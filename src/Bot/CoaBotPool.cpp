/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "CoaBotPool.h"

#include "BattlegroundMgr.h"
#include "CharacterCache.h"
#include "CoaArenaTeams.h"
#include "CoaBotPoolRules.h"
#include "CoaBotRaces.h"
#include "CoaBuildClock.h"
#include "CoaMissionMgr.h"
#include "CoaSpecialization.h"
#include "CoaWorldBots.h"
#include "CoaWorldGuildPresence.h"
#include "Config.h"
#include "DBCStores.h"
#include "DatabaseEnv.h"
#include "Group.h"
#include "LFGMgr.h"
#include "LfgActions.h"
#include "Log.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "PlayerbotAIConfig.h"
#include "Playerbots.h"
#include "PlayerbotsDatabase.h"
#include "RandomPlayerbotMgr.h"
#include "SocialMgr.h"
#include "StringFormat.h"

#include <algorithm>
#include <functional>
#include <random>
#include <unordered_map>
#include <unordered_set>

namespace
{
namespace Rules = CoaBotPoolRules;

struct Settings
{
    uint32 size = 0;
    uint32 maxLevelPct = 0;
    uint32 tankPct = 20;
    uint32 healPct = 20;
    bool keepLevels = true;
    uint32 buildPerMinute = 30;
    bool onDemand = true;
    uint32 extraBots = 0;
    bool fillBattlegrounds = true;
};

struct Slot
{
    uint8 level = 0;
    uint8 role = Rules::ROLE_DPS;
    uint8 team = TEAM_ALLIANCE;
    bool built = false;
};

// A bot sent to a queue, already online or logged in for it.
struct Call
{
    bool battleground = false;
    bool arena = false;                 // held by CoaArenaTeams
    TeamId team = TEAM_ALLIANCE;
    uint32 queueType = 0, bracket = 0;  // battleground
    uint8 role = Rules::ROLE_DPS;       // dungeon
    time_t since = 0;
    time_t online = 0;                  // since when it is in the world
    time_t nextTry = 0;
};

// What a queue lacks.
struct Want
{
    bool battleground = false;
    TeamId team = TEAM_ALLIANCE;
    uint32 queueType = 0, bracket = 0;
    uint8 role = Rules::ROLE_DPS;
    uint32 count = 0;
    std::function<bool(uint32)> fits;  // by level
};

constexpr char const* EVENT_SLOT = "pool";         // value: level + role * 256 + built * 65536
constexpr char const* EVENT_PLAN = "poolPlan";     // bot 0: Rules::Signature
constexpr char const* EVENT_GEAR = "poolGear";     // bot 0: PackLimit, what the bots were geared under
constexpr char const* EVENT_ARENA = "poolArena";   // bot 0: CoaArenaTeams::Signature
constexpr uint32 LOGINS_PER_SECOND = 3;
constexpr time_t PASS_SECONDS = 5;
constexpr time_t LOGIN_TIMEOUT = 90;               // a call that never got in the world
constexpr time_t JOIN_TIMEOUT = 120;               // in the world, but no queue took it
constexpr time_t REST_SECONDS = 10 * MINUTE;       // before the same bot is called again after that
constexpr time_t BUILD_TIMEOUT = 120;
constexpr time_t AWAY_SECONDS = 10 * MINUTE;       // a bot that made room does not come straight back

Settings settings;
bool loadWanted = false;
std::unordered_map<uint32, Slot> slots;            // filled by Load; afterwards only the values change
std::unordered_map<uint32, Call> calls;
std::unordered_map<uint32, time_t> resting;
std::unordered_map<uint32, time_t> building;
std::vector<uint32> toBuild;
std::vector<Want> wants;                           // of the last pass
std::vector<uint32> pendingLogins;                 // of the last pass, the next one makes them anew
std::unordered_map<uint32, Call> pendingCalls;
uint32 msTimer = 0;
uint32 buildCredit = 0;
time_t nextPass = 0;
time_t nextSync = 0;
time_t nextReport = 0;
uint32 builtSinceReport = 0;  // by the pool itself, for CoaBuildClock's averages
bool buildReported = true;

std::mt19937& Rng()
{
    static std::mt19937 rng(std::random_device{}());
    return rng;
}

ObjectGuid GuidOf(uint32 bot) { return ObjectGuid::Create<HighGuid::Player>(bot); }

uint32 Pack(Slot const& slot) { return slot.level | uint32(slot.role) << 8 | uint32(slot.built) << 16; }

std::string Row(uint32 bot, char const* event, uint32 value)
{
    return Acore::StringFormat("(0, {}, {}, 0, '{}', {})", bot, uint32(time(nullptr)), event, value);
}

void SaveRows(std::string const& rows)
{
    PlayerbotsDatabase.Execute("INSERT INTO playerbots_random_bots (owner, bot, time, validIn, event, value) VALUES " +
                               rows + " ON DUPLICATE KEY UPDATE time = VALUES(time), validIn = 0, value = VALUES(value)");
}

void SaveSlot(uint32 bot, Slot const& slot) { SaveRows(Row(bot, EVENT_SLOT, Pack(slot))); }

CoaBotPool::GearLimit RandomLimit()
{
    return { uint32(std::max(1, sPlayerbotAIConfig.randomGearQualityLimit)),
             uint32(std::max(0, sPlayerbotAIConfig.randomGearScoreLimit)) };
}

CoaBotPool::GearLimit PoolLimit()
{
    return { uint32(std::max(1, sPlayerbotAIConfig.autoGearQualityLimit)),
             uint32(std::max(0, sPlayerbotAIConfig.autoGearScoreLimit)) };
}

uint32 PackLimit(CoaBotPool::GearLimit const& limit) { return limit.quality | limit.itemLevel << 8; }

Slot* Find(uint32 bot)
{
    auto const itr = slots.find(bot);
    return itr == slots.end() ? nullptr : &itr->second;
}

// In the party of a real player, not one the dungeon finder or a battleground made: there it levels with them.
bool InPlayersParty(Player* bot)
{
    Group* group = bot->GetGroup();
    if (!group || group->isLFGGroup() || group->isBGGroup())
        return false;
    for (Group::MemberSlot const& member : group->GetMemberSlots())
        if (member.guid != bot->GetGUID() &&
            !sPlayerbotAIConfig.IsInRandomAccountList(sCharacterCache->GetCharacterAccountIdByGuid(member.guid)))
            return true;
    return false;
}

void Load()
{
    loadWanted = false;
    std::vector<uint32> const& accounts = sRandomPlayerbotMgr.CoaLoginAccounts();
    std::unordered_set<uint32> const accountSet(accounts.begin(), accounts.end());

    Rules::Plan plan;
    plan.minLevel = std::max<uint32>(1, sPlayerbotAIConfig.randomBotMinLevel);
    plan.maxLevel = std::max(plan.minLevel, std::min<uint32>(sPlayerbotAIConfig.randomBotMaxLevel,
                                                             sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL)));
    plan.tankPct = settings.tankPct;
    plan.healPct = settings.healPct;
    plan.topBots = settings.maxLevelPct;  // the share itself: more bots do not move those there
    uint32 const signature = Rules::Signature(plan);

