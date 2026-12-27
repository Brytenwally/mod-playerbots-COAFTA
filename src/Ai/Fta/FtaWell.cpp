/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "FtaWell.h"

#include "AttackAction.h"
#include "Creature.h"
#include "CreatureAI.h"
#include "FtaMarkers.h"
#include "Group.h"
#include "Pet.h"
#include "Player.h"
#include "Playerbots.h"
#include "ReachTargetActions.h"
#include "Timer.h"

#include <cmath>
#include <list>

using namespace FtaWellRules;
using FtaMarkerRules::Marker;

namespace
{
    // Illidan's cloak reaches this far; the core sets NPCBots back on their owner within the same distance.
    constexpr float CLOAK_RADIUS = 25.0f;
    constexpr float CUT_OFF_RADIUS = 40.0f;
    constexpr uint32 CUT_OFF_MS = 2000;

    bool InWell(Player const* bot) { return bot->IsInWorld() && bot->GetMapId() == MAP_ID; }

    uint32 AiData(Creature const* creature, uint32 type)
    {
        return creature->IsAIEnabled ? creature->AI()->GetData(type) : 0;
    }

    // The real player whose cloaked group is on its way through the courtyard, when the bot may be set beside them.
    Player* EscortedPlayer(PlayerbotAI* botAI)
    {
        Player* bot = botAI->GetBot();
        Player* master = botAI->GetMaster();
        if (!InWell(bot) || !master || master == bot || (!IsRealPlayer(master) && !IsSelfBot(master)) || !master->IsInWorld() ||
            master->FindMap() != bot->FindMap() || !bot->InSamePhase(master) || !bot->IsAlive() ||
            !master->IsAlive() || bot->IsInCombat() || master->IsInCombat() || bot->IsBeingTeleported() ||
            master->IsBeingTeleported() || !master->HasAura(SPELL_SHADOWCLOAK) ||
            bot->GetExactDist(master) > CUT_OFF_RADIUS ||
            // Not onto a player who is about to be hit.
            FtaMarkerRules::InDanger(FtaMarkers::Around(botAI), master->GetPositionX(), master->GetPositionY(), 1.0f))
            return nullptr;
        return master;
    }
}

void FtaWell::AddHazards(Player* bot, std::vector<Marker>& markers)
{
    if (!InWell(bot))
        return;

    static std::vector<uint32> const entries = {MARCHING_DEMON, HUNTING_EYE, COURTYARD_GUARDIAN, ARCANE_BOMB};
    std::list<Creature*> creatures;
    bot->GetCreatureListWithEntryInGrid(creatures, entries, CUT_OFF_RADIUS);
    std::vector<Walker> walkers;
    for (Creature const* creature : creatures)
    {
        if (!creature->IsAlive() || !creature->IsVisible() || !creature->InSamePhase(bot) ||
            std::fabs(creature->GetPositionZ() - bot->GetPositionZ()) > FtaMarkerRules::HEIGHT_TOLERANCE)
            continue;
        uint32 const entry = creature->GetEntry();
        if ((entry == MARCHING_DEMON && AiData(creature, DATA_COURTYARD_HELD)) ||  // Illidan holds it back
            (entry == HUNTING_EYE && !AiData(creature, DATA_HIDING)))
            continue;
        walkers.push_back({entry, creature->GetPositionX(), creature->GetPositionY(), creature->GetOrientation(),
                           creature->isMoving()});
    }
    if (!walkers.empty())
        FtaWellRules::AddHazards(markers, walkers, bot->HasAura(SPELL_SHADOWCLOAK), bot->GetPet() != nullptr);
}

bool FtaWell::Protected(Unit const* target)
{
    if (!target || target->GetMapId() != MAP_ID)
        return false;
    Creature const* creature = target->ToCreature();
    return creature && FtaWellRules::Protected(creature->GetEntry(), AiData(creature, DATA_BOSS_ATTACKABLE) != 0);
}

Unit* FtaWell::DpsTarget(PlayerbotAI* botAI, Unit* usual)
{
    Player* bot = botAI->GetBot();
    if (!InWell(bot) || !bot->IsInCombat())
        return usual;

    // What a player marked comes first.
    if (Group* group = bot->GetGroup(); group && usual && !Protected(usual))
        for (uint8 icon = 0; icon < TARGETICONCOUNT; ++icon)
            if (group->GetTargetIcon(icon) == usual->GetGUID())
                return usual;

    AiObjectContext* context = botAI->GetAiObjectContext();
    Unit* current = AI_VALUE(Unit*, "current target");
    std::vector<Target> targets;
    std::vector<Unit*> units;
    for (ObjectGuid const guid : AI_VALUE(GuidVector, "attackers"))
    {
        Unit* unit = botAI->GetUnit(guid);
        if (!unit || !unit->IsAlive() || !unit->ToCreature() || Protected(unit) ||
            std::fabs(unit->GetPositionZ() - bot->GetPositionZ()) > 12.0f)
            continue;
        targets.push_back({unit->GetEntry(), bot->GetExactDist2d(unit), unit == current});
        units.push_back(unit);
    }
    int const pick = Pick(targets, botAI->IsMelee(bot));
    if (pick >= 0)
        return units[pick];
    return Protected(usual) ? nullptr : usual;
}

