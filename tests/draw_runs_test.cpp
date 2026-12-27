// (Longshot Trinity v0.8.96) gpu/vk/draw_runs.h, draws in a row the short way, beside stand-ins for the renderer (tests/test_draw_runs.py cuts what it can from the
// sources). Random streams of draws with random changes between them: what is bound at each draw command, by whichever way it came, is what a draw made from nothing
// would have bound
#include <algorithm>
#include <array>
#include <bit>
#include <atomic>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>
using std::size_t;
#define CHECK(x) do { if (!(x)) { printf("FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)
using u32 = uint32_t;
// ---- Vulkan ----
using VkBuffer = uint64_t; using VkImageView = uint64_t; using VkSampler = uint64_t; using VkPipeline = uint64_t; using VkPipelineLayout = uint64_t; using VkCommandBuffer = uint64_t;
using VkDescriptorUpdateTemplate = uint64_t; using VkDescriptorSet = uint64_t; using VkDeviceSize = uint64_t; using VkShaderStageFlags = uint32_t; using VkQueryPool = uint64_t;
constexpr uint64_t VK_NULL_HANDLE = 0, VK_WHOLE_SIZE = ~0ull;
enum VkImageViewType { VK_IMAGE_VIEW_TYPE_2D = 1 }; enum VkFormat { VK_FORMAT_UNDEFINED };
enum VkImageLayout : uint32_t { VK_IMAGE_LAYOUT_GENERAL = 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL = 3, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL = 4 };
enum VkIndexType { VK_INDEX_TYPE_UINT16 = 0, VK_INDEX_TYPE_UINT32 = 1, VK_INDEX_TYPE_UINT8_EXT = 2 };
enum VkPrimitiveTopology { VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST = 3 };
enum { VK_SHADER_STAGE_FRAGMENT_BIT = 16, VK_SHADER_STAGE_VERTEX_BIT = 1, VK_PIPELINE_BIND_POINT_GRAPHICS = 0, NVN_DRAW_PRIMITIVE_QUADS = 7 };
struct VkDescriptorBufferInfo { VkBuffer buffer; VkDeviceSize offset, range; };
struct VkDescriptorImageInfo { VkSampler sampler; VkImageView imageView; VkImageLayout imageLayout; };
struct NVNbufferRange { uint64_t address = 0, size = 0; };
namespace Shader {
enum class TextureType : uint32_t { Color2D = 2 };
struct TextureDescriptor { uint32_t handle_program = ~0u, cbuf_index = 2, cbuf_offset = 0, size_shift = 3, count = 1; bool has_secondary = false; uint32_t secondary_cbuf_index = 2, secondary_cbuf_offset = 0, shift_left = 0, secondary_shift_left = 0; bool shift_single_word = false, is_depth = false, handle_is_pointer_word = false; TextureType type = TextureType::Color2D; };
struct StorageBufferDescriptor { uint32_t cbuf_index = 0, cbuf_offset = 0, count = 1; bool is_written = false; };
struct ConstantBufferDescriptor { uint32_t index = 0, count = 1; };
enum class HandleOp : uint32_t { Immediate, Cbuf, CbufDynamic, Storage, Add, Sub, Tee = 20, Load, Index };
struct Info {
    std::vector<std::vector<uint32_t>> handle_programs;
    static constexpr uint32_t MAX_CBUFS = 18;
    bool uses_global_memory = false, native_global_bounds = false, stores_global_memory = false;
    std::vector<ConstantBufferDescriptor> constant_buffer_descriptors; std::vector<StorageBufferDescriptor> storage_buffers_descriptors;
    std::vector<int> image_descriptors, texture_buffer_descriptors, image_buffer_descriptors; std::vector<TextureDescriptor> texture_descriptors;
};
bool IsSimTurfStorage(const StorageBufferDescriptor&) { return false; }
uint32_t SimTurfStorageOrig(const StorageBufferDescriptor& d) { return d.cbuf_offset; }
}
namespace mkwvk {
void logf(const char* f, ...) { va_list v; va_start(v, f); vprintf(f, v); va_end(v); puts(""); }
constexpr int kNvnStages = 8;
struct nvn_prog { uint64_t serial = 0, more = 0; int nstage = 2; int pad = 0; };
struct nvn_p_bind_buf { uint64_t addr = 0, size = 0; };
struct St { uint32_t v[4]{}; };
struct Stream { uint32_t stride = 0; };
struct nvn_view { uint64_t w[2]{}; };
struct nvn_p_set_rt { int32_t n = 0; const void* color[8]{}; nvn_view cview[8]{}; uint8_t has_cview[8]{}; const void* depth = nullptr; nvn_view dview{}; uint8_t has_dview = 0; };
struct NvnState {
    nvn_prog prog{}; bool has_prog = false;
    nvn_p_bind_buf ubo[kNvnStages][16]{}, ssbo[kNvnStages][16]{};
    uint64_t tex[kNvnStages][128]{}, samp[kNvnStages][128]{}, img[kNvnStages][32]{};
    St blend[8]{}, color{}, chmask{}, ms{}, poly{}, ds{};
    uint32_t vattr[16]{}; int nvattr = 0; Stream vstream[16]{};
    NVNbufferRange vbuf[16]{};
    uint64_t rt_serial = 0, bind_gen = 0, tex_gen[kNvnStages]{}, ssbo_gen[kNvnStages]{}; nvn_p_set_rt rt{};
    float viewport[16][4]{}, depth_near = 0, depth_far = 1; int32_t scissor[4]{}; float poly_offset[3]{}, blend_color[4]{};
    bool restart = false; uint32_t restart_index = 0; bool depth_clamp = false, raster_discard = false, render_enabled = true;
    int64_t copy_stride = 0;
};
struct BufferRef { VkBuffer buffer = 0; uint64_t offset = 0, size = 0, address = 0; explicit operator bool() const { return buffer != 0; } };
struct Stage { int nvn_stage = 0; int vk_stage = 0; Shader::Info info; };
struct Program { uint64_t key = 0, variant = 0; bool push = true, fallback = false, fallback_task = false, compute = false, uses_push = false; std::vector<Stage> stages; VkPipelineLayout layout = 0; uint32_t push_stages = 0; };
struct PipeEntry { std::atomic<bool> ready{true}; std::atomic<VkPipeline> pipeline{0}; std::atomic<uint32_t> area{0}; };
struct Texture { uint32_t id = 0, levels = 2; bool gpu_written = false; int format = 0; VkImageLayout layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL; bool twin = false, scene = false; uint32_t touched = 0; };
Texture depth_a, depth_b, colour_a, colour_b;   // (what is drawn into, and read)
struct DrawArgs { int prim = 0; bool indexed = false; int itype = 1, count = 3, first = 0, base_vertex = 0, base_instance = 0, instances = 1; uint64_t ibuf = 0, indirect = 0; bool mesh = false; VkQueryPool occ_pool = 0; uint32_t occ_query = 0; };
struct Targets { int n = 0; Texture* color[8]{}; Texture* depth = nullptr; uint32_t width = 0, height = 0; uint64_t rt_serial = 0; };
struct Pass { bool open = false; int draws = 0; uint16_t sampled_targets = 0, written = 0, sampled_alone = 0; uint64_t prog = 0; VkImageLayout depth_layout{}; } pass_; Pass& pass() { return pass_; }
struct LastVb { VkBuffer b[16]; VkDeviceSize o[16], z[16], s[16]; };
struct DynState { uint32_t v[40]; };
struct IndexBind { uint64_t buffer = 0, offset = 0; uint32_t type = 0; bool on = false; };
constexpr size_t kPushSize = 64;
struct CmdBound { VkPipeline pipeline = 0; LastVb vb{}; bool vb_valid = false; struct { bool on = false; } vertex_set; IndexBind ib; DynState dyn{}; bool dyn_valid = false; struct { bool valid = false; } desc; VkPipelineLayout push_layout = 0; uint32_t push_stages = 0; uint8_t push_data[kPushSize]{}; bool push_valid = false; } bound_; CmdBound& bound() { return bound_; }
struct Pushed { VkCommandBuffer cmd = 0; VkPipelineLayout layout = 0; size_t n = 0; size_t packed_n = 0, packed_writes = 0; alignas(32) uint8_t packed[4096]; VkCommandBuffer set_cmd = 0; VkPipelineLayout set_layout = 0; };
std::array<Pushed, 2> pushed_; std::array<Pushed, 2>& pushed() { return pushed_; }
struct DescTemplate { VkDescriptorUpdateTemplate push_tpl[2]{}, set_tpl = 0; size_t data_bytes = 0; };
struct DescWriter { const Program* prog = nullptr; std::vector<int> writes; std::vector<uint8_t> data; } dw_; DescWriter& dw() { return dw_; }
size_t pack_writes(const DescWriter& w, const DescTemplate& t, uint8_t* to, uint16_t*) { CHECK(w.data.size() == t.data_bytes); memcpy(to, w.data.data(), w.data.size()); return w.data.size(); }
template <class K, class V> struct FlatMap { std::unordered_map<K, V> m; std::pair<const K, V>* find(K k) { auto i = m.find(k); return i == m.end() ? nullptr : &*i; } V& operator[](K k) { return m[k]; } };
#define TLS_OBJECT(name, ...) __VA_ARGS__& name() { static __VA_ARGS__* p = new __VA_ARGS__(); return *p; }
// ---- the world the draws are made from: every address is a place of its own, and what moves the places moves a generation ----
std::mt19937_64 rng{20261225};
uint32_t under(uint32_t n) { return (uint32_t)(rng() % n); }
uint64_t w_table = 1, w_stamp = 1, w_updates = 1, w_view = 1, g_co_writes = 0, w_reg = 1, w_destroy = 1, w_samp = 1, w_recording = 1, w_copy = 1; uint32_t w_epoch = 1; bool w_character = false;
int64_t w_noted = 0; bool g_co_on = true, g_co_tail = false; int64_t st_draws = 0, st_passes = 0;
VkBuffer zero_buffer = 77;
struct { bool null_descriptor = true, index_uint8 = true; } dev;
struct { int dlss = 0, framegen = 0; } opts;
enum CoWhy { kCoPointers, kCoBare, kCoRead };
int64_t expect_in_place = 0;
void memory_co_in_place(CoWhy, uint64_t) { w_noted++; }
uint64_t memory_co_in_place_n() { return (uint64_t)w_noted; }
uint64_t lean_bind_stamp() { return w_stamp; }
uint64_t ub_generation() { return w_updates; }
uint64_t memory_capture_view() { return w_view; }
uint64_t registrations_generation() { return w_reg; }
uint64_t texture_destroy_generation() { return w_destroy; }
uint64_t sampler_registrations_generation() { return w_samp; }
uint32_t texture_epoch() { return w_epoch; }
uint64_t storage_binding_align() { return 16; }
struct Cur { VkBuffer stream = 5; void* mapped = nullptr; uint64_t used = 0; struct Strm { VkBuffer buffer; void* mapped; uint64_t size; }; std::vector<Strm> streams; size_t si = 0; uint32_t pool_sets = 0, pool_descs[6] = {}; } cur_; Cur* cur = &cur_;
/// (where a read of an address is bound now, before the frame's tail: by the submission, and by what was copied since)
BufferRef place(uint64_t addr, uint64_t n) { if (g_co_tail) return {5, (addr & 0xffffffff) | w_copy << 32, n, 0}; return {1000 + (addr >> 30) + (w_stamp << 32) + (w_recording << 16), (addr & 0x3fffffff) ^ (g_co_writes << 12 & 0xfff000), n, 0}; }
bool lies_in_place(uint64_t addr) { return (addr >> 12) % 7 == 3; }
BufferRef fast_read_bind(uint64_t addr, uint64_t n) { if (lies_in_place(addr)) memory_co_in_place(kCoRead, addr); return place(addr, n); }
BufferRef gpu_buffer_bind(uint64_t addr, uint64_t n, bool) { return place(addr, n); }
BufferRef lie(uint64_t addr, uint64_t n) { if (g_co_tail) return {5, (addr & 0xffffffff) | w_copy << 32, n, 0}; return {1000 + (addr >> 30) + (w_stamp << 32), addr & 0x3fffffff, n, 0}; }   // (geometry: kept by the submission alone, both ways)
BufferRef geometry_bind(uint64_t addr, uint64_t n) { return lie(addr, n); }
BufferRef geometry_bind_at(uint64_t addr, uint64_t n) { return lie(addr, n); }
uint64_t gpu_pool_end(uint64_t addr) { return (addr | 0xfffffff) + 1; }
struct Host { uint64_t gpu_guest(uint64_t a) { return a; } int (*ab_value)(const char*, int) = nullptr; } host_; Host* host = &host_;
/// A word of a uniform buffer's memory: by its address and what the stream has written since
uint32_t memory_word(uint64_t at) { return (uint32_t)((at * 0x9E3779B97F4A7C15ull ^ (w_updates + w_view) * 0xBF58476D1CE4E5B9ull) >> 40); }
uint32_t stage_cbuf_word(const NvnState& s, const Stage& st, uint32_t index, uint32_t off) {
    if (index == 0) { const auto& b = s.ssbo[st.nvn_stage][(off - 0x110) / 16 % 16]; return off % 16 == 0 ? (uint32_t)b.addr : off % 16 == 4 ? (uint32_t)(b.addr >> 32) : off % 16 == 8 ? (uint32_t)b.size : 0; }
    const auto& u = s.ubo[st.nvn_stage][index - 3];
    if (!u.addr) return 0;
    const uint32_t w = memory_word(u.addr + off / 16);
    return off % 16 == 0 ? (w & 0xffffff0) : off % 16 == 4 ? 1 + (w & 3) : off % 16 == 8 ? (w % 5 ? 0x100 + (w & 0xf0) : 0) : (w >> 5 & 1);
}
uint64_t ub_prog_key = 0;
VkDescriptorBufferInfo uniform_range(const NvnState& s, const Stage& st, uint32_t index) {
    if (index == 0 || index == 2) return {cur->stream, (index == 2 ? s.tex_gen : s.ssbo_gen)[st.nvn_stage] * 256 + index, 256};
    if (index == 1) return {cur->stream, w_recording * 64, 64};
    const auto& u = s.ubo[st.nvn_stage][index - 3];
    if (!u.addr) return {0, 0, VK_WHOLE_SIZE};
    uint64_t reach = 0;
    if (st.info.uses_global_memory) for (const auto& d : st.info.storage_buffers_descriptors) if (d.cbuf_index == index) reach = std::max<uint64_t>(reach, d.cbuf_offset + d.count * 16);
    CHECK(ub_prog_key);
    const BufferRef b = fast_read_bind(u.addr, std::max<uint64_t>(reach, 64) + u.size % 3);
    return {b.buffer, b.offset, std::max<uint64_t>(reach, 64) + u.size % 3};
}
bool uniform_quick(const NvnState& s, const Stage& st, uint32_t index, VkDescriptorBufferInfo* out, uint32_t reach) {
    if (under(5) == 0) return false;
    if (index >= 3 && st.info.uses_global_memory && s.ubo[st.nvn_stage][index - 3].addr) {   // (the reach it is given is the one the stage has)
        uint32_t want = 0; for (const auto& d : st.info.storage_buffers_descriptors) if (d.cbuf_index == index) want = std::max(want, d.cbuf_offset + d.count * 16);
        CHECK(want == reach);
    }
    return *out = uniform_range(s, st, index), true;
}
struct KeptVertex { uint64_t addr = 0, size = 0, stamp = 0; BufferRef ref; int ok = 0; } kept_vb[16];
bool vertex_bind_reuse(uint64_t a, uint64_t n, uint64_t st, uint64_t ca, uint64_t cn, uint64_t cs, int ok) { return ok && a == ca && n == cn && st == cs && false; }
// ---- textures: 64 slots ----
struct Slot { uint32_t version = 1; uint8_t answer = 0; bool written = false, depth = false, dummy = false; Texture own; Texture* tex = &own; } slots[64];
uint32_t texture_slot_version(int id) { return slots[id & 63].version; }
VkImageView view_of(uint32_t h) { return 0x100000 + (h & 63) * 1000 + slots[h & 63].version; }
VkSampler sampler_of(uint32_t h) { return 0x900000 + (h >> 20) * 100 + w_samp; }
struct SlotAnswers { static constexpr uint32_t kFast = 65536; static constexpr uint8_t kUnknown = 0xfe; uint64_t reg = 0; uint8_t fast[kFast]; SlotAnswers() { memset(fast, kUnknown, sizeof fast); } };
TLS_OBJECT(slot_answers, SlotAnswers)
uint8_t slot_answer_slow(SlotAnswers& t, uint32_t h) { return t.fast[h & 0xfffff] = slots[h & 63].answer; }
int prog_memo_mode() { return 1; }
struct Program; Program* translated(const NvnState& st);
struct MemoAnswers { bool skip = false; } all_answers;
const MemoAnswers* memo_answers_of(const Program&) { return &all_answers; }
bool memo_answers_hold(const NvnState& s, const Program& p, const MemoAnswers&, uint64_t reg) { CHECK(reg == w_reg); return translated(s) == &p; }
bool character_draw(const NvnState&, const DrawArgs& d) { return w_character = d.base_instance != 0; }
bool desc_span_fast_on() { return true; }
bool depth_twin_pending(const Texture* t) { return t->twin; }
bool temporal_scene_waits(const Texture* t) { return t->scene; }
void texture_transition_layout(VkCommandBuffer, Texture* t, VkImageLayout to) { CHECK(t->layout == to); }
VkImageViewType view_type(Shader::TextureType) { return VK_IMAGE_VIEW_TYPE_2D; }
struct { VkImageView view[7]{0, 0xD1, 0, 0, 0, 0, 0}; } dummies;
bool tex_desc_exact_stale = true; int tex_desc_memo_mode = 1, ubo_ssbo_fast_mode = 1, draw_overhead_lean_mode = 1;
bool texture_still_resolved(uint32_t, uint64_t, uint64_t) { return true; }
VkSampler tex_desc_zero_sampler(bool) { return 1; }
namespace tex_desc_memo {
struct State {}; struct Entry {};
struct HitResult { VkDescriptorImageInfo img; Texture *sampled_tex, *depth_tex; bool fp_dummy, nonzero_dummy; };
struct PeekResult { bool hit; VkDescriptorImageInfo img; Texture* tex; bool depth_img, nonzero_dummy; };
template <class A> void sync_generations(State&, uint64_t reg, uint64_t samp, A, bool) { CHECK(reg == w_reg && samp == w_samp); }
bool c2_can_read(int, const Shader::TextureDescriptor& d) { return d.cbuf_index == 2 && d.handle_program == ~0u; }
bool c0_ssbo_can_read(int, uint32_t index, uint32_t off) { return index == 0 && off % 16 == 0 && off >= 0x110; }
void c0_ssbo_read(const NvnState& s, int ns, uint32_t off, uint64_t* a, uint64_t* n) { const auto& b = s.ssbo[ns][(off - 0x110) / 16]; *a = b.addr, *n = (uint32_t)b.size; }
uint32_t c2_handle_of(const NvnState& s, int ns, const Shader::TextureDescriptor& d, uint32_t k) { return (uint32_t)s.tex[ns][(d.cbuf_offset - 0x20) / 8 + k]; }
template <class A, class B, class C, class D> bool lookup(State&, uint32_t h, VkImageViewType, bool, bool defer, uint32_t epoch, uint64_t dgen, bool, VkImageView, HitResult& r, A, B, C, D) {
    CHECK(defer == !w_character && epoch == w_epoch && dgen == w_destroy);   // (a character's are kept by themselves)
    if (!h) return r = {{1, 0xD1, VK_IMAGE_LAYOUT_GENERAL}, nullptr, nullptr, true, false}, true;
    if (under(12) == 0) return false;   // (not known yet)
    Slot& t = slots[h & 63];
    if (!t.dummy) t.tex->touched = w_epoch;
    r = {{sampler_of(h), t.dummy ? 0xD1 : view_of(h), t.depth && !t.dummy ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL}, t.written && !t.dummy ? t.tex : nullptr, t.depth && !t.dummy ? t.tex : nullptr, false, t.dummy};
    return true;
}
template <class A, class B> PeekResult peek(const State&, uint32_t h, VkImageViewType, bool, bool defer, uint64_t, bool, VkImageView, A, B) {
    CHECK(defer == !w_character);
    Slot& t = slots[h & 63]; t.tex->gpu_written = t.written;
    return {true, {sampler_of(h), t.dummy ? 0xD1 : view_of(h), t.depth && !t.dummy ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL}, t.dummy ? nullptr : t.tex, t.depth, t.dummy};
}
}
TLS_OBJECT(tex_desc_memo_tls, tex_desc_memo::State)
void tex_desc_touch_slow(tex_desc_memo::State&, tex_desc_memo::Entry&, uint32_t, bool, uint64_t*) {}
bool handle_is_storage_pointer(const Shader::Info&, const Shader::TextureDescriptor& d, uint32_t) { return d.handle_is_pointer_word; }
// ---- a table of the lights' shadow maps, slots 40 to 47: how many there are, and a handle each, by where it lies and what was written there since ----
uint64_t table_base(const NvnState& s, const Stage& st) {
    const auto& d = st.info.storage_buffers_descriptors[0];
    return stage_cbuf_word(s, st, d.cbuf_index, d.cbuf_offset) | (uint64_t)stage_cbuf_word(s, st, d.cbuf_index, d.cbuf_offset + 4) << 32;
}
uint32_t table_word(uint64_t at) { return (uint32_t)((at * 0x9E3779B97F4A7C15ull ^ w_table * 0xBF58476D1CE4E5B9ull) >> 40); }
uint32_t stage_handle(const NvnState& s, const Stage& st, uint32_t program, uint32_t element) {   // (whatever the table's count is; its second program's by a word of uniform buffer 4 too)
    const uint64_t base = table_base(s, st);
    if (!base) return 0;
    const uint32_t w = table_word(base + 64 + element + (program ? 256 + (stage_cbuf_word(s, st, 4, 16) & 3) * 64 : 0));
    return 40 + w % 8 | (1 + (w >> 5 & 1)) << 20;
}
void stage_handles(const NvnState& s, const Stage& st, uint32_t program, uint32_t count, uint32_t* out, uint64_t key) {
    CHECK(key);
    const uint64_t base = table_base(s, st);
    const uint32_t live = base ? table_word(base) % 5 : 0;
    for (uint32_t k = 0; k < count; k++) out[k] = k < live ? stage_handle(s, st, program, k) : 0;
}
bool upload_defer_ok = false;
bool is_depth_format(int f) { return f == 1; }
bool is_depth_texture(const Texture* t) { return t->format == 1; }
VkSampler sampler_for(int id, bool, bool one_level) { return id ? 0x900000 + id * 100 + w_samp + (one_level ? 50 : 0) : 1; }
enum class ViewUse { Sample };
VkImageView texture_view_of(uint32_t h, VkImageViewType, ViewUse, VkFormat, Texture** out) {
    CHECK(upload_defer_ok && h);
    Slot& t = slots[h & 63];
    t.tex->touched = w_epoch, t.tex->gpu_written = t.written, *out = t.tex;
    return view_of(h);
}
bool is_table(const Shader::TextureDescriptor& t) { return t.handle_program != ~0u && t.count > 1; }
uint32_t handle_of(const NvnState& s, const Stage& st, const Shader::TextureDescriptor& d, uint32_t k) {
    if (is_table(d)) return stage_handle(s, st, d.handle_program, k);
    if (d.handle_program != ~0u) {   // (a word of uniform buffer 4 says which word of the first storage buffer)
        const uint64_t base = stage_cbuf_word(s, st, st.info.storage_buffers_descriptors[0].cbuf_index, st.info.storage_buffers_descriptors[0].cbuf_offset);
        return 1 + memory_word(base + (stage_cbuf_word(s, st, 4, 16) & 15)) % 39;
    }
    if (d.cbuf_index == 2) return tex_desc_memo::c2_handle_of(s, st.nvn_stage, d, k);
    const auto& u = s.ubo[st.nvn_stage][d.cbuf_index - 3];
    return u.addr ? 1 + memory_word(u.addr + d.cbuf_offset + k) % 39 : 0;
}
namespace draw_overhead_lean { bool image_unbindable(const VkDescriptorImageInfo& i, bool) { return !i.sampler; } bool skin_check_needed(bool, int, int, int) { return false; } bool hidden_depth_draw_needed(int, bool, bool) { return false; } }
// ---- what is left ----
bool env_value_off(const char* e) { return !strcmp(e, "0"); }
bool ub_snapshot_wanted() { return false; } int desc_reuse_level() { return 2; } const char* stats_dir() { return nullptr; } bool push_packed_on() { return true; } bool checkpoints_on() { return false; } bool gprof_on() { return false; }
namespace reactive { bool wanted() { return false; } }
bool writes_memory(const Program& p) { for (auto& st : p.stages) for (auto& d : st.info.storage_buffers_descriptors) if (d.is_written) return true; return false; }
Targets cached_targets; uint64_t targets_serial = 0; void color_types_of(const Targets&, uint8_t* t) { memset(t, 0, 8); }
std::map<std::string, PipeEntry> pipes;
PipeEntry* graphics_pipeline(Program& p, const NvnState& s, const Targets& at, VkPrimitiveTopology, const uint8_t*) {   // (made for the program, the targets, blending and the vertices' strides)
    std::string k((const char*)&p.key, 8);
    k.append((const char*)&at.rt_serial, 8), k.append((const char*)s.blend, sizeof s.blend), k.append((const char*)s.vstream, sizeof s.vstream), k.append((const char*)&s.ds, sizeof s.ds);
    PipeEntry& e = pipes[k];
    if (!e.pipeline) e.pipeline = 0x5000 + pipes.size();
    return &e;
}
enum class ProgramKind { Graphics };
uint32_t target_write_mask(const Program&, const NvnState& s, int) { return s.chmask.v[0] ? 0 : 15; }
bool depth_writes_enabled(const NvnState& s, const Targets& at) { return at.depth && s.ds.v[0]; }
VkImageLayout depth_attachment_layout(bool samples, bool writes, bool open_read_only) {
    return samples && writes ? VK_IMAGE_LAYOUT_GENERAL : samples || (!writes && open_read_only) ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
}
int pr_keep() { return 1; } std::atomic<uint32_t> pr_area{3};
bool dump_on() { return false; } bool env_temporal_or_fg() { return false; } bool temporal_wanted() { return false; } int temporal_hidden_mesh_mode() { return 0; }
namespace upscaler_rows { enum { OFF }; }
struct SkinnedDraw { Texture* depth = nullptr; }; void skin_check(const NvnState&, const Program&, const DrawArgs&, const Targets&, SkinnedDraw&) {} void temporal_note_skinned_draw(const SkinnedDraw&) {}
struct Hid { struct { bool active() { return false; } } t; } *hidden_meshes_one = nullptr;
int64_t w_follows = 0, w_scene = 0; void frame_overlap_op(bool f) { w_follows += f; } void draw_scene_notes(const NvnState&, const Targets&) { w_scene++; }
enum OccNotBegun { kOccVertexInput }; struct OccGuard { OccGuard(VkCommandBuffer, const DrawArgs&) {} void drop(OccNotBegun) {} void issue() {} };
std::vector<Texture*>& gfx_depth_sampled() { static std::vector<Texture*> v; return v; }
uint64_t w_prog_gen = 1; uint64_t state_prog_vattr_gen(const NvnState&) { return w_prog_gen; }
std::map<const Program*, DescTemplate> templates; const DescTemplate* desc_template_for(const Program& p) { return &templates[&p]; }
// ---- the command buffer, as the GPU has it ----
struct Hw { VkPipeline pipeline = 0; std::vector<uint8_t> desc; LastVb vb{}; uint64_t ib = 0, ib_offset = 0; uint32_t ib_type = 0; DynState dyn{}; VkPipelineLayout constants = 0; } hw;
uint16_t pass_written = 0, pass_read = 0, pass_alone = 0, draw_writes = 0, draw_reads = 0; std::vector<Slot*> draw_textures;   // (the open pass's targets, as its draws had them; this draw's)
std::optional<Hw> want; int64_t issued = 0; uint32_t w_first = 0;
uint64_t pass_targets = 0, draw_targets = 0;   // (what the open pass draws into, and what this draw is to)
void push_packed_send(VkCommandBuffer, VkDescriptorUpdateTemplate t, Pushed& p) { CHECK(t == templates.begin()->second.push_tpl[0] || t); hw.desc.assign(p.packed, p.packed + p.packed_n); }
void vkCmdBindPipeline(VkCommandBuffer, int, VkPipeline p) { hw.pipeline = p; }
void vkCmdBindVertexBuffers2(VkCommandBuffer, uint32_t f, uint32_t n, const VkBuffer* b, const VkDeviceSize* o, const VkDeviceSize* z, const VkDeviceSize* s) { for (uint32_t i = 0; i < n; i++) hw.vb.b[f + i] = b[i], hw.vb.o[f + i] = o[i], hw.vb.z[f + i] = z[i], hw.vb.s[f + i] = s[i]; }
DynState dyn_of(const NvnState& s, const Targets& at) { DynState d{}; memcpy(d.v, s.viewport[0], 16), memcpy(d.v + 4, s.scissor, 16), memcpy(d.v + 8, &s.poly, 16), memcpy(d.v + 12, &s.ds, 16), memcpy(d.v + 16, s.poly_offset, 12), memcpy(d.v + 20, &s.color, 16), d.v[30] = (uint32_t)at.rt_serial, d.v[31] = s.raster_discard; return d; }
void dynamic_state_of_draw(VkCommandBuffer, const NvnState& s, const Targets& at, VkPrimitiveTopology, bool, const Program&) { hw.dyn = bound().dyn = dyn_of(s, at), bound().dyn_valid = true; }
uint32_t bind_index_at(VkCommandBuffer, const BufferRef& b, uint32_t unit, VkIndexType t) { bound().ib = {b.buffer, 0, (uint32_t)t, true}, hw.ib = b.buffer, hw.ib_offset = 0, hw.ib_type = t; return (uint32_t)(b.offset / unit); }
void issue(uint32_t first) {
    CHECK(want);
    CHECK(pass_.open && pass_targets == draw_targets);
    CHECK(hw.pipeline == want->pipeline);
    CHECK(hw.desc.size() == want->desc.size());
    CHECK(!memcmp(hw.desc.data(), want->desc.data(), hw.desc.size()));
    CHECK(!memcmp(&hw.dyn, &want->dyn, sizeof hw.dyn));
    CHECK(!want->constants || hw.constants == want->constants);
    CHECK(!(draw_reads & pass_written & ~draw_writes) && !(draw_writes & pass_read));   // (what the whole way ends a pass for)
    pass_written |= draw_writes, pass_read |= draw_reads, pass_alone |= draw_reads & ~draw_writes;
    CHECK(pass_.written == pass_written && pass_.sampled_targets == pass_read && pass_.sampled_alone == pass_alone);
    CHECK(pass_.depth_layout == depth_attachment_layout(draw_reads & 0x100, draw_writes & 0x100, pass_.depth_layout == VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL));
    for (const Slot* t : draw_textures) {   // (what it reads is up to date, and lies as it is read)
        CHECK(t->tex->touched == w_epoch && !t->tex->twin && !t->tex->scene);
        if (t->depth) CHECK(t->tex->layout == (draw_reads & draw_writes & 0x100 && t->tex == cached_targets.depth ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL));
    }
    CHECK(!memcmp(&hw.vb, &want->vb, sizeof hw.vb));
    CHECK(hw.ib == want->ib && hw.ib_type == want->ib_type && first == w_first);
    want.reset(), issued++;
}
#define COND_DRAW(x) x
void push_constants(VkCommandBuffer, const Program& p, const Targets*) {
    frame_overlap_op(p.uses_push && p.stages[0].info.uses_global_memory);
    if (!p.uses_push) return;
    CmdBound& cb = bound();
    if (cb.push_valid && cb.push_layout == p.layout && cb.push_stages == p.push_stages) return;
    hw.constants = p.layout, cb.push_valid = true, cb.push_layout = p.layout, cb.push_stages = p.push_stages;
}
VkDescriptorSet pool_set_take(const Program& p) { CHECK(!p.push); return under(50) ? 0x600 + under(1000) : 0; }
void pool_set_send(VkCommandBuffer, const Program& p, VkDescriptorSet set, VkDescriptorUpdateTemplate t, const uint8_t* data, size_t n) { CHECK(set && t == templates[&p].set_tpl && n == templates[&p].data_bytes); hw.desc.assign(data, data + n); }
void vkCmdDrawIndexed(VkCommandBuffer, uint32_t, uint32_t, uint32_t first, int32_t, uint32_t) { issue(first); }
void vkCmdDraw(VkCommandBuffer, uint32_t, uint32_t, uint32_t first, uint32_t) { hw.ib = 0, hw.ib_type = 0; issue(first); }
namespace {
#include "draw_runs.h"
}
int64_t picks = 0;
const Program* ahead_program(const NvnState& s, ProgramKind, const uint8_t*, const Targets& at) { CHECK(at.rt_serial == s.rt_serial); return picks++, translated(s); }
PipeEntry* ahead_pipeline(const Program& p, const NvnState& s, const Targets& at, VkPrimitiveTopology topo, const uint8_t types[8]) { return graphics_pipeline(const_cast<Program&>(p), s, at, topo, types); }
}   // namespace mkwvk
using namespace mkwvk;

