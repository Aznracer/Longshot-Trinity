// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v1.4.6) RX_VK_DISPATCH_RUNS: dispatches in a row that the game does not order. The rule alone, no Vulkan calls: tests/test_dispatch_runs.py.
//
// The renderer put a barrier before every dispatch that came after other work, and outdoors 136 of the 147 a frame come right after another dispatch. At each the GPU runs dry: the
// last one's slowest wave ends alone, and some microseconds pass until the next one fills the compute units again. The console's GPU orders no dispatch after another. A game that needs
// it says so (nvnCommandBufferBarrier), and this one does: some 40 times a frame, a barrier of its own comes after dispatches. So a dispatch of the same program as the one right
// before it, with no barrier and nothing else recorded between the two, goes on beside it, as there: the particles, the grass and the culling of one model after another.
//
// Only where the two write buffers alone (an image is one step of a chain, or what an upscaler stands in for), are dispatched directly (an indirect one's grid is copied for it), and
// the renderer adds nothing of its own around them. 1 (the default on the console): the same program's. 2: another such program's too. 0: a barrier before each, as before
#pragma once
#include <cstdint>

namespace mkwvk::dispatch_runs {

struct Runs {
    int mode = 0;
    const void* cmd = nullptr;     // (the last one's command buffer, program, and the count of recorded work right after it: vk_work.h work_epoch)
    const void* prog = nullptr;
    uint64_t epoch = 0;
    int64_t all = 0, beside = 0, others = 0;   // (counts: those that came after work; those that waited for none; those that would not at mode 2)
    /// A recording begins: nothing of it is there yet
    void begin(int m) { mode = m, prog = nullptr; }
    /// Whether the dispatch about to be recorded need not wait for the one before it
    bool goes_on(const void* c, uint64_t now, const void* p, bool plain) {
        all++;
        if (!plain || !prog || c != cmd || now != epoch) return false;
        if (p != prog) others++;
        const bool on = mode >= 2 || (mode == 1 && p == prog);
        beside += on;
        return on;
    }
    /// It was recorded
    void done(const void* c, uint64_t now, const void* p, bool plain) { cmd = c, epoch = now, prog = plain ? p : nullptr; }
};

}  // namespace mkwvk::dispatch_runs
