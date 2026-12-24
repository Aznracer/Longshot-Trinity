// gpu/vk/room_ahead.h: the memory looked at before an image is made, and the pictures held back (tests/test_room_ahead.py)
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include "room_ahead.h"
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); std::exit(1); } } while (0)
using namespace room_ahead;
int main() {
    const Lines l;
    // far from the floor nothing is looked at; the game's 298 MiB shadow map with 400 free is
    CHECK(!near_floor(2048 * MiB, 298 * MiB, l) && near_floor(400 * MiB, 298 * MiB, l) && !near_floor(400 * MiB, 8 * MiB, l));
    // and that map as a render target would leave 102: under the hard line, the title closed at once. Left out
    CHECK(!may_make(400 * MiB, 298 * MiB, true, l) && may_make(460 * MiB, 298 * MiB, true, l));
    // a texture stops over the floor, a target may go under it, where the title still has its 1.5 s
    CHECK(!may_make(212 * MiB, 8 * MiB, false, l) && may_make(216 * MiB, 8 * MiB, false, l));
    CHECK(may_make(212 * MiB, 8 * MiB, true, l) && may_make(168 * MiB, 8 * MiB, true, l) && !may_make(167 * MiB, 8 * MiB, true, l));
    // whatever is made, the title is never brought to the hard line by it
    for (uint64_t free = 0; free < 1024; free++)
        for (uint64_t bytes : {1, 8, 32, 298})
            for (bool target : {false, true})
                if (may_make(free * MiB, bytes * MiB, target, l)) CHECK(free * MiB - bytes * MiB >= l.hard + 32 * MiB);
    // between two counts what was made comes off; a new count starts again; never under nothing
    Estimate e;
    CHECK(e.now(500 * MiB) == 500 * MiB);
    e.made += 100 * MiB;
    CHECK(e.now(500 * MiB) == 400 * MiB && e.now(390 * MiB) == 390 * MiB && e.made == 0);
    e.made += 400 * MiB;
    CHECK(e.now(390 * MiB) == 0);
    // at most 8 pictures held in a row, then all shown until a whole one
    HoldBroken h;
    int held = 0;
    for (int i = 0; i < 20; i++) held += h.hold(true, 8);
    CHECK(held == 8 && h.broken == 20 && !h.hold(false, 8) && h.hold(true, 8) && !HoldBroken{}.hold(true, 0));
    std::puts("room_ahead: ok");
}
