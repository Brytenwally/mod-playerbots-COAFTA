/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "FtaMarkers.h"

#include "Creature.h"
#include "FtaWell.h"
#include "LastMovementValue.h"
#include "Player.h"
#include "PlayerbotAIConfig.h"
#include "Playerbots.h"
#include "Timer.h"

#include <cmath>
#include <list>

using namespace FtaMarkerRules;

std::vector<Marker> FtaMarkersValue::Calculate()
{
    std::vector<Marker> markers;
    if (!sPlayerbotAIConfig.ftaMarkersEnable || !bot->IsInWorld() || !bot->GetMap()->IsDungeon())
        return markers;

    // The longest markers in use start 25 yd from their far end; the ways out reach 40 yd.
    std::list<Creature*> helpers;
    bot->GetCreatureListWithEntryInGrid(helpers, HELPER_ENTRY, 70.0f);
    for (Creature const* helper : helpers)
    {
        if (!helper->IsAlive() || !helper->IsSummon() ||
            std::fabs(helper->GetPositionZ() - bot->GetPositionZ()) > HEIGHT_TOLERANCE)
            continue;
        Marker const marker = Read(helper->GetDisplayId(), helper->GetObjectScale(), helper->GetPositionX(),
                                   helper->GetPositionY(), helper->GetOrientation());
        if (marker.shape != Shape::None)
            markers.push_back(marker);
    }
    FtaWell::AddHazards(bot, markers);
    return markers;
}

std::vector<Marker> const& FtaMarkers::Around(PlayerbotAI* botAI)
{
    return botAI->GetAiObjectContext()->GetValue<std::vector<Marker>>("fta markers")->RefGet();
}

bool FtaMarkers::InDanger(PlayerbotAI* botAI)
{
    Player* bot = botAI->GetBot();
    if (!sPlayerbotAIConfig.ftaMarkersEnable || !bot->IsAlive() || !bot->GetMap()->IsDungeon() || !botAI->CanMove())
        return false;
    return FtaMarkerRules::InDanger(Around(botAI), bot->GetPositionX(), bot->GetPositionY());
}

bool FtaMarkers::WalksIn(PlayerbotAI* botAI, float x, float y)
{
    Player* bot = botAI->GetBot();
    if (!sPlayerbotAIConfig.ftaMarkersEnable || !bot->IsAlive() || !bot->GetMap()->IsDungeon())
        return false;
    return FtaMarkerRules::WalksIn(Around(botAI), bot->GetPositionX(), bot->GetPositionY(), x, y);
}

bool FtaMarkerTrigger::IsActive() { return FtaMarkers::InDanger(botAI); }

bool FtaMarkerAction::Execute(Event /*event*/)
{
    std::vector<Marker> const& markers = FtaMarkers::Around(botAI);
    if (markers.empty())
        return false;

    // On its way out already: nothing else may turn it back.
    if (bot->isMoving() && goalMap == bot->GetMapId() && getMSTime() < goalUntil &&
        !FtaMarkerRules::InDanger(markers, goalX, goalY))
        return true;
    // Its goal is no longer safe (the Well of Eternity's eyes turn): the forced move under way would hold the new one
    // back.
    if (goalMap == bot->GetMapId() && getMSTime() < goalUntil)
        AI_VALUE(LastMovement&, "last movement").clear();

    Unit* target = AI_VALUE(Unit*, "current target");
    float range = 0.0f;
    if (target)
        range = target->GetCombatReach() + (botAI->IsMelee(bot) ? bot->GetCombatReach() + 1.0f
                                                                 : sPlayerbotAIConfig.spellDistance);
    std::vector<CoaGround> const ground = CoaHostileGround(bot);
    int tries = 0;
    for (Spot const& spot : SafeSpots(markers, bot->GetPositionX(), bot->GetPositionY(),
                                      target ? target->GetPositionX() : 0.0f, target ? target->GetPositionY() : 0.0f,
                                      range))
    {
        if (CoaInGround(ground, spot.x, spot.y))
            continue;
        if (++tries > 16)
            break;
        float x = spot.x, y = spot.y, z = bot->GetPositionZ();
        if (!bot->GetMap()->CheckCollisionAndGetValidCoords(bot, bot->GetPositionX(), bot->GetPositionY(),
                                                            bot->GetPositionZ(), x, y, z) ||
            FtaMarkerRules::InDanger(markers, x, y))
            continue;  // a wall stops it short
        // Forced: a combat move in flight must not hold it back, the hit falls within seconds.
        if (!MoveTo(bot->GetMapId(), x, y, z, false, false, true, false, MovementPriority::MOVEMENT_FORCED))
            continue;
        goalX = x;
        goalY = y;
        goalMap = bot->GetMapId();
        goalUntil = getMSTime() + 4000;
        return true;
    }
    return false;
}

void FtaMarkerStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    // Just above "avoid aoe": these markers announce the heavier hit, and this way out looks at every marker at once.
    triggers.push_back(new TriggerNode("fta marker", {NextAction("leave fta marker", ACTION_EMERGENCY + 1.0f)}));
}
