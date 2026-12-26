// When the GPU's occlusion counts are believed (vk_replay.cpp occ_collect; Longshot Trinity v1.3.0). The game leaves out of the next frames what a
// count of 0 says is hidden, so a wrong 0 takes something off the screen that the player sees. Three looks at them, each erring on "visible":
//  - the chip's (Chip): a chip keeps a count in each of its depth units, and the driver adds up as many as it was told the chip has. The PS5's driver
//    says 16, the base console's; nobody has measured the Pro's. With more than that, the counts of the rest are not in the sum, and lie in the memory
//    of the next query. So a square of a known size is drawn once, and no count is asked for until its own came out right;
//  - the menus' (Hold): with no world drawn (a pause menu, the map, a load) or the item wheel up, and for 1.5 s after, no 0 is believed: the first
//    counts after a menu saw the menu's frames, and the world went and was loaded again for 2 to 3 s (found by Longshot Oberon, rimidalv333, GPL-3.0:
//    its OCM1, github.com/rimidalv333/longshot-oberon, whose signs of a menu that need the game's own state are not taken);
//  - a whole look's (nearly_all): in play about half of what the game asks about is hidden. Nearly all of it at once is a depth buffer the
//    boxes do not belong to (a cut, a first frame), or a wall before the camera, where believing it would save little more.
// No GPU, no game: tests/test_occ_trust.py
#pragma once

#include <cstdint>

namespace mkwvk::occ_trust {

enum class Chip : int { kUnknown, kRight, kWrong };
constexpr uint32_t kSide = 1024;   // (the square's side: every depth unit has its share of it, their tiles are at most 64 wide)
constexpr uint64_t kSquare = (uint64_t)kSide * kSide;
/// What the square's count says, once the GPU is done with it
inline Chip judge(bool counted, uint64_t count) { return counted && count == kSquare ? Chip::kRight : Chip::kWrong; }
/// About how many depth units a chip has whose count came out too small, the driver adding up `told` of them (0: it does not say)
inline int units(uint64_t count, int told) { return count && count < kSquare ? (int)(((uint64_t)told * kSquare + count / 2) / count) : 0; }

struct Hold {
    int64_t until = 0;
    /// Now, at each look (also at one that finds no counts: a menu's time would run out inside it): whether a 0 is to be left. presents: the frames so
    /// far; world, wheel: the last of them that drew the world, and the item wheel's background (0: none yet)
    bool now(int64_t now_ns, int64_t presents, int64_t world, int64_t wheel, int64_t hold_ns) {
        const bool menu = !world || presents - world > 2 || (wheel && presents - wheel <= 30);
        if (menu) until = now_ns + hold_ns;
        return menu || now_ns < until;
    }
};
/// Of the n counts of one look, this many 0: too many to believe
inline bool nearly_all(uint64_t zero, uint64_t n) { return n >= 32 && zero * 100 >= n * 97; }

} // namespace mkwvk::occ_trust
