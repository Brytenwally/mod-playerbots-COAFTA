/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

// The bot pool (AiPlayerbot.BotPool.*): who gets which level and role, and what a dungeon group still lacks.
// No game type, tested in tests/coa_bot_pool_rules.cpp.

#ifndef PLAYERBOTS_COABOTPOOLRULES_H
#define PLAYERBOTS_COABOTPOOLRULES_H

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace CoaBotPoolRules
{
// The order of CoaRole.
enum Role : uint8_t
{
    ROLE_DPS = 0,
    ROLE_TANK = 1,
    ROLE_HEAL = 2,
    ROLES = 3
};

constexpr uint8_t Mask(uint8_t role) { return uint8_t(1u << role); }

// 1-9, 10-19, 20-29... as the battlegrounds: a realm's top level (60) is a bracket of its own.
constexpr uint32_t BracketOf(uint32_t level) { return level / 10; }

struct Member
{
    uint32_t guid = 0;
    uint8_t classId = 0;
    uint8_t canPlay = 0;  // Mask() of the roles its class can fill
    uint8_t level = 0;    // 0: no place yet
    uint8_t role = ROLE_DPS;
};

struct Plan
{
    uint32_t minLevel = 1;
    uint32_t maxLevel = 60;
    uint32_t tankPct = 20;
    uint32_t healPct = 20;
    uint32_t topBots = 0;  // bots at maxLevel, 0: as many as in any bracket
};

// Changes when the settings the places depend on do.
inline uint32_t Signature(Plan const& plan)
{
    return 1 + plan.minLevel + plan.maxLevel * 101 + plan.tankPct * 101 * 101 + plan.healPct * 101 * 101 * 101 +
           plan.topBots * 104060401u;
}

// What the gear limits (quality, item level, 0: none) come to at a level: nothing exists above the item levels given
// here, and below epicLevel no epics are worn. The same value: a bot's gear needs no renewal.
constexpr uint32_t GearKey(uint32_t level, uint32_t quality, uint32_t itemLevel, uint32_t epicLevel)
{
    uint32_t const highest = level <= 60 ? 92 : level <= 70 ? 164 : 999;
    if (level < epicLevel && quality > 3)
        quality = 3;
    return quality << 16 | (itemLevel && itemLevel < highest ? itemLevel : highest);
}

// Gives every member of one faction without a level its place: the roles to their shares first, spread over the
// classes able to play them, then the levels, as many bots in each bracket for each role. Members with a place keep
// it and count. The order of the members decides between equals: the caller shuffles them.
inline void Assign(std::vector<Member>& members, Plan const& plan)
{
    std::array<uint32_t, ROLES> have{};
    std::map<std::pair<uint8_t, uint8_t>, uint32_t> classRole;
    std::map<std::pair<uint8_t, uint32_t>, uint32_t> roleBracket, roleLevel;
    std::map<uint32_t, uint32_t> bracketTotal, levelTotal;
    auto const count = [&](Member const& m)
    {
        ++roleBracket[{ m.role, BracketOf(m.level) }];
        ++roleLevel[{ m.role, m.level }];
        ++bracketTotal[BracketOf(m.level)];
        ++levelTotal[m.level];
    };

    std::vector<Member*> open;
    for (Member& m : members)
    {
        if (!m.level)
        {
            open.push_back(&m);
            continue;
        }
        ++have[m.role];
        ++classRole[{ m.classId, m.role }];
        count(m);
    }

    std::vector<bool> placed(open.size(), false);
    std::array<uint32_t, ROLES> want{};
    want[ROLE_TANK] = (uint32_t(members.size()) * plan.tankPct + 50) / 100;
    want[ROLE_HEAL] = (uint32_t(members.size()) * plan.healPct + 50) / 100;
    // One of each in turn: a class that can do both is not used up by the first role.
    for (bool more = true; more;)
    {
        more = false;
        for (uint8_t role : { uint8_t(ROLE_HEAL), uint8_t(ROLE_TANK) })
        {
            if (have[role] >= want[role])
                continue;
            std::size_t best = open.size();
            uint32_t bestCount = 0;
            for (std::size_t i = 0; i < open.size(); ++i)
            {
                if (placed[i] || !(open[i]->canPlay & Mask(role)))
                    continue;
                uint32_t const n = classRole[{ open[i]->classId, role }];
                if (best == open.size() || n < bestCount)
                {
                    best = i;
                    bestCount = n;
                }
            }
            if (best == open.size())
                continue;
            placed[best] = true;
            open[best]->role = role;
            ++classRole[{ open[best]->classId, role }];
            ++have[role];
            more = true;
        }
    }

    for (std::size_t i = 0; i < open.size(); ++i)
    {
        Member& m = *open[i];
        if (!placed[i])
        {
            m.role = ROLE_DPS;
            if (m.canPlay && !(m.canPlay & Mask(ROLE_DPS)))
                m.role = m.canPlay & Mask(ROLE_TANK) ? ROLE_TANK : ROLE_HEAL;
        }

        // The top level first, up to its own number, with the same shares of roles.
        uint32_t last = plan.maxLevel;
        if (plan.topBots && plan.maxLevel > plan.minLevel)
        {
            uint32_t const tanks = (plan.topBots * plan.tankPct + 50) / 100;
            uint32_t const healers = (plan.topBots * plan.healPct + 50) / 100;
            uint32_t const wanted = m.role == ROLE_TANK   ? tanks
                                    : m.role == ROLE_HEAL ? healers
                                                          : plan.topBots - std::min(plan.topBots, tanks + healers);
            if (roleLevel[{ m.role, plan.maxLevel }] < wanted)
            {
                m.level = uint8_t(plan.maxLevel);
                count(m);
                continue;
            }
            last = plan.maxLevel - 1;
        }

        uint32_t bracket = BracketOf(plan.minLevel);
        for (uint32_t b = bracket; b <= BracketOf(last); ++b)
            if (std::make_pair(roleBracket[{ m.role, b }], bracketTotal[b]) <
                std::make_pair(roleBracket[{ m.role, bracket }], bracketTotal[bracket]))
                bracket = b;

        uint32_t const low = std::max(plan.minLevel, bracket * 10);
        uint32_t const high = std::min(last, bracket * 10 + 9);
        uint32_t level = low;
        for (uint32_t l = low; l <= high; ++l)
            if (std::make_pair(roleLevel[{ m.role, l }], levelTotal[l]) <
                std::make_pair(roleLevel[{ m.role, level }], levelTotal[level]))
                level = l;
        m.level = uint8_t(level);
        count(m);
    }
}

// What a party waiting for a dungeon still lacks (one tank, one healer, three damage dealers), from the roles each
// member queued with, as a Mask(). A member with several takes the scarcest seat left.
inline std::array<uint32_t, ROLES> MissingSeats(std::vector<uint8_t> roles)
{
    std::array<uint32_t, ROLES> seats{};
    seats[ROLE_DPS] = 3;
    seats[ROLE_TANK] = 1;
    seats[ROLE_HEAL] = 1;
    std::sort(roles.begin(), roles.end(), [](uint8_t a, uint8_t b)
              { return std::popcount(a) < std::popcount(b); });
    for (uint8_t const mask : roles)
        for (uint8_t role : { uint8_t(ROLE_TANK), uint8_t(ROLE_HEAL), uint8_t(ROLE_DPS) })
            if ((mask & Mask(role)) && seats[role])
            {
                --seats[role];
                break;
            }
    return seats;
}
}  // namespace CoaBotPoolRules

#endif
