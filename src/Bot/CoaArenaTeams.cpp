/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "CoaArenaTeams.h"

#include "ArenaTeam.h"
#include "ArenaTeamMgr.h"
#include "Battleground.h"
#include "BattlegroundMgr.h"
#include "CharacterCache.h"
#include "CoaBotPool.h"
#include "Config.h"
#include "DBCStores.h"
#include "DatabaseEnv.h"
#include "Group.h"
#include "GroupMgr.h"
#include "Log.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "PlayerbotAIConfig.h"
#include "Playerbots.h"
#include "RandomPlayerbotFactory.h"
#include "RandomPlayerbotMgr.h"
#include "ScriptMgr.h"
#include "StringFormat.h"
#include "WorldPacket.h"

#include <algorithm>
#include <map>
#include <random>
#include <unordered_map>
#include <unordered_set>

namespace
{
namespace Rules = CoaArenaTeamRules;

struct BotTeam
{
    uint8 type = 0;
    std::vector<uint32> members;
};

// A bot team called against a real one, from the call to the end of the match.
struct Match
{
    uint32 opponent = 0;  // the real players' team
    std::vector<uint32> members;
    time_t since = 0;
    bool queued = false;
    bool started = false;
};

// A real team in a rated queue, not invited to a match yet.
struct Waiting
{
    uint8 type = 0;
    uint32 rating = 0;
    std::string name;
};

constexpr time_t GATHER_TIMEOUT = 180;

std::array<uint32, 3> wanted{};              // by Rules::TYPES
std::unordered_map<uint32, BotTeam> teams;   // by arena team id
std::unordered_set<uint32> memberSet;
std::map<uint32, Match> matches;             // by arena team id
std::unordered_set<uint32> unanswered;       // real teams no bot team could be found for: said once
uint32 level = 0;                            // of every member

std::mt19937& Rng()
{
    static std::mt19937 rng(std::random_device{}());
    return rng;
}

ObjectGuid GuidOf(uint32 bot) { return ObjectGuid::Create<HighGuid::Player>(bot); }

BattlegroundQueueTypeId QueueOf(uint8 type) { return BattlegroundMgr::BGQueueTypeId(BATTLEGROUND_AA, type); }

uint32 AverageRating(ArenaTeam* team)
{
    uint32 sum = 0;
    for (ArenaTeamMember const& member : team->GetMembers())
        sum += member.MatchMakerRating;
    return team->GetMembersSize() ? sum / uint32(team->GetMembersSize()) : 0;
}

void Add(ArenaTeam* team)
{
    BotTeam entry;
    entry.type = uint8(team->GetType());
    for (ArenaTeamMember const& member : team->GetMembers())
    {
        entry.members.push_back(member.Guid.GetCounter());
        memberSet.insert(member.Guid.GetCounter());
    }
    teams[team->GetId()] = std::move(entry);
}

// The core only founds a team for a captain who is online: these are written to the database, then loaded from it
// as at the server's start.
void Found(std::vector<Rules::Team> const& founded, std::vector<uint32> const& ratings)
{
    CharacterDatabaseTransaction trans = CharacterDatabase.BeginTransaction();
    std::string ids;
    for (std::size_t i = 0; i < founded.size(); ++i)
    {
        std::string name = RandomPlayerbotFactory::CreateRandomArenaTeamName();
        if (name.empty())
            break;
        CharacterDatabase.EscapeString(name);
        Rules::Team const& team = founded[i];
        uint32 const id = sArenaTeamMgr->GenerateArenaTeamId();
        trans->Append(Acore::StringFormat(
            "INSERT INTO arena_team (arenaTeamId, name, captainGuid, type, rating, backgroundColor, emblemStyle, "
            "emblemColor, borderStyle, borderColor) VALUES ({}, '{}', {}, {}, {}, {}, {}, {}, {}, {})",
            id, name, team.members.front(), uint32(team.type), ratings[i], urand(0xFF000000, 0xFFFFFFFF), urand(0, 101),
            urand(0xFF000000, 0xFFFFFFFF), urand(0, 5), urand(0xFF000000, 0xFFFFFFFF)));
        for (uint32 const bot : team.members)
        {
            trans->Append(Acore::StringFormat(
                "INSERT INTO arena_team_member (arenaTeamId, guid, personalRating) VALUES ({}, {}, {})", id, bot,
                ratings[i]));
            trans->Append(Acore::StringFormat(
                "REPLACE INTO character_arena_stats (guid, slot, matchMakerRating, maxMMR) VALUES ({}, {}, {}, {})",
                bot, uint32(ArenaTeam::GetSlotByType(team.type)), ratings[i], ratings[i]));
        }
        ids += (ids.empty() ? "" : ",") + std::to_string(id);
    }
    if (ids.empty())
        return;
    CharacterDatabase.DirectCommitTransaction(trans);

    // The columns ArenaTeamMgr::LoadArenaTeams reads.
    QueryResult result = CharacterDatabase.Query(
        "SELECT arenaTeamId, name, captainGuid, type, backgroundColor, emblemStyle, emblemColor, borderStyle, "
        "borderColor, rating, weekGames, weekWins, seasonGames, seasonWins, `rank` FROM arena_team "
        "WHERE arenaTeamId IN ({}) ORDER BY arenaTeamId", ids);
    if (!result)
    {
        LOG_ERROR("playerbots", "Bot pool: the new arena teams could not be written to the characters database");
        return;
    }
    do
    {
        uint32 const id = result->Fetch()[0].Get<uint32>();
        QueryResult members = CharacterDatabase.Query(
            "SELECT atm.arenaTeamId, atm.guid, atm.weekGames, atm.weekWins, atm.seasonGames, atm.seasonWins, c.name, "
            "c.class, atm.personalRating, cas.matchMakerRating, cas.maxMMR FROM arena_team_member atm "
            "INNER JOIN arena_team ate ON ate.arenaTeamId = atm.arenaTeamId "
            "INNER JOIN characters c ON c.guid = atm.guid "
            "INNER JOIN character_arena_stats cas ON cas.guid = atm.guid AND "
            "cas.slot = CASE ate.type WHEN 2 THEN 0 WHEN 3 THEN 1 ELSE 2 END WHERE atm.arenaTeamId = {}", id);
        ArenaTeam* team = new ArenaTeam();
        if (!team->LoadArenaTeamFromDB(result) || !team->LoadMembersFromDB(members))
        {
            LOG_ERROR("playerbots", "Bot pool: arena team {} could not be loaded", id);
            team->Disband();
            delete team;
            continue;
        }
        sArenaTeamMgr->AddArenaTeam(team);
        for (ArenaTeamMember const& member : team->GetMembers())
            if (Player* bot = ObjectAccessor::FindConnectedPlayer(member.Guid))
            {
                bot->SetInArenaTeam(id, team->GetSlot(), uint8(team->GetType()));
                bot->SetArenaTeamInfoField(team->GetSlot(), ARENA_TEAM_MEMBER, member.Guid == team->GetCaptain() ? 0 : 1);
            }
        Add(team);
    } while (result->NextRow());
}

// The real teams waiting for a rated match the bots can play: at the bots' level bracket, no opponent found yet.
std::map<uint32, Waiting> WaitingTeams(std::vector<Player*> const& humans)
{
    std::map<uint32, Waiting> waiting;
    Battleground* arena = sBattlegroundMgr->GetBattlegroundTemplate(BATTLEGROUND_AA);
    PvPDifficultyEntry const* bracket = arena ? GetBattlegroundBracketByLevel(arena->GetMapId(), level) : nullptr;
    if (!bracket)
        return waiting;
    for (Player* player : humans)
        for (uint8 const type : Rules::TYPES)
        {
            BattlegroundQueueTypeId const queueTypeId = QueueOf(type);
            GroupQueueInfo queued;
            if (!player->InBattlegroundQueueForBattlegroundQueueType(queueTypeId) ||
                !sBattlegroundMgr->GetBattlegroundQueue(queueTypeId).GetPlayerGroupInfoData(player->GetGUID(), &queued) ||
                !queued.IsRated || queued.IsInvitedToBGInstanceGUID || !queued.ArenaTeamId ||
                queued.BracketId != bracket->GetBracketId())
                continue;
            ArenaTeam* team = sArenaTeamMgr->GetArenaTeamById(queued.ArenaTeamId);
            waiting[queued.ArenaTeamId] = { type, queued.ArenaMatchmakerRating, team ? team->GetName() : "" };
        }
    return waiting;
}

void LeaveQueue(Match const& match, uint8 type)
{
    BattlegroundQueueTypeId const queueTypeId = QueueOf(type);
    Battleground* arena = sBattlegroundMgr->GetBattlegroundTemplate(BATTLEGROUND_AA);
    for (uint32 const bot : match.members)
    {
        Player* player = ObjectAccessor::FindConnectedPlayer(GuidOf(bot));
        if (!player || !player->InBattlegroundQueueForBattlegroundQueueType(queueTypeId))
            continue;
        uint32 const slot = player->GetBattlegroundQueueIndex(queueTypeId);
        sBattlegroundMgr->GetBattlegroundQueue(queueTypeId).RemovePlayer(player->GetGUID(), true);
        player->RemoveBattlegroundQueueId(queueTypeId);
        WorldPacket data;
        sBattlegroundMgr->BuildBattlegroundStatusPacket(&data, arena, uint8(slot), STATUS_NONE, 0, 0, 0, TEAM_NEUTRAL);
        player->SendDirectMessage(&data);
    }
}

// The bots go their own way: the party ends, and they are idle bots like the others.
void Release(Match const& match, bool rest)
{
    for (uint32 const bot : match.members)
    {
        CoaBotPool::EndArenaCall(bot, rest);
        if (Player* player = ObjectAccessor::FindConnectedPlayer(GuidOf(bot)))
            if (Group* group = player->GetGroup();
                group && !group->isBGGroup() && match.queued &&
                std::all_of(group->GetMemberSlots().begin(), group->GetMemberSlots().end(),
                            [&match](Group::MemberSlot const& member)
                            {
                                return std::find(match.members.begin(), match.members.end(),
                                                 member.guid.GetCounter()) != match.members.end();
                            }))
                group->Disband();
    }
}

// As WorldSession::HandleBattlemasterJoinArena, without a battlemaster beside the captain.
bool JoinQueue(ArenaTeam* team, std::vector<Player*> const& members)
{
    Battleground* arena = sBattlegroundMgr->GetBattlegroundTemplate(BATTLEGROUND_AA);
    Player* leader = members.front();
    PvPDifficultyEntry const* bracket =
        arena ? GetBattlegroundBracketByLevel(arena->GetMapId(), leader->GetLevel()) : nullptr;
    if (!bracket)
        return false;

    Group* group = new Group();
    if (!group->Create(leader))
    {
        delete group;
        return false;
    }
    sGroupMgr->AddGroup(group);
    for (Player* member : members)
        if (member != leader)
            group->AddMember(member);

    uint8 const type = uint8(team->GetType());
    BattlegroundTypeId const bgTypeId = arena->GetBgTypeID();
    BattlegroundQueueTypeId const queueTypeId = BattlegroundMgr::BGQueueTypeId(bgTypeId, type);
    BattlegroundQueue& queue = sBattlegroundMgr->GetBattlegroundQueue(queueTypeId);
    GroupJoinBattlegroundResult const result =
        group->CanJoinBattlegroundQueue(arena, queueTypeId, type, type, true, team->GetSlot());
    if (result <= 0)
    {
        LOG_ERROR("playerbots", "Bot pool: arena team {} cannot queue (result {})", team->GetName(), int32(result));
        group->Disband();
        return false;
    }

    uint32 const rating = team->GetAverageMMR(group);
    arena->SetRated(true);
    GroupQueueInfo* info = queue.AddGroup(leader, group, bgTypeId, bracket, type, true, false,
                                          std::max<uint32>(team->GetRating(), 1), rating, team->GetId(),
                                          team->GetPreviousOpponents());
    uint32 const wait = queue.GetAverageQueueWaitTime(info);
    for (Player* member : members)
    {
        uint32 const slot = member->AddBattlegroundQueueId(queueTypeId);
        WorldPacket data;
        sBattlegroundMgr->BuildBattlegroundStatusPacket(&data, arena, uint8(slot), STATUS_WAIT_QUEUE, wait, 0, type,
                                                        TEAM_NEUTRAL, true);
        member->SendDirectMessage(&data);
        sScriptMgr->OnPlayerJoinArena(member);
    }
    sBattlegroundMgr->ScheduleQueueUpdate(rating, type, queueTypeId, bgTypeId, bracket->GetBracketId());
    return true;
}

// Calls the members not on their way yet; queues once all are there. False: the team cannot come.
bool Gather(uint32 id, Match& match, time_t now)
{
    ArenaTeam* team = sArenaTeamMgr->GetArenaTeamById(id);
    if (!team || now - match.since > GATHER_TIMEOUT)
        return false;
    std::vector<Player*> ready;
    for (uint32 const bot : match.members)
    {
        if (!CoaBotPool::IsArenaCalled(bot))
        {
            if (!CoaBotPool::CanCall(bot))
                return false;
            CoaBotPool::CallToArena(bot, now);
        }
        else if (Player* player = CoaBotPool::ArrivedForArena(bot, now))
            ready.push_back(player);
    }
    if (ready.size() < match.members.size())
        return true;

    for (Player* player : ready)
        sRandomPlayerbotMgr.CoaWearArenaGear(player);
    if (!JoinQueue(team, ready))
        return false;
    match.queued = true;
    for (uint32 const bot : match.members)
        CoaBotPool::EndArenaCall(bot, false);  // the queue holds them now
    LOG_INFO("playerbots", "Bot pool: arena team {} ({}v{}, rating {}) queued", team->GetName(), team->GetType(),
             team->GetType(), AverageRating(team));
    return true;
}

// One step of a match under way. False: it is over.
bool Follow(uint32 id, Match& match, std::map<uint32, Waiting> const& waiting, time_t now)
{
    bool inside = false;
    bool inQueue = false;
    bool invited = false;
    uint8 const type = uint8(match.members.size());
    BattlegroundQueue& queue = sBattlegroundMgr->GetBattlegroundQueue(QueueOf(type));
    for (uint32 const bot : match.members)
        if (Player* player = ObjectAccessor::FindConnectedPlayer(GuidOf(bot)))
        {
            inside |= player->InBattleground() || (match.started && player->IsBeingTeleported());
            GroupQueueInfo info;
            if (queue.GetPlayerGroupInfoData(player->GetGUID(), &info))
            {
                inQueue = true;
                invited |= info.IsInvitedToBGInstanceGUID != 0;
            }
        }

    if (inside)
    {
        match.started = true;
        return true;
    }
    if (match.started)
    {
        Release(match, false);
        return false;
    }
    if (match.queued)
    {
        if (invited || (inQueue && waiting.contains(match.opponent)))
            return true;
        LeaveQueue(match, type);
        Release(match, false);
        return false;
    }
    if (waiting.contains(match.opponent) && Gather(id, match, now))
        return true;
    // The players left the queue, or a bot did not come: then another team is tried.
    Release(match, waiting.contains(match.opponent));
    return false;
}
}  // namespace

