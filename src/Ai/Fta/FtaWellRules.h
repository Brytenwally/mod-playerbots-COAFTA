/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_FTA_WELL_RULES_H
#define PLAYERBOTS_FTA_WELL_RULES_H

#include "FtaMarkerRules.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

// The Well of Eternity, From The Ashes' own raid (map 939): the decisions, without core types (tests/fta_well_rules.cpp).
// Ids and radii mirror the core's scripts/Custom/WellOfEternity, the target order its AI/NpcBots/bot_well_of_eternity.h:
// compare them after an update of the core.
namespace FtaWellRules
{
    inline constexpr std::uint32_t MAP_ID = 939;

    enum Entries : std::uint32_t
    {
        PEROTHARN = 939001,
        AZSHARA = 939002,
        MANNOROTH = 939003,
        VAROTHEN = 939004,
        HUNTING_EYE = 939020,
        FIRE_MAGUS = 939021,
        FROST_MAGUS = 939022,
        ARCANE_MAGUS = 939023,
        FINALE_DEMON = 939026,
        MARCHING_DEMON = 939033,
        COURTYARD_GUARDIAN = 939034,
        SERVANT_HAND = 939035,
        ARCANE_BOMB = 939041,
        BAT_RIDER = 939042
    };

    // CreatureAI::GetData of the raid's scripts.
    inline constexpr std::uint32_t DATA_BOSS_ATTACKABLE = 1000;
    inline constexpr std::uint32_t DATA_COURTYARD_HELD = 1002;
    inline constexpr std::uint32_t DATA_HIDING = 1101;

    inline constexpr std::uint32_t SPELL_SHADOWCLOAK = 939107;  // Illidan's, on the way through the courtyard
    inline constexpr std::uint32_t SOAK_DISPLAY = 972806;       // Mannoroth's green circle
    inline constexpr float SOAK_RADIUS = 10.0f;

    // ---- targets ----

    inline constexpr unsigned USUAL_CHOICE = 100;

    // The lower the sooner. USUAL_CHOICE: left to the usual choice.
    inline unsigned Priority(std::uint32_t entry)
    {
        switch (entry)
        {
            case SERVANT_HAND:  // holds a raider in fear until it dies, four seconds at most
                return 0;
            case VAROTHEN:
                return 2;
            case FIRE_MAGUS: case FROST_MAGUS: case ARCANE_MAGUS:
                return 3;
            case FINALE_DEMON: case BAT_RIDER:
                return 4;
            case PEROTHARN: case MANNOROTH:
                return 5;
            default:
                return USUAL_CHOICE;
        }
    }

    // A boss nothing can hurt now. Azshara never can be: her council is the fight.
    inline bool Protected(std::uint32_t entry, bool attackable)
    {
        return entry == AZSHARA || ((entry == PEROTHARN || entry == MANNOROTH) && !attackable);
    }

    // Whether a damage dealer goes for it at all from this far.
    inline bool WorthGoing(std::uint32_t entry, bool melee, float distance)
    {
        if (entry == SERVANT_HAND)
            return distance <= (melee ? 12.0f : 35.0f);  // gone before anyone farther gets there
        if (entry == BAT_RIDER)
            return !melee;  // in the air
        return true;
    }

    struct Target
    {
        std::uint32_t entry;
        float distance;
        bool current;
    };

    // The one to attack, -1 for none of the list. The current target is kept against others of the same priority.
    inline int Pick(std::vector<Target> const& targets, bool melee)
    {
        int best = -1;
        for (std::size_t i = 0; i < targets.size(); ++i)
        {
            Target const& t = targets[i];
            unsigned const priority = Priority(t.entry);
            if (priority == USUAL_CHOICE || !WorthGoing(t.entry, melee, t.distance))
                continue;
            if (best >= 0)
            {
                Target const& b = targets[best];
                unsigned const old = Priority(b.entry);
                if (priority > old || (priority == old && (b.current || (!t.current && t.distance >= b.distance))))
                    continue;
            }
            best = int(i);
        }
        return best;
    }

    // ---- things that walk about and must not be touched ----

    inline FtaMarkerRules::Marker Disc(float x, float y, float radius)
    {
        return {FtaMarkerRules::Shape::Circle, x, y, 0.0f, radius, 1.0f, 0.0f};
    }

    struct Walker
    {
        std::uint32_t entry;
        float x, y, heading;
        bool moving;
    };

