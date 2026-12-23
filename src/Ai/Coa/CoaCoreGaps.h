/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

// FTA: the CoA core answers these questions with systems FTA does not have (Bloodforged item copies, item level
// scaling, release stages). Here they get the answer of a server without them.

#ifndef PLAYERBOTS_COACOREGAPS_H
#define PLAYERBOTS_COACOREGAPS_H

#include "Define.h"

#include <string_view>

struct ItemTemplate;

// No 1v1 arena, so no queue ever has this type.
constexpr uint8 ARENA_TYPE_1v1 = 1;

namespace Bloodforging
{
inline bool IsBloodforged(ItemTemplate const& /*item*/) { return false; }
}

namespace ItemScaling
{
inline bool IsScaledEntry(uint32 /*entry*/) { return false; }
inline bool IsWorldforgedDescription(std::string_view description) { return description.starts_with("@Worldforged@"); }
}

namespace RaidRelease
{
constexpr uint32 DungeonDifficultyHeroic = 1;
constexpr uint32 DungeonDifficultyMythic = 2;

inline uint32 ReleasedStage() { return 0; }

// Heroic dungeons are open, Mythic ones do not exist.
constexpr bool IsDungeonDifficultyReleased(uint32 difficulty, uint32 /*releasedStage*/)
{
    return difficulty != DungeonDifficultyMythic;
}
}

#endif
