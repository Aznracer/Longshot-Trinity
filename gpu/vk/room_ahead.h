// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE), and the authors named below
// room_ahead.h: the title's free memory looked at before an image is made (PS5; vk_texture.cpp create_image_room).
//
// (Longshot Trinity, after Grapnel Shot Next by hypnotiqphil, GPL-3.0, github.com/hypnotiqphil/PS5_GrapnelShotNext f31ab0b9, ca391998,
// f1bde034 and 77b3b8b8) The title closes itself when its free direct memory is under a floor (host/ps5/win32_ps5.c: 192 MiB, once
// 1.5 s of letting textures go did not bring it back; at once under the hard line, 128). Everything that lets memory go looks at a
// present, and a scene's first frame makes its images by the hundred before the next one: the game's 298 MiB shadow map asked for
// with 400 MiB free ended the title in one step. So before an image is made whose bytes would leave the title near its floor, what
// is only waiting to be used again goes on the spot; and one that would still end the title is not asked of the driver: it is left
// out, and asked for again at its next use. Nothing a picture uses is let go here: Trinity's own passes do that, by their rules, and
// one is asked for (rx_vk_memory_short).
#pragma once
#include <cstdint>

namespace room_ahead {
constexpr uint64_t MiB = 1ull << 20;

struct Lines {
    uint64_t floor = 192 * MiB, hard = 128 * MiB;   // (the title's: HOS_PS5_MEM_FLOOR_MB, HOS_PS5_FLOOR_HARD_MB)
};

/// The free memory between two counts of it (hos_ps5_direct_room counts at most every 50 ms): the last count less what was made
/// since. What was let go since is not known, so it never says more than there is by much
struct Estimate {
    uint64_t counted = UINT64_MAX, made = 0;
    uint64_t now(uint64_t count) {
        if (count != counted) counted = count, made = 0;
        return count > made ? count - made : 0;
    }
};

/// Near enough to the floor, once `bytes` more are taken, to count the free memory again and to let go of what waits
inline bool near_floor(uint64_t free, uint64_t bytes, const Lines& l) { return free < l.floor + 128 * MiB + bytes; }

/// The image may be asked of the driver. A texture left out is one object missing until its next use, and stays 16 MiB over the
/// floor; a render target left out is a picture without its scene, so it may go under the floor, where the title still has its
/// 1.5 s to come back, but never within 32 MiB of the hard line
inline bool may_make(uint64_t free, uint64_t bytes, bool target, const Lines& l) {
    return free >= bytes + (target ? l.hard + 32 * MiB : l.floor + 16 * MiB);
}

/// A picture one of whose render targets was left out is not shown: the one before it stays, at most `most` in a row
/// (RX_VK_HOLD_BROKEN), then all are shown until a whole one has come, so that the game never seems to stand still
struct HoldBroken {
    uint32_t row = 0;
    uint64_t broken = 0, held = 0;
    bool hold(bool missing, uint32_t most) {
        if (!missing) return row = 0, false;
        broken++;
        if (row >= most) return false;
        return row++, held++, true;
    }
};
}   // namespace room_ahead
