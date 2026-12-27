// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v1.4.3, PS5) The large images the GPU drew for a map that was left. What the GPU drew and the game has not finalized stays for 600 presents
// unused (keep_rendered.h): its image is its only copy, and a menu or a cutscene must not lose it. One of them is large: the far shadows' 12288 x 12288 depth,
// 288 MB. Every map but Hyrule Field draws it anew as it loads, within a dozen presents of its first; Hyrule Field never touches it. So after each warp there
// 288 MB of the map before lay unused for ten seconds, just while the new map's textures came in, and those were made at 128 texels across (v1.3.3's run: most
// of its 600 small textures were made in its two warps there).
// The free memory's fall does not tell a map from a cutscene or a respawn on the same one; the game's own name of the map does (game/oot_tools.c). So: once the
// name is another, such an image last used well before that goes, at once in Hyrule Field, elsewhere when the map had the time to draw it.
// Free of Vulkan: tests/test_ps5_map_left.py
#pragma once
#include <cstdint>
#include <cstring>

namespace mkwvk::map_left {
constexpr uint64_t kLarge = 256ull << 20;   // (one of these or more: smaller ones wait as before)
constexpr uint64_t kBefore = 40;            // (presents: the name is read twice a second, and the new map may have drawn that long already)
constexpr uint64_t kSettle = 24;            // (presents: the maps that use it drew it 5 or 6 after their textures began to come in, up to 12 after their name)

/// The two names' maps are not the same ("HyruleField_Adult (adult)": up to the space)
inline bool other(const char* a, const char* b) {
    const size_t n = std::strcspn(a, " "), m = std::strcspn(b, " ");
    return n != m || std::memcmp(a, b, n) != 0;
}
/// How many presents after the new name
inline uint64_t wait(const char* map) { return std::strncmp(map, "HyruleField", 11) ? kSettle : 0; }
/// Whether an image the GPU drew is the map before's
inline bool behind(uint64_t bytes, uint64_t last_used, uint64_t told_at) { return bytes >= kLarge && last_used + kBefore < told_at; }
}  // namespace mkwvk::map_left
