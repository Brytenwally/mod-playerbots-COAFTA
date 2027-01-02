/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#ifndef COA_ASCENSION_AVERAGE_ITEM_LEVEL_H
#define COA_ASCENSION_AVERAGE_ITEM_LEVEL_H

#include "Item.h"
#include "Player.h"

// The CoA core has this header, From The Ashes does not. mod-dungeon-clear needs it for the gear lines of its test runs.
namespace AscensionAverageItemLevel
{
    // Average item level of what the player wears: no shirt or tabard, heirlooms count as 0, and an
    // empty off hand does not count beside a two-hander.
    [[nodiscard]] inline float Equipped(Player const* player)
    {
        auto const at = [player](uint8 slot) { return player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot); };
        Item const* const mainHand = at(EQUIPMENT_SLOT_MAINHAND);
        bool const twoHander = mainHand && mainHand->GetTemplate()->InventoryType == INVTYPE_2HWEAPON &&
                               !at(EQUIPMENT_SLOT_OFFHAND);
        float sum = 0.0f;
        uint32 count = 0;
        for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
        {
            if (slot == EQUIPMENT_SLOT_TABARD || slot == EQUIPMENT_SLOT_BODY ||
                (slot == EQUIPMENT_SLOT_OFFHAND && twoHander))
                continue;
            ++count;
            Item const* const item = at(slot);
            if (item && item->GetTemplate()->Quality != ITEM_QUALITY_HEIRLOOM)
                sum += item->GetTemplate()->ItemLevel;
        }
        return sum / count;
    }
}

#endif
