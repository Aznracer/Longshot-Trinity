// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE), and the authors named below
// vk_lazy_modules.cpp: the SPIR-V of the programs read from the program cache, kept packed.
//
// (Longshot Trinity: after Longshot Oberon by rimidalv333, GPL-3.0, github.com/rimidalv333/longshot-oberon, "Lazy shader modules",
// and Grapnel Shot Next by hypnotiqphil, GPL-3.0, github.com/hypnotiqphil/PS5_GrapnelShotNext 4f0d0c4f, 8efd2ea4)
//
// Each stage of a program read from the program cache kept a VkShaderModule for the whole session, and RADV keeps a copy of its
// SPIR-V in each. A long session here had 6,593 programs read and none of their modules let go (the console's cache is of
// compressed records, whose modules program_cache_drop_loaded keeps: they are not made again from the file); Grapnel Shot Next
// measured 1.1 GB of the title's heap for 5,539 programs.
//
// Here such a stage's module is a stand-in: the address of its packed SPIR-V (zstd, level 1) with the low bit set, which no handle
// of the driver's has. vkCreateGraphicsPipelines and vkCreateComputePipelines (the loaded pointers, vkx) are wrapped: a stage with
// a stand-in gets a real module for that call, gone when it returns. The driver's caches key the SPIR-V's hash, the same as before.
// vkDestroyShaderModule takes a stand-in's packing away, kGrace later: a build that copied the handle before may still be at it.
// The handle owns the packing (both of the others keep it in the Stage beside it), so whoever lets a module go today does it right.
#include "lazy_modules.h"

#ifndef _WIN32
#include <sys/mman.h>
#endif
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <utility>

#include "compat/longshot_env.h"
#include "pack_store.h"
#include "vk_internal.h"
#include "vk_progcache.h"
#include "zstd.h"

#ifdef __PROSPERO__
extern "C" int32_t sceKernelAvailableFlexibleMemorySize(size_t* available);
#endif