FtaWellSoak FtaWellSoakValue::Calculate()
{
    FtaWellSoak soak;
    Group* group = bot->GetGroup();
    if (!InWell(bot) || !bot->IsInCombat() || !bot->IsAlive() || !group || botAI->IsTank(bot) || botAI->IsHeal(bot))
        return soak;

    std::list<Creature*> helpers;
    bot->GetCreatureListWithEntryInGrid(helpers, FtaMarkerRules::HELPER_ENTRY, 70.0f);
    Creature const* circle = nullptr;
    for (Creature const* helper : helpers)
        if (helper->IsAlive() && helper->GetDisplayId() == SOAK_DISPLAY && helper->InSamePhase(bot))
            circle = helper;
    if (!circle)
        return soak;

    std::vector<Marker> const& markers = FtaMarkers::Around(botAI);
    std::vector<Soaker> candidates;
    for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
    {
        Player* member = ref->GetSource();
        if (!member || !member->IsInWorld() || member->FindMap() != bot->FindMap() || !member->IsAlive() ||
            !member->InSamePhase(bot))
            continue;
        float const distance = member->GetExactDist2d(circle);
        PlayerbotAI* memberAI = GET_PLAYERBOT_AI(member);
        if (!memberAI || IsRealPlayer(member))
        {
            if (distance <= SOAK_RADIUS)
                return soak;  // a player takes it
            continue;
        }
        if (PlayerbotAI::IsTank(member) || PlayerbotAI::IsHeal(member) || !memberAI->CanMove())
            continue;
        candidates.push_back({member->GetGUID().GetRawValue(), distance, PlayerbotAI::IsMelee(member),
                              FtaMarkerRules::DangerOnWay(markers, member->GetPositionX(), member->GetPositionY(),
                                                          circle->GetPositionX(), circle->GetPositionY()) <= 0.0f});
    }
    soak.mine = Soaks(candidates, bot->GetGUID().GetRawValue());
    soak.x = circle->GetPositionX();
    soak.y = circle->GetPositionY();
    soak.z = circle->GetPositionZ();
    return soak;
}

bool FtaWellSoakTrigger::IsActive()
{
    FtaWellSoak const soak = AI_VALUE(FtaWellSoak, "fta well soak");
    return soak.mine && bot->GetExactDist2d(soak.x, soak.y) > SOAK_INSIDE;
}

bool FtaWellSoakAction::Execute(Event /*event*/)
{
    FtaWellSoak const soak = AI_VALUE(FtaWellSoak, "fta well soak");
    float x = 0.0f, y = 0.0f;
    if (!soak.mine || !SoakSpot(FtaMarkers::Around(botAI), soak.x, soak.y, bot->GetPositionX(), bot->GetPositionY(), x, y))
        return false;
    return MoveTo(bot->GetMapId(), x, y, soak.z, false, false, false, false, MovementPriority::MOVEMENT_COMBAT);
}

float FtaWellSoakMultiplier::GetValue(Action* action)
{
    if (!InWell(bot) || !AI_VALUE(FtaWellSoak, "fta well soak").mine)
        return 1.0f;
    if (dynamic_cast<CastReachTargetSpellAction*>(action))
        return 0.0f;
    // Attacking goes on; walking only into the circle, or away from a hit.
    if (!dynamic_cast<MovementAction*>(action) || dynamic_cast<AttackAction*>(action) ||
        dynamic_cast<FtaWellSoakAction*>(action) || dynamic_cast<FtaMarkerAction*>(action) ||
        dynamic_cast<AvoidAoeAction*>(action))
        return 1.0f;
    return 0.0f;
}

bool FtaWellRejoinTrigger::IsActive()
{
    Player* player = EscortedPlayer(botAI);
    if (!player)
    {
        cutOffSince = 0;
        return false;
    }

    std::vector<Marker> const& markers = FtaMarkers::Around(botAI);
    if (bot->GetExactDist(player) <= CLOAK_RADIUS &&
        FtaMarkerRules::InDanger(markers, bot->GetPositionX(), bot->GetPositionY(), 0.0f))
        return true;
    if (!FtaMarkerRules::WalksIn(markers, bot->GetPositionX(), bot->GetPositionY(), player->GetPositionX(),
                                 player->GetPositionY()))
    {
        cutOffSince = 0;
        return false;
    }
    if (!cutOffSince)
        cutOffSince = getMSTime();
    return getMSTimeDiff(cutOffSince, getMSTime()) >= CUT_OFF_MS;
}

bool FtaWellRejoinAction::Execute(Event /*event*/)
{
    Player* player = EscortedPlayer(botAI);
    if (!player)
        return false;
    bot->StopMoving();
    bot->NearTeleportTo(player->GetPositionX(), player->GetPositionY(), player->GetPositionZ(),
                        player->GetOrientation());
    return true;
}

void FtaWellStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode("fta well rejoin", {NextAction("fta well rejoin", ACTION_EMERGENCY + 2.0f)}));
    triggers.push_back(new TriggerNode("fta well soak", {NextAction("fta well soak", ACTION_RAID + 2.0f)}));
}

void FtaWellStrategy::InitMultipliers(std::vector<Multiplier*>& multipliers)
{
    multipliers.push_back(new FtaWellSoakMultiplier(botAI));
}

void FtaWellStrategy::AppendTargetExclusions(GuidSet& exclusions, TargetValueExclusionType /*type*/)
{
    if (!InWell(botAI->GetBot()))
        return;
    AiObjectContext* context = botAI->GetAiObjectContext();
    for (ObjectGuid const guid : AI_VALUE(GuidVector, "attackers"))
        if (FtaWell::Protected(botAI->GetUnit(guid)))
            exclusions.insert(guid);
}
