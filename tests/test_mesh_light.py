"""RX_VK_MESH_LIGHT, RX_VK_COND_LIGHT and RX_VK_COMPUTE_BARRIER (Longshot Trinity): a mesh draw's compute steps and a render
condition's with no drain of the GPU, and a full barrier after dispatches alone that waits for them alone (gpu/vk/vk_draw.cpp
fallback_light_begin, light_steps_end, pass_resumes, cond_gpu_eval; gpu/vk/vk_texture.cpp's barrier state).

The functions are cut from the sources and run on a recorder of the barriers and dispatches, with the same draw begun in
each state a command buffer can be in: which barrier comes first, whether the pass goes on without one after the steps, and
that what comes later still waits. The shader's checked-in SPIR-V is compared with its source's hash, and made again where
glslang is on the PATH.

python -I -B tests/test_mesh_light.py [--cxx clang++] [--glslang glslangValidator] [--write]
"""
import argparse
import hashlib
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from srccut import between, block  # noqa: E402

RUN_ALL_ARGS = ["--cxx", "{cxx}", "--glslang", "{glslang}"]
ROOT = Path(__file__).resolve().parents[1]
SHADER = ROOT / "gpu/vk/shaders/mesh_begin.comp"
HEADER = ROOT / "gpu/vk/shaders/mesh_begin_comp_spv.h"
COMMAND = "glslangValidator -V --target-env vulkan1.3 --vn MESH_BEGIN_COMP_SPV"

SHIM = r'''
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>
#include <vulkan/vulkan_core.h>
#define SW_UNUSED
static thread_local uint64_t work_epoch = 1;
static thread_local bool other_work_since_barrier = false;
static thread_local bool beside_dispatch_since_barrier = true;
@NOTES@
struct { bool conditional_rendering = true; } dev;
static thread_local bool compute_barriers = false;
static void barrier_reason_note(const char*, int) {}
static std::vector<std::string> rec;
static std::vector<VkMemoryBarrier2> bars;
static bool in_full = false;
#define vkCmdPipelineBarrier2(c, d) (note_work(), bars.push_back((d)->pMemoryBarriers[0]), rec.push_back(\
    (d)->pMemoryBarriers[0].srcStageMask == VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT ? "FULL" : in_full ? "compute" : "step"))
#define vkCmdEndRendering(c) (note_work(), rec.push_back("end"))
#define vkCmdDispatch(c, x, y, z) (note_dispatch(), rec.push_back("dispatch"))
#define vkCmdBindPipeline(c, b, p) ((void)0)
#define vkCmdPushConstants(c, l, s, o, n, p) (std::memcpy(&pushed, p, n))
struct { uint64_t header, count, groups; } pushed;
struct GprofSpan { GprofSpan(VkCommandBuffer, const char*) { in_full = true; } ~GprofSpan() { in_full = false; } };
static bool env_on(const char*) { return false; }
static void logf(const char*, ...) {}
static std::atomic<int64_t> st_barriers_made, st_barriers_left_out, st_pass_relaxed;
static thread_local VkCommandBuffer last_barrier_cmd = VK_NULL_HANDLE, last_frag_cmd = VK_NULL_HANDLE;
static thread_local uint64_t last_barrier_epoch = 0, last_frag_epoch = 0;
struct Texture {};
struct Targets {
    VkImageView color_view[8]{}, depth_view = VK_NULL_HANDLE;
    Texture* depth = nullptr;
    VkImageLayout depth_layout = VK_IMAGE_LAYOUT_UNDEFINED;
    int n = 1;
    uint32_t width = 1920, height = 1080;
    bool has_block_images = false;
};
struct Pass {
    bool open = false, has_block_images = false;
    VkImageView color[8]{}, depth = VK_NULL_HANDLE;
    VkImageLayout depth_layout = VK_IMAGE_LAYOUT_UNDEFINED;
    int n = 0;
    uint32_t width = 0, height = 0;
    uint16_t sampled_targets = 0, sampled_alone = 0, written = 0;
    int draws = 0;
};
static Pass the_pass;
static Pass& pass() { return the_pass; }
struct DrawArgs { uint64_t indirect = 0; };
struct FallbackBuffers { uint64_t records_address = 0x1000; };
struct BufferRef { VkBuffer buffer = VK_NULL_HANDLE; uint64_t offset = 0; explicit operator bool() const { return buffer; } };
static BufferRef gpu_buffer_bind(uint64_t a, uint64_t, bool) { return {(VkBuffer)(uintptr_t)0x100000, a}; }
static uint64_t fallback_buffer_address(VkBuffer b) { return (uint64_t)(uintptr_t)b; }
static uint32_t mesh_count_word() { return 0; }
static VkBuffer mesh_ring = (VkBuffer)(uintptr_t)0x900000;
static bool mesh_ring_slot(uint32_t, uint64_t* off, uint64_t* start) { *off = 48, *start = 48; return true; }
static thread_local VkBuffer mesh_conv_buf = VK_NULL_HANDLE;
static thread_local uint64_t mesh_conv_off = 0;
static thread_local int mesh_light = 1;
static std::atomic<int64_t> st_mesh_light[3];
static struct { bool push_valid = true; } the_bound;
static auto& bound() { return the_bound; }
static VkPipeline mesh_begin_pipeline(VkPipelineLayout*) { return (VkPipeline)(uintptr_t)1; }
namespace Shader::Backend::SPIRV { static bool MeshFallbackCounters() { return false; } static bool mesh_fallback_global_attributes = false; }
static void end_pass(VkCommandBuffer cmd) {
    if (!pass().open) return;
    vkCmdEndRendering(cmd);
    pass().open = false, pass().depth_layout = VK_IMAGE_LAYOUT_UNDEFINED;
}
'''

