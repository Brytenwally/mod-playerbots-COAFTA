/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

/*
 * The arena teams of the bot pool (AiPlayerbot.BotPool.ArenaTeams): permanent teams of the bots at the top level, as
 * many as they are enough for, a bot in one of each type, at ratings of their own that real matches change. They stay offline: when a real team queues for a rated arena, one
 * near its rating logs in, queues as a party and leaves after the match.
 *
 * Changed on the world thread only, between two map updates; the bots' threads read it.
 */

#ifndef PLAYERBOTS_COAARENATEAMS_H
#define PLAYERBOTS_COAARENATEAMS_H

#include "CoaArenaTeamRules.h"
#include "Define.h"

#include <array>
#include <string>
#include <vector>

class Player;

namespace CoaArenaTeams
{
void LoadConfig();
// The pool was read: keeps the teams whose members are still at the top level, disbands the other bot teams and
// founds all it can with the others. topBots: by TeamId, shuffled. anew: none is kept (Signature changed).
void Sync(std::array<std::vector<CoaArenaTeamRules::Fighter>, 2> topBots, uint32 topLevel, bool anew);
// Changes when the settings the ratings depend on do.
uint32 Signature();
void Clear();
bool IsMember(uint32 bot);
// Every few seconds: the rated queues real players wait in, and the matches under way.
void Pass(std::vector<Player*> const& humans, time_t now);
std::vector<std::string> Status();
}  // namespace CoaArenaTeams

#endif
