// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v0.8.100) What would go wrong if a frame's recording began before the game's signal. The render thread has the frame's commands in hand and waits,
// 3 to 5 ms in busy scenes, for the main thread to write the frame's last data and say so. Nothing is recorded early here: the same span is looked at right after
// the signal, and what the recording reads of the game's memory there is counted. A read of a page that came with the signal (its capture's) is one that an
// early recording would have made of older bytes. Of those:
//  - a copy made for the GPU could be made again once the signal is there, before the GPU gets it;
//  - a word the recording itself goes by (a texture's handle, a pointer) could not, unless it is what it was. That is told by the last read of the same place.
// Not counted: the pointer table of task and mesh programs (vk_bank.cpp pointer_table)
//
// No Vulkan: tests/test_early_reads.py
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>

namespace mkwvk::early_reads {

enum Kind { kCopy, kWord, kOther, kKinds };
inline const char* const kKindName[kKinds] = {"copies for the GPU", "handles and other words", "other reads"};

/// The bytes last read of each place, as a hash
class LastReads {
public:
    enum Was { kNew, kSame, kChanged };
    LastReads() : at_(new Entry[kSize]{}) {}
    Was look(uint64_t place, const void* bytes, uint64_t n) {
        uint64_t h = 0xcbf29ce484222325ull ^ n;
        const uint8_t* p = (const uint8_t*)bytes;
        for (uint64_t i = 0; i < n; i += 8) {
            uint64_t w = 0;
            std::memcpy(&w, p + i, (size_t)(n - i < 8 ? n - i : 8));
            h = (h ^ w) * 0x9E3779B97F4A7C15ull, h ^= h >> 32;
        }
        const uint64_t key = place * 31 + n + 1;   // (never 0)
        Entry& e = at_[(key * 0x9E3779B97F4A7C15ull) >> 50];
        const Was was = e.key != key ? kNew : e.hash == h ? kSame : kChanged;
        e = {key, h};
        return was;
    }

private:
    static constexpr size_t kSize = 1u << 14;
    struct Entry { uint64_t key = 0, hash = 0; };
    std::unique_ptr<Entry[]> at_;
};

struct Tally {
    struct Of { int64_t reads = 0, bytes = 0, late = 0, late_bytes = 0, same = 0, changed = 0, fresh = 0; } of[kKinds]{};
    int64_t frames = 0, frames_changed = 0, works = 0, lead_ns = 0;
    int64_t changed_now = 0;   // (this frame's)

    void frame_begin(int64_t lead) { frame_end(), frames++, lead_ns += lead; }
    void frame_end() { frames_changed += changed_now != 0, changed_now = 0; }
    /// late: of a page that came with the signal; was: what the last read of the place says (for one that is late and no copy)
    void read(Kind k, uint64_t n, bool late, LastReads::Was was) {
        Of& o = of[k];
        o.reads++, o.bytes += (int64_t)n;
        if (!late) return;
        o.late++, o.late_bytes += (int64_t)n;
        if (k == kCopy) return;
        (was == LastReads::kSame ? o.same : was == LastReads::kChanged ? o.changed : o.fresh)++;
        changed_now += was == LastReads::kChanged;
    }
    /// The line, and all of it from zero
    int line(char* out, size_t size, double presents) {
        frame_end();
        int n = snprintf(out, size, "%.2f ms a frame with its commands in hand before the signal (%lld frames), %.0f draws and dispatches recorded in as long after it", (double)lead_ns / 1e6 / presents,
                         (long long)frames, (double)works / presents);
        for (int k = 0; k < kKinds; k++) {
            const Of& o = of[k];
            if (n < 0 || (size_t)n >= size) break;
            n += snprintf(out + n, size - (size_t)n, "; %s: %.1f (%.1f KB), %.1f (%.1f KB) of pages that came with the signal", kKindName[k], (double)o.reads / presents,
                          (double)o.bytes / 1024 / presents, (double)o.late / presents, (double)o.late_bytes / 1024 / presents);
            if (k == kCopy || n < 0 || (size_t)n >= size) continue;
            n += snprintf(out + n, size - (size_t)n, ": %.2f as the time before, %.2f changed, %.2f read the first time", (double)o.same / presents, (double)o.changed / presents,
                          (double)o.fresh / presents);
        }
        if (n >= 0 && (size_t)n < size) n += snprintf(out + n, size - (size_t)n, "; frames with a changed one: %lld", (long long)frames_changed);
        *this = {};
        return n;
    }
};

}  // namespace mkwvk::early_reads