    // Kept from the starts before, unless the settings they were given under changed.
    std::unordered_map<uint32, uint32> stored;
    uint32 storedSignature = 0;
    uint32 storedGear = PackLimit(RandomLimit());  // the limits of the versions that kept none
    uint32 storedArena = 0;
    if (QueryResult result = PlayerbotsDatabase.Query(
            "SELECT bot, event, value FROM playerbots_random_bots WHERE owner = 0 AND event IN ('{}', '{}', '{}', '{}')",
            EVENT_SLOT, EVENT_PLAN, EVENT_GEAR, EVENT_ARENA))
    {
        do
        {
            Field* fields = result->Fetch();
            if (fields[1].Get<std::string>() == EVENT_PLAN)
                storedSignature = fields[2].Get<uint32>();
            else if (fields[1].Get<std::string>() == EVENT_GEAR)
                storedGear = fields[2].Get<uint32>();
            else if (fields[1].Get<std::string>() == EVENT_ARENA)
                storedArena = fields[2].Get<uint32>();
            else
                stored[fields[0].Get<uint32>()] = fields[2].Get<uint32>();
        } while (result->NextRow());
    }
    bool const samePlan = storedSignature == signature;

    std::vector<std::pair<uint8, Rules::Member>> members;  // with the faction
    if (!accounts.empty())
    {
        auto const [minimum, maximum] = std::minmax_element(accounts.begin(), accounts.end());
        if (QueryResult result = CharacterDatabase.Query(
                "SELECT guid, class, race, account FROM characters WHERE account BETWEEN {} AND {} ORDER BY guid",
                *minimum, *maximum))
        {
            do
            {
                Field* fields = result->Fetch();
                uint8 const race = fields[2].Get<uint8>();
                if (!accountSet.contains(fields[3].Get<uint32>()) || !CoaBotRaces::Allowed(race))
                    continue;
                Rules::Member member;
                member.guid = fields[0].Get<uint32>();
                member.classId = fields[1].Get<uint8>();
                member.canPlay = CoaClassRoleMask(member.classId);
                auto const known = stored.find(member.guid);
                if (samePlan && known != stored.end() && (known->second & 0xFF) &&
                    (known->second >> 8 & 0xFF) < Rules::ROLES)
                {
                    member.level = uint8(known->second & 0xFF);
                    member.role = uint8(known->second >> 8 & 0xFF);
                }
                members.emplace_back(IsAlliance(race) ? TEAM_ALLIANCE : TEAM_HORDE, member);
            } while (result->NextRow());
        }
    }

    // No more than Size, those with a place first; the other characters of the accounts are left alone.
    std::stable_partition(members.begin(), members.end(), [](auto const& entry) { return entry.second.level != 0; });
    if (members.size() > settings.size)
        members.resize(settings.size);
    std::array<std::vector<Rules::Member>, 2> factions;
    for (auto const& [team, member] : members)
        factions[team].push_back(member);

