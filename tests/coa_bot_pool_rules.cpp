// The bot pool: places by level and role, seats a dungeon party lacks (src/Bot/CoaBotPoolRules.h).
#include "CoaBotPoolRules.h"

#undef NDEBUG
#include <cassert>
#include <set>

using namespace CoaBotPoolRules;

namespace
{
std::vector<Member> Faction(uint32_t size)
{
    // 21 classes: 11 can tank, 8 heal, some both; all deal damage.
    std::vector<Member> members;
    for (uint32_t i = 0; i < size; ++i)
    {
        Member m;
        m.guid = i + 1;
        m.classId = uint8_t(12 + i % 21);
        m.canPlay = Mask(ROLE_DPS);
        if (m.classId < 23)
            m.canPlay |= Mask(ROLE_TANK);
        if (m.classId >= 20 && m.classId < 28)
            m.canPlay |= Mask(ROLE_HEAL);
        members.push_back(m);
    }
    return members;
}
}

int main()
{
    Plan plan;
    std::vector<Member> members = Faction(750);
    Assign(members, plan);

    std::map<uint32_t, uint32_t> brackets, levels;
    std::array<uint32_t, ROLES> roles{};
    std::map<std::pair<uint8_t, uint32_t>, uint32_t> roleBracket;
    std::map<uint8_t, std::set<uint8_t>> tankClasses;
    for (Member const& m : members)
    {
        assert(m.level >= 1 && m.level <= 60);
        assert(m.canPlay & Mask(m.role));
        ++roles[m.role];
        ++brackets[BracketOf(m.level)];
        ++levels[m.level];
        ++roleBracket[{ m.role, BracketOf(m.level) }];
        tankClasses[m.role].insert(m.classId);
    }
    assert(roles[ROLE_TANK] == 150 && roles[ROLE_HEAL] == 150 && roles[ROLE_DPS] == 450);
    assert(brackets.size() == 7 && levels.size() == 60);
    for (auto const& [bracket, n] : brackets)
        assert(n >= 105 && n <= 109);
    for (auto const& [key, n] : roleBracket)
        assert(key.first == ROLE_DPS ? n >= 64 && n <= 65 : n >= 21 && n <= 22);
    assert(tankClasses[ROLE_TANK].size() == 11 && tankClasses[ROLE_HEAL].size() == 8);

    // Newcomers fill the gaps, the others keep their place.
    std::vector<Member> grown = members;
    for (Member m : Faction(150))
    {
        m.guid += 10000;
        grown.push_back(m);
    }
    Assign(grown, plan);
    std::array<uint32_t, ROLES> after{};
    for (std::size_t i = 0; i < grown.size(); ++i)
    {
        ++after[grown[i].role];
        if (i < members.size())
            assert(grown[i].level == members[i].level && grown[i].role == members[i].role);
    }
    assert(after[ROLE_TANK] == 180 && after[ROLE_HEAL] == 180);

    // Not enough healers in the classes at hand: the rest deal damage, nobody is left out.
    std::vector<Member> few = Faction(3);
    Assign(few, { 60, 60, 20, 100 });
    for (Member const& m : few)
        assert(m.level == 60 && m.role != ROLE_HEAL);

    // A number of its own at the top level, the roles in their shares; the rest even below it.
    std::vector<Member> topped = Faction(1000);
    Assign(topped, { 1, 70, 20, 20, 175 });
    std::array<uint32_t, ROLES> top{};
    std::map<uint32_t, uint32_t> below;
    for (Member const& m : topped)
        if (m.level == 70)
            ++top[m.role];
        else
            ++below[BracketOf(m.level)];
    assert(top[ROLE_TANK] == 35 && top[ROLE_HEAL] == 35 && top[ROLE_DPS] == 105);
    assert(below.size() == 7);
    for (auto const& [bracket, n] : below)
        assert(n >= 116 && n <= 120);

    std::vector<Member> none;
    Assign(none, plan);
    assert(none.empty());

    assert(Signature(plan) != Signature({ 1, 60, 20, 25 }) && Signature(plan) != Signature({ 10, 60, 20, 20 }) &&
           Signature(plan) != Signature({ 1, 60, 20, 20, 175 }));

    using Seats = std::array<uint32_t, ROLES>;
    assert((MissingSeats({}) == Seats{ 3, 1, 1 }));
    assert((MissingSeats({ Mask(ROLE_DPS) }) == Seats{ 2, 1, 1 }));
    assert((MissingSeats({ Mask(ROLE_TANK) }) == Seats{ 3, 0, 1 }));
    // Tank or damage beside a real tank: a damage seat, whatever the order.
    assert((MissingSeats({ uint8_t(Mask(ROLE_TANK) | Mask(ROLE_DPS)), Mask(ROLE_TANK) }) == Seats{ 2, 0, 1 }));
    assert((MissingSeats({ uint8_t(7), uint8_t(7), uint8_t(7) }) == Seats{ 2, 0, 0 }));
    // Rares instead of epics up to item level 125: nothing changes below the epics, but at 60 and 70.
    assert(GearKey(50, 4, 125, 60) == GearKey(50, 3, 0, 60) && GearKey(70, 4, 125, 60) != GearKey(70, 3, 0, 60));
    assert(GearKey(60, 4, 125, 60) != GearKey(60, 3, 0, 60) && GearKey(60, 4, 125, 60) == GearKey(60, 4, 0, 60));
    assert(GearKey(70, 4, 125, 60) != GearKey(70, 4, 0, 60) && GearKey(70, 4, 164, 60) == GearKey(70, 4, 0, 60));
    return 0;
}