namespace CoaArenaTeams
{
void LoadConfig()
{
    bool const off = sPlayerbotAIConfig.deleteRandomBotArenaTeams;
    wanted[0] = off ? 0 : sConfigMgr->GetOption<uint32>("AiPlayerbot.BotPool.ArenaTeams2v2", 30);
    wanted[1] = off ? 0 : sConfigMgr->GetOption<uint32>("AiPlayerbot.BotPool.ArenaTeams3v3", 30);
    wanted[2] = off ? 0 : sConfigMgr->GetOption<uint32>("AiPlayerbot.BotPool.ArenaTeams5v5", 20);
}

void Clear()
{
    for (auto const& [id, match] : matches)
        Release(match, false);
    matches.clear();
    teams.clear();
    memberSet.clear();
    unanswered.clear();
}

void Sync(std::array<std::vector<CoaArenaTeamRules::Fighter>, 2> const& topBots, uint32 topLevel)
{
    teams.clear();
    memberSet.clear();
    unanswered.clear();
    level = topLevel;
    std::unordered_map<uint32, std::pair<uint8, uint8>> places;  // faction, role
    for (uint8 faction = 0; faction < 2; ++faction)
        for (Rules::Fighter const& fighter : topBots[faction])
            places[fighter.guid] = { faction, fighter.role };

    std::array<std::vector<uint32>, 3> ratings;
    std::vector<uint32> ids;
    std::vector<uint32> disband;
    for (auto const& [id, team] : sArenaTeamMgr->GetArenaTeams())
        ids.push_back(id);
    std::sort(ids.begin(), ids.end());
    for (uint32 const id : ids)
    {
        ArenaTeam* team = sArenaTeamMgr->GetArenaTeamById(id);
        auto const type = team ? std::find(Rules::TYPES.begin(), Rules::TYPES.end(), team->GetType()) : Rules::TYPES.end();
        // A player's team, or one a player's character is in, is theirs.
        if (type == Rules::TYPES.end() || !RandomPlayerbotFactory::IsBotArenaTeam(team) ||
            std::any_of(team->GetMembers().begin(), team->GetMembers().end(), [](ArenaTeamMember const& member)
            {
                return !sPlayerbotAIConfig.IsInRandomAccountList(
                    sCharacterCache->GetCharacterAccountIdByGuid(member.Guid));
            }))
            continue;
        std::size_t const index = std::size_t(type - Rules::TYPES.begin());
        bool keep = ratings[index].size() < wanted[index] && team->GetMembersSize() == team->GetType();
        int32 faction = -1;
        for (ArenaTeamMember const& member : team->GetMembers())
        {
            auto const place = places.find(member.Guid.GetCounter());
            keep = keep && place != places.end() && place->second.second != CoaBotPoolRules::ROLE_TANK &&
                   (faction < 0 || faction == place->second.first) && !memberSet.contains(member.Guid.GetCounter());
            if (keep)
                faction = place->second.first;
        }
        // One playing or called stays as it is until the next reading.
        if (matches.contains(id) || keep)
        {
            ratings[index].push_back(team->GetRating());
            Add(team);
        }
        else
            disband.push_back(id);
    }
    for (uint32 const id : disband)
        if (ArenaTeam* team = sArenaTeamMgr->GetArenaTeamById(id))
        {
            team->Disband();
            delete team;
        }

    // The bots without a team, those a player took in theirs left out.
    std::array<std::vector<Rules::Fighter>, 2> open;
    for (uint8 faction = 0; faction < 2; ++faction)
        for (Rules::Fighter const& fighter : topBots[faction])
            if (std::none_of(Rules::TYPES.begin(), Rules::TYPES.end(), [&fighter](uint8 type)
                {
                    return sCharacterCache->GetCharacterArenaTeamIdByGuid(GuidOf(fighter.guid),
                                                                          ArenaTeam::GetSlotByType(type)) != 0;
                }))
                open[faction].push_back(fighter);
    std::array<uint32, 3> missing{};
    for (std::size_t i = 0; i < missing.size(); ++i)
        missing[i] = wanted[i] - std::min<uint32>(wanted[i], uint32(ratings[i].size()));
    std::vector<Rules::Team> const founded = Rules::Form(open, missing);

    std::array<uint32, 3> count{};
    for (Rules::Team const& team : founded)
        ++count[std::find(Rules::TYPES.begin(), Rules::TYPES.end(), team.type) - Rules::TYPES.begin()];
    std::array<std::vector<uint32>, 3> openRatings;
    for (std::size_t i = 0; i < openRatings.size(); ++i)
    {
        openRatings[i] = Rules::OpenRatings(ratings[i], uint32(ratings[i].size()) + count[i],
                                            sPlayerbotAIConfig.randomBotArenaTeamMinRating,
                                            sPlayerbotAIConfig.randomBotArenaTeamMaxRating);
        std::shuffle(openRatings[i].begin(), openRatings[i].end(), Rng());
    }
    std::vector<uint32> given;
    for (Rules::Team const& team : founded)
    {
        std::vector<uint32>& from =
            openRatings[std::find(Rules::TYPES.begin(), Rules::TYPES.end(), team.type) - Rules::TYPES.begin()];
        given.push_back(from.back());
        from.pop_back();
    }
    if (!founded.empty())
        Found(founded, given);

    LOG_INFO("playerbots", "Bot pool: {} arena teams ({} new, {} old ones disbanded)", teams.size(), founded.size(),
             disband.size());
    if (founded.size() < missing[0] + missing[1] + missing[2])
        LOG_WARN("playerbots", "Bot pool: {} arena teams wanted (AiPlayerbot.BotPool.ArenaTeams*), the bots at level {} "
                 "are enough for {}: raise BotPool.MaxLevelPercent", wanted[0] + wanted[1] + wanted[2], topLevel,
                 teams.size());
}

bool IsMember(uint32 bot) { return memberSet.contains(bot); }

void Pass(std::vector<Player*> const& humans, time_t now)
{
    if (teams.empty() && matches.empty())
        return;
    std::map<uint32, Waiting> const waiting = WaitingTeams(humans);
    for (auto itr = matches.begin(); itr != matches.end();)
        itr = Follow(itr->first, itr->second, waiting, now) ? std::next(itr) : matches.erase(itr);
    std::erase_if(unanswered, [&waiting](uint32 id) { return !waiting.contains(id); });

    for (auto const& [opponent, team] : waiting)
    {
        if (std::any_of(matches.begin(), matches.end(), [opponent](auto const& entry)
                        { return entry.second.opponent == opponent; }))
            continue;
        ArenaTeam* const real = sArenaTeamMgr->GetArenaTeamById(opponent);
        std::vector<Rules::Opponent> candidates;
        for (auto const& [id, entry] : teams)
        {
            ArenaTeam* const bots = entry.type == team.type && !matches.contains(id)
                                        ? sArenaTeamMgr->GetArenaTeamById(id) : nullptr;
            if (!bots || !std::all_of(entry.members.begin(), entry.members.end(), CoaBotPool::CanCall))
                continue;
            bool const recent = bots->GetPreviousOpponents() == opponent || (real && real->GetPreviousOpponents() == id);
            candidates.push_back({ id, AverageRating(bots), recent });
        }
        std::shuffle(candidates.begin(), candidates.end(), Rng());
        uint32 const id = Rules::PickOpponent(candidates, team.rating, sBattlegroundMgr->GetMaxRatingDifference());
        if (!id)
        {
            if (unanswered.insert(opponent).second)
                LOG_INFO("playerbots", "Bot pool: no {}v{} team is free to play {} (rating {})", team.type, team.type,
                         team.name, team.rating);
            continue;
        }
        Match match;
        match.opponent = opponent;
        match.members = teams[id].members;
        match.since = now;
        LOG_INFO("playerbots", "Bot pool: arena team {} (rating {}) is called to play {} ({}v{}, rating {})",
                 sArenaTeamMgr->GetArenaTeamById(id)->GetName(), AverageRating(sArenaTeamMgr->GetArenaTeamById(id)),
                 team.name, team.type, team.type, team.rating);
        if (Gather(id, match, now))
            matches[id] = std::move(match);
        else
            Release(match, true);
    }
}

std::vector<std::string> Status()
{
    std::vector<std::string> lines;
    for (uint8 const type : Rules::TYPES)
    {
        uint32 count = 0, low = 0, high = 0;
        for (auto const& [id, entry] : teams)
            if (ArenaTeam* team = entry.type == type ? sArenaTeamMgr->GetArenaTeamById(id) : nullptr)
            {
                low = count ? std::min(low, team->GetRating()) : team->GetRating();
                high = std::max(high, team->GetRating());
                ++count;
            }
        if (count)
            lines.push_back(Acore::StringFormat("Arena {}v{}: {} teams, rated {} to {}", type, type, count, low, high));
    }
    if (!matches.empty())
        lines.push_back(Acore::StringFormat("{} arena teams called or playing", matches.size()));
    return lines;
}
}  // namespace CoaArenaTeams