    // Other gear limits: the bots they mean something to are built again.
    uint32 const gear = PackLimit(PoolLimit());
    uint32 const epicLevel = sConfigMgr->GetOption<uint32>("AiPlayerbot.CoaEpicGearMinLevel", 60);
    auto const sameGear = [&](uint32 level)
    {
        return Rules::GearKey(level, storedGear & 0xFF, storedGear >> 8, epicLevel) ==
               Rules::GearKey(level, gear & 0xFF, gear >> 8, epicLevel);
    };

    slots.clear();
    toBuild.clear();
    std::string rows;
    uint32 rowCount = 0;
    for (uint8 team : { TEAM_ALLIANCE, TEAM_HORDE })
    {
        std::shuffle(factions[team].begin(), factions[team].end(), Rng());
        plan.topBots = uint32((settings.maxLevelPct * factions[team].size() + 50) / 100);
        Rules::Assign(factions[team], plan);
        for (Rules::Member const& member : factions[team])
        {
            Slot slot;
            slot.level = member.level;
            slot.role = member.role;
            slot.team = team;
            // A bot already built for the place it gets again stays as it is.
            auto const known = stored.find(member.guid);
            slot.built = known != stored.end() && (known->second & 0xFFFF) == (Pack(slot) & 0xFFFF) &&
                         (known->second >> 16 & 1) && sameGear(slot.level);
            if (!slot.built)
                toBuild.push_back(member.guid);
            if (known == stored.end() || known->second != Pack(slot))
            {
                rows += (rows.empty() ? "" : ",") + Row(member.guid, EVENT_SLOT, Pack(slot));
                if (++rowCount % 500 == 0)
                {
                    SaveRows(rows);
                    rows.clear();
                }
            }
            slots.emplace(member.guid, slot);
        }
    }
    if (!samePlan)
        rows += (rows.empty() ? "" : ",") + Row(0, EVENT_PLAN, signature);
    rows += (rows.empty() ? "" : ",") + Row(0, EVENT_GEAR, gear);
    rows += "," + Row(0, EVENT_ARENA, CoaArenaTeams::Signature());
    if (!rows.empty())
        SaveRows(rows);

    std::array<std::vector<CoaArenaTeamRules::Fighter>, 2> topBots;
    for (uint8 team : { TEAM_ALLIANCE, TEAM_HORDE })
        for (Rules::Member const& member : factions[team])
            if (member.level == plan.maxLevel)
                topBots[team].push_back({ member.guid, member.classId, member.role });
    CoaArenaTeams::Sync(std::move(topBots), plan.maxLevel, storedArena != CoaArenaTeams::Signature());

    std::shuffle(toBuild.begin(), toBuild.end(), Rng());
    // Taken from the end: the arena teams first, a team needs all its members.
    std::stable_partition(toBuild.begin(), toBuild.end(), [](uint32 bot) { return !CoaArenaTeams::IsMember(bot); });
    buildReported = toBuild.empty();
    LOG_INFO("playerbots", "Bot pool: {} bots ({} Alliance, {} Horde), {} still to build", slots.size(),
             factions[TEAM_ALLIANCE].size(), factions[TEAM_HORDE].size(), toBuild.size());
    if (slots.size() < settings.size)
        LOG_WARN("playerbots", "Bot pool: {} bots wanted (AiPlayerbot.BotPool.Size), {} found: restart the server to "
                 "create the missing ones", settings.size, slots.size());
}

// Standing about with nothing to do: may join a queue, or make room.
bool IsIdle(Player* bot)
{
    return CoaWorld::IsFreeBot(bot) && sLFGMgr->GetState(bot->GetGUID()) == lfg::LFG_STATE_NONE &&
           !sCoaMissionMgr.IsOnMission(bot) && !building.contains(bot->GetGUID().GetCounter());
}

bool IsAsleep(uint32 bot)
{
    return !sRandomPlayerbotMgr.CoaIsCurrentBot(bot) && !CoaWorldIsBotHeld(bot) &&
           !ObjectAccessor::FindConnectedPlayer(GuidOf(bot));
}

bool PlaysRole(Player* bot, uint8 role)
{
    if (bot->GetLevel() < 10)
        return false;
    uint32 const roles = LfgJoinAction::RolesOf(bot);
    return roles & (role == Rules::ROLE_TANK   ? lfg::PLAYER_ROLE_TANK
                    : role == Rules::ROLE_HEAL ? lfg::PLAYER_ROLE_HEALER
                                               : lfg::PLAYER_ROLE_DAMAGE);
}

uint8 RoleMaskOf(uint8 lfgRoles)
{
    uint8 mask = 0;
    if (lfgRoles & lfg::PLAYER_ROLE_TANK)
        mask |= Rules::Mask(Rules::ROLE_TANK);
    if (lfgRoles & lfg::PLAYER_ROLE_HEALER)
        mask |= Rules::Mask(Rules::ROLE_HEAL);
    if (lfgRoles & lfg::PLAYER_ROLE_DAMAGE)
        mask |= Rules::Mask(Rules::ROLE_DPS);
    return mask;
}