namespace mkwvk {
bool driver_faulted_program(uint64_t key);   // (vk_draw.cpp)

// ---- lazy modules: begin (tests/test_lazy_modules.py cuts from here) ----
namespace {
struct PackedSpirv {
    const uint8_t* z = nullptr;   // (in the store below, or own's)
    size_t stored = 0;
    std::vector<uint8_t> own;     // (what the store had no room for)
    size_t words = 0;
    PackedSpirv() = default;
    PackedSpirv(const PackedSpirv&) = delete;
    PackedSpirv& operator=(const PackedSpirv&) = delete;
    ~PackedSpirv();
};
/// A region for the packings' store: the console's flexible memory, as long as 80 MiB of it stay free for the system and its threads
void* pack_region(size_t bytes) {
#ifdef _WIN32
    (void)bytes;
    return nullptr;
#else
#ifdef __PROSPERO__
    constexpr size_t keep = 80u << 20;
    size_t free = 0;
    if (sceKernelAvailableFlexibleMemorySize(&free) != 0 || free < bytes + keep) return nullptr;
#endif
    return pack_store::placed(bytes, [](void* place, size_t n) -> void* {
        void* const p = mmap(place, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        return p == MAP_FAILED ? nullptr : p;
    }, [](void* p, size_t n) { munmap(p, n); });
#endif
}
/// Where the packings go (pack_store.h). Null: the heap (RX_VK_PACK_FLEX=0; and anywhere but on the console unless it is 1)
pack_store::Store* packs() {
    static pack_store::Store* const store = []() -> pack_store::Store* {
        const char* e = getenv("RX_VK_PACK_FLEX");
#ifdef __PROSPERO__
        const bool on = !(e && *e) || !env_value_off(e);
#else
        const bool on = e && *e && !env_value_off(e);
#endif
        return on ? new pack_store::Store(pack_region) : nullptr;   // (never deleted: packings are given back at the very end too)
    }();
    return store;
}
PackedSpirv::~PackedSpirv() {
    if (z && own.empty()) packs()->give(z, stored);
}
std::atomic<int64_t> stages_n{0}, plain_bytes{0}, packed_bytes{0}, made_n{0}, made_failed{0}, freed_n{0}, freed_bytes{0};
bool tagged(VkShaderModule m) { return ((uintptr_t)m & 1) != 0; }
PackedSpirv* packing_of(VkShaderModule m) { return reinterpret_cast<PackedSpirv*>((uintptr_t)m & ~(uintptr_t)1); }
PFN_vkCreateGraphicsPipelines real_graphics = nullptr;
PFN_vkCreateComputePipelines real_compute = nullptr;
PFN_vkDestroyShaderModule real_destroy = nullptr;
std::atomic<bool> installed{false};   // (the driver would take a stand-in for one of its modules before)

VkShaderModule pack(const std::vector<uint32_t>& spirv) {
    // (packed into a buffer the thread keeps, then copied to its exact size: a worst-case buffer for each stage would leave a hole
    // in the heap between the long-lived blocks each time)
    static thread_local std::vector<uint8_t> scratch;
    scratch.resize(ZSTD_compressBound(spirv.size() * 4));
    const size_t n = ZSTD_compress(scratch.data(), scratch.size(), spirv.data(), spirv.size() * 4, 1);
    if (ZSTD_isError(n)) return VK_NULL_HANDLE;
    PackedSpirv* const p = new PackedSpirv;
    p->words = spirv.size(), p->stored = n;
    if (uint8_t* const at = packs() ? packs()->take(n) : nullptr) std::memcpy(at, scratch.data(), n), p->z = at;
    else p->own.assign(scratch.data(), scratch.data() + n), p->z = p->own.data();
    if (scratch.capacity() > (16u << 20)) std::vector<uint8_t>().swap(scratch);
    stages_n++, packed_bytes += (int64_t)n, plain_bytes += (int64_t)(spirv.size() * 4);
    return reinterpret_cast<VkShaderModule>((uintptr_t)p | 1);
}
/// A real module of a stand-in's SPIR-V (VK_NULL_HANDLE: not made)
VkShaderModule unpack(VkShaderModule stand_in) {
    const PackedSpirv* p = packing_of(stand_in);
    std::vector<uint32_t> spirv(p->words);
    const size_t got = ZSTD_decompress(spirv.data(), spirv.size() * 4, p->z, p->stored);
    if (ZSTD_isError(got) || got != spirv.size() * 4) return made_failed++, VK_NULL_HANDLE;
    VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    ci.codeSize = spirv.size() * 4, ci.pCode = spirv.data();
    VkShaderModule m = VK_NULL_HANDLE;
    // (not the guarded call: this runs inside guarded_graphics' and guarded_compute's armed window, one a thread; a fault is theirs)
    if (vkx::vkCreateShaderModule(dev.device, &ci, nullptr, &m) != VK_SUCCESS) return made_failed++, VK_NULL_HANDLE;
    made_n++;
    return m;
}
/// The real modules of one call, gone with it
struct Made {
    std::vector<VkShaderModule> list;
    bool swap(VkShaderModule& m) {
        if (!tagged(m)) return true;
        m = unpack(m);
        if (m) list.push_back(m);
        return m != VK_NULL_HANDLE;
    }
    ~Made() {
        for (VkShaderModule m : list) real_destroy(dev.device, m, nullptr);
    }
};
VkResult none_made(uint32_t count, VkPipeline* out) {
    for (uint32_t k = 0; k < count; k++) out[k] = VK_NULL_HANDLE;
    return VK_ERROR_OUT_OF_HOST_MEMORY;
}
VKAPI_ATTR VkResult VKAPI_CALL create_graphics(VkDevice d, VkPipelineCache cache, uint32_t count, const VkGraphicsPipelineCreateInfo* ci,
                                               const VkAllocationCallbacks* a, VkPipeline* out) {
    bool any = false;
    for (uint32_t i = 0; i < count && !any; i++)
        for (uint32_t k = 0; k < ci[i].stageCount && !any; k++) any = ci[i].pStages && tagged(ci[i].pStages[k].module);
    if (!any) return real_graphics(d, cache, count, ci, a, out);
    std::vector<VkGraphicsPipelineCreateInfo> c2(ci, ci + count);
    std::vector<std::vector<VkPipelineShaderStageCreateInfo>> st(count);
    Made made;
    for (uint32_t i = 0; i < count; i++) {
        if (!ci[i].pStages) continue;
        st[i].assign(ci[i].pStages, ci[i].pStages + ci[i].stageCount);
        for (VkPipelineShaderStageCreateInfo& si : st[i])
            if (!made.swap(si.module)) return none_made(count, out);
        c2[i].pStages = st[i].data();
    }
    return real_graphics(d, cache, count, c2.data(), a, out);
}
VKAPI_ATTR VkResult VKAPI_CALL create_compute(VkDevice d, VkPipelineCache cache, uint32_t count, const VkComputePipelineCreateInfo* ci,
                                              const VkAllocationCallbacks* a, VkPipeline* out) {
    bool any = false;
    for (uint32_t i = 0; i < count && !any; i++) any = tagged(ci[i].stage.module);
    if (!any) return real_compute(d, cache, count, ci, a, out);
    std::vector<VkComputePipelineCreateInfo> c2(ci, ci + count);
    Made made;
    for (VkComputePipelineCreateInfo& c : c2)
        if (!made.swap(c.stage.module)) return none_made(count, out);
    return real_compute(d, cache, count, c2.data(), a, out);
}
constexpr std::chrono::seconds kGrace{10};
std::mutex grave_mu;
auto& grave = *new std::deque<std::pair<std::chrono::steady_clock::time_point, PackedSpirv*>>;   // (the packings let go, oldest first)
void sweep_locked(std::chrono::steady_clock::time_point now) {
    while (!grave.empty() && now - grave.front().first >= kGrace) {
        PackedSpirv* const p = grave.front().second;
        grave.pop_front();
        freed_n++, freed_bytes += (int64_t)p->stored;
        delete p;
    }
}
VKAPI_ATTR void VKAPI_CALL destroy_module(VkDevice d, VkShaderModule m, const VkAllocationCallbacks* a) {
    if (!tagged(m)) return real_destroy(d, m, a);
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard lk(grave_mu);
    sweep_locked(now);
    grave.emplace_back(now, packing_of(m));
}
}   // namespace

bool lazy_modules_on() {
    static const bool on = [] {
        const char* e = getenv("RX_VK_LAZY_MODULES");
        if (e && *e) return !env_value_off(e);
#ifdef __PROSPERO__
        return true;
#else
        return false;
#endif
    }();
    return on;
}
void lazy_modules_install() {
    if (installed.load(std::memory_order_acquire) || !lazy_modules_on()) return;
    if (!vkx::vkCreateGraphicsPipelines || !vkx::vkCreateComputePipelines || !vkx::vkDestroyShaderModule) return;
    real_graphics = vkx::vkCreateGraphicsPipelines, real_compute = vkx::vkCreateComputePipelines;
    real_destroy = vkx::vkDestroyShaderModule;
    vkx::vkCreateGraphicsPipelines = create_graphics;
    vkx::vkCreateComputePipelines = create_compute;
    vkx::vkDestroyShaderModule = destroy_module;
    installed.store(true, std::memory_order_release);
    logf("vk: lazy shader modules: the programs read from the program cache keep their SPIR-V packed, and the driver's module is "
         "made for a pipeline build only (RX_VK_LAZY_MODULES=0: a module each)");
}
VkShaderModule lazy_module(const std::vector<uint32_t>& spirv, uint64_t program) {
    if (installed.load(std::memory_order_acquire) && !spirv.empty() && !driver_faulted_program(program))
        if (const VkShaderModule m = pack(spirv)) return m;
    return make_module(spirv, program, nullptr);
}
bool lazy_module_code(VkShaderModule m, std::vector<uint32_t>& spirv) {
    if (!m || !tagged(m)) return false;
    const PackedSpirv* const p = packing_of(m);
    spirv.resize(p->words);
    const size_t got = ZSTD_decompress(spirv.data(), spirv.size() * 4, p->z, p->stored);
    return !ZSTD_isError(got) && got == spirv.size() * 4;
}
void lazy_modules_report() {
    if (!installed.load(std::memory_order_acquire)) return;
    {
        std::lock_guard lk(grave_mu);
        sweep_locked(std::chrono::steady_clock::now());
    }
    const long long held = (packed_bytes.load() - freed_bytes.load()) >> 20;
    logf("vk: lazy shader modules: %lld stages, %lld MB of SPIR-V as %lld MB (%lld MB of it held now, %lld packings freed); %lld modules "
         "made for builds, %lld not made",
         (long long)stages_n.load(), (long long)(plain_bytes.load() >> 20), (long long)(packed_bytes.load() >> 20), held,
         (long long)freed_n.load(), (long long)made_n.load(), (long long)made_failed.load());
    if (!packs()) return;
    const pack_store::Store::Stats m = packs()->stats();
    logf("vk: the packings' own memory (flexible, not direct; RX_VK_PACK_FLEX=0: the heap): %lld MB of them in %lld MB from %#llx, %lld "
         "MB in the heap for want of room",
         (long long)(m.used >> 20), (long long)(m.held >> 20), (unsigned long long)m.first,
         (long long)std::max<int64_t>(held - (int64_t)(m.used >> 20), 0));
}
// ---- lazy modules: end ----
}   // namespace mkwvk
