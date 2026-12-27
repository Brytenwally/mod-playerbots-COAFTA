/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

// Spending Character Advancement points past the level builds, which end at level 60. No game type, tested in
// tests/coa_talent_build_rules.cpp.

#ifndef PLAYERBOTS_COATALENTBUILDRULES_H
#define PLAYERBOTS_COATALENTBUILDRULES_H

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <tuple>
#include <utility>
#include <vector>

namespace CoaTalentBuildRules
{
// A paid entry of the class tree or of the specialization's tree.
struct Node
{
    uint32_t id = 0;
    bool classTree = false;
    uint32_t cost = 1;                       // each rank
    uint32_t ranks = 1;
    uint32_t level = 0;
    uint32_t investment = 0;                 // points spent in its tree first
    std::array<uint32_t, 3> required = {};
    uint32_t builds = 0;                     // builds of the class that take it
};

using Ranks = std::map<uint32_t, uint32_t>;  // entry -> rank

// The points spent in the node's tree on entries that ask for fewer than `below` themselves (0: on all), as the core
// counts them.
inline uint32_t Spent(std::vector<Node> const& nodes, Ranks const& held, bool classTree, uint32_t below = 0)
{
    uint32_t spent = 0;
    for (Node const& node : nodes)
        if (node.classTree == classTree && (!below || node.investment < below))
            if (auto const itr = held.find(node.id); itr != held.end())
                spent += node.cost * itr->second;
    return spent;
}

// The order in which points no build has a use for are spent: what is begun first, then what most builds of the class
// take, then the deepest.
inline std::vector<Node> FillOrder(std::vector<Node> nodes, Ranks const& held)
{
    auto const key = [&held](Node const& node)
    { return std::make_tuple(!held.contains(node.id), ~node.builds, ~node.investment, node.id); };
    std::sort(nodes.begin(), nodes.end(), [&key](Node const& a, Node const& b) { return key(a) < key(b); });
    return nodes;
}

// Spends what is left of the points on `held`, by the rules of the talent window.
inline void Fill(std::vector<Node> const& nodes, Ranks& held, uint32_t level, uint32_t classBudget, uint32_t specBudget)
{
    std::vector<Node> const order = FillOrder(nodes, held);
    for (bool more = true; more;)
    {
        more = false;
        for (Node const& node : order)
        {
            auto const itr = held.find(node.id);
            uint32_t const rank = itr == held.end() ? 0 : itr->second;
            if (rank >= node.ranks || level < node.level || !node.cost ||
                Spent(nodes, held, node.classTree) + node.cost > (node.classTree ? classBudget : specBudget) ||
                (node.investment && Spent(nodes, held, node.classTree, node.investment) < node.investment) ||
                std::any_of(node.required.begin(), node.required.end(),
                            [&held](uint32_t id) { return id && !held.contains(id); }))
                continue;
            held[node.id] = rank + 1;
            more = true;
            break;  // the best one again: this rank may have opened it
        }
    }
}
}  // namespace CoaTalentBuildRules

#endif
