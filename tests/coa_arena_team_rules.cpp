// The arena teams of the bot pool: line-ups, ratings, gear tiers, opponents (src/Bot/CoaArenaTeamRules.h).
#include "CoaArenaTeamRules.h"

#undef NDEBUG
#include <cassert>
#include <map>
#include <set>

using namespace CoaArenaTeamRules;
using CoaBotPoolRules::ROLE_DPS;
using CoaBotPoolRules::ROLE_HEAL;
using CoaBotPoolRules::ROLE_TANK;

namespace
{
// 60 % damage, 20 % tanks, 20 % healers, as the pool.
std::array<std::vector<Fighter>, 2> Bots(uint32_t perFaction)
{
    std::array<std::vector<Fighter>, 2> factions;
    for (uint32_t f = 0; f < 2; ++f)
        for (uint32_t i = 0; i < perFaction; ++i)
            factions[f].push_back({ f * 1000 + i + 1, uint8_t(12 + i % 21),
                                    uint8_t(i % 5 == 0 ? ROLE_TANK : i % 5 == 1 ? ROLE_HEAL : ROLE_DPS) });
    return factions;
}
}

int main()
{
    // 340 bots at the top level: 30, 30 and 20 teams of one faction each, nobody in two, no tank.
    std::array<std::vector<Fighter>, 2> const factions = Bots(170);
    std::map<uint32_t, Fighter> byGuid;
    for (auto const& faction : factions)
        for (Fighter const& fighter : faction)
            byGuid[fighter.guid] = fighter;
    std::vector<Team> const teams = Form(factions, { 30, 30, 20 });
    std::map<uint8_t, uint32_t> count, healers;
    std::set<uint32_t> used;
    uint32_t alliance = 0;
    for (Team const& team : teams)
    {
        ++count[team.type];
        assert(team.members.size() == team.type);
        std::set<uint8_t> classes;
        for (uint32_t const guid : team.members)
        {
            assert(used.insert(guid).second);
            assert(guid / 1000 == team.members[0] / 1000);
            assert(byGuid[guid].role != ROLE_TANK);
            healers[team.type] += byGuid[guid].role == ROLE_HEAL;
            classes.insert(byGuid[guid].classId);
        }
        assert(classes.size() + 1 >= team.type);
        alliance += team.members[0] < 1000;
    }
    assert(count[2] == 30 && count[3] == 30 && count[5] == 20);
    assert(healers[2] >= 11 && healers[2] <= 15 && healers[3] >= 26 && healers[5] >= 20);
    assert(alliance >= 36 && alliance <= 44);

    // Too few bots: every type gets its share, none is short of members.
    std::map<uint8_t, uint32_t> few;
    for (Team const& team : Form(Bots(40), { 30, 30, 20 }))
    {
        assert(team.members.size() == team.type);
        ++few[team.type];
    }
    assert(few[2] >= 6 && few[3] >= 6 && few[5] >= 4 && few[2] < 30);
    assert(Form({}, { 30, 30, 20 }).empty() && Form(factions, { 0, 0, 0 }).empty());

    // Most teams in the middle, both ends reached.
    uint32_t middle = 0, last = 0;
    for (uint32_t i = 0; i < 30; ++i)
    {
        uint32_t const rating = Rating(i, 30, 1000, 2200);
        assert(rating > last && rating >= 1000 && rating <= 2200);
        last = rating;
        middle += rating >= 1400 && rating <= 1800;
    }
    assert(Rating(0, 30, 1000, 2200) < 1150 && last > 2050 && middle >= 13);
    assert(Rating(0, 1, 1000, 2200) == 1600 && Rating(0, 1, 1500, 1500) == 1500);

    // New teams take the ratings those there leave open.
    std::vector<uint32_t> const open = OpenRatings({ Rating(0, 4, 1000, 2200) + 5, Rating(3, 4, 1000, 2200) }, 4, 1000, 2200);
    assert(open.size() == 2 && open[0] == Rating(1, 4, 1000, 2200) && open[1] == Rating(2, 4, 1000, 2200));
    assert(OpenRatings({ 1, 2, 3 }, 2, 1000, 2200).empty());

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
