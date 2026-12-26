/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

// From The Ashes core compatibility. Adapted from the AzerothCore DBUpdater
// (src/server/database/Updater/DBUpdater.cpp of the FTA core), GPL v2.

#include "ModuleDBUpdater.h"

#include "Config.h"
#include "DBUpdater.h"
#include "Duration.h"
#include "Log.h"
#include "QueryResult.h"
#include "StartProcess.h"
#include "StringFormat.h"
#include "UpdateFetcher.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <thread>
#include <vector>

namespace
{
    using Path = std::filesystem::path;

    QueryResult Retrieve(PlayerbotsDatabasePool& pool, std::string const& query) { return pool.Query(query); }

    void Apply(PlayerbotsDatabasePool& pool, std::string const& query) { pool.DirectExecute(query); }

    // Runs a file through the mysql CLI, as DBUpdater<T>::ApplyFile does. Throws UpdateException on failure.
    void ApplyFile(PlayerbotsDatabasePool& pool, Path const& path, bool withDatabase = true)
    {
        MySQLConnectionInfo const* conn = pool.GetConnectionInfo();

        std::string const configTempDir = sConfigMgr->GetOption<std::string>("TempDir", "");
        std::string tempDir = configTempDir.empty() ? std::filesystem::temp_directory_path().string() : configTempDir;
        tempDir = Acore::String::AddSuffixIfNotExists(tempDir, std::filesystem::path::preferred_separator);

        std::string const confFile = tempDir + "mysql_playerbots.conf";
        {
            std::ofstream outfile(confFile);
            outfile << "[client]\npassword = \"" << conn->password << '"' << std::endl;
        }

        std::vector<std::string> args;
        args.emplace_back("--defaults-extra-file=" + confFile);
        args.emplace_back("-h" + conn->host);
        args.emplace_back("-u" + conn->user);

#ifdef _WIN32
        if (conn->host == ".")
            args.emplace_back("--protocol=PIPE");
        else
            args.emplace_back("-P" + conn->port_or_socket);
#else
        if (!conn->port_or_socket.empty() && !std::isdigit(static_cast<unsigned char>(conn->port_or_socket[0])))
        {
            args.emplace_back("-P0");
            args.emplace_back("--protocol=SOCKET");
            args.emplace_back("-S" + conn->port_or_socket);
        }
        else
            args.emplace_back("-P" + conn->port_or_socket);
#endif

        args.emplace_back("--default-character-set=utf8");
        args.emplace_back("--max-allowed-packet=1GB");

        if (conn->ssl == "ssl")
            args.emplace_back("--ssl-mode=REQUIRED");

        if (withDatabase)
            args.emplace_back(conn->database);

        int const ret = Acore::StartProcess(DBUpdaterUtil::GetCorrectedMySQLExecutable(), args, "sql.updates",
                                            path.generic_string(), true);

        std::error_code ec;
        std::filesystem::remove(confFile, ec);

        if (ret != EXIT_SUCCESS)
        {
            LOG_FATAL("sql.updates", "Applying of file '{}' to database '{}' failed!", path.generic_string(),
                      conn->database);

            if (uint32 delay = sConfigMgr->GetOption<uint32>("Updates.ExceptionShutdownDelay", 10000))
                std::this_thread::sleep_for(Milliseconds(delay));

            throw UpdateException("update failed");
        }
    }
}

bool ModuleDBUpdater::Create(PlayerbotsDatabasePool& pool)
{
    std::string const& database = pool.GetConnectionInfo()->database;
    LOG_INFO("sql.updates", "Creating database \"{}\"...", database);

    Path const temp("create_playerbots_database.sql");
    {
        std::ofstream file(temp.generic_string());
        if (!file.is_open())
        {
            LOG_FATAL("sql.updates", "Failed to create temporary query file \"{}\"!", temp.generic_string());
            return false;
        }

        file << "CREATE DATABASE `" << database << "` DEFAULT CHARACTER SET UTF8MB4 COLLATE utf8mb4_general_ci;\n";
    }

    bool ok = true;
    try
    {
        ApplyFile(pool, temp, false);
    }
    catch (UpdateException&)
    {
        LOG_FATAL("sql.updates", "Failed to create database {}! Does the user (named in *.conf) have `CREATE` privileges?",
                  database);
        ok = false;
    }

    std::error_code ec;
    std::filesystem::remove(temp, ec);
    return ok;
}

