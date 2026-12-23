/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef _PLAYERBOTS_MODULE_DB_UPDATER_H
#define _PLAYERBOTS_MODULE_DB_UPDATER_H

// From The Ashes core compatibility.
//
// Upstream mod-playerbots creates, populates and updates its database through the core's
// ModuleDBUpdater (AzerothCore modular database support). The FTA core predates it, so this is the
// same logic for the playerbots pool, built on the core's UpdateFetcher and mysql CLI handling.

#include "PlayerbotsDatabase.h"
#include <string>

struct DBUpdaterInfo
{
    std::string Name;            // shown in the log
    std::string SourceDirectory; // root that "$/" in updates_include refers to
    std::string BaseDirectory;   // folder of the base *.sql files, with a trailing separator
    std::string DBModuleName;    // updates folder name filter, e.g. "db_playerbot"
};

class ModuleDBUpdater
{
public:
    // CREATE DATABASE through the mysql CLI, for a pool whose database does not exist yet.
    static bool Create(PlayerbotsDatabasePool& pool);

    // Applies every base *.sql file when the database has no table yet.
    static bool Populate(PlayerbotsDatabasePool& pool, DBUpdaterInfo const& info);

    // Applies the pending files listed through the database's updates_include table.
    static bool Update(PlayerbotsDatabasePool& pool, DBUpdaterInfo const& info);
};

#endif
