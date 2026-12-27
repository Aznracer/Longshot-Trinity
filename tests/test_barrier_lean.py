"""gpu/vk/barrier_lean.h (Longshot Trinity v1.4.5, RX_VK_BARRIER_LEAN): what the console's driver is asked for by a barrier made lean, beside the same one as it was, over
random recordings. The driver's rules (PS5_Mesa's radv_cmd_buffer.c: radv_stage_flush, radv_src_access_flush, radv_dst_access_flush, for a barrier that names no image) are
modelled here. A lean barrier waits for all the plain one waits for; its shaders' caches are new; the colour and depth caches are flushed unless nothing was drawn, cleared or
copied since they last were; and the GPU's L2 is written back and dropped where memory was written past it, towards the host, and in any command buffer that is not the
recording's own. vk_work.h's list of commands is checked against what each writes."""
import argparse
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

MODEL = r'''
#include "barrier_lean.h"
#include <cstdio>
#include <cstring>
#include <random>
using namespace mkwvk::barrier_lean;
enum : uint32_t { CS = 1, PS = 2, VS = 4, CB = 8, CBM = 16, DB = 32, DBM = 64, L2 = 128, L2M = 256, SC = 512, VC = 1024 };
constexpr VkAccessFlags2 kAllWrites = VK_ACCESS_2_SHADER_WRITE_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                      VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_HOST_WRITE_BIT;
constexpr VkAccessFlags2 kAllReads = VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT | VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_UNIFORM_READ_BIT |
                                     VK_ACCESS_2_INPUT_ATTACHMENT_READ_BIT | VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT |
                                     VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_HOST_READ_BIT |
                                     VK_ACCESS_2_CONDITIONAL_RENDERING_READ_BIT_EXT;
uint32_t stage_flush(VkPipelineStageFlags2 s) {
    uint32_t f = 0;
    if (s & (VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT | VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT)) f |= CS;
    if (s & (VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT |
             VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT | VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT | VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT)) f |= PS;
    else if (s & (VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT)) f |= VS;
    return f;
}
uint32_t src_flush(VkAccessFlags2 a) {   // (no image is named: every write goes past L2, to memory)
    if (a & VK_ACCESS_2_MEMORY_WRITE_BIT) a |= kAllWrites;
    if (a & VK_ACCESS_2_SHADER_WRITE_BIT) a |= VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    uint32_t f = 0;
    if (a & VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT) f |= L2;
    if (a & VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT) f |= CB | CBM | L2;
    if (a & VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT) f |= DB | DBM | L2;
    if (a & VK_ACCESS_2_TRANSFER_WRITE_BIT) f |= CB | CBM | DB | DBM | L2;
    return f;
}
uint32_t dst_flush(VkAccessFlags2 a, bool noncoherent) {   // (noncoherent: rb_noncoherent_dirty, an image drawn to past L2)
    if (a & VK_ACCESS_2_MEMORY_READ_BIT) a |= kAllReads;
    if (a & VK_ACCESS_2_SHADER_READ_BIT) a |= VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    uint32_t f = 0;
    if (a & VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT) f |= SC;
    if (a & VK_ACCESS_2_UNIFORM_READ_BIT) f |= VC | SC;
    if (a & (VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_INPUT_ATTACHMENT_READ_BIT | VK_ACCESS_2_TRANSFER_READ_BIT)) f |= VC | L2M | (noncoherent ? L2 : 0);
    if (a & VK_ACCESS_2_SHADER_STORAGE_READ_BIT) f |= SC;
    if (a & (VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT)) f |= VC | L2M | (noncoherent ? L2 : 0);
    if (a & VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT) f |= CB | CBM;
    if (a & VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT) f |= DB | DBM;
    return f;
}
uint32_t asked(const VkDependencyInfo& d, bool noncoherent) {
    uint32_t f = 0;
    for (uint32_t i = 0; i < d.memoryBarrierCount; i++) f |= stage_flush(d.pMemoryBarriers[i].srcStageMask) | src_flush(d.pMemoryBarriers[i].srcAccessMask) | dst_flush(d.pMemoryBarriers[i].dstAccessMask, noncoherent);
    for (uint32_t i = 0; i < d.bufferMemoryBarrierCount; i++)
        f |= stage_flush(d.pBufferMemoryBarriers[i].srcStageMask) | src_flush(d.pBufferMemoryBarriers[i].srcAccessMask) | dst_flush(d.pBufferMemoryBarriers[i].dstAccessMask, noncoherent);
    return f;
}
#define CHECK(x) do { if (!(x)) return std::printf("mode %d, step %d: %s (plain %#x, lean %#x)\n", mode, step, #x, plain, got), 1; } while (0)
int main() {
    std::mt19937 r(5);
    const auto under = [&](uint32_t n) { return r() % n; };
    const VkCommandBuffer mine = (VkCommandBuffer)8, upload = (VkCommandBuffer)16, other = (VkCommandBuffer)24;
    long kept = 0, bare = 0, all = 0;
    for (int mode = 0; mode <= 2; mode++) {
        Slots slots;
        slots.begin(mode, true, mine, upload);
        struct Truth { bool memory = true, targets = true; } truth[2];   // (since that command buffer's last barrier over everything)
        for (int step = 0; step < 400000; step++) {
            const uint32_t pick = under(100);
            const int which = pick < 70 ? 0 : pick < 90 ? 1 : 2;
            const VkCommandBuffer cmd = which == 0 ? mine : which == 1 ? upload : other;
            if (under(3000) == 0) { slots.begin(mode, true, mine, upload), truth[0] = truth[1] = {}; continue; }
            if (under(500) == 0) { slots.note_all(), truth[0] = truth[1] = {}; continue; }   // (a library's own work)
            switch (under(6)) {
            case 0: slots.note(cmd, true, false); if (which < 2) truth[which].memory = true; continue;            // (a copy between buffers)
            case 1: slots.note(cmd, false, true); if (which < 2) truth[which].targets = true; continue;           // (a pass)
            case 2: slots.note(cmd, true, true); if (which < 2) truth[which] = {true, true}; continue;            // (a copy to an image)
            default: break;                                                                                       // (dispatches, draws within a pass: nothing to note)
            }
            VkMemoryBarrier2 b{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
            b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT, b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
            const uint32_t kind = under(6);
            bool host = false;
            if (kind == 3) {   // (after dispatches alone)
                b.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, b.srcAccessMask = VK_ACCESS_2_SHADER_WRITE_BIT;
                b.dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT | VK_ACCESS_2_UNIFORM_READ_BIT | VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_2_TRANSFER_READ_BIT;
            } else if (kind == 4) {   // (towards the host)
                b.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT, b.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT, host = true;
            } else if (kind == 5) {   // (a copy's, said on purpose)
                b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            }
            VkBufferMemoryBarrier2 bb{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2};
            bb.srcStageMask = b.srcStageMask, bb.dstStageMask = b.dstStageMask, bb.srcAccessMask = b.srcAccessMask, bb.dstAccessMask = b.dstAccessMask;
            VkImageMemoryBarrier2 im{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
            im.oldLayout = VK_IMAGE_LAYOUT_GENERAL, im.newLayout = under(2) ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
            VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            const bool buffer = under(5) == 0, image = under(8) == 0;
            if (buffer) d.bufferMemoryBarrierCount = 1, d.pBufferMemoryBarriers = &bb;
            else d.memoryBarrierCount = 1, d.pMemoryBarriers = &b;
            if (image) d.imageMemoryBarrierCount = 1, d.pImageMemoryBarriers = &im;
            const bool noncoherent = under(20) == 0;
            const Truth was = which < 2 ? truth[which] : Truth{};
            Lean l;
            const VkDependencyInfo* const to = lean(&d, cmd, slots, l);
            const uint32_t plain = asked(d, noncoherent), got = asked(*to, noncoherent);
            CHECK((got & (CS | PS | VS | SC | VC | L2M)) == (plain & (CS | PS | VS | SC | VC | L2M)));                  // (the same waits, the same shader caches)
            CHECK(!(got & ~(plain | CB | CBM | DB | DBM)));
            CHECK(to->imageMemoryBarrierCount == d.imageMemoryBarrierCount && to->pImageMemoryBarriers == d.pImageMemoryBarriers);
            if (mode < 2 || was.targets) CHECK((got & (CB | CBM | DB | DBM)) == (plain & (CB | CBM | DB | DBM)));       // (what was drawn is written out)
            if (mode == 0 || was.memory || host || which == 2 || kind == 5 || noncoherent) CHECK((got & L2) == (plain & L2));   // (what went past L2 is seen)
            else {
                CHECK(!(got & L2));
                kept++;
            }
            if (mode == 2 && which < 2 && !was.memory && !was.targets && !host && kind < 3) {
                CHECK(!(got & (CB | CBM | DB | DBM)));
                bare++;
            }
            all++;
            if (which < 2) {
                if (!buffer && (b.srcStageMask & VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT)) truth[which] = {false, false};
                if (image && im.oldLayout != im.newLayout) truth[which].targets = true;   // (the driver may clear or expand its metadata)
            }
        }
    }
    std::printf("%ld barriers, %ld kept L2, %ld the targets' caches too\n", all, kept, bare);
    return kept > 1000 && bare > 100 ? 0 : 2;
}
'''
BROKEN = {
    "L2 kept after a copy": ("if (!mode || !src || s.memory) return as_is;", "if (!mode || !src) return as_is;"),
    "L2 kept towards the host": ("    if ((dst_stages & VK_PIPELINE_STAGE_2_HOST_BIT) || (dst & (VK_ACCESS_2_HOST_READ_BIT | VK_ACCESS_2_HOST_WRITE_BIT))) return as_is;\n", ""),
    "a copy's own barrier made lean": ("        return as_is;   // (a copy's, the host's: said on purpose)\n", "        ;\n"),
    "the targets' caches left alone after a pass": ("if (mode >= 2 && !s.targets) {", "if (mode >= 2) {"),
    "another command buffer's barriers": ("            if (s.cmd == cmd && cmd) return &s;\n        return nullptr;", "            if (s.cmd == cmd && cmd) return &s;\n        return &e[0];"),
    "a layout's change forgotten": ("    if (meta) s.targets = true;\n", ""),
    "a buffer's barrier settles nothing but its own": ("    for (uint32_t i = 0; i < d->memoryBarrierCount; i++) settles |= whole(", "    settles = nm + nb;\n    for (uint32_t i = 0; i < 0; i++) settles |= whole("),
    "a new recording begins as the last ended": ("e[0] = Since{cmd}, e[1] = Since{upload};", "e[0].cmd = cmd, e[1].cmd = upload;"),
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--headers", required=True, help="the Vulkan headers' include folder")
    ap.add_argument("--cxx", default=shutil.which("clang++") or shutil.which("g++") or "c++")
    a = ap.parse_args()
    head = (ROOT / "gpu/vk/barrier_lean.h").read_text(encoding="utf-8")

    def run(d, name, text):
        w = Path(d) / name
        w.mkdir()
        (w / "barrier_lean.h").write_text(text, encoding="utf-8")
        (w / "t.cpp").write_text(MODEL, encoding="utf-8")
        exe = w / ("t.exe" if sys.platform == "win32" else "t")
        subprocess.run([a.cxx, "-std=c++20", "-O1", "-w", "-I", str(w), "-I", a.headers, str(w / "t.cpp"), "-o", str(exe)], check=True)
        return subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)

    with tempfile.TemporaryDirectory() as d:
        r = run(d, "good", head)
        print(r.stdout.strip())
        assert r.returncode == 0, "the barriers (%d)" % r.returncode
        for i, (what, (old, new)) in enumerate(BROKEN.items()):
            text = head.replace("    const uint32_t nm = d->memoryBarrierCount, nb = d->bufferMemoryBarrierCount;\n", "").replace("    Since& s = *at;\n", "    Since& s = *at;\n    const uint32_t nm = d->memoryBarrierCount, nb = d->bufferMemoryBarrierCount;\n", 1)
            assert text.count(old) == 1, what
            assert run(d, "b%d" % i, text.replace(old, new)).returncode, "not caught: " + what
    # (every command of vk_work.h that writes past the shaders is noted, by what it writes)
    work = (ROOT / "gpu/vk/vk_work.h").read_text(encoding="utf-8")
    want = {"true, false": "CopyBuffer FillBuffer UpdateBuffer CopyQueryPoolResults WriteBufferMarkerAMD", "false, true": "BeginRendering EndRendering ClearAttachments",
            "true, true": "CopyBufferToImage CopyImageToBuffer CopyImage BlitImage ResolveImage ClearColorImage ClearDepthStencilImage"}
    noted = set()
    for flags, names in want.items():
        for n in names.split():
            line = re.search(r"^#define vkCmd%s\(\.\.\.\) .*$" % n, work, re.M).group(0)
            assert "lean_note<%s>" % flags in line, n
            noted.add(n)
    assert len(re.findall(r"lean_note<(?:true|false), (?:true|false)>\(MKWVK_CMD0", work)) == len(noted)
    assert re.search(r"^#define vkCmdPipelineBarrier2\(\.\.\.\) .*lean_barrier\(__VA_ARGS__\)\)$", work, re.M)
    rec = (ROOT / "gpu/vk/vk_recorder.h").read_text(encoding="utf-8")
    assert "    if (k == B_DIRECT) g_direct_work++;\n" in rec and "direct != slots.direct) slots.direct = direct, slots.note_all();" in work, "a library's own work"
    print("PASS: lean barriers, and %d broken variants caught" % len(BROKEN))


if __name__ == "__main__":
    main()
