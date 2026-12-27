/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_FTA_WELL_H
#define PLAYERBOTS_FTA_WELL_H

#include "FtaWellRules.h"
#include "MovementActions.h"
#include "Multiplier.h"
#include "Strategy.h"
#include "Trigger.h"
#include "Value.h"

// The Well of Eternity (map 939, FtaWellRules.h): what to attack, what not to touch on the way, who stands in the green
// circle. The marker avoidance (FtaMarkers) does the walking away.
namespace FtaWell
{
    // The marching demons, guardians, hunting eyes and arcane bombs around the bot, as circles to stay out of.
    void AddHazards(Player* bot, std::vector<FtaMarkerRules::Marker>& markers);
    // A boss of the raid that nothing can hurt now.
    bool Protected(Unit const* target);
    // The raid's order of targets over the usual choice, which stays when a player marked it or the order has none.
    Unit* DpsTarget(PlayerbotAI* botAI, Unit* usual);
}

struct FtaWellSoak
{
    bool mine = false;  // this bot is one of those who go
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

class FtaWellSoakValue : public CalculatedValue<FtaWellSoak>
{
public:
    FtaWellSoakValue(PlayerbotAI* botAI) : CalculatedValue(botAI, "fta well soak", 400) {}
    FtaWellSoak Calculate() override;
};

class FtaWellSoakTrigger : public Trigger
{
public:
    FtaWellSoakTrigger(PlayerbotAI* botAI) : Trigger(botAI, "fta well soak") {}
    bool IsActive() override;
};

class FtaWellSoakAction : public MovementAction
{
public:
    FtaWellSoakAction(PlayerbotAI* botAI) : MovementAction(botAI, "fta well soak") {}
    bool Execute(Event event) override;
};

// In the courtyard: the demons reach the bot, or their rows cut it off from its player.
class FtaWellRejoinTrigger : public Trigger
{
public:
    FtaWellRejoinTrigger(PlayerbotAI* botAI) : Trigger(botAI, "fta well rejoin") {}
    bool IsActive() override;

private:
    uint32 cutOffSince = 0;
};

class FtaWellRejoinAction : public Action
{
public:
    FtaWellRejoinAction(PlayerbotAI* botAI) : Action(botAI, "fta well rejoin") {}
    bool Execute(Event event) override;
};

// Keeps the one in the green circle there.
class FtaWellSoakMultiplier : public Multiplier
{
public:
    FtaWellSoakMultiplier(PlayerbotAI* botAI) : Multiplier(botAI, "fta well soak") {}
    float GetValue(Action* action) override;
};

class FtaWellStrategy : public Strategy
{
public:
    FtaWellStrategy(PlayerbotAI* botAI) : Strategy(botAI) {}
    std::string const getName() override { return "fta-well"; }
    void InitTriggers(std::vector<TriggerNode*>& triggers) override;
    void InitMultipliers(std::vector<Multiplier*>& multipliers) override;
    bool HasTargetExclusions() const override { return true; }
    void AppendTargetExclusions(GuidSet& exclusions, TargetValueExclusionType type) override;
};

#endif
