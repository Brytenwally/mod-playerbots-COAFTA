/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_FTA_MARKER_RULES_H
#define PLAYERBOTS_FTA_MARKER_RULES_H

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

// The ground markers of From The Ashes' own encounters (the Well of Eternity, the Dark Portal siege): a helper creature
// whose display tells the shape and the purpose, and whose scale tells the size. They announce a hit and carry no aura,
// so "avoid aoe" does not see them. Mirrors the core's scripts/Custom/encounter_telegraph.cpp (DEFINITIONS): compare the
// two after an update of the core. Pure geometry, no core types (tests/fta_marker_rules.cpp).
namespace FtaMarkerRules
{
    inline constexpr std::uint32_t HELPER_ENTRY = 972800;
    inline constexpr float CLEARANCE = 1.5f;        // yards kept from the edge of a marker
    inline constexpr float HEIGHT_TOLERANCE = 5.0f; // the core hits up to this far above or below
    inline constexpr float MIN_EXTENT = 0.5f;
    inline constexpr float MAX_EXTENT = 100.0f;
    inline constexpr float PI = 3.14159265358979f;

    enum class Shape : std::uint8_t
    {
        None,  // not a danger: a soak circle, or another display (a beam)
        Circle,
        Line,
        Cone
    };

    struct Marker
    {
        Shape shape = Shape::None;
        float x = 0.0f, y = 0.0f, heading = 0.0f;
        float extent = 0.0f;  // radius of a circle, length of a line, reach of a cone
        float c = 1.0f, s = 0.0f;  // cosine and sine of the heading
    };

    inline Shape ShapeOf(std::uint32_t display)
    {
        switch (display)
        {
            case 972800: case 972801: case 972802: case 972803: case 972804: case 972830: case 972836:
                return Shape::Circle;
            case 972807: case 972814: case 972818: case 972822: case 972825: case 972831: case 972837:
                return Shape::Line;
            case 972808: case 972809: case 972810: case 972819: case 972826: case 972832: case 972838:
                return Shape::Cone;
            default:
                return Shape::None;
        }
    }

    // The danger a helper of this display and scale shows; Shape::None when it shows none.
    inline Marker Read(std::uint32_t display, float scale, float x, float y, float heading)
    {
        Marker marker{ShapeOf(display), x, y, heading, 0.0f, std::cos(heading), std::sin(heading)};
        float const base = marker.shape == Shape::Circle ? 5.0f : marker.shape == Shape::Line ? 20.0f : 10.0f;
        marker.extent = base * scale;
        if (!std::isfinite(marker.extent) || marker.extent < MIN_EXTENT || marker.extent > MAX_EXTENT)
            marker.shape = Shape::None;
        return marker;
    }

    // Yards from the point to the marker's edge; 0 inside it.
    inline float Distance(Marker const& marker, float x, float y)
    {
        float const dx = x - marker.x, dy = y - marker.y;
        if (marker.shape == Shape::Circle)
            return std::max(0.0f, std::hypot(dx, dy) - marker.extent);

        float const forward = dx * marker.c + dy * marker.s;
        float const side = std::fabs(dy * marker.c - dx * marker.s);
        if (marker.shape == Shape::Line)
        {
            // 4 yd wide at 20 yd long, both scaled.
            float const past = std::max({0.0f, -forward, forward - marker.extent});
            return std::hypot(past, std::max(0.0f, side - marker.extent * 0.1f));
        }
        if (marker.shape == Shape::Cone)
        {
            // A sector of 60 degrees.
            constexpr float cosHalf = 0.8660254f, sinHalf = 0.5f;
            if (side * cosHalf <= forward * sinHalf)
                return std::max(0.0f, std::hypot(forward, side) - marker.extent);
            float const along = std::clamp(forward * cosHalf + side * sinHalf, 0.0f, marker.extent);
            return std::hypot(forward - along * cosHalf, side - along * sinHalf);
        }
        return MAX_EXTENT;
    }

    inline bool InDanger(std::vector<Marker> const& markers, float x, float y, float clearance = CLEARANCE)
    {
        for (Marker const& marker : markers)
            if (marker.shape != Shape::None && Distance(marker, x, y) < clearance)
                return true;
        return false;
    }

    // Yards of the straight way that lie in danger, by steps of about a yard.
    inline float DangerOnWay(std::vector<Marker> const& markers, float x0, float y0, float x1, float y1,
                             float clearance = CLEARANCE)
    {
        float const length = std::hypot(x1 - x0, y1 - y0);
        int const steps = std::max(1, int(std::ceil(length)));
        int hits = 0;
        for (int i = 1; i <= steps; ++i)
            if (InDanger(markers, x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps, clearance))
                ++hits;
        return length * hits / steps;
    }

    // Whether a bot out of danger would walk into it. One that stands in danger may always move.
    inline bool WalksIn(std::vector<Marker> const& markers, float x0, float y0, float x1, float y1)
    {
        return !markers.empty() && !InDanger(markers, x0, y0) && DangerOnWay(markers, x0, y0, x1, y1) > 0.0f;
    }

    struct Spot
    {
        float x, y, cost;
    };

    // Safe points around the bot, best first: the least way to walk, and least of it in danger, then near enough to the
    // target (`range` yards from its centre, 0 without one) to go on fighting.
    inline std::vector<Spot> SafeSpots(std::vector<Marker> const& markers, float x, float y, float targetX,
                                       float targetY, float range)
    {
        std::vector<Spot> spots;
        constexpr int angles = 24;
        constexpr std::size_t enough = 16;
        auto const cheaper = [](Spot const& a, Spot const& b) { return a.cost < b.cost; };
        for (float distance = 2.0f; distance <= 40.0f; distance += distance < 12.0f ? 1.0f : 2.0f)
        {
            // No spot this far or farther costs less than its distance.
            if (spots.size() > enough)
            {
                std::nth_element(spots.begin(), spots.begin() + enough, spots.end(), cheaper);
                if (spots[enough].cost <= distance)
                    break;
            }
            for (int i = 0; i < angles; ++i)
            {
                float const angle = 2.0f * PI * i / angles;
                float const px = x + distance * std::cos(angle), py = y + distance * std::sin(angle);
                if (InDanger(markers, px, py))
                    continue;
                float cost = distance + DangerOnWay(markers, x, y, px, py, 0.0f);
                if (range > 0.0f)
                    cost += 0.5f * std::max(0.0f, std::hypot(px - targetX, py - targetY) - range);
                spots.push_back({px, py, cost});
            }
        }
        std::sort(spots.begin(), spots.end(), cheaper);
        return spots;
    }
}

#endif