// The parties and players waiting in the dungeon finder, less the bots already waiting with them.
void DungeonWants(std::vector<Player*> const& humans)
{
    std::unordered_set<ObjectGuid> seen;
    std::unordered_set<ObjectGuid> counted;
    bool refreshed = false;
    for (Player* player : humans)
    {
        Group* group = player->GetGroup();
        ObjectGuid const party = group ? group->GetGUID() : player->GetGUID();
        if (sLFGMgr->GetState(party) != lfg::LFG_STATE_QUEUED || !seen.insert(party).second)
            continue;
        if (!refreshed)
        {
            sRandomPlayerbotMgr.CheckLfgQueue();  // the bots look at its list to join
            refreshed = true;
        }

        std::vector<uint8> roles;
        if (group)
        {
            for (Group::MemberSlot const& member : group->GetMemberSlots())
                roles.push_back(RoleMaskOf(sLFGMgr->GetRoles(member.guid)));
        }
        else
            roles.push_back(RoleMaskOf(sLFGMgr->GetRoles(player->GetGUID())));

        TeamId const team = player->GetTeamId();
        std::vector<LFGDungeonEntry const*> dungeons;
        bool raid = false;
        for (uint32 id : sLFGMgr->GetSelectedDungeons(player->GetGUID()))
            if (LFGDungeonEntry const* dungeon = sLFGDungeonStore.LookupEntry(id))
            {
                raid |= dungeon->TypeID == lfg::LFG_TYPE_RAID;
                dungeons.push_back(dungeon);
            }
        if (dungeons.empty() || raid)
            continue;
        auto const fits = [team, dungeons](uint32 level)
        {
            return level >= 15 && std::any_of(dungeons.begin(), dungeons.end(), [&](LFGDungeonEntry const* dungeon)
                                              { return LfgJoinAction::LevelFits(team, level, dungeon); });
        };

        std::array<uint32, Rules::ROLES> seats = Rules::MissingSeats(roles);
        for (auto const& [guid, bot] : CoaWorld::RandomBots())
        {
            if (!bot || !bot->IsInWorld() || bot->GetTeamId() != team || bot->GetGroup() || counted.contains(guid) ||
                sLFGMgr->GetState(guid) != lfg::LFG_STATE_QUEUED || !fits(bot->GetLevel()))
                continue;
            uint8 const mask = RoleMaskOf(sLFGMgr->GetRoles(guid));
            for (uint8 role : { uint8(Rules::ROLE_TANK), uint8(Rules::ROLE_HEAL), uint8(Rules::ROLE_DPS) })
                if ((mask & Rules::Mask(role)) && seats[role])
                {
                    --seats[role];
                    counted.insert(guid);
                    break;
                }
        }

        for (uint8 role : { uint8(Rules::ROLE_TANK), uint8(Rules::ROLE_HEAL), uint8(Rules::ROLE_DPS) })
            if (seats[role])
            {
                Want want;
                want.team = team;
                want.role = role;
                want.count = seats[role];
                want.fits = fits;
                wants.push_back(want);
            }
    }
}

// The battlegrounds real players wait for or play in: the bots needed to start first, then those to fill them.
void BattlegroundWants(std::vector<Player*> const& humans)
{
    if (std::none_of(humans.begin(), humans.end(), [](Player* player) { return player->InBattlegroundQueue(); }))
        return;

    sRandomPlayerbotMgr.CheckBgQueue();
    std::vector<Want> filling;
    for (auto const& [queueType, brackets] : sRandomPlayerbotMgr.BattlegroundData)
    {
        BattlegroundQueueTypeId const queueTypeId = BattlegroundQueueTypeId(queueType);
        if (queueTypeId == BATTLEGROUND_QUEUE_NONE || BattlegroundMgr::BGArenaType(queueTypeId))
            continue;
        Battleground* bg = sBattlegroundMgr->GetBattlegroundTemplate(BattlegroundMgr::BGTemplateId(queueTypeId));
        if (!bg)
            continue;
        for (auto const& [bracket, info] : brackets)
        {
            if (!(info.bgAlliancePlayerCount + info.bgHordePlayerCount) || !info.maxLevel)
                continue;
            uint32 const full = bg->GetMaxPlayersPerTeam() * (info.activeBgQueue + info.bgInstanceCount);
            for (TeamId team : { TEAM_ALLIANCE, TEAM_HORDE })
            {
                bool const alliance = team == TEAM_ALLIANCE;
                uint32 const there = alliance ? info.bgAllianceBotCount + info.bgAlliancePlayerCount
                                              : info.bgHordeBotCount + info.bgHordePlayerCount;
                uint32 const missing = alliance ? info.bgAllianceMissing : info.bgHordeMissing;
                Want want;
                want.battleground = true;
                want.team = team;
                want.queueType = queueType;
                want.bracket = bracket;
                want.fits = [low = std::max<uint32>(10, info.minLevel), high = info.maxLevel](uint32 level)
                { return level >= low && level <= high; };
                if (missing)
                {
                    want.count = missing;
                    wants.push_back(want);
                }
                if (settings.fillBattlegrounds && full > there + missing)
                {
                    want.count = full - there - missing;
                    filling.push_back(want);
                }
            }
        }
    }
    wants.insert(wants.end(), filling.begin(), filling.end());
}

bool Serves(Call const& call, Want const& want)
{
    return !call.arena && call.battleground == want.battleground && call.team == want.team &&
           (want.battleground ? call.queueType == want.queueType && call.bracket == want.bracket
                              : call.role == want.role);
}

