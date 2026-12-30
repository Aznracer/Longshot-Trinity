// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v2.0.0) heap_who.h over the whole of the title's heap, in a test build on the console: the renderer's, the shader translator's, the graphics driver's, C's and C++'s. The
// linker puts these between the heap and everything that asks it (ps5/tools/link.sh, --wrap=ps5_heap_malloc and the others, by host/test_build.h). A stack is walked by its frame
// pointers, which all of the build keeps: the unwinder takes a lock and asks for memory itself
#include "../../host/test_build.h"
#include "vk_internal.h"
#if defined(__PROSPERO__) && !defined(__linux__) && TRINITY_TEST_BUILD && TRINITY_TEST_HEAP   // (ps5/prep makes a program for a computer of these files too: that one has no such heap)
#include "heap_who.h"
extern "C" {
void hos_ps5_heap_now(uint64_t* mapped, uint64_t* holes, uint64_t* given);   // (host/ps5/win32_ps5.c)
uintptr_t hos_ps5_exe_base(void);
void* __real_ps5_heap_malloc(size_t);
void* __real_ps5_heap_calloc(size_t, size_t);
void* __real_ps5_heap_memalign(size_t, size_t);
void* __real_ps5_heap_realloc(void*, size_t);
void __real_ps5_heap_free(void*);
}

namespace {
constinit mkwvk::heap_who::Table table, buffers;   // (the heap's blocks; the graphics chip's buffers, every one of 64 KB and up)
constinit mkwvk::heap_who::Paces paces;   // (nothing here may be thread_local: heap_who.h)
[[gnu::noinline]] void noted(mkwvk::heap_who::Table& table, void* p, int64_t bytes, uintptr_t fp) {
    uintptr_t pc[mkwvk::heap_who::kDepth] = {};
    const uintptr_t base = hos_ps5_exe_base(), lo = (uintptr_t)__builtin_frame_address(0), hi = lo + (16u << 20);
    for (int n = 0; n < mkwvk::heap_who::kDepth && fp >= lo && fp < hi && !(fp & 7);) {
        pc[n++] = ((const uintptr_t*)fp)[1] - base;
        const uintptr_t next = *(const uintptr_t*)fp;
        if (next <= fp) break;
        fp = next;
    }
    if (pc[0]) table.note(p, bytes, pc);
}
inline void* got(void* p, size_t n, uintptr_t fp) {
    if (p)
        if (const int64_t bytes = paces.step(fp, n)) [[unlikely]] noted(table, p, bytes, fp);
    return p;
}
}  // namespace
#define HERE (uintptr_t)__builtin_frame_address(0)   // (this function's own frame: its caller is the first address)
extern "C" {
void* __wrap_ps5_heap_malloc(size_t n) { return got(__real_ps5_heap_malloc(n), n, HERE); }
void* __wrap_ps5_heap_calloc(size_t k, size_t n) { return got(__real_ps5_heap_calloc(k, n), k * n, HERE); }
void* __wrap_ps5_heap_memalign(size_t align, size_t n) { return got(__real_ps5_heap_memalign(align, n), n, HERE); }
void __wrap_ps5_heap_free(void* p) {
    if (p) table.gone(p);
    __real_ps5_heap_free(p);
}
void* __wrap_ps5_heap_realloc(void* p, size_t n) {
    if (p) table.gone(p);
    return got(__real_ps5_heap_realloc(p, n), n, HERE);
}
}

namespace mkwvk {
void heap_who_buffer(const void* buffer, uint64_t bytes) {
    if (bytes >= 64 << 10) noted(buffers, const_cast<void*>(buffer), (int64_t)bytes, HERE);
}
void heap_who_buffer_gone(const void* buffer) {
    if (buffer) buffers.gone(const_cast<void*>(buffer));
}
/// Every 600 presents: the heap's totals, and every sixth time who holds the most of it, and of the buffers
void heap_who_log() {
    static int looks = 0;
    uint64_t mapped = 0, holes = 0, given = 0;
    hos_ps5_heap_now(&mapped, &holes, &given);
    logf("vk: the heap: %llu MB mapped, %llu of it free in large blocks and %llu of those given back; %.0f MB held by who asked for it (a block noted in each 256 KB: %lld now, %.0f MB not kept)",
         (unsigned long long)(mapped >> 20), (unsigned long long)(holes >> 20), (unsigned long long)(given >> 20), table.bytes() / 1048576.0, (long long)table.blocks(), table.lost() / 1048576.0);
    if (looks++ % 6) return;
    static heap_who::Stack top[32];
    for (heap_who::Table* of : {&table, &buffers}) {
        const int n = of->top(top, of == &table ? 32 : 16);
        for (int i = 0; i < n; i++) {
            char at[256];
            int m = 0;
            for (const uintptr_t x : top[i].pc)
                if (x && m < (int)sizeof at - 20) m += snprintf(at + m, sizeof at - (size_t)m, " %llx", (unsigned long long)x);
            logf("vk: who holds the %s, look %d, %d: %.1f MB in %lld noted:%s", of == &table ? "heap" : "buffers", looks, i + 1, top[i].bytes / 1048576.0, (long long)top[i].blocks, at);
        }
    }
}
}  // namespace mkwvk
#else
namespace mkwvk {
void heap_who_buffer(const void*, uint64_t) {}
void heap_who_buffer_gone(const void*) {}
void heap_who_log() {}
}  // namespace mkwvk
#endif
