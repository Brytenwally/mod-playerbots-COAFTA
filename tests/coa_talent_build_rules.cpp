// Points past the level builds (src/CoaTalentBuildRules.h).
#include "CoaTalentBuildRules.h"

#undef NDEBUG
#include <cassert>

using namespace CoaTalentBuildRules;

int main()
{
    std::vector<Node> const nodes = {
        { 1, false, 1, 3, 10, 0, {}, 3 },      // begun: goes first
        { 2, false, 1, 1, 10, 4, {}, 0 },      // needs 4 points in the tree
        { 3, false, 1, 1, 10, 0, { 2 }, 5 },   // needs entry 2
        { 4, false, 1, 1, 70, 0, {}, 9 },      // level 70
        { 5, false, 1, 1, 10, 0, { 99 }, 9 },  // needs something nobody has
        { 6, false, 2, 1, 10, 0, {}, 1 },
        { 7, true, 1, 2, 10, 0, {}, 1 },
    };
    Ranks held = { { 1, 1 } };
    Fill(nodes, held, 65, 1, 7);
    assert((held == Ranks{ { 1, 3 }, { 2, 1 }, { 3, 1 }, { 6, 1 }, { 7, 1 } }));
    assert(Spent(nodes, held, false) == 7 && Spent(nodes, held, true) == 1);
    // Entry 2 does not count for its own minimum.
    assert(Spent(nodes, held, false, 4) == 6);

    // At 70 entry 4 is open; nothing goes over the points, and nothing is left to do a second time.
    held = { { 1, 1 } };
    Fill(nodes, held, 70, 9, 2);
    assert((held == Ranks{ { 1, 2 }, { 7, 2 } }));
    Ranks again = held;
    Fill(nodes, again, 70, 9, 2);
    assert(again == held);
    Fill(nodes, held, 70, 0, 0);
    assert(again == held);
    Fill(nodes, held, 70, 2, 99);
    assert(held.contains(4) && !held.contains(5));
    return 0;
}
