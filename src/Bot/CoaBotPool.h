/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

/*
 * The bot pool (AiPlayerbot.BotPool.Size): a fixed cast of random bots, far more than are online. Each has a level
 * and a role of its own, spread evenly over the level brackets, and keeps them. The server builds them by itself, a
 * few at a time. The world draws its random bots from them, and when a real player queues for a dungeon or a
 * battleground the bots still missing log in from the pool, each in place of an idle one.
 *
 * Changed on the world thread only, between two map updates; the bots' threads read it.
 */

#ifndef PLAYERBOTS_COABOTPOOL_H
#define PLAYERBOTS_COABOTPOOL_H

#include "Define.h"

#include <ctime>
#include <string>
#include <vector>

class Player;

namespace CoaBotPool
{
void LoadConfig();
bool Enabled();
// Bots the pool holds at most (0: off).
uint32 Size();

// The random bot accounts changed (start, ".playerbots rndbot reload"): the places are read again on the next update.
void RequestLoad();
void Update(uint32 diff);

// The level (0: not in the pool) and the role (a CoaRole, -1: not in the pool) of a bot, by low guid.
uint8 LevelOf(uint32 bot);
int32 RoleOf(uint32 bot);
// Built at its level already: its periodic randomize renews it, never starts it over.
bool IsBuilt(uint32 bot);
// Its level is kept: no experience, except in the group of a real player.
bool KeepsLevel(Player* bot);
// Being built while the world does not need it: no trip across the world.
bool BuildsInPlace(uint32 bot);
// Bots that may be online above the usual number: those being built, and OnDemand.ExtraBots.
uint32 Allowance();
// The best gear a random bot gets on its own: a bot of the pool the limits of the autogear command, any other those of
// the random bots. itemLevel 0: no limit.
struct GearLimit
{
    uint32 quality = 0;
    uint32 itemLevel = 0;
};
GearLimit GearLimitOf(uint32 bot);
// Called for a real player's queue: it joins at once.
bool IsCalled(uint32 bot);

// For CoaArenaTeams, on the world thread. CanCall: built, and idle or offline.
bool CanCall(uint32 bot);
void CallToArena(uint32 bot, time_t now);
bool IsArenaCalled(uint32 bot);
// In the world and ready to queue, else nullptr.
Player* ArrivedForArena(uint32 bot, time_t now);
// rest: not called again for a while.
void EndArenaCall(uint32 bot, bool rest);

// At login: a bot not built yet is built.
void OnBotLogin(Player* bot);

std::vector<std::string> Status();
}  // namespace CoaBotPool

#endif
