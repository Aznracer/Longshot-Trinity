// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v2.0.0) A hash map's old entries let go a part at a time.
//
// The page copies of the captures (vk_memory.cpp shadow) were looked at all together every 256 captures, some four seconds, and each one no capture had taken since was freed there and then:
// up to twenty thousand buffers of 4 KB at once, on the render thread, in the middle of a frame. In a player's run of December 29, 2026 sixteen frames stood still for it, 50 to 100 ms each,
// after a warp, or as an area was left. Here a call looks at the next buckets alone and lets go a few entries, and the round begins again at the end.
#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>

namespace mkwvk {
struct SweepPart {
    size_t at = 0;   // the bucket the next call begins with
    /// Looks at up to `buckets` buckets of map and lets go at most `most` entries that are old; answers how many. let_go(key) erases one: it must leave the buckets' number as it is, as
    /// std::unordered_map::erase does. A map that grew in between has its entries in other buckets: some are looked at twice in that round, or in the next
    template <class Map, class Old, class LetGo>
    int run(const Map& map, size_t buckets, int most, Old&& old, LetGo&& let_go) {
        const size_t all = map.bucket_count();
        int gone = 0;
        for (size_t n = 0; n < buckets && n < all && gone < most; n++) {
            if (at >= all) at = 0;
            bool rest = false;   // (more of this bucket's than this call may let go: it is the next call's first)
            for (auto it = map.begin(at); it != map.end(at);) {
                if (!old(it->second)) { ++it; continue; }
                if (gone >= most) { rest = true; break; }
                const auto key = it->first;
                ++it;   // (before the erase, which leaves the other entries of the bucket where they are)
                let_go(key);
                gone++;
            }
            if (rest) break;
            at++;
        }
        return gone;
    }
};
} // namespace mkwvk
