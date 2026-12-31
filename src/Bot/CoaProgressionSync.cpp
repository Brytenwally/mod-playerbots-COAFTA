/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

// From The Ashes: a random bot in a player's group has the Individual Progression stage of the player it follows.
// mod-individual-progression copies the stage of the group's leader, and only when somebody joins: a stage reached
// later, a bot that logs in again (it gets the stage of its level) or a group led by a bot left them apart.
// The player's own characters are never touched: only bots of the random bot accounts.

#include "CoaProgression.h"
#include "Group.h"
#include "Log.h"
#include "Player.h"
#include "PlayerbotAIConfig.h"
#include "Playerbots.h"
#include "RandomPlayerbotMgr.h"
#include "ScriptMgr.h"

namespace
{
    constexpr uint32 CheckMs = 5000;

    void SyncBotsOf(Player* player)
    {
        Group* group = player->IsInWorld() ? player->GetGroup() : nullptr;
        if (!group || group->isBGGroup() || group->isBFGroup())
            return;

        uint8 const stage = CoaProgression::Stage(player);
        for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
        {
            Player* bot = ref->GetSource();
            if (!bot || bot == player || !bot->IsInWorld() || bot->IsBeingTeleported() ||
                !sPlayerbotAIConfig.IsInRandomAccountList(bot->GetSession()->GetAccountId()))
                continue;

            PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
            if (!botAI || botAI->GetMaster() != player)
                continue;

            uint8 const before = CoaProgression::Stage(bot);
            if (before == stage || !CoaProgression::SetStage(bot, stage))
                continue;

            LOG_INFO("playerbots", "coa progression: {} from stage {} to {}, as {}", bot->GetName(), before, stage,
                     player->GetName());
        }
    }
}

// The world update runs after every map: no other thread changes the quests of the player or the bot then.
class CoaProgressionSyncWorldScript : public WorldScript
{
public:
    CoaProgressionSyncWorldScript() : WorldScript("CoaProgressionSyncWorldScript", {WORLDHOOK_ON_UPDATE}) {}

    void OnUpdate(uint32 diff) override
    {
        elapsed += diff;
        if (elapsed < CheckMs)
            return;
        elapsed = 0;

        if (!sPlayerbotAIConfig.enabled || !CoaProgression::Enabled())
            return;
        for (Player* player : sRandomPlayerbotMgr.GetPlayers())
            if (player && (IsRealPlayer(player) || IsSelfBot(player)))
                SyncBotsOf(player);
    }

private:
    uint32 elapsed = 0;
};

void AddSC_coa_progression_sync() { new CoaProgressionSyncWorldScript(); }
