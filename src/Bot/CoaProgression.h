/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#ifndef PLAYERBOT_COAPROGRESSION_H
#define PLAYERBOT_COAPROGRESSION_H

#include "Define.h"

class Player;

// mod-individual-progression, without its header: names in it clash with those of the bots.
// Without that module in the build it is off.
namespace CoaProgression
{
    bool Enabled();
    uint8 Stage(Player* player);
    // World thread only. False: refused (a teleport, a missing quest), the old stage stays.
    bool SetStage(Player* player, uint8 stage);
}

#endif
