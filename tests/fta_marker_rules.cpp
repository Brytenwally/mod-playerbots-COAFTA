// From The Ashes' ground markers (src/Ai/Fta/FtaMarkerRules.h), checked against the core's own hit test.
#include "Ai/Fta/FtaMarkerRules.h"
#include FTA_GEOMETRY

#undef NDEBUG
#include <cassert>
#include <chrono>
#include <cstdio>
#include <random>

using namespace FtaMarkerRules;

int main()
{
    assert(ShapeOf(972805) == Shape::None && ShapeOf(972839) == Shape::None);  // soak circles
    assert(ShapeOf(11686) == Shape::None);                                    // the helper before its display is set
    assert(Read(972800, 0.0f, 0, 0, 0).shape == Shape::None);

    // Inside for the core <=> distance 0 here, over random markers and points.
    std::mt19937 rng(7);
    auto roll = [&rng](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
    struct { std::uint32_t display; EncounterTelegraph::Geometry shape; float base, width, cone; } const kinds[] = {
        {972836, EncounterTelegraph::Geometry::Circle, 5, 0, 0},
        {972814, EncounterTelegraph::Geometry::Line, 20, 4, 0},
        {972838, EncounterTelegraph::Geometry::Cone, 10, 0, 60}};
    int inside = 0;
    for (int i = 0; i < 300000; ++i)
    {
        auto const& kind = kinds[i % 3];
        float const scale = roll(0.3f, 3.0f), heading = roll(0, 6.28f), dx = roll(-40, 40), dy = roll(-40, 40);
        Marker const marker = Read(kind.display, scale, 100, -50, heading);
        bool const core = EncounterTelegraph::ShapeContains2D(kind.shape, dx, dy, heading, kind.base * scale,
                                                              kind.width * scale, kind.cone);
        float const distance = Distance(marker, 100 + dx, -50 + dy);
        assert(core ? distance < 0.01f : distance >= 0.0f);
        if (!core && distance == 0.0f)
            assert(EncounterTelegraph::ShapeContains2D(kind.shape, dx, dy, heading, kind.base * scale + 0.01f,
                                                       kind.width * scale + 0.01f, kind.cone + 0.1f));
        inside += core;
    }
    assert(inside > 1000);

    // Encounters: every bot standing in danger has a safe spot, and walking there is short.
    float worst = 0.0f; double slowest = 0.0;
    auto check = [&](std::vector<Marker> const& markers, char const* name)
    {
        float far = 0.0f;
        for (int i = 0; i < 300; ++i)
        {
            float const x = roll(-25, 25), y = roll(-25, 25);
            if (!InDanger(markers, x, y))
                continue;
            auto const start = std::chrono::steady_clock::now();
            std::vector<Spot> const spots = SafeSpots(markers, x, y, 0, 0, 5);
            slowest = std::max(slowest, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            assert(!spots.empty());
            assert(!InDanger(markers, spots[0].x, spots[0].y));
            far = std::max(far, std::hypot(spots[0].x - x, spots[0].y - y));
        }
        std::printf("%-22s longest way out %.0f yd\n", name, far);
        worst = std::max(worst, far);
    };
    check({Read(972836, 1.2f, 0, 0, 0)}, "one 6 yd circle");
    check({Read(972838, 2.0f, 0, 0, 0)}, "20 yd cone");
    std::vector<Marker> rays;  // ten rays of four 25 x 5 yd pieces, from two sources
    for (int source = 0; source < 2; ++source)
        for (int ray = 0; ray < 5; ++ray)
            for (int part = 0; part < 4; ++part)
            {
                float const heading = source * PI + (ray - 2) * 0.5f, ox = source ? 40.0f : -40.0f;
                rays.push_back(Read(972814, 1.25f, ox + part * 25 * std::cos(heading), part * 25 * std::sin(heading), heading));
            }
    check(rays, "ten rays");
    std::vector<Marker> storm;  // six arms of circles
    for (int arm = 0; arm < 6; ++arm)
        for (int step = 1; step < 6; ++step)
            storm.push_back(Read(972836, 1.0f, step * 9 * std::cos(arm * PI / 3), step * 9 * std::sin(arm * PI / 3), 0));
    check(storm, "six arms of circles");
    assert(worst <= 14.0f);
    std::printf("slowest search %.2f ms\n", slowest);

    // Walking in from outside is refused; leaving, or passing beside it, is not.
    std::vector<Marker> const circle{Read(972800, 1.0f, 0, 0, 0)};
    assert(WalksIn(circle, 20, 0, 3, 0) && WalksIn(circle, 20, 0, -20, 0));
    assert(!WalksIn(circle, 20, 0, 20, 20) && !WalksIn(circle, 2, 0, 20, 0));
    assert(!WalksIn({}, 0, 0, 5, 5));
    std::puts("ok");
}
