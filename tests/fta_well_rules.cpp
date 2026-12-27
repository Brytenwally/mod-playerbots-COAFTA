// The Well of Eternity's rules (src/Ai/Fta/FtaWellRules.h), with Perotharn's hunt played out against the bots' way out.
#include "Ai/Fta/FtaWellRules.h"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <random>

using namespace FtaWellRules;
using FtaMarkerRules::InDanger;
using FtaMarkerRules::Marker;

static std::mt19937 rng(11);
static float Roll(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); }

// The hunt of boss_fta_perotharn.cpp: eight eyes fan out from the centre and sweep the arena at 7 yd/s for 18 s, seeing
// 4 yd around after the first three. The bots walk 7 yd/s, look every 200 ms and act up to 200 ms later.
// `dodge` false: they stand still. Returns the share of hunts in which nobody is found.
static float Hunts(int hunts, int bots, bool dodge)
{
    struct Eye { float x, y, gx, gy; };
    struct Bot { float x, y, gx, gy; bool going; };
    int hidden = 0;
    for (int hunt = 0; hunt < hunts; ++hunt)
    {
        std::vector<Eye> eyes(8);
        float const first = Roll(0, 6.28f);
        for (int i = 0; i < 8; ++i)
        {
            float const a = first + 6.2832f * i / 8 + Roll(-0.196f, 0.196f), r = Roll(40, 50);
            eyes[i] = {0, 0, r * std::cos(a), r * std::sin(a)};
        }
        std::vector<Bot> group(bots);
        float const cx = Roll(-30, 30), cy = Roll(-30, 30);
        for (Bot& b : group)
            b = {cx + Roll(-8, 8), cy + Roll(-8, 8), 0, 0, false};
        bool found = false;
        for (int tick = 0; tick < 180 && !found; ++tick)  // 100 ms
        {
            for (Eye& e : eyes)
            {
                float const d = std::hypot(e.gx - e.x, e.gy - e.y);
                if (d <= 0.7f)
                    for (;;)
                    {
                        float const a = Roll(0, 6.2832f), r = 60 * std::sqrt(Roll(0, 1));
                        e.gx = r * std::cos(a);
                        e.gy = r * std::sin(a);
                        float const leg = std::hypot(e.gx - e.x, e.gy - e.y);
                        if (leg >= 10 && leg <= 50)
                            break;
                    }
                else
                {
                    e.x += (e.gx - e.x) / d * 0.7f;
                    e.y += (e.gy - e.y) / d * 0.7f;
                }
            }
            std::vector<Marker> markers;
            std::vector<Walker> walkers;
            for (Eye const& e : eyes)
                walkers.push_back({HUNTING_EYE, e.x, e.y, std::atan2(e.gy - e.y, e.gx - e.x), true});
            AddHazards(markers, walkers, false, false);
            for (std::size_t i = 0; i < group.size(); ++i)
            {
                Bot& b = group[i];
                if (dodge && (tick + int(i)) % 3 == 0 && InDanger(markers, b.x, b.y) &&
                    !(b.going && !InDanger(markers, b.gx, b.gy)))
                {
                    auto const spots = FtaMarkerRules::SafeSpots(markers, b.x, b.y, 0, 0, 0);
                    if (!spots.empty())
                    {
                        b.gx = spots[0].x;
                        b.gy = spots[0].y;
                        b.going = true;
                    }
                }
                if (b.going)
                {
                    float const d = std::hypot(b.gx - b.x, b.gy - b.y);
                    if (d <= 0.7f)
                        b.going = false;
                    else
                    {
                        b.x += (b.gx - b.x) / d * 0.7f;
                        b.y += (b.gy - b.y) / d * 0.7f;
                    }
                }
                if (tick >= 30 && tick % 2 == 0)
                    for (Eye const& e : eyes)
                        found |= std::hypot(e.x - b.x, e.y - b.y) <= 4.0f;
            }
        }
        hidden += !found;
    }
    return float(hidden) / hunts;
}

int main()
{
    // Targets.
    assert(Protected(AZSHARA, true) && Protected(MANNOROTH, false) && !Protected(MANNOROTH, true));
    assert(!Protected(VAROTHEN, false));
    std::vector<Target> const finale = {{MANNOROTH, 5, true}, {FINALE_DEMON, 30, false}, {FINALE_DEMON, 20, false},
                                        {BAT_RIDER, 8, false}, {939011, 1, false}};
    assert(Pick(finale, true) == 2 && Pick(finale, false) == 3);
    assert(Pick({{FIRE_MAGUS, 5, false}, {FROST_MAGUS, 30, true}, {SERVANT_HAND, 20, false}}, true) == 1);
    assert(Pick({{FIRE_MAGUS, 5, false}, {FROST_MAGUS, 30, true}, {SERVANT_HAND, 20, false}}, false) == 2);
    assert(Pick({{FROST_MAGUS, 30, true}, {FIRE_MAGUS, 5, false}}, true) == 0);
    assert(Pick({{AZSHARA, 5, true}, {939011, 5, false}}, true) == -1);

    // The courtyard's rows are a wall while they march; the guardians only see a bot without the cloak.
    std::vector<Marker> rows;
    std::vector<Walker> demons;
    for (float x = -30; x <= 30; x += 2.33f)
        for (float y : {-2.0f, 2.0f})
            demons.push_back({MARCHING_DEMON, x, y, 0, true});
    AddHazards(rows, demons, true, false);
    assert(rows.size() < 80);
    assert(FtaMarkerRules::WalksIn(rows, 0, -10, 0, 10) && !FtaMarkerRules::WalksIn(rows, 0, -10, 10, -10));
    for (float x = -20; x <= 20; x += 1.0f)
        assert(InDanger(rows, x, 0) && FtaMarkerRules::SafeSpots(rows, x, -5, 0, 0, 0)[0].y < -5);
    std::vector<Marker> guard;
    AddHazards(guard, {{COURTYARD_GUARDIAN, 0, 0, 0, false}}, true, false);
    assert(guard.empty());
    AddHazards(guard, {{COURTYARD_GUARDIAN, 0, 0, 0, false}}, false, false);
    assert(InDanger(guard, 8, 0) && !InDanger(guard, 10, 0));

    // The green circle.
    std::vector<Soaker> const soakers = {{1, 12, true, true}, {2, 20, false, true}, {3, 25, false, true},
                                         {4, 15, false, false}};
    assert(Soaks(soakers, 2) && Soaks(soakers, 3) && !Soaks(soakers, 1) && !Soaks(soakers, 4));
    assert(Soaks({{1, 7, true, true}, {2, 20, false, true}, {3, 25, false, true}}, 1));
    assert(!Soaks({}, 1));
    float x = 0, y = 0;
    assert(SoakSpot({}, 0, 0, 30, 0, x, y) && std::hypot(x, y) <= SOAK_INSIDE + 0.01f && x > 7);
    assert(SoakSpot({Disc(8, 0, 4)}, 0, 0, 30, 0, x, y) && !InDanger({Disc(8, 0, 4)}, x, y));
    assert(!SoakSpot({Disc(0, 0, 15)}, 0, 0, 30, 0, x, y));

    for (int bots : {1, 9, 24})
    {
        float const still = Hunts(400, bots, false), dodge = Hunts(400, bots, true);
        std::printf("hunt, %2d bots: nobody found in %3.0f%% (standing still %3.0f%%)\n", bots, dodge * 100, still * 100);
        if (bots == 9)
            assert(dodge > 0.6f && dodge > still + 0.3f);
    }
    std::puts("ok");
}