bool ModuleDBUpdater::Populate(PlayerbotsDatabasePool& pool, DBUpdaterInfo const& info)
{
    {
        QueryResult const result = Retrieve(pool, "SHOW TABLES");
        if (result && result->GetRowCount() > 0)
            return true;
    }

    if (!DBUpdaterUtil::CheckExecutable())
        return false;

    LOG_INFO("sql.updates", "Database {} is empty, auto populating it...", info.Name);

    Path const dir(info.BaseDirectory);
    if (!std::filesystem::is_directory(dir))
    {
        LOG_ERROR("sql.updates", ">> Directory \"{}\" does not exist", dir.generic_string());
        return false;
    }

    std::vector<Path> sqlFiles;
    for (auto const& entry : std::filesystem::directory_iterator(dir))
        if (entry.path().extension() == ".sql")
            sqlFiles.push_back(entry.path());

    if (sqlFiles.empty())
    {
        LOG_ERROR("sql.updates", ">> Directory \"{}\" has no *.sql file", dir.generic_string());
        return false;
    }

    std::sort(sqlFiles.begin(), sqlFiles.end());

    for (Path const& file : sqlFiles)
    {
        LOG_INFO("sql.updates", ">> Applying '{}'...", file.filename().generic_string());
        try
        {
            ApplyFile(pool, file);
        }
        catch (UpdateException&)
        {
            return false;
        }
    }

    LOG_INFO("sql.updates", ">> Done!");
    return true;
}

bool ModuleDBUpdater::Update(PlayerbotsDatabasePool& pool, DBUpdaterInfo const& info)
{
    if (!DBUpdaterUtil::CheckExecutable())
        return false;

    LOG_INFO("sql.updates", "Updating {} database...", info.Name);

    Path const sourceDirectory(info.SourceDirectory);
    if (!std::filesystem::is_directory(sourceDirectory))
    {
        // A repack has no module sources: its SQL is applied by apply-playerbots-sql.bat.
        LOG_WARN("sql.updates", "The {} source directory {} does not exist, its updates are skipped.",
                 info.Name, sourceDirectory.generic_string());
        return true;
    }

    for (char const* table : { "updates", "updates_include" })
    {
        if (Retrieve(pool, Acore::StringFormat("SHOW TABLES LIKE '{}'", table)))
            continue;

        LOG_WARN("sql.updates", "> Table '{}' does not exist, adding it from the base files", table);
        try
        {
            ApplyFile(pool, Path(info.BaseDirectory + table + ".sql"));
        }
        catch (UpdateException&)
        {
            return false;
        }
    }

    UpdateFetcher updateFetcher(
        sourceDirectory, [&](std::string const& query) { Apply(pool, query); },
        [&](Path const& file) { ApplyFile(pool, file); },
        [&](std::string const& query) -> QueryResult { return Retrieve(pool, query); }, info.DBModuleName,
        static_cast<std::vector<std::string> const*>(nullptr));

    UpdateResult result;
    try
    {
        result = updateFetcher.Update(sConfigMgr->GetOption<bool>("Updates.Redundancy", true),
                                      sConfigMgr->GetOption<bool>("Updates.AllowRehash", true),
                                      sConfigMgr->GetOption<bool>("Updates.ArchivedRedundancy", false),
                                      sConfigMgr->GetOption<int32>("Updates.CleanDeadRefMaxCount", 3));
    }
    catch (UpdateException&)
    {
        return false;
    }

    if (!result.updated)
        LOG_INFO("sql.updates", ">> {} database is up-to-date! Containing {} new and {} archived updates.", info.Name,
                 result.recent, result.archived);
    else
        LOG_INFO("sql.updates", ">> Applied {} {}.", result.updated, result.updated == 1 ? "query" : "queries");

    return true;
}
