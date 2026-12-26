// (PS5) Which of the textures made small while memory was short come back at their own size first, and how many a pass (vk_texture.cpp evict_textures' restore pass).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// They came back by their last use alone. What is on the screen is used every frame, so among those the order was none: after a warp to Lake Hylia the symbol Link
// stands on, 128 texels across, waited two seconds behind walls and stones that had lost next to nothing (v0.9.2's run). Now what is on the screen comes first,
// what lost the most detail before what lost little, and a pass ends at `most` texels: a restored texture is uploaded in the frame that draws it, never put off
// Pure, for tests/test_ps5_tex_restore.py.
#pragma once
#include <algorithm>
#include <cstdint>

namespace mkwvk::tex_restore {

struct One {
    uint64_t last_frame = 0;      // when it was last drawn
    uint32_t side = 0, cap = 1;   // its own longer side, and the one it was made under
    uint64_t texels = 0;          // of its own size, all layers
    bool live = false;            // recorded work may still read the small one
    bool first = false;           // it went off the screen a moment ago (v0.8.72)
};
constexpr uint64_t kOnScreen = 8;   // (presents)
constexpr uint32_t lost(const One& o) { return o.side / std::max(1u, o.cap); }
constexpr bool before(const One& a, const One& b, uint64_t now) {
    if (a.first != b.first) return a.first;
    const bool x = a.last_frame + kOnScreen >= now, y = b.last_frame + kOnScreen >= now;
    if (x != y) return x;
    if (x && lost(a) != lost(b)) return lost(a) > lost(b);
    return a.last_frame > b.last_frame;
}
struct Pass {
    int count, live_max;
    uint64_t most;
    int n = 0, live = 0;
    uint64_t texels = 0;
    /// Whether this one still comes in this pass (the first always, however large)
    constexpr bool takes(const One& o) {
        if (n >= count || (o.live && live >= live_max) || (n && texels + o.texels > most)) return false;
        n++, live += o.live, texels += o.texels;
        return true;
    }
    constexpr bool full() const { return n >= count || texels >= most; }
};

}  // namespace mkwvk::tex_restore
