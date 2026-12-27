/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_FTA_MARKERS_H
#define PLAYERBOTS_FTA_MARKERS_H

#include "FtaMarkerRules.h"
#include "MovementActions.h"
#include "Strategy.h"
#include "Trigger.h"
#include "Value.h"

// From The Ashes' ground markers (FtaMarkerRules.h), in instances only. AiPlayerbot.FtaMarkers.Enable.
// The green or frost "soak" circles are left to the players: the bots neither seek nor flee them.
namespace FtaMarkers
{
    std::vector<FtaMarkerRules::Marker> const& Around(PlayerbotAI* botAI);
    // The bot stands in a marker and can walk out of it.
    bool InDanger(PlayerbotAI* botAI);
    // A move to this point would take the bot from safe ground into a marker.
    bool WalksIn(PlayerbotAI* botAI, float x, float y);
}

class FtaMarkersValue : public CalculatedValue<std::vector<FtaMarkerRules::Marker>>
{
public:
    FtaMarkersValue(PlayerbotAI* botAI) : CalculatedValue(botAI, "fta markers", 200) {}
    std::vector<FtaMarkerRules::Marker> Calculate() override;
};

class FtaMarkerTrigger : public Trigger
{
public:
    FtaMarkerTrigger(PlayerbotAI* botAI) : Trigger(botAI, "fta marker") {}
    bool IsActive() override;
};

class FtaMarkerAction : public MovementAction
{
public:
    FtaMarkerAction(PlayerbotAI* botAI) : MovementAction(botAI, "leave fta marker") {}
    bool Execute(Event event) override;

private:
    float goalX = 0.0f, goalY = 0.0f;
    uint32 goalMap = 0, goalUntil = 0;
};

class FtaMarkerStrategy : public Strategy
{
public:
    FtaMarkerStrategy(PlayerbotAI* botAI) : Strategy(botAI) {}
    std::string const getName() override { return "fta markers"; }
    void InitTriggers(std::vector<TriggerNode*>& triggers) override;
};

#endif
