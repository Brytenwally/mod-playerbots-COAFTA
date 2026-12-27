/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

// The arena teams of the bot pool (AiPlayerbot.BotPool.ArenaTeams): line-ups, ratings, gear tiers, opponents.
// No game type, tested in tests/coa_arena_team_rules.cpp.

#ifndef PLAYERBOTS_COAARENATEAMRULES_H
#define PLAYERBOTS_COAARENATEAMRULES_H

#include "CoaBotPoolRules.h"

#include <algorithm>
#include <array>
#include <cstddef>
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
    bool rated = false;                         // from its teams there; Rate() gives the others one
    uint32_t rating = 0;
    std::array<bool, 3> taken = {};             // has a team of this type (by TYPES)
};

struct Team
{
    uint8_t type = 0;
    uint32_t rating = 0;
    std::vector<uint32_t> members;  // the captain first
};

// The rating of the index-th of count bots, evenly from low to high. Never 0: the core takes that for "not rated".
inline uint32_t Rating(uint32_t index, uint32_t count, uint32_t low, uint32_t high)
{
    low = std::max<uint32_t>(low, 1);
    high = std::max(high, low);
    return count < 2 ? low + (high - low) / 2 : low + uint32_t(uint64_t(high - low) * index / (count - 1));
}

// The ratings still open when count bots are spread as above: each bot with a rating stands for the nearest one.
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

// A tank wins no arena.
inline bool Fights(Fighter const& fighter) { return fighter.role != CoaBotPoolRules::ROLE_TANK; }

// Gives every bot of one faction without a team its rating: healers and damage dealers each spread over the whole
// range, so that both are found at any rating. The caller shuffles the bots.
inline void Rate(std::vector<Fighter>& bots, uint32_t low, uint32_t high)
{
    for (bool const healers : { false, true })
    {
        auto const mine = [healers](Fighter const& bot)
        { return Fights(bot) && (bot.role == CoaBotPoolRules::ROLE_HEAL) == healers; };
        std::vector<uint32_t> there;
        for (Fighter const& bot : bots)
            if (mine(bot) && bot.rated)
                there.push_back(bot.rating);
        std::vector<uint32_t> const open =
            OpenRatings(there, uint32_t(std::count_if(bots.begin(), bots.end(), mine)), low, high);
        std::size_t next = 0;
        for (Fighter& bot : bots)
            if (mine(bot) && !bot.rated && next < open.size())
            {
                bot.rating = open[next++];
                bot.rated = true;
            }
    }
}

// How far apart the members of a team may be rated: 10 %, more at the lowest ratings and with few bots.
inline uint32_t Reach(uint32_t rating, uint8_t type, uint32_t range, std::size_t bots)
{
    uint32_t const sparse = std::min<uint32_t>(300, uint32_t(range * type / std::max<std::size_t>(bots, 1)));
    return std::max({ rating / 10, 100u, sparse });
}

// Founds as many teams of each type as the rated bots of one faction are enough for, a bot in one team of each type
// at most, with bots of about the same rating. A healer when one is near, else damage in its place, except in 5v5: no
// team without one there. Two of a class only when there is no other. Bots nobody can team up with are left out.
inline std::vector<Team> Form(std::vector<Fighter> const& bots, uint32_t range)
{
    std::size_t const fighting = std::size_t(std::count_if(bots.begin(), bots.end(), Fights));
    std::vector<Team> teams;
    for (std::size_t t = 0; t < TYPES.size(); ++t)
    {
        uint8_t const type = TYPES[t];
        std::array<std::vector<Fighter>, 2> open;  // damage, healers; the best first
        for (Fighter const& bot : bots)
            if (Fights(bot) && bot.rated && !bot.taken[t])
                open[bot.role == CoaBotPoolRules::ROLE_HEAL].push_back(bot);
        for (std::vector<Fighter>& list : open)
            std::stable_sort(list.begin(), list.end(),
                             [](Fighter const& a, Fighter const& b) { return a.rating > b.rating; });
        while (!open[0].empty())
        {
            uint32_t const anchor = open[0].front().rating;
            uint32_t const reach = Reach(anchor, type, range, fighting);
            auto const distance = [anchor](Fighter const& bot)
            { return uint32_t(std::abs(int32_t(bot.rating) - int32_t(anchor))); };
            auto const inReach = [&distance, reach](Fighter const& bot) { return distance(bot) <= reach; };
            uint32_t const wanted = type == 5 && open[1].size() * 4 > open[0].size() ? 2 : 1;
            uint32_t const healers =
                std::min(wanted, uint32_t(std::count_if(open[1].begin(), open[1].end(), inReach)));
            if ((type == 5 && !healers) ||
                std::count_if(open[0].begin(), open[0].end(), inReach) < std::ptrdiff_t(type - healers))
            {
                open[0].erase(open[0].begin());  // left out: those below it are no nearer
                continue;
            }

            Team team;
            team.type = type;
            std::vector<uint8_t> classes;
            for (uint32_t seat = 0; seat < type; ++seat)
            {
                std::vector<Fighter>& from = open[seat >= type - healers];
                auto pick = from.end();
                bool pickNew = false;
                for (auto itr = from.begin(); itr != from.end(); ++itr)
                {
                    if (!inReach(*itr))
                        continue;
                    bool const isNew = std::find(classes.begin(), classes.end(), itr->classId) == classes.end();
                    if (pick == from.end() || (isNew && !pickNew) ||
                        (isNew == pickNew && distance(*itr) < distance(*pick)))
                    {
                        pick = itr;
                        pickNew = isNew;
                    }
                }
                team.members.push_back(pick->guid);
                team.rating += pick->rating;
                classes.push_back(pick->classId);
                from.erase(pick);
            }
            team.rating = std::max<uint32_t>(1, team.rating / type);
            teams.push_back(team);
        }
    }
    return teams;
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
