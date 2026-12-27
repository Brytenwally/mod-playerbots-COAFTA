// Step times of the pool's builds (src/Bot/CoaBuildClock.h).
#include "CoaBuildClock.h"

#undef NDEBUG
#include <cassert>

int main()
{
    CoaBuildClock::Add("reset", 24000);
    CoaBuildClock::Add("gear", 1);  // too short to show
    CoaBuildClock::Add("spells", 3100);
    CoaBuildClock::Add("spells", 3100);
    assert(CoaBuildClock::Report(2) == "reset 12.0, spells 3.1");
    assert(CoaBuildClock::Report(2).empty());
    CoaBuildClock::Add("reset", 5000);
    assert(CoaBuildClock::Report(0).empty());

    CoaBuildClock off(false);
    off.Step("reset");
    assert(CoaBuildClock::Report(1).empty());
    return 0;
}
