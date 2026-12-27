// The arena teams of the bot pool: line-ups, ratings, gear tiers, opponents (src/Bot/CoaArenaTeamRules.h).
#include "CoaArenaTeamRules.h"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <map>
#include <set>

using namespace CoaArenaTeamRules;
using CoaBotPoolRules::ROLE_DPS;
using CoaBotPoolRules::ROLE_HEAL;
using CoaBotPoolRules::ROLE_TANK;

namespace
{
// 60 % damage, 20 % tanks, 20 % healers, as the pool.
std::vector<Fighter> Bots(uint32_t count)
{
    std::vector<Fighter> bots;
    for (uint32_t i = 0; i < count; ++i)
        bots.push_back({ i + 1, uint8_t(12 + i % 21),
                         uint8_t(i % 5 == 0 ? ROLE_TANK : i % 5 == 1 ? ROLE_HEAL : ROLE_DPS) });
    return bots;
}

std::vector<Fighter> Of(uint32_t healers, uint32_t damage)
{
    std::vector<Fighter> bots;
    for (uint32_t i = 0; i < healers + damage; ++i)
        bots.push_back({ i + 1, uint8_t(12 + i % 21), uint8_t(i < healers ? ROLE_HEAL : ROLE_DPS) });
    return bots;
}

std::map<uint8_t, uint32_t> Count(std::vector<Team> const& teams)
{
    std::map<uint8_t, uint32_t> count;
    for (Team const& team : teams)
        ++count[team.type];
    return count;
}

// What holds for any teams made of these bots; returns the bots in one.
std::size_t Check(std::vector<Fighter> const& bots, std::vector<Team> const& teams, uint32_t range)
{
    std::map<uint32_t, Fighter> byGuid;
    uint32_t fighting = 0;
    for (Fighter const& bot : bots)
    {
        byGuid[bot.guid] = bot;
        fighting += Fights(bot);
    }
    std::set<std::pair<uint8_t, uint32_t>> used;
    std::set<uint32_t> members;
    for (Team const& team : teams)
    {
        assert(team.members.size() == team.type);
        uint32_t healers = 0, low = 100000, high = 0;
        for (uint32_t const guid : team.members)
        {
            Fighter const& bot = byGuid.at(guid);
            assert(used.insert({ team.type, guid }).second && Fights(bot) && bot.rated);
            members.insert(guid);
            healers += bot.role == ROLE_HEAL;
            low = std::min(low, bot.rating);
            high = std::max(high, bot.rating);
        }
        assert(healers <= (team.type == 5 ? 2u : 1u) && (team.type != 5 || healers));
        assert(team.rating >= low && team.rating <= high && team.rating > 0);
        assert(high - low <= 2 * Reach(high, team.type, range, fighting));
    }
    return members.size();
}
}

int main()
{
    // Evenly spread, both ends reached, never 0.
    assert(Rating(0, 30, 0, 2200) == 1 && Rating(29, 30, 0, 2200) == 2200 && Rating(0, 1, 1000, 2200) == 1600);
    assert(Rating(3, 5, 1500, 1500) == 1500);
    std::vector<uint32_t> const open = OpenRatings({ Rating(0, 4, 1000, 2200) + 5, Rating(3, 4, 1000, 2200) }, 4, 1000, 2200);
    assert(open.size() == 2 && open[0] == Rating(1, 4, 1000, 2200) && open[1] == Rating(2, 4, 1000, 2200));
    assert(OpenRatings({ 1, 2, 3 }, 2, 1000, 2200).empty());

    // 170 bots of a faction at the top level, 34 of them tanks: nearly all of the others play in all three types.
    std::vector<Fighter> bots = Bots(170);
    Rate(bots, 0, 2200);
    std::vector<Team> const teams = Form(bots, 2200);
    assert(Check(bots, teams, 2200) >= 132);
    std::map<uint8_t, uint32_t> count = Count(teams);
    std::printf("170 bots: %u, %u, %u teams\n", count[2], count[3], count[5]);
    assert(count[2] >= 64 && count[3] >= 42 && count[5] >= 23);
    for (uint8_t const type : TYPES)
        for (uint32_t from = 0; from < 2200; from += 200)
        {
            uint32_t here = 0;
            for (Team const& team : teams)
                here += team.type == type && team.rating >= from && team.rating <= from + 200;
            assert(here >= 1);  // no gap anywhere
        }

    // Most have a healer.
    uint32_t healed = 0;
    for (Team const& team : teams)
        for (uint32_t const guid : team.members)
            healed += team.type == 3 && bots[guid - 1].role == ROLE_HEAL;
    assert(healed * 10 >= count[3] * 6);

    // Three pairs at 1800: two teams of three with the same bots.
    std::vector<Fighter> six = Of(2, 4);
    for (Fighter& bot : six)
    {
        bot.rated = true;
        bot.rating = 1780 + bot.guid * 5;
        bot.taken[0] = true;
    }
    std::vector<Team> const threes = Form(six, 2200);
    assert(Count(threes)[2] == 0 && Count(threes)[3] == 2 && Count(threes)[5] == 1);
    Check(six, threes, 2200);

    // Nobody to team up with: left out, no team founded short.
    for (auto const& [healers, damage] : std::vector<std::pair<uint32_t, uint32_t>>{
             { 0, 0 }, { 2, 0 }, { 1, 0 }, { 0, 1 }, { 5, 1 }, { 1, 1 }, { 0, 5 }, { 1, 4 }, { 40, 3 }, { 0, 40 } })
    {
        std::vector<Fighter> few = Of(healers, damage);
        Rate(few, 1500, 1500);
        std::vector<Team> const made = Form(few, 0);
        Check(few, made, 0);
        std::map<uint8_t, uint32_t> n = Count(made);
        assert(n[2] == (healers >= damage ? damage : healers + (damage - healers) / 2));
        assert(!healers || damage < 5 || n[5]);
        assert(healers || !n[5]);
    }
    // Any number of bots, any range.
    for (uint32_t n = 0; n < 60; ++n)
        for (uint32_t high : { 0u, 1000u, 2200u, 3000u })
        {
            std::vector<Fighter> some = Bots(n);
            for (std::size_t i = 0; i < some.size(); i += 7)
            {
                some[i].rated = true;
                some[i].rating = uint32_t(i * 90);
                some[i].taken[i % 3] = true;
            }
            Rate(some, 0, high);
            Check(some, Form(some, high), high);
        }
    assert(Form({}, 2200).empty());

    assert(GearTier(0) == 0 && GearTier(1299) == 0 && GearTier(1300) == 1 && GearTier(1500) == 2 &&
           GearTier(1700) == 3 && GearTier(1900) == 4);

    std::vector<Opponent> const near = { { 1, 1000 }, { 2, 1640 }, { 3, 1510 }, { 4, 2100 } };
    assert(PickOpponent(near, 1500, 150) == 2);
    assert(PickOpponent(near, 1700, 50) == 2);
    assert(PickOpponent(near, 2400, 150) == 4);
    assert(PickOpponent({ { 1, 1500, true }, { 2, 2200 } }, 1500, 150) == 2);
    assert(PickOpponent({ { 1, 1500, true } }, 1500, 150) == 1);
    assert(PickOpponent({}, 1500, 150) == 0);
    return 0;
}