Call MakeCall(Want const& want, time_t now)
{
    Call call;
    call.battleground = want.battleground;
    call.team = want.team;
    call.queueType = want.queueType;
    call.bracket = want.bracket;
    call.role = want.role;
    call.since = now;
    return call;
}

// Drops the calls that are answered, given up or no longer needed.
void ReviewCalls(time_t now)
{
    for (auto itr = calls.begin(); itr != calls.end();)
    {
        auto const& [bot, call] = *itr;
        Player* player = sRandomPlayerbotMgr.GetPlayerBot(GuidOf(bot));
        bool drop = false;
        if (player && player->IsInWorld())
        {
            if (player->GetGroup() || player->InBattleground() || player->InBattlegroundQueue() ||
                sLFGMgr->GetState(player->GetGUID()) != lfg::LFG_STATE_NONE)
                drop = true;
            else if (!call.arena && call.online && now - call.online > JOIN_TIMEOUT)
            {
                LOG_DEBUG("playerbots", "Bot pool: {} was called and joined no queue", player->GetName());
                resting[bot] = now + REST_SECONDS;
                drop = true;
            }
        }
        else if (call.online || now - call.since > LOGIN_TIMEOUT)  // gone again, or never came
        {
            resting[bot] = now + REST_SECONDS;
            drop = true;
        }
        if (drop)
            itr = calls.erase(itr);
        else
            ++itr;
    }
    std::erase_if(resting, [now](auto const& entry) { return entry.second <= now; });
}

void Pass(time_t now)
{
    ReviewCalls(now);
    wants.clear();
    pendingLogins.clear();
    pendingCalls.clear();

    std::vector<Player*> humans;
    for (Player* player : sRandomPlayerbotMgr.GetPlayers())
        if (player && player->IsInWorld() && !GET_PLAYERBOT_AI(player))
            humans.push_back(player);
    CoaArenaTeams::Pass(humans, now);
    DungeonWants(humans);
    BattlegroundWants(humans);

    // Those on their way already.
    std::unordered_set<uint32> useful;
    for (Want& want : wants)
        for (auto const& [bot, call] : calls)
            if (want.count && !useful.contains(bot) && Serves(call, want))
            {
                --want.count;
                useful.insert(bot);
            }
    std::erase_if(calls, [&useful](auto const& entry) { return !entry.second.arena && !useful.contains(entry.first); });
    if (std::none_of(wants.begin(), wants.end(), [](Want const& want) { return want.count > 0; }))
        return;

    // Then the bots online with nothing to do, then the pool.
    std::vector<Player*> idle;
    for (auto const& [guid, bot] : CoaWorld::RandomBots())
        if (bot && !calls.contains(guid.GetCounter()) && !resting.contains(guid.GetCounter()) && IsIdle(bot) &&
            sRandomPlayerbotMgr.IsRandomBot(bot) && !bot->IsDeserter())
            idle.push_back(bot);
    std::shuffle(idle.begin(), idle.end(), Rng());
    for (Want& want : wants)
        for (Player*& bot : idle)
            if (want.count && bot && bot->GetTeamId() == want.team && want.fits(bot->GetLevel()) &&
                (want.battleground || PlaysRole(bot, want.role)))
            {
                Call call = MakeCall(want, now);
                call.online = now;
                calls[bot->GetGUID().GetCounter()] = call;
                bot = nullptr;
                --want.count;
            }

    std::array<std::vector<uint32>, 2> asleep;
    for (auto const& [bot, slot] : slots)
        if (!pendingCalls.contains(bot) && !resting.contains(bot) && IsAsleep(bot))
            asleep[slot.team].push_back(bot);
    for (std::vector<uint32>& bots : asleep)
    {
        std::shuffle(bots.begin(), bots.end(), Rng());
        // The built ones first: they log in ready.
        std::stable_partition(bots.begin(), bots.end(), [](uint32 bot) { return slots[bot].built; });
    }

    // One for each queue in turn, so that no faction or party waits for the end of another's list.
    for (bool more = true; more;)
    {
        more = false;
        for (Want& want : wants)
        {
            if (!want.count)
                continue;
            std::vector<uint32>& bots = asleep[want.team];
            auto const pick = std::find_if(bots.begin(), bots.end(), [&want](uint32 bot)
            {
                if (!bot)
                    return false;
                Slot const& slot = slots[bot];
                return want.fits(slot.level) && (want.battleground || slot.role == want.role);
            });
            if (pick == bots.end())
            {
                want.count = 0;
                continue;
            }
            pendingLogins.push_back(*pick);
            pendingCalls[*pick] = MakeCall(want, now);
            *pick = 0;
            --want.count;
            more = true;
        }
    }
}

