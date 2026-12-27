/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

// Where the time of building the pool's bots goes: the average of each step, for the log line of the progress. No game
// type, tested in tests/coa_build_clock.cpp.

#ifndef PLAYERBOTS_COABUILDCLOCK_H
#define PLAYERBOTS_COABUILDCLOCK_H

#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

class CoaBuildClock
{
public:
    // Counts nothing when not `counting`: the same code also rebuilds bots outside the pool.
    explicit CoaBuildClock(bool counting) : _counting(counting), _last(std::chrono::steady_clock::now()) {}

    // The time since the last step (or the start) went to `name`.
    void Step(char const* name)
    {
        if (!_counting)
            return;
        auto const now = std::chrono::steady_clock::now();
        Add(name, uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(now - _last).count()));
        _last = now;
    }

    static void Add(std::string const& name, uint64_t microseconds)
    {
        std::lock_guard<std::mutex> guard(Lock());
        for (auto& [known, total] : Steps())
            if (known == name)
            {
                total += microseconds;
                return;
            }
        Steps().emplace_back(name, microseconds);
    }

    // "reset 12.0, spells 8.1": milliseconds a bot, in the order of the steps, and starts anew.
    static std::string Report(uint32_t bots)
    {
        std::lock_guard<std::mutex> guard(Lock());
        std::string report;
        for (auto const& [name, total] : Steps())
        {
            uint64_t const tenths = bots ? total / bots / 100 : 0;
            if (tenths)
                report += (report.empty() ? "" : ", ") + name + " " + std::to_string(tenths / 10) + "." +
                          std::to_string(tenths % 10);
        }
        Steps().clear();
        return report;
    }

private:
    static std::mutex& Lock()
    {
        static std::mutex lock;
        return lock;
    }
    static std::vector<std::pair<std::string, uint64_t>>& Steps()
    {
        static std::vector<std::pair<std::string, uint64_t>> steps;
        return steps;
    }

    bool _counting;
    std::chrono::steady_clock::time_point _last;
};

#endif
