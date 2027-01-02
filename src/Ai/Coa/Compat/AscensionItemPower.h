/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#ifndef COA_ASCENSION_ITEM_POWER_H
#define COA_ASCENSION_ITEM_POWER_H

#include "Define.h"

class Player;

// PvE power is an item stat of the CoA core; From The Ashes items have none. mod-dungeon-clear logs it in its test runs.
namespace AscensionItemPower
{
    [[nodiscard]] inline uint32 EquippedPvE(Player const* /*player*/) { return 0; }
}

#endif
