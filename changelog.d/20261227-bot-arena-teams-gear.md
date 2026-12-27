---
area: pvp
type: changed
audience: admins
title: As many bot arena teams as there are bots, and pool gear by the autogear limits
---
The bot pool founds as many arena teams as its top level bots are enough for: `BotPool.ArenaTeams` (1 or 0) replaces the three counts, a bot may be in a 2v2, a 3v3 and a 5v5 team of about the same rating, and the ratings are spread evenly from 0 (`RandomBotArenaTeamMinRating`, was 1000) to 2200. The bot teams there are founded anew once. Bots of the pool are geared by `AutoGearQualityLimit` and `AutoGearScoreLimit` instead of `RandomGear*Limit`, except the PvP gear of the arena teams; those it matters to are built again.