NvnState s;
std::vector<std::unique_ptr<Program>> programs;
uint64_t next_gen = 1;
Program* mkwvk::translated(const NvnState& st) {   // (which variant of the bound program is drawn: by what its textures answer)
    Program* base = programs[st.prog.serial * 2 - 2].get();
    for (const Stage& g : base->stages)
        for (const auto& t : g.info.texture_descriptors)
            if (const uint32_t h = handle_of(st, g, t, 0); h && slots[h & 63].answer) return programs[st.prog.serial * 2 - 1].get();
    return base;
}
void put(std::vector<uint8_t>& v, const void* p, size_t n) { v.insert(v.end(), (const uint8_t*)p, (const uint8_t*)p + n); }
/// All of it from nothing, as draw() has it
Hw from_nothing(const DrawArgs& d, Program& p, bool& stand_in) {
    Hw h;
    stand_in = false;
    uint8_t types[8]{};
    h.pipeline = graphics_pipeline(p, s, cached_targets, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, types)->pipeline;
    h.constants = p.uses_push ? p.layout : 0;
    ub_prog_key = 1;
    for (const Stage& st : p.stages) {
        for (const auto& c : st.info.constant_buffer_descriptors) for (uint32_t k = 0; k < c.count; k++) { const auto b = uniform_range(s, st, c.index + k); put(h.desc, &b, 24); }
        for (const auto& c : st.info.storage_buffers_descriptors) {
            const uint64_t addr = stage_cbuf_word(s, st, c.cbuf_index, c.cbuf_offset) | (uint64_t)stage_cbuf_word(s, st, c.cbuf_index, c.cbuf_offset + 4) << 32;
            uint64_t size = stage_cbuf_word(s, st, c.cbuf_index, c.cbuf_offset + 8);
            VkDescriptorBufferInfo b{0, 0, VK_WHOLE_SIZE};
            if (addr) {
                if (st.info.native_global_bounds && c.cbuf_index != 0 && !(addr & 3)) {
                    const uint64_t end = gpu_pool_end(addr);
                    if (!(size && !stage_cbuf_word(s, st, c.cbuf_index, c.cbuf_offset + 12) && size <= end - addr)) size = std::min<uint64_t>(end - addr, 8ull << 20) & ~3ull;
                }
                const uint64_t base = addr & ~15ull, n = std::max<uint64_t>(((size + (addr - base)) + 3) & ~3ull, 16);
                const BufferRef q = place(base, n);
                b = {q.buffer, q.offset, n};
            }
            put(h.desc, &b, 24);
        }
        for (const auto& t : st.info.texture_descriptors) for (uint32_t k = 0; k < t.count; k++) {
            uint32_t table[64];
            if (is_table(t)) stage_handles(s, st, t.handle_program, t.count, table, 1);
            const uint32_t v = t.handle_is_pointer_word ? 0 : is_table(t) ? table[k] : handle_of(s, st, t, k);
            VkDescriptorImageInfo i;
            memset(&i, 0, sizeof i);
            if (!v) i.sampler = 1, i.imageView = 0xD1, i.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            else if (is_table(t)) {   // (a colour texture among them is nothing)
                const Slot& of = slots[v & 63];
                i.sampler = sampler_of(v) + (of.depth && of.tex->levels == 1 ? 50 : 0), i.imageView = of.depth ? view_of(v) : 0xD1, i.imageLayout = of.depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL;
            } else i.sampler = sampler_of(v), i.imageView = slots[v & 63].dummy ? 0xD1 : view_of(v), i.imageLayout = slots[v & 63].depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL;
            stand_in |= v && slots[v & 63].dummy;
            put(h.desc, &i, 24);
        }
    }
    ub_prog_key = 0;
    for (int b = 0; b < 16; b++) {
        h.vb.b[b] = zero_buffer, h.vb.o[b] = 0, h.vb.z[b] = 65536, h.vb.s[b] = 0;
        if (b == 15 || !s.vbuf[b].address) continue;
        const BufferRef q = lie(s.vbuf[b].address, 1);
        h.vb.b[b] = q.buffer, h.vb.o[b] = q.offset, h.vb.z[b] = s.vbuf[b].size ? s.vbuf[b].size : VK_WHOLE_SIZE, h.vb.s[b] = s.vstream[b].stride;
    }
    h.dyn = dyn_of(s, cached_targets);
    if (d.indexed) {
        const BufferRef q = lie(d.ibuf, 1);
        h.ib = q.buffer, h.ib_type = d.itype == 0 ? VK_INDEX_TYPE_UINT8_EXT : d.itype == 1 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32, w_first = (uint32_t)(q.offset / (d.itype == 0 ? 1 : d.itype == 1 ? 2 : 4));
    } else {
        w_first = (uint32_t)d.first;
    }
    return h;
}
VkCommandBuffer cmd = 9;
int64_t whole = 0;
void draw(const DrawArgs& d) {
    w_copy++;   // (in the tail what is bound is a copy of what lies there at that draw)
    Program& p = *translated(s);
    bool stand_in;
    want = from_nothing(d, p, stand_in);
    const Hw full = *want;
    draw_targets = s.rt_serial;
    RunCheck check;
    draw_writes = (uint16_t)((cached_targets.n && target_write_mask(p, s, 0) ? 1 : 0) | (s.ds.v[0] ? 0x100 : 0)), draw_reads = 0;
    draw_textures.clear();
    for (const Stage& g : p.stages)   // (which targets it reads: those bound as its textures)
        for (const auto& t : g.info.texture_descriptors) for (uint32_t k = 0; k < t.count; k++) {
            uint32_t table[64];
            if (is_table(t)) stage_handles(s, g, t.handle_program, t.count, table, 1);
            const uint32_t h = t.handle_is_pointer_word ? 0 : is_table(t) ? table[k] : handle_of(s, g, t, k);
            Slot& of = slots[h & 63];
            if (!h || of.dummy || (is_table(t) && !of.depth)) continue;
            draw_textures.push_back(&of);
            if (of.written && cached_targets.n && cached_targets.color[0] == of.tex) draw_reads |= 1;
            if ((of.written || of.depth) && cached_targets.depth == of.tex) draw_reads |= 0x100;
        }
    character_draw(s, d);
    if (RunBook& run = run_book(); run.on) {
        if (draw_run_next(cmd, s, d, run, check)) return;
        run.cur = nullptr;
    }
    whole++;
    // the whole way: bound from nothing, and the trackers as draw() leaves them
    Pass& ps = pass();
    const VkImageLayout ro = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    if (pass_targets != s.rt_serial) ps.open = false;
    const VkImageLayout held = depth_attachment_layout(draw_reads & 0x100, draw_writes & 0x100, ps.open && ps.depth_layout == ro);
    const bool feedback = held == VK_IMAGE_LAYOUT_GENERAL;
    if (ps.open && (ps.depth_layout != held || (draw_reads & ps.written & ~draw_writes) || (draw_writes & ps.sampled_targets))) ps.open = false;
    for (Slot* t : draw_textures) {   // (what the pass has to end for)
        if (t->tex->twin || t->tex->scene || (t->depth && t->tex != cached_targets.depth && t->tex->layout != ro)) ps.open = false;
        t->tex->twin = t->tex->scene = false, t->tex->touched = w_epoch;
        if (t->depth) t->tex->layout = ro;
    }
    if (!ps.open) ps = {true}, st_passes++, pass_targets = s.rt_serial, pass_written = pass_read = pass_alone = 0;
    ps.depth_layout = held, cached_targets.depth->layout = held;
    ps.sampled_targets |= draw_reads, ps.sampled_alone |= draw_reads & ~draw_writes, ps.written |= draw_writes, ps.prog = p.key;
    const VkPipelineLayout constants = hw.constants;
    hw = full, hw.constants = constants;
    push_constants(cmd, p, nullptr);
    CmdBound& cb = bound();
    cb.pipeline = full.pipeline, cb.vb = full.vb, cb.vb_valid = true, cb.dyn = full.dyn, cb.dyn_valid = true, cb.ib = {full.ib, 0, full.ib_type, d.indexed}, cb.desc.valid = true;
    Pushed& pd = pushed()[0];
    dw().prog = &p, dw().data = full.desc;
    if (p.push) pd.cmd = cmd, pd.layout = p.layout, pd.packed_n = full.desc.size(), pd.n = SIZE_MAX, memcpy(pd.packed, full.desc.data(), full.desc.size());
    else pd.cmd = 0, pd.set_cmd = cmd, pd.set_layout = p.layout;
    if (d.indexed) vkCmdDrawIndexed(cmd, 0, 0, w_first, 0, 0); else vkCmdDraw(cmd, 0, 0, w_first, 0);
    ps.draws++, st_draws++;
    uint8_t types[8]{};
    if (!feedback) draw_run_begin(cmd, s, d, p, graphics_pipeline(p, s, cached_targets, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, types), full.pipeline, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, cached_targets, draw_reads, draw_writes);
}
uint64_t address() { return (1ull << 32) + ((uint64_t)under(4) << 30) + under(1 << 12) * 256ull; }
void change_buffer(nvn_p_bind_buf& b) { b = under(12) ? nvn_p_bind_buf{address(), 64ull + under(200)} : nvn_p_bind_buf{}; }
void change(bool often) {
    const int stage = under(2);
    switch (under(often ? 60 : 9)) {
    case 0: case 1: case 2: change_buffer(s.ubo[stage][under(4)]), s.bind_gen++; break;
    case 3: case 4: s.vbuf[under(3)] = {address(), under(8) ? 1024ull + under(100) : 0ull}; break;
    case 5: s.tex[stage][under(4)] = under(15) ? (uint64_t)(under(10) ? 1 + under(20) : 21 + under(4)) | (uint64_t)(1 + under(3)) << 20 : 0, s.tex_gen[stage] = ++next_gen; break;
    case 6: change_buffer(s.ssbo[stage][under(3)]), s.ssbo_gen[stage] = ++next_gen; break;
    case 7: s.vbuf[0].address = address(), change_buffer(s.ubo[0][0]); break;
    case 8:   // (back and forth, as a scene's objects do)
        if (under(8) == 0) s.ds.v[0] ^= 1;
        break;
    case 9: s.poly.v[under(4)] = under(3); break;
    case 10: s.viewport[0][under(4)] = (float)under(3); break;
    case 11: s.blend[under(8)].v[0] = under(2); break;
    case 12: s.ds.v[0] = under(2); break;
    case 13: s.vstream[under(3)].stride = 16 + under(3) * 4; break;
    case 14: if (under(2)) s.color.v[1] = under(2); else s.chmask.v[0] = under(2); break;
    case 15: w_updates++, w_table += under(4) == 0; break;   // (the stream wrote a uniform: what is read of the game's memory moves; the lights' table now and then)
    case 16: w_view++, w_table += under(3) == 0; break;
    case 17: w_stamp++; if (under(2)) w_epoch++; break;   // (a new submission; or a mirror made anew)
    case 18: g_co_writes++; break;
    case 19: { Slot& t = slots[1 + under(20)]; t.version++, t.answer = under(6) == 0, t.written = under(5) == 0, t.depth = under(7) == 0, t.dummy = under(9) == 0, t.tex->layout = under(3) ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
               t.tex->twin = t.written && under(3) == 0, t.tex->scene = t.written && under(3) == 0, w_reg++; break; }
    case 20: w_destroy++; break;
    case 21: w_samp++; break;
    case 22: case 23: s.prog.serial = 1 + under((uint32_t)programs.size() / 2), w_prog_gen++, draw_run_bound(s.prog.serial); break;   // (as replay() at the bind: it only asks for lines)
    case 24: s.vattr[under(4)] = under(2), w_prog_gen++; break;   // (its formats: in no pipeline here, so the program's variant is the same; the run must end all the same)
    case 25: case 26: s.rt.n = 1 + under(2), s.rt.color[0] = &s.rt + under(3), s.rt_serial++, targets_serial = s.rt_serial, cached_targets.rt_serial = s.rt_serial, cached_targets.n = under(2), pass().open = false;
        cached_targets.depth = under(2) ? &depth_a : &depth_b, cached_targets.color[0] = under(2) ? &colour_a : &colour_b; break;
    case 27: pass().open = false; break;
    case 34: pass() = {true}, st_passes++, pass_targets = ~0ull; break;   // (the renderer's own, into something else)
    case 28: { CmdBound& b = bound(); switch (under(3)) { case 0: b.pipeline = 0, hw.pipeline = 1; break; case 1: b.vb_valid = false, hw.vb.b[0] = 1; break; default: b.dyn_valid = false, hw.dyn.v[0] = ~0u; } break; }   // (a clear of the renderer's own)
    case 29: pushed()[0].cmd = 0, pushed()[0].set_cmd = 0, hw.desc.clear(); break;
    case 30: g_co_tail = !g_co_tail && under(2); break;
    case 31: cmd++, pass().open = false, bound() = {}, pushed()[0].cmd = 0, pushed()[0].set_cmd = 0, hw = {}, w_recording++, draw_runs_begin_recording(); break;
    case 35: { Slot& t = slots[40 + under(8)]; if (under(2)) { if (t.depth) { if (under(4)) t.tex->layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL; t.tex->twin = under(4) == 0, pass().open = false; } } else t.version++, w_reg++; break; }   // (a shadow map drawn again, or made anew; its twin waits whatever it lies in)
    case 32: s.raster_discard = !s.raster_discard; break;
    case 33: s.ubo[0][3] = s.ubo[0][0]; break;
    default: change_buffer(s.ubo[0][0]), s.vbuf[0].address = address(); break;
    }
}
/// Another program, or another state, of a few in turn
void change_kind() {
    if (under(3)) s.prog.serial = 1 + (s.prog.serial / 4 * 4 + under(4)) % (programs.size() / 2), w_prog_gen++, draw_run_bound(s.prog.serial);
    else if (under(2)) s.blend[0].v[0] ^= 1;
    else if (under(2)) s.chmask.v[0] ^= 1;
    else s.poly.v[0] ^= 1;
}
/// A copy in a stream the recording outgrew is the same as one in the stream it went on in, by their bytes (run_same_range)
void same_ranges() {
    uint8_t one[320], two[320], three[64];   // (the bytes past an end are alike too: only the bounds say no)
    for (int i = 0; i < 320; i++) one[i] = two[i] = three[i & 63] = (uint8_t)((i & 63) * 7);
    const Cur was = cur_;
    cur_.streams = {{5, one, 256}, {6, two, 256}, {7, three, 64}}, cur_.si = 1, cur_.stream = 6, cur_.mapped = two, cur_.used = 128;
    CHECK(run_same_range(5, 32, 64, 6, 32, 64) && run_same_range(6, 32, 64, 5, 32, 64) && run_same_range(5, 200, 32, 5, 200, 32));
    CHECK(!run_same_range(5, 32, 64, 6, 48, 64) && !run_same_range(5, 32, 64, 6, 32, 32));   // (other bytes; another size)
    CHECK(!run_same_range(5, 100, 64, 6, 100, 64));    // (past what the stream in use has)
    CHECK(!run_same_range(5, 256, 64, 6, 0, 64));      // (past the old one's end)
    CHECK(!run_same_range(5, 0, 32, 9, 0, 32) && !run_same_range(9, 0, 32, 5, 0, 32) && !run_same_range(0, 0, 16, 5, 0, 16));   // (the game's memory: not to be compared)
    CHECK(!run_same_range(5, 0, 32, 7, 0, 32) && !run_same_range(5, 0, VK_WHOLE_SIZE, 6, 0, VK_WHOLE_SIZE));   // (a stream not come to yet)
    two[40] ^= 1;
    CHECK(!run_same_range(5, 32, 64, 6, 32, 64));
    cur_ = was;
}
int main(int, char**) {
    same_ranges();
    for (uint32_t i = 0; i < 14; i++) {
        for (int variant = 0; variant < 2; variant++) {
            auto p = std::make_unique<Program>();
            p->key = 100 + i, p->variant = (uint64_t)variant, p->layout = 0x7000 + i * 2 + (uint64_t)variant, p->push_stages = 1, p->uses_push = i % 3 == 0, p->push = i % 4 != 1;
            for (int n = 0; n < 2; n++) {
                Stage st;
                st.nvn_stage = n, st.vk_stage = n ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT;
                st.info.constant_buffer_descriptors = {{0, 1}, {1, 1}, {2, 1}, {3, 2}, {5, 1}};
                if (i % 2) st.info.storage_buffers_descriptors = {{0, 0x110u, 1, false}, {3, 32, 1, false}};
                if (i == 7) st.info.storage_buffers_descriptors.push_back({0, 0x120u, 1, true});   // (writes: no run)
                if (i % 4 == 3) st.info.native_global_bounds = true;
                if (i % 5 == 4) st.info.uses_global_memory = true;
                const uint32_t textures = i == 13 ? 0 : n ? 1 + i % 3 : i % 2;   // (the last has a table alone)
                for (uint32_t k = 0; k < textures; k++) { Shader::TextureDescriptor t; t.cbuf_offset = 0x20 + 8 * k; if (i == 5 && k == 1) t.cbuf_index = 4; if (i == 9 && n) t.handle_is_pointer_word = k == 1; st.info.texture_descriptors.push_back(t); if (i == 2 && n && k == 2) st.info.texture_descriptors.back().count = 2;
                    if (i == 6 && n) st.info.texture_descriptors.back().count = 3, st.info.texture_descriptors.back().has_secondary = true;   // (an array whose handles are not whole words of the state)
                    if (n && (i == 1 || i == 9) && k == 0) {   // (one table between two textures; or one before and one after)
                        Shader::TextureDescriptor h; h.handle_program = 0, h.count = i == 1 ? 64 : 8, h.is_depth = true;
                        const uint32_t storage = (uint32_t)Shader::HandleOp::Storage, index = (uint32_t)Shader::HandleOp::Index, word = (uint32_t)Shader::HandleOp::Cbuf;
                        st.info.handle_programs = {{index, storage, 0}, {word, 4, 16, index, (uint32_t)Shader::HandleOp::Add, storage, 0}};
                        st.info.texture_descriptors.insert(i == 1 ? st.info.texture_descriptors.end() : st.info.texture_descriptors.begin(), h);
                        if (i == 9) h.handle_program = 1, h.count = 5, st.info.texture_descriptors.push_back(h);
                    } }
                if (i == 13 && n) { Shader::TextureDescriptor h; h.handle_program = 0, h.count = 16, h.is_depth = true, st.info.texture_descriptors.push_back(h); st.info.handle_programs = {{(uint32_t)Shader::HandleOp::Index, (uint32_t)Shader::HandleOp::Storage, 0}}; }
                if ((i == 3 || i == 5) && n) { Shader::TextureDescriptor t; t.handle_program = 0, st.info.texture_descriptors.push_back(t); st.info.handle_programs = {{(uint32_t)Shader::HandleOp::Cbuf, 4, 16, (uint32_t)Shader::HandleOp::Immediate, 15, 7, (uint32_t)Shader::HandleOp::Storage, 0, 8}}; }
                p->stages.push_back(st);
            }
            size_t n = 0;
            for (auto& st : p->stages) { n += 6 + st.info.storage_buffers_descriptors.size(); for (auto& t : st.info.texture_descriptors) n += t.count; }
            templates[p.get()] = p->push ? DescTemplate{{0x8000 + i * 2ull + (uint64_t)variant, 0}, 0, n * 24} : DescTemplate{{0, 0}, 0x9000 + i * 2ull + (uint64_t)variant, n * 24};
            programs.push_back(std::move(p));
        }
    }
    Texture* const drawn[] = {&depth_a, &depth_b, &colour_a, &colour_b};
    for (int i = 0; i < 4; i++) slots[21 + i].tex = drawn[i], slots[21 + i].written = true, slots[21 + i].depth = i < 2;
    for (int i = 40; i < 48; i++) slots[i].written = true, slots[i].depth = i < 47, slots[i].own.format = i < 47, slots[i].own.levels = i == 42 ? 1 : 2, slots[i].answer = i == 44;   // (the shadow maps, and a colour texture among them)
    cached_targets.depth = &depth_a, cached_targets.color[0] = &colour_a, cached_targets.rt_serial = targets_serial = s.rt_serial = 1, cached_targets.width = cached_targets.height = 64;
    s.has_prog = true, s.prog.serial = 1;
    for (int st = 0; st < 2; st++) { for (int i = 0; i < 4; i++) change_buffer(s.ubo[st][i]), change_buffer(s.ssbo[st][i]); for (int i = 0; i < 4; i++) s.tex[st][i] = 1 + under(20) | 1u << 20; }
    draw_runs_begin_recording();
    const int phases[] = {30000, 400000};
    for (int phase = 0; phase < 2; phase++) {
        if (phase) for (int k = 0; k < kRunKinds; k++) run_st.all_checked[k] = 1000000, run_st.one_in[k] = 31;   // (from here on nearly every one goes the short way)
        for (int i = 0; i < phases[phase]; i++) {
            DrawArgs d;
            d.indexed = under(9) != 0, d.itype = under(20) ? 1 : 2, d.ibuf = address(), d.count = 3 + under(500), d.first = under(4);
            if (under(300) == 0) d.count = 0;
            d.base_instance = under(4) == 0;   // (a character's)
            if (d.count) draw(d);
            for (uint32_t n = under(4); n; n--) change(false);
            if (i / 1000 % 3 == 0 && under(3)) change_kind();   // (stretches where few draws are like the one before)
            if (under(7) == 0) change(true);
        }
        int64_t eq = 0, chk = 0, dif = 0, shorts = 0;
        for (int k = 0; k < kRunKinds; k++) eq += run_st.all_equal[k], chk += run_st.checked[k], dif += run_st.differ[k], shorts += run_st.drawn[k];
        printf("phase %d: %lld draws, %lld the short way (%lld with textures of their own, %lld in another state, %lld of an earlier pass), %lld compared, %lld differed\n", phase, (long long)issued, (long long)shorts, (long long)run_st.moved, (long long)run_st.restated, (long long)run_st.renewed, (long long)chk, (long long)dif);
        CHECK(!dif);
        if (phase) for (int k = 0; k < kRunWhys; k++) if (run_st.why[k]) printf("  %s: %lld\n", kRunWhy[k], (long long)run_st.why[k]);
        if (phase) for (int k = 0; k < kRunKinds; k++) printf("  kind %d: %lld\n", k, (long long)run_st.drawn[k]);
        if (phase) for (int k = 0; k < kRunKinds; k++) CHECK(run_st.drawn[k] > 3000);
        if (phase) printf("  tables: %lld, asked %lld, looked up %lld, %zu kept\n", (long long)run_st.tables, (long long)run_st.tables_asked, (long long)run_st.tables_ready, run_tables().all.size());
        if (phase) CHECK(run_st.tables_asked * 2 < run_st.tables * 3 && run_st.tables_asked < run_st.tables && run_st.tables_ready * 2 < run_st.tables);
        if (phase) CHECK(run_st.moved > 500 && run_st.restated > 500 && run_st.unread > 500 && run_st.read > 500);
        CHECK(chk > 1000);
    }
    CHECK(issued == st_draws && w_scene > 0 && w_follows > 0);
    puts("OK");
}
