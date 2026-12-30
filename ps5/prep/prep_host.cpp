// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// longshot-prep's host: what a start with no game answers the renderer (host/rx_backend.c's vk_host, for --prepare-shaders),
// and the console's own calls the renderer makes (host/ps5), done the PC's way.
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <ctime>
#include <dlfcn.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "vk_api.h"

extern "C" const char* prep_folder(void);

namespace {
void host_log(const char* line) { std::fprintf(stderr, "[prep] %s\n", line); }
uint8_t* guest = nullptr;
const uint64_t kGuest = 64ull << 20;
uint8_t* guest_base() {
    if (!guest) guest = (uint8_t*)mmap(nullptr, kGuest, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    return guest;
}
uint64_t guest_size() { return kGuest; }
int64_t now_ns() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}
uint64_t ticks() { return (uint64_t)(now_ns() / 32); }   // (31.25 MHz)
int64_t collect_written(uint32_t** pages) {
    *pages = nullptr;
    return 0;
}
void free_pages(uint32_t* p) { std::free(p); }
void mark_written(const void*, uint64_t) {}
int gpu_pools(uint64_t (*)[2], int) { return 0; }
uint32_t zero32() { return 0; }
uint64_t reserved_cpus() { return 0; }
void log_flush() { std::fflush(stderr); }
std::string options;
const char* options_path() {
    options = std::string(prep_folder()) + "/longshot_options.ini";
    return options.c_str();
}
int console_pro() { return 1; }   // (the Pro alone: a base console's GPU is another to the driver)
int depth_minus_w() { return 1; }   // (OoT's depth mode from the start, host/nvn_native.c: the programs' key has it)
MkwVkHost table;
} // namespace

extern "C" const MkwVkHost* prep_host_table(void) {
    std::memset(&table, 0, sizeof table);
    table.version = MKWVK_API_VERSION;
    table.log = host_log;
    table.guest_base = guest_base;
    table.guest_size = guest_size;
    table.collect_written = collect_written;
    table.free_pages = free_pages;
    table.mark_written = mark_written;
    table.ticks = ticks;
    table.now_ns = now_ns;
    table.gpu_pools = gpu_pools;
    table.maps_generation = zero32;
    table.vmap_generation = zero32;
    table.reserved_cpus = reserved_cpus;
    table.log_flush = log_flush;
    table.options_path = options_path;
    table.console_pro = console_pro;
    table.depth_minus_w = depth_minus_w;
    return &table;
}
extern "C" int prep_start(const MkwVkRenderer* r) { return r && r->start(nullptr); }

// ---- the console's calls (host/ps5), the PC's way ----
extern "C" {
int sceKernelUsleep(unsigned us) { return usleep(us); }
void hos_ps5_klog_now(const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    std::vfprintf(stderr, fmt, a);
    va_end(a);
    std::fputc('\n', stderr);
}
int hos_ps5_remote_play_now(void) { return 0; }   // (VRR: gpu/vk/vrr_ps5.h; the driver here shows nothing)
int platform_is_pro(void) { return -1; }   // (host/ps5/platform.c: the menu asks for its first settings; no menu here)
void hos_ps5_notify(const char*) {}   // (host/ps5/win32_ps5.c: a notice on the console's screen, the Christmas event's welcome)
void hos_ps5_restart(const char* why) {
    std::fprintf(stderr, "[prep] the title would start again here (%s): the preparation is done\n", why ? why : "");
    std::fflush(stdout);
    std::exit(0);
}
int hos_ps5_mkdir(const char* path, unsigned mode) { return mkdir(path, (mode_t)(mode | 0777)); }
void* hos_ps5_dlopen(const char* path, int mode) { return dlopen(path, mode); }
void* hos_ps5_dlsym(void* m, const char* name) { return dlsym(m, name); }
int hos_ps5_dlclose(void* m) { return dlclose(m); }
}

// (the console's clock, host/posix/windows.h's QueryPerformanceCounter on the PS5: the time stamp counter, here the host's
// own on x86-64, else its monotonic clock in ns through prep_rdtsc)
extern "C" {
uint64_t prep_rdtsc(void) {
#if defined(__x86_64__)
    return __builtin_ia32_rdtsc();
#else
    return (uint64_t)now_ns();
#endif
}
uint64_t hos_ps5_tsc0, hos_ps5_tsc_mult;
int64_t hos_ps5_ns0;
void hos_ps5_clock_init(void) {
    if (hos_ps5_tsc_mult) return;
    uint64_t hz = 1000000000ull;
#if defined(__x86_64__)
    const int64_t a = now_ns();
    const uint64_t ta = prep_rdtsc();
    usleep(20000);
    hz = (uint64_t)((prep_rdtsc() - ta) * 1e9 / (double)(now_ns() - a));
#endif
    hos_ps5_tsc0 = prep_rdtsc();
    hos_ps5_ns0 = now_ns();
    __atomic_store_n(&hos_ps5_tsc_mult, (uint64_t)(((unsigned __int128)1000000000ull << 32) / hz), __ATOMIC_RELEASE);
}
// (the PS5 Pro's free direct memory at a title's start, about: the sizes the renderer takes from it are not the shaders')
uint64_t hos_ps5_direct_room(void) { return 8ull << 30; }
uint64_t hos_ps5_direct_room_fresh(void) { return 8ull << 30; }
int32_t sceKernelAvailableFlexibleMemorySize(size_t* available) { return *available = 448ull << 20, 0; }
int hos_ps5_commit_now(void*, size_t) { return 1; }
void hos_ps5_gpu_unpin(void*, size_t) {}
int hos_ps5_unit_untouched(uintptr_t) { return 0; }   // (every page here has its memory)
void hos_ps5_trace(const char*, ...) {}   // (longshot_trace.txt is the console's)
void hos_ps5_fatal_note(const char*) {}   // (replay_fatal has said why on standard error, which is no pipe here)
int hos_ps5_raise_thread(int) { return 0; }
void hos_ps5_frame_draws(int) {}
void hos_ps5_tls_pin(size_t) {}   // (this system finds a thread's variables by itself)
int hos_ps5_render_core(int, int*) { return 0; }   // (no thread of play here to give a core of its own)
int64_t hos_zstd_busy_ns(void) { return 0; }
void hos_vcore_keep(int) {}   // (v1.5.1: no game's threads here)
void hos_vcore_keep_counts(int64_t out[2][8]) { std::memset(out, 0, 2 * 8 * sizeof(int64_t)); }
void hos_late_signal(int) {}
int hos_ps5_layout(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, int* refused) {   // (nor threads to deal the cores out to)
    *refused = 0;
    return 0;
}
const char* hos_ps5_console_language(int* id) {
    if (id) *id = 1;
    return "en-US";
}
const char* hos_desired_language(void) { return "en-US"; }
// (the menu's fonts: no menu is drawn in a preparation)
extern const unsigned char longshot_font_body[1] = {0};
extern const unsigned char longshot_font_strong[1] = {0};
extern const unsigned char longshot_font_heading[1] = {0};
extern const unsigned longshot_font_body_size = 0;
extern const unsigned longshot_font_strong_size = 0;
extern const unsigned longshot_font_heading_size = 0;
extern const unsigned char longshot_font_ja[1] = {0}, longshot_font_ko[1] = {0}, longshot_font_zh_hans[1] = {0}, longshot_font_zh_hant[1] = {0};
extern const unsigned longshot_font_ja_size = 0, longshot_font_ko_size = 0, longshot_font_zh_hans_size = 0, longshot_font_zh_hant_size = 0;
}