// An online bot nobody would miss: free, out of the players' sight, no friend or guild mate of theirs, called for no
// queue. The farther its level from every player's, the better.
Player* PickLeaver()
{
    std::vector<Player*> humans;
    for (Player* player : sRandomPlayerbotMgr.GetPlayers())
        if (player && player->IsInWorld() && !GET_PLAYERBOT_AI(player))
            humans.push_back(player);

    Player* best = nullptr;
    uint32 bestScore = 0;
    for (auto const& [guid, bot] : CoaWorld::RandomBots())
    {
        if (!bot || calls.contains(guid.GetCounter()) || !sRandomPlayerbotMgr.IsRandomBot(bot) || !IsIdle(bot) ||
            CoaWorldGuildPresenceKeep(bot) || GET_PLAYERBOT_AI(bot)->HasPlayerNearby(150.0f))
            continue;
        uint32 gap = 100;
        bool known = false;
        for (Player* human : humans)
        {
            gap = std::min<uint32>(gap, std::abs(int32(human->GetLevel()) - int32(bot->GetLevel())));
            PlayerSocial* social = human->GetSocial();
            known |= (social && social->HasFriend(guid)) ||
                     (bot->GetGuildId() && bot->GetGuildId() == human->GetGuildId());
        }
        if (known)
            continue;
        uint32 const score = std::min<uint32>(gap, 10) * 100 + urand(1, 99);
        if (score > bestScore)
        {
            best = bot;
            bestScore = score;
        }
    }
    return best;
}

uint32 OnlineWanted() { return sRandomPlayerbotMgr.GetTargetBotCount(); }

void LoginCalled(time_t now)
{
    for (uint32 n = 0; n < LOGINS_PER_SECOND && !pendingLogins.empty(); ++n)
    {
        uint32 const bot = pendingLogins.front();
        pendingLogins.erase(pendingLogins.begin());
        if (sRandomPlayerbotMgr.CoaCurrentBotCount() >= OnlineWanted() + settings.extraBots + building.size())
        {
            Player* leaver = PickLeaver();
            if (!leaver)
            {
                LOG_DEBUG("playerbots", "Bot pool: no idle bot to make room, {} calls wait", pendingLogins.size() + 1);
                pendingLogins.clear();
                return;
            }
            LOG_INFO("playerbots", "Bot pool: {} (level {}) logs out to make room", leaver->GetName(),
                     leaver->GetLevel());
            sRandomPlayerbotMgr.CoaLogoutNow(leaver->GetGUID().GetCounter(), AWAY_SECONDS);
        }
        if (!sRandomPlayerbotMgr.CoaLoginNow(bot))
            continue;
        Call call = pendingCalls[bot];
        call.since = now;
        calls[bot] = call;
        Slot const& slot = slots[bot];
        LOG_INFO("playerbots", "Bot pool: bot {} (level {}, {}) logs in for a {}", bot, slot.level,
                 slot.role == Rules::ROLE_TANK ? "tank" : slot.role == Rules::ROLE_HEAL ? "healer" : "damage",
                 call.arena ? "arena" : call.battleground ? "battleground" : "dungeon");
    }
}

// The called bots join their queue as soon as they can.
void PushCalled(time_t now)
{
    for (auto& [bot, call] : calls)
    {
        Player* player = sRandomPlayerbotMgr.GetPlayerBot(GuidOf(bot));
        if (!player || !player->IsInWorld() || player->IsBeingTeleported())
            continue;
        if (!call.online)
        {
            call.online = now;
            call.nextTry = now + 5;  // its login settles first
        }
        PlayerbotAI* botAI = GET_PLAYERBOT_AI(player);
        if (now < call.nextTry || !botAI)
            continue;
        call.nextTry = now + 5;
        if (player->isDead())
        {
            sRandomPlayerbotMgr.Revive(player);
            continue;
        }
        if (!call.arena && IsIdle(player))
            botAI->DoSpecificAction(call.battleground ? "bg join" : "lfg join", Event(), true);
    }
}

// The bots above the usual number (BotPool.OnDemand.ExtraBots) leave once they are done.
void RetireExtras()
{
    if (!settings.extraBots || !calls.empty() || !pendingLogins.empty())
        return;
    for (uint32 n = 0; n < LOGINS_PER_SECOND; ++n)
    {
        if (sRandomPlayerbotMgr.CoaCurrentBotCount() <= OnlineWanted() + building.size())
            return;
        Player* leaver = PickLeaver();
        if (!leaver)
            return;
        sRandomPlayerbotMgr.CoaLogoutNow(leaver->GetGUID().GetCounter(), AWAY_SECONDS);
    }
}