    // Their bodies now and where they will be next. `cloaked`: the bot carries Illidan's cloak, the guardians do not
    // see it. `pet`: the bot has one, and an eye that finds a pet has found its owner.
    inline void AddHazards(std::vector<FtaMarkerRules::Marker>& markers, std::vector<Walker> const& walkers,
                           bool cloaked, bool pet)
    {
        struct Reach
        {
            float radius = 0.0f, ahead = 0.0f, step = 3.0f;
        };
        auto const reachOf = [&](std::uint32_t entry) -> Reach
        {
            switch (entry)
            {
                case MARCHING_DEMON:  // rows 2.3 yd apart, 7 yd/s, each touch kills
                    return {2.6f, 6.0f};
                case HUNTING_EYE:  // finds at 4 yd; 7 yd/s, as fast as the bot
                    return {pet ? 6.5f : 4.5f, 8.0f, 4.0f};
                case COURTYARD_GUARDIAN:
                    return {cloaked ? 0.0f : 8.0f};
                case ARCANE_BOMB:  // 4 yd/s
                    return {2.5f, 3.0f};
                default:
                    return {};
            }
        };
        for (Walker const& w : walkers)
            if (float const radius = reachOf(w.entry).radius; radius > 0.0f)
                markers.push_back(Disc(w.x, w.y, radius));
        for (Walker const& w : walkers)
        {
            Reach const reach = reachOf(w.entry);
            if (!w.moving || reach.radius <= 0.0f)
                continue;
            for (float forward = reach.step; forward <= reach.ahead; forward += reach.step)
            {
                float const x = w.x + forward * std::cos(w.heading), y = w.y + forward * std::sin(w.heading);
                // In a row the next one already stands there.
                if (std::none_of(markers.begin(), markers.end(), [&](FtaMarkerRules::Marker const& m)
                                 { return m.shape == FtaMarkerRules::Shape::Circle &&
                                          std::hypot(m.x - x, m.y - y) + reach.radius <= m.extent + 1.2f; }))
                    markers.push_back(Disc(x, y, reach.radius));
            }
        }
    }

    // ---- Mannoroth's green circle: somebody has to stand in it after six seconds ----

    inline constexpr std::size_t SOAKERS = 2;  // one is enough, the second in case the first has to dodge
    inline constexpr float SOAK_INSIDE = SOAK_RADIUS - 2.0f;

    struct Soaker
    {
        std::uint64_t id;
        float distance;  // to the centre
        bool melee;
        bool wayClear;
    };

    // Whether `id` is one of those who go: the nearest, ranged before melee, a clear way first.
    inline bool Soaks(std::vector<Soaker> candidates, std::uint64_t id)
    {
        auto const cost = [](Soaker const& s)
        {
            // Whoever is in already stays.
            if (s.distance <= SOAK_INSIDE)
                return 0.0f;
            return s.distance + (s.melee ? 15.0f : 0.0f) + (s.wayClear ? 0.0f : 50.0f);
        };
        std::sort(candidates.begin(), candidates.end(), [&](Soaker const& a, Soaker const& b)
                  { return cost(a) != cost(b) ? cost(a) < cost(b) : a.id < b.id; });
        for (std::size_t i = 0; i < std::min(SOAKERS, candidates.size()); ++i)
            if (candidates[i].id == id)
                return true;
        return false;
    }

    // The nearest safe place inside the circle with a safe way to it; false when there is none.
    inline bool SoakSpot(std::vector<FtaMarkerRules::Marker> const& markers, float cx, float cy, float x, float y,
                         float& outX, float& outY)
    {
        float best = -1.0f;
        for (int ring = 0; ring <= 3; ++ring)
            for (int i = 0; i < (ring ? 12 : 1); ++i)
            {
                float const angle = 2.0f * FtaMarkerRules::PI * i / 12, distance = ring * SOAK_INSIDE / 3.0f;
                float const px = cx + distance * std::cos(angle), py = cy + distance * std::sin(angle);
                float const way = std::hypot(px - x, py - y);
                if ((best >= 0.0f && way >= best) || FtaMarkerRules::InDanger(markers, px, py) ||
                    FtaMarkerRules::WalksIn(markers, x, y, px, py))
                    continue;
                best = way;
                outX = px;
                outY = py;
            }
        return best >= 0.0f;
    }
}

#endif
