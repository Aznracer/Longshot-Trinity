// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v1.5.0) The textures every place of the game draws, kept over a warp.
//
// On a loading screen the place left behind goes, as its textures are not drawn there and the next place needs the room (vk_texture.cpp RX_VK_LOAD_RELEASE_MB). With it went what the
// next place draws in its first frame as well: the ground's two arrays of 90 pictures (321 MB of images), the grass's and the leaves' four of nearly 400 (8 ms each to upload), and Link's.
// All of them stay where they are in the game's memory, and every arrival of v1.0.5's run made them again in one frame: 142 to 303 MB, 51 to 67 ms, the largest part of the longest frames
// there are (129 to 176 ms). So one with that many pictures stays, and so does one that was let go for a load and asked for in the place after it: it is a texture of more than one place.
// One not drawn in the whole place behind is not, and goes with the rest. At most kMost bytes a load, kMostKnown of them the learnt ones'.
//
// No Vulkan: tests/test_common_textures.py. The caller holds one lock around all of it
#pragma once
#include <cstdint>
#include <unordered_map>
#include <unordered_set>

namespace mkwvk::common_textures {

constexpr uint64_t kMost = 512ull << 20, kMostKnown = 128ull << 20;
constexpr uint32_t kPictures = 64;   // (so many in one texture: the ground's, the grass's, the leaves')

class Common {
public:
    /// A load begins at present `frame`: what is not kept from here on goes
    void load(uint64_t frame) {
        behind_ = began_, began_ = frame, loads_++;
        kept_.clear(), bytes_ = known_bytes_ = 0;
        for (auto it = gone_.begin(); it != gone_.end();) it = it->second + 1 < loads_ ? gone_.erase(it) : std::next(it);
    }
    /// Whether one that would go for that load stays: its bytes, the pictures in it, and the present that drew it last
    bool keep(uint64_t key, uint64_t bytes, uint32_t pictures, uint64_t drawn, uint64_t most = kMost) {
        const auto it = known_.find(key);
        if (it == known_.end() && pictures < kPictures) return false;
        if (drawn < behind_) {   // (not in the place behind: no texture of every place)
            if (it != known_.end()) known_.erase(it);
            return false;
        }
        if (kept_.count(key)) return true;
        const bool learnt = pictures < kPictures;
        if (bytes_ + bytes > most || (learnt && known_bytes_ + bytes > kMostKnown)) return false;
        return kept_.insert(key), bytes_ += bytes, known_bytes_ += learnt ? bytes : 0, true;
    }
    /// One went for that load
    void gone(uint64_t key) { gone_[key] = loads_; }
    /// One is made: known from now on if the last load had let it go
    bool made(uint64_t key) {
        const auto it = gone_.find(key);
        if (it == gone_.end()) return false;
        const bool since = it->second == loads_;
        gone_.erase(it);
        return since && known_.insert(key).second;
    }
    /// The game moved one in its memory
    void moved(uint64_t from, uint64_t to) {
        if (known_.erase(from)) known_.insert(to);
        if (const auto it = gone_.find(from); it != gone_.end()) {
            const uint64_t n = it->second;
            gone_.erase(it), gone_[to] = n;
        }
    }
    uint64_t kept_bytes() const { return bytes_; }
    size_t kept() const { return kept_.size(); }
    size_t known() const { return known_.size(); }

private:
    uint64_t began_ = 0, behind_ = 0, loads_ = 0, bytes_ = 0, known_bytes_ = 0;
    std::unordered_set<uint64_t> known_, kept_;
    std::unordered_map<uint64_t, uint64_t> gone_;   // (-> the load it went for)
};

}  // namespace mkwvk::common_textures