void Build(time_t now, uint32 diff)
{
    for (auto itr = building.begin(); itr != building.end();)
    {
        uint32 const bot = itr->first;
        Player* player = sRandomPlayerbotMgr.GetPlayerBot(GuidOf(bot));
        Slot const* slot = Find(bot);
        bool const late = now - itr->second > BUILD_TIMEOUT;
        bool const done = player && player->IsInWorld() && !player->IsBeingTeleported() && slot && slot->built &&
                          now - itr->second >= 3 && !CoaTalentsMissing(player);
        if (!done && !late)
        {
            ++itr;
            continue;
        }
        if (!done)
            LOG_WARN("playerbots", "Bot pool: bot {} could not be built, tried again at its next login", bot);
        itr = building.erase(itr);
        sRandomPlayerbotMgr.CoaLogoutNow(bot, 0);
    }

    if (toBuild.empty())
    {
        if (!buildReported && building.empty())
        {
            buildReported = true;
            LOG_INFO("playerbots", "Bot pool: every bot is built. The last {}, in ms each: {}", builtSinceReport,
                     CoaBuildClock::Report(builtSinceReport));
            builtSinceReport = 0;
        }
        return;
    }
    if (now >= nextReport)
    {
        if (nextReport)
            LOG_INFO("playerbots", "Bot pool: {} bots still to build. The last {}, in ms each: {}", toBuild.size(),
                     builtSinceReport, CoaBuildClock::Report(builtSinceReport));
        builtSinceReport = 0;
        nextReport = now + 5 * MINUTE;
    }

    // The world and the queues come first.
    if (!settings.buildPerMinute || !calls.empty() || !pendingLogins.empty() ||
        sRandomPlayerbotMgr.CoaCurrentBotCount() < OnlineWanted() + building.size())
        return;
    buildCredit = std::min<uint32>(buildCredit + diff * settings.buildPerMinute, 2 * MINUTE * IN_MILLISECONDS);
    while (buildCredit >= MINUTE * IN_MILLISECONDS && !toBuild.empty() && building.size() < 5)
    {
        uint32 const bot = toBuild.back();
        toBuild.pop_back();
        if (Slot const* slot = Find(bot); !slot || slot->built || sRandomPlayerbotMgr.CoaIsCurrentBot(bot) ||
            ObjectAccessor::FindConnectedPlayer(GuidOf(bot)))
            continue;
        building[bot] = now;
        if (!sRandomPlayerbotMgr.CoaLoginNow(bot))
            building.erase(bot);
        buildCredit -= MINUTE * IN_MILLISECONDS;
    }
}

// The places follow the bots a player levelled up, and the others earn nothing.
void SyncOnline()
{
    for (auto const& [guid, bot] : CoaWorld::RandomBots())
    {
        if (!bot || !bot->IsInWorld())
            continue;
        Slot* slot = Find(guid.GetCounter());
        if (!slot || !slot->built)
            continue;
        if (settings.keepLevels && !sPlayerbotAIConfig.randomBotFixedLevel)
        {
            if (InPlayersParty(bot))
                bot->RemovePlayerFlag(PLAYER_FLAGS_NO_XP_GAIN);
            else
                bot->SetPlayerFlag(PLAYER_FLAGS_NO_XP_GAIN);
        }
        if (slot->level != bot->GetLevel())
        {
            slot->level = bot->GetLevel();
            SaveSlot(guid.GetCounter(), *slot);
        }
    }
}
}  // namespace