DRIVER = r'''
static void open_pass(VkCommandBuffer cmd, const Targets& at) {   // (begin_pass's start: its barrier, then the pass)
    const bool resumes = pass_resumes(cmd, at, 0);
    if (!resumes) pass_start_barrier(cmd);
    note_work(), rec.push_back("begin");
    Pass& p = pass();
    p.open = true, p.depth = at.depth_view, p.depth_layout = at.depth_layout, p.n = at.n, p.width = at.width, p.height = at.height;
    std::copy(std::begin(at.color_view), std::end(at.color_view), p.color);
    { Pass& ps = p; ps.draws = 0; @KEEP@ }
}
/// draw_hazards while no pass is open, and clear_after_draws
static void hazards(VkCommandBuffer cmd, uint16_t samples, uint16_t writes) {
    const Pass& ps = pass();
    auto check = [&]() -> uint16_t { @HAZARD@ return writes; };
    check();
}
static void draw(uint16_t samples = 0, uint16_t writes = 0) { note_work(), rec.push_back("draw"); Pass& p = pass(); p.draws++, p.sampled_targets |= samples, p.sampled_alone |= samples & ~writes, p.written |= writes; }
static bool foliage(VkCommandBuffer cmd, const Targets& at, bool task = true, uint64_t indirect = 0x40) {
    FallbackBuffers f; DrawArgs d; d.indirect = indirect;
    LightSteps l;
    if (!fallback_light_ready(cmd, f, d, at, l)) return false;
    end_pass(cmd);
    fallback_light_begin(cmd, l);
    vkCmdDispatch(cmd, 1, 1, 1);
    if (task) { mesh_step_done(cmd); vkCmdDispatch(cmd, 1, 1, 1); }
    light_steps_end(cmd, l.clean);
    return true;
}
static void condition(VkCommandBuffer cmd) {
    const bool cond_light = true;
    @CONDITION@
    vkCmdDispatch(cmd, 1, 1, 1);
    light_steps_end(cmd, clean, VK_ACCESS_2_CONDITIONAL_RENDERING_READ_BIT_EXT);
}
static std::string took() { std::string s; for (auto& r : rec) s += (s.empty() ? "" : " ") + r; rec.clear(); return s; }
static int bad = 0;
static void want(const char* what, const std::string& got, const char* expected) {
    if (got != expected) printf("%s:\n  got      %s\n  expected %s\n", what, got.c_str(), expected), bad = 1;
}
int main() {
    const VkCommandBuffer a = (VkCommandBuffer)(uintptr_t)8, b = (VkCommandBuffer)(uintptr_t)16;
    Targets scene, other; Texture depth;
    scene.color_view[0] = (VkImageView)(uintptr_t)1, scene.depth_view = (VkImageView)(uintptr_t)2, scene.depth = &depth;
    scene.depth_layout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    other = scene, other.color_view[0] = (VkImageView)(uintptr_t)3;
    #define STEPS "step dispatch step dispatch step dispatch step"
    // in the middle of a pass: no drain, and the pass goes on with none
    open_pass(a, scene), draw(), took(), bars.clear();
    foliage(a, scene), open_pass(a, scene), draw();
    want("within a pass", took(), "end " STEPS " begin draw");
    if (bars.size() != 4 || bars[0].srcStageMask != (VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT) || bars[0].srcAccessMask ||
        bars[1].srcStageMask != VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT || bars[1].srcAccessMask != VK_ACCESS_2_SHADER_WRITE_BIT ||
        !(bars[2].dstStageMask & VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT) || !(bars[2].dstAccessMask & VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT) ||
        bars[3].dstStageMask != VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT || bars[3].srcAccessMask != VK_ACCESS_2_SHADER_WRITE_BIT)
        printf("the steps' barriers\n"), bad = 1;
    for (const VkMemoryBarrier2& m : bars)   // (what RADV flushes the targets' caches for)
        if (m.dstAccessMask & (VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_MEMORY_READ_BIT))
            printf("a step's barrier names the targets\n"), bad = 1;
    if (pushed.header != 0x1000 || pushed.count != 0x100040 || pushed.groups != 0x900030 || mesh_conv_off != 48 || the_bound.push_valid)
        printf("what the first step is told\n"), bad = 1;
    // two in a row, and the direct draw
    foliage(a, scene, false, 0), open_pass(a, scene), draw(), foliage(a, scene), open_pass(a, scene), draw();
    want("two in a row", took(), "end step dispatch step dispatch step begin draw end " STEPS " begin draw");
    if (st_mesh_light[0] != 3 || st_mesh_light[1]) printf("the counts\n"), bad = 1;
    // the pass after goes to other targets: its own barrier
    foliage(a, scene), open_pass(a, other), draw();
    want("then other targets", took(), "end " STEPS " FULL begin draw");
    // the draw's own targets are not the open pass's: the pixels it may read were just drawn
    foliage(a, scene), open_pass(a, scene), draw();
    want("from other targets", took(), "end FULL " STEPS " begin draw");
    // the depth begins to be read: another layout
    Targets ro = scene; ro.depth_layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    foliage(a, ro), open_pass(a, ro), draw();
    want("another depth layout", took(), "end FULL " STEPS " begin draw");
    foliage(a, ro), open_pass(a, scene), draw();
    want("another depth layout at the pass", took(), "end " STEPS " FULL begin draw");
    // a dispatch of the game's before it, with no barrier known since
    end_pass(a), vkCmdDispatch(a, 1, 1, 1), took();
    foliage(a, scene), open_pass(a, scene), draw();
    want("after a dispatch", took(), "FULL " STEPS " begin draw");
    // right after the game's full barrier: no second one, before or after the steps
    end_pass(a), full_barrier(a, ""), took();
    foliage(a, scene), open_pass(a, scene), draw();
    want("after the game's barrier", took(), STEPS " begin draw");
    // something recorded between the steps and the pass (an upload's copy): the pass waits for it
    foliage(a, scene), note_other_work(), open_pass(a, scene), draw();
    want("a copy after the steps", took(), "end " STEPS " FULL begin draw");
    // the steps are work a later barrier of the game's still covers
    foliage(a, scene), open_pass(a, scene), draw(), end_pass(a), took();
    full_barrier(a, "");
    want("the game's barrier later", took(), "FULL");
    // another command buffer: the draw before on the records may be in the one before
    foliage(b, scene), open_pass(b, scene), draw();
    want("another command buffer", took(), "FULL " STEPS " begin draw");
    // a condition within a pass: no drain, and the pass goes on; two in a row, and one before a mesh draw
    condition(b), open_pass(b, scene), draw();
    want("a condition", took(), "end dispatch step begin draw");
    if (!(bars.back().dstAccessMask & VK_ACCESS_2_CONDITIONAL_RENDERING_READ_BIT_EXT)) printf("the condition's reader\n"), bad = 1;
    condition(b), condition(b), foliage(b, scene), open_pass(b, scene), draw();
    want("two conditions and a mesh draw", took(), "end dispatch step dispatch step " STEPS " begin draw");
    condition(b), foliage(b, other), open_pass(b, other), draw();
    want("a condition, then a mesh draw elsewhere", took(), "end dispatch step FULL " STEPS " begin draw");
    condition(b), open_pass(b, scene), draw();
    want("a condition, then a pass elsewhere", took(), "end dispatch step FULL begin draw");
    end_pass(b), vkCmdDispatch(b, 1, 1, 1), took(), condition(b), open_pass(b, scene), draw();
    want("a condition after a dispatch", took(), "FULL dispatch step begin draw");
    end_pass(b), full_barrier(b, ""), took(), condition(b), foliage(b, scene), open_pass(b, scene), draw();
    want("a condition after the game's barrier", took(), "dispatch step " STEPS " begin draw");
    // what the pass's draws before the steps wrote or sampled is remembered: a draw that reads it, or writes what they read, waits
    end_pass(b), open_pass(b, scene), draw(0, 0x101), took();
    condition(b), hazards(b, 0, 1), open_pass(b, scene), draw(0, 1);
    want("no hazard", took(), "end dispatch step begin draw");
    if (pass().written != 0x101 || pass().draws != 2) printf("the pass gone on with forgot its draws\n"), bad = 1;
    condition(b), hazards(b, 0x100, 1), open_pass(b, scene), draw(0x100, 1);
    want("a draw that samples the depth they wrote", took(), "end dispatch step FULL begin draw");
    condition(b), hazards(b, 0, 0x101), open_pass(b, scene), draw(0, 0x101);
    want("a draw that writes the depth they sampled", took(), "end dispatch step FULL begin draw");
    // the draw's targets were reopened without a barrier: the old open pass is not taken for one again later
    end_pass(b), took(), open_pass(b, scene), draw();
    want("a pass begun again later", took(), "FULL begin draw");
    // dispatches alone since a full barrier are waited for alone; with a draw, a copy or a hand-made barrier among them, all is
    compute_barriers = true;
    end_pass(b), full_barrier(b, ""), vkCmdDispatch(b, 1, 1, 1), took(), bars.clear(), full_barrier(b, "");
    want("after a dispatch alone", took(), "compute");
    if (bars[0].srcStageMask != VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT || bars[0].dstStageMask != VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT ||
        bars[0].dstAccessMask & (VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT)) printf("the dispatches' barrier\n"), bad = 1;
    vkCmdDispatch(b, 1, 1, 1), full_barrier(b, ""), full_barrier(b, "");
    want("and again", took(), "dispatch compute");
    vkCmdDispatch(b, 1, 1, 1), note_other_work(), full_barrier(b, "");
    want("with a copy", took(), "dispatch FULL");
    open_pass(b, scene), draw(), end_pass(b), vkCmdDispatch(b, 1, 1, 1), full_barrier(b, "");
    want("with a pass", took(), "begin draw end dispatch FULL");
    vkCmdDispatch(b, 1, 1, 1), full_barrier(a, ""), full_barrier(b, "");
    want("on another command buffer", took(), "dispatch FULL FULL");
    open_pass(b, scene), draw(), foliage(b, scene), full_barrier(b, "");
    want("after steps within a pass", took(), "begin draw end " STEPS " FULL");
    compute_barriers = false, open_pass(b, scene), took();
    // level 2 names no writes between the steps, and does at the end
    mesh_light = 2, bars.clear();
    foliage(b, scene);
    if (bars.size() != 4 || bars[1].srcAccessMask || bars[2].srcAccessMask || !bars[3].srcAccessMask) printf("level 2\n"), bad = 1;
    mesh_light = 0;
    if (foliage(b, scene)) printf("off is not off\n"), bad = 1;
    return bad;
}
'''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default="clang++")
    ap.add_argument("--glslang", default="glslangValidator")
    ap.add_argument("--write", action="store_true")
    a = ap.parse_args()
    digest = hashlib.sha256(SHADER.read_bytes().replace(b"\r\n", b"\n")).hexdigest()
    first = f"// mesh_begin.comp sha256 {digest} (tests/test_mesh_light.py --write: {COMMAND})\n"
    glslang = shutil.which(a.glslang)
    if glslang:
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "o.h"
            subprocess.run([glslang, *COMMAND.split()[1:], str(SHADER), "-o", str(out)], check=True, stdout=subprocess.DEVNULL)
            made = first + out.read_text(encoding="utf-8")
        if a.write:
            HEADER.write_text(made, encoding="utf-8", newline="\n")
        words = lambda t: re.findall(r"0x[0-9a-f]{8}", t)   # noqa: E731
        if words(made) != words(HEADER.read_text(encoding="utf-8")):
            print("note: this glslang makes other words than the checked-in header's")
    if not HEADER.read_text(encoding="utf-8").startswith(first):
        raise SystemExit("FAIL: mesh_begin_comp_spv.h is not mesh_begin.comp's: run with --write")

    draw = (ROOT / "gpu/vk/vk_draw.cpp").read_text(encoding="utf-8")
    texture = (ROOT / "gpu/vk/vk_texture.cpp").read_text(encoding="utf-8")
    lean = (ROOT / "gpu/vk/draw_overhead_lean.h").read_text(encoding="utf-8")
    work = (ROOT / "gpu/vk/vk_work.h").read_text(encoding="utf-8")
    # (up to the barriers' own way out, barrier_lean.h: here they go to the model as they are)
    notes = between(work, "inline void note_work() {", "/// (v1.4.5, RX_VK_BARRIER_LEAN")
    for name, note in (("vkCmdDispatch", "note_dispatch"), ("vkCmdDispatchIndirect", "note_dispatch"), ("vkCmdPipelineBarrier2", "note_work"),
                       ("vkCmdFillBuffer", "note_other_work"), ("vkCmdEndRendering", "note_work"), ("vkCmdDraw", "note_work")):
        if f"#define {name}(...) (::mkwvk::{note}()," not in work:
            raise SystemExit(f"FAIL: vk_work.h: {name} is not counted by {note}")
    begin = block(draw, "void begin_pass(VkCommandBuffer cmd, const Targets& at")
    keep = block(begin, "if (resumes) {\n        const PassResume& r")
    hazard = block(block(draw, "uint16_t draw_hazards("), "if (!ps.open) {")
    if "if (!pass().open) pass_resume_drop();" not in block(draw, "void clear_after_draws("):
        raise SystemExit("FAIL: a clear does not wait for the draws before some steps")
    condition = between(block(draw, "bool cond_gpu_eval(VkCommandBuffer cmd"), "const bool within = cond_light", "vkCmdBindPipeline")
    code = "\n".join([
        SHIM.replace("@NOTES@", notes),
        "namespace draw_overhead_lean {", block(lean, "[[gnu::always_inline]] inline bool pass_targets_eq("), "}",
        block(texture, "void full_barrier(VkCommandBuffer cmd, const char* why) {"),
        between(texture, "bool barrier_clean(VkCommandBuffer cmd) {", "// (Longshot Trinity) A depth target's twin"),
        block(texture, "void pass_start_barrier(VkCommandBuffer cmd) {"),
        between(draw, "struct PassResume {", "void begin_pass(VkCommandBuffer cmd, const Targets& at"),
        between(draw, "/// One step before the next: compute, and its indirect arguments.", "bool fallback_record(VkCommandBuffer cmd, Program& p"),
        DRIVER.replace("@CONDITION@", condition).replace("@KEEP@", keep).replace("@HAZARD@", hazard)])
    with tempfile.TemporaryDirectory() as tmp:
        src, exe = Path(tmp) / "t.cpp", Path(tmp) / "t"
        src.write_text(code, encoding="utf-8")
        includes = [f"-I{p}" for p in (ROOT / "deps/Vulkan-Headers/include", ROOT / "third_party/Vulkan-Headers/include") if p.is_dir()]
        subprocess.run([a.cxx, "-std=c++20", "-O1", *includes, str(src), "-o", str(exe)], check=True)
        if subprocess.run([str(exe)]).returncode:
            raise SystemExit("FAIL: a mesh draw's light steps")
    if "const bool resumes = pass_resumes(cmd, at, depth_clear_aspect);" not in begin or "} else if (!resumes) {" not in begin:
        raise SystemExit("FAIL: begin_pass does not ask pass_resumes")
    print("PASS: a mesh draw's compute steps: no drain within a pass, one where anything else came before, and what follows waits")


if __name__ == "__main__":
    main()
