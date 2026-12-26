/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

// The arena teams of the bot pool (AiPlayerbot.BotPool.ArenaTeams*): line-ups, ratings, gear tiers, opponents.
// No game type, tested in tests/coa_arena_team_rules.cpp.

#ifndef PLAYERBOTS_COAARENATEAMRULES_H
#define PLAYERBOTS_COAARENATEAMRULES_H

#include "CoaBotPoolRules.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace CoaArenaTeamRules
{
constexpr std::array<uint8_t, 3> TYPES = { 2, 3, 5 };

struct Fighter
{
    uint32_t guid = 0;
    uint8_t classId = 0;
    uint8_t role = CoaBotPoolRules::ROLE_DPS;
};

struct Team
{
    uint8_t type = 0;
    std::vector<uint32_t> members;  // the captain first
};

// Healers in the line-up of the index-th team of its type: half the 2v2 teams have one, every 3v3 one, the 5v5 one or
// two in turn. The rest deal damage; a tank wins no arena.
constexpr uint32_t Healers(uint8_t type, uint32_t index)
{
    return type == 2 ? index % 2 : type == 3 ? 1 : 1 + index % 2;
}

// Founds the wanted teams (by TYPES) from the bots of each faction, one team a bot. The types take turns, so that
// a shortage is shared; a missing healer is replaced by damage, and no team is founded short. Two of a class only
// when there is no other. The order of the bots decides between equals: the caller shuffles them.
inline std::vector<Team> Form(std::array<std::vector<Fighter>, 2> const& factions, std::array<uint32_t, 3> wanted)
{
    using namespace CoaBotPoolRules;
    std::array<std::array<std::vector<Fighter>, 2>, 2> open;  // by faction, damage and healers
    for (std::size_t f = 0; f < 2; ++f)
        for (Fighter const& fighter : factions[f])
            if (fighter.role != ROLE_TANK)
                open[f][fighter.role == ROLE_HEAL].push_back(fighter);

    std::vector<Team> teams;
    std::array<uint32_t, 3> founded{};
    for (;;)
    {
        std::size_t next = TYPES.size();
        for (std::size_t t = 0; t < TYPES.size(); ++t)
            if (founded[t] < wanted[t] &&
                (next == TYPES.size() || (founded[t] + 1) * wanted[next] < (founded[next] + 1) * wanted[t]))
                next = t;
        if (next == TYPES.size())
            return teams;

        uint8_t const type = TYPES[next];
        std::array<bool, 2> can{};
        std::array<uint32_t, 2> healers{};
        for (std::size_t f = 0; f < 2; ++f)
        {
            healers[f] = std::min<uint32_t>(Healers(type, founded[next]), uint32_t(open[f][1].size()));
            can[f] = open[f][0].size() >= type - healers[f];
        }
        if (!can[0] && !can[1])
        {
            wanted[next] = founded[next];
            continue;
        }
        std::size_t f = open[0][0].size() + open[0][1].size() >= open[1][0].size() + open[1][1].size() ? 0 : 1;
        if (!can[f])
            f = 1 - f;

        Team team;
        team.type = type;
        std::vector<uint8_t> classes;
        for (uint32_t seat = 0; seat < type; ++seat)
        {
            std::vector<Fighter>& from = open[f][seat < healers[f]];
            auto pick = std::find_if(from.begin(), from.end(), [&classes](Fighter const& fighter)
            { return std::find(classes.begin(), classes.end(), fighter.classId) == classes.end(); });
            if (pick == from.end())
                pick = from.begin();
            team.members.push_back(pick->guid);
            classes.push_back(pick->classId);
            from.erase(pick);
        }
        teams.push_back(team);
        ++founded[next];
    }
}

// The rating of the index-th of count teams, spread from low to high with most of them around the middle.
inline uint32_t Rating(uint32_t index, uint32_t count, uint32_t low, uint32_t high)
{
    double const share = (index + 0.5) / std::max<uint32_t>(count, 1);
    double const place = 0.5 - std::sin(std::asin(1.0 - 2.0 * share) / 3.0);
    return low + uint32_t(std::lround(place * (high - low)));
}

// The ratings for new teams, so that all count teams of a type are spread as above: each team there already stands for
// the nearest one.
inline std::vector<uint32_t> OpenRatings(std::vector<uint32_t> const& there, uint32_t count, uint32_t low, uint32_t high)
{
    std::vector<uint32_t> ratings;
    for (uint32_t i = 0; i < count; ++i)
        ratings.push_back(Rating(i, count, low, high));
    for (uint32_t const rating : there)
        if (!ratings.empty())
            ratings.erase(std::min_element(ratings.begin(), ratings.end(), [rating](uint32_t a, uint32_t b)
            { return std::abs(int32_t(a) - int32_t(rating)) < std::abs(int32_t(b) - int32_t(rating)); }));
    return ratings;
}

// The gear of a rating: 0 the honor set, then the four seasons.
constexpr uint32_t GearTier(uint32_t rating)
{
    return rating < 1300 ? 0 : rating < 1500 ? 1 : rating < 1700 ? 2 : rating < 1900 ? 3 : 4;
}

struct Opponent
{
    uint32_t team = 0;
    uint32_t rating = 0;
    bool recent = false;  // met in the last match: only when there is no other
};

// The team to call against this rating, 0: none. The first of those within reach, else the nearest one.
inline uint32_t PickOpponent(std::vector<Opponent> const& teams, uint32_t rating, uint32_t reach)
{
    Opponent const* best = nullptr;
    uint32_t bestGap = 0;
    for (Opponent const& team : teams)
    {
        uint32_t const distance = uint32_t(std::abs(int32_t(team.rating) - int32_t(rating)));
        uint32_t const gap = (team.recent ? 100000 : 0) + (distance <= reach ? 0 : distance);
        if (!best || gap < bestGap)
        {
            best = &team;
            bestGap = gap;
        }
    }
    return best ? best->team : 0;
}
}  // namespace CoaArenaTeamRules

#endif