namespace CoaBotPool
{
void LoadConfig()
{
    Settings loaded;
    loaded.size = sConfigMgr->GetOption<uint32>("AiPlayerbot.BotPool.Size", 0);
    loaded.maxLevelPct = std::min<uint32>(100, sConfigMgr->GetOption<uint32>("AiPlayerbot.BotPool.MaxLevelPercent", 0));
    loaded.tankPct = std::min<uint32>(50, sConfigMgr->GetOption<uint32>("AiPlayerbot.BotPool.TankPercent", 20));
    loaded.healPct = std::min<uint32>(50, sConfigMgr->GetOption<uint32>("AiPlayerbot.BotPool.HealerPercent", 20));
    loaded.keepLevels = sConfigMgr->GetOption<bool>("AiPlayerbot.BotPool.KeepLevels", true);
    loaded.buildPerMinute = std::min<uint32>(120, sConfigMgr->GetOption<uint32>("AiPlayerbot.BotPool.BuildPerMinute", 30));
    loaded.onDemand = sConfigMgr->GetOption<bool>("AiPlayerbot.BotPool.OnDemand", true);
    loaded.extraBots = sConfigMgr->GetOption<uint32>("AiPlayerbot.BotPool.OnDemand.ExtraBots", 0);
    loaded.fillBattlegrounds = sConfigMgr->GetOption<bool>("AiPlayerbot.BotPool.OnDemand.FillBattlegrounds", true);
    if (loaded.size && (sPlayerbotAIConfig.coaSelfFound || sPlayerbotAIConfig.coaFreshStartEnable))
    {
        LOG_ERROR("server.loading", "AiPlayerbot.BotPool.Size is ignored: the bots of a self-found or fresh start "
                  "realm earn their levels.");
        loaded.size = 0;
    }
    settings = loaded;
    CoaArenaTeams::LoadConfig();
}

bool Enabled() { return settings.size > 0; }
uint32 Size() { return settings.size; }
void RequestLoad() { loadWanted = true; }

uint8 LevelOf(uint32 bot)
{
    Slot const* slot = Find(bot);
    return slot ? slot->level : 0;
}

int32 RoleOf(uint32 bot)
{
    Slot const* slot = Find(bot);
    return slot ? int32(slot->role) : -1;
}

bool IsBuilt(uint32 bot)
{
    Slot const* slot = Find(bot);
    return slot && slot->built;
}

bool KeepsLevel(Player* bot)
{
    return settings.keepLevels && bot && Find(bot->GetGUID().GetCounter()) && !InPlayersParty(bot);
}

bool BuildsInPlace(uint32 bot) { return building.contains(bot); }
uint32 Allowance()
{
    return Enabled() ? uint32(building.size()) + (settings.onDemand ? settings.extraBots : 0) : 0;
}

GearLimit GearLimitOf(uint32 bot) { return Find(bot) ? PoolLimit() : RandomLimit(); }

bool IsCalled(uint32 bot) { return calls.contains(bot); }

bool CanCall(uint32 bot)
{
    Slot const* slot = Find(bot);
    if (!slot || !slot->built || calls.contains(bot) || pendingCalls.contains(bot) || resting.contains(bot))
        return false;
    if (Player* player = sRandomPlayerbotMgr.GetPlayerBot(GuidOf(bot)))
        return sRandomPlayerbotMgr.IsRandomBot(player) && IsIdle(player);
    return IsAsleep(bot);
}

void CallToArena(uint32 bot, time_t now)
{
    Call call;
    call.arena = true;
    call.since = now;
    if (sRandomPlayerbotMgr.GetPlayerBot(GuidOf(bot)))
    {
        call.online = now;
        calls[bot] = call;
        return;
    }
    pendingLogins.push_back(bot);
    pendingCalls[bot] = call;
}

bool IsArenaCalled(uint32 bot)
{
    auto const itr = calls.find(bot);
    return itr != calls.end() && itr->second.arena;
}

Player* ArrivedForArena(uint32 bot, time_t now)
{
    auto const itr = calls.find(bot);
    if (itr == calls.end() || !itr->second.arena || !itr->second.online || now - itr->second.online < 3)
        return nullptr;
    Player* player = sRandomPlayerbotMgr.GetPlayerBot(GuidOf(bot));
    return player && IsIdle(player) ? player : nullptr;
}

void EndArenaCall(uint32 bot, bool rest)
{
    if (IsArenaCalled(bot))
        calls.erase(bot);
    if (pendingCalls.erase(bot))
        std::erase(pendingLogins, bot);
    if (rest)
        resting[bot] = time(nullptr) + REST_SECONDS;
}

void OnBotLogin(Player* bot)
{
    uint32 const id = bot->GetGUID().GetCounter();
    Slot* slot = Find(id);
    if (!slot || !sRandomPlayerbotMgr.IsRandomBot(bot) || bot->InBattleground() || InPlayersParty(bot))
        return;
    if (slot->built)
    {
        sRandomPlayerbotMgr.CoaPrepareArenaGear(bot);
        return;
    }
    sRandomPlayerbotMgr.CoaBuildPoolBot(bot);
    if (bot->GetLevel() != slot->level)
    {
        LOG_ERROR("playerbots", "Bot pool: {} is level {} after its build, not {}", bot->GetName(), bot->GetLevel(),
                  slot->level);
        slot->level = bot->GetLevel();
    }
    slot->built = true;
    SaveSlot(id, *slot);
    sRandomPlayerbotMgr.CoaPrepareArenaGear(bot);
    if (building.contains(id))
        ++builtSinceReport;
}

void Update(uint32 diff)
{
    if (!Enabled())
    {
        if (!slots.empty())  // switched off by a reload
        {
            CoaArenaTeams::Clear();
            slots.clear();
            toBuild.clear();
            calls.clear();
            pendingLogins.clear();
        }
        return;
    }
    if (!sPlayerbotAIConfig.enabled || !sPlayerbotAIConfig.randomBotAutologin)
        return;
    if (loadWanted)
        Load();

    msTimer += diff;
    if (msTimer < IN_MILLISECONDS)
        return;
    uint32 const elapsed = msTimer;
    msTimer = 0;
    time_t const now = time(nullptr);

    if (settings.onDemand)
    {
        if (now >= nextPass)
        {
            nextPass = now + PASS_SECONDS;
            Pass(now);
            RetireExtras();
        }
        LoginCalled(now);
        PushCalled(now);
    }
    Build(now, elapsed);
    if (now >= nextSync)
    {
        nextSync = now + 10;
        SyncOnline();
    }
}

std::vector<std::string> Status()
{
    if (!Enabled())
        return { "The bot pool is off (AiPlayerbot.BotPool.Size = 0)." };
    uint32 built = 0;
    std::map<uint32, std::array<std::array<uint32, Rules::ROLES>, 2>> brackets;
    for (auto const& [bot, slot] : slots)
    {
        built += slot.built;
        ++brackets[Rules::BracketOf(slot.level)][slot.team][slot.role];
    }
    std::vector<std::string> lines;
    lines.push_back(Acore::StringFormat("Bot pool: {} bots, {} built, {} random bots online ({} wanted), {} called for "
                                        "queues, {} logins waiting.", slots.size(), built,
                                        sRandomPlayerbotMgr.CoaCurrentBotCount(), OnlineWanted(), calls.size(),
                                        pendingLogins.size()));
    for (auto const& [bracket, teams] : brackets)
        lines.push_back(Acore::StringFormat("Levels {}-{}: Alliance {} tanks, {} healers, {} damage; Horde {} tanks, "
                                            "{} healers, {} damage", std::max<uint32>(1, bracket * 10), bracket * 10 + 9,
                                            teams[0][1], teams[0][2], teams[0][0], teams[1][1], teams[1][2], teams[1][0]));
    for (std::string const& line : CoaArenaTeams::Status())
        lines.push_back(line);
    return lines;
}
}  // namespace CoaBotPool
