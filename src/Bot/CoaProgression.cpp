/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "CoaProgression.h"

#if __has_include("IndividualProgression.h")

#include "IndividualProgression.h"

bool CoaProgression::Enabled() { return sIndividualProgression->enabled; }

uint8 CoaProgression::Stage(Player* player) { return sIndividualProgression->GetPlayerProgressionFromQuests(player); }

bool CoaProgression::SetStage(Player* player, uint8 stage)
{
    IndividualProgression::ForceUpdateProgressionState(player, static_cast<ProgressionState>(stage));
    if (Stage(player) != stage)
        return false;

    sIndividualProgression->CheckAdjustments(player);
    sIndividualProgression->checkIPPhasing(player, player->GetAreaId());
    return true;
}

#else

bool CoaProgression::Enabled() { return false; }
uint8 CoaProgression::Stage(Player*) { return 0; }
bool CoaProgression::SetStage(Player*, uint8) { return false; }

#endif
