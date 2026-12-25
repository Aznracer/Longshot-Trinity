"""RX_VK_DEPTH_TWIN (Longshot Trinity): a depth target the game reads as numbers over the same storage (Hyrule Field's 640 x 360 one, read
as R16G16_UINT) has its texels copied to the texture it is read from once, at the game's barrier after it was drawn, or before the first
read where that texture was not made yet. gpu/vk/vk_texture.cpp's functions, cut from it, on stand-ins that count the copies.

python -I -B tests/test_depth_twin.py [--cxx clang++]
"""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from srccut import between, block  # noqa: E402

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]

SHIM = r"""
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <string>
#include <unordered_map>
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan_core.h>
constexpr int NVN_FORMAT_RG16UI = 0x14;
using VmaAllocation = void*;
struct Texture {
    uint32_t id; uint64_t gpu; uint32_t width, height, depth = 1, levels = 1, layers = 1; VkFormat format; int nvn_format = 0;
    uint64_t first_render_frame = 0; bool astc = false, bc = false, image_empty = true, uploaded = false; VkImage image = (VkImage)(uintptr_t)1;
    int copies = 0;
};
static std::unordered_multimap<uint64_t, Texture*> by_gpu;
static bool on = true;
static const char* getenv_twin(const char*) { return on ? "1" : "0"; }
#define getenv getenv_twin
static bool env_value_off(const char* e) { return *e == '0'; }
static bool is_depth_format(VkFormat f) { return f == VK_FORMAT_D32_SFLOAT; }
static bool create_device_buffer(uint64_t, int, VkBuffer& b, VmaAllocation&) { b = (VkBuffer)(uintptr_t)2; return true; }
static void logf(const char*, ...) {}
static void texture_transition_layout(VkCommandBuffer, Texture*, VkImageLayout) {}
static std::string rec;
static uint64_t frame_no = 5;
static void full_barrier(VkCommandBuffer, const char*) { rec += 'b'; }
static uint32_t from_w, to_w;
static void vkCmdCopyImageToBuffer(VkCommandBuffer, VkImage, VkImageLayout, VkBuffer, uint32_t, const VkBufferImageCopy* c) { rec += 'r', from_w = c->imageExtent.width; }
static void vkCmdCopyBufferToImage(VkCommandBuffer, VkBuffer, VkImage, VkImageLayout, uint32_t, const VkBufferImageCopy* c) { rec += 'w', to_w = c->imageExtent.width; }
static void texture_written(Texture* t, const char*) { t->copies++; }
"""

DRIVER = r"""
static int bad = 0;
#define CHECK(x) do { if (!(x)) printf("line %d: %s\n", __LINE__, #x), bad = 1; } while (0)
static Texture* add(Texture* t) { by_gpu.emplace(t->gpu, t); return t; }
static void drop(Texture* t) { for (auto it = by_gpu.begin(); it != by_gpu.end(); ++it) if (it->second == t) { by_gpu.erase(it); return; } }
int main() {
    VkCommandBuffer c = nullptr;
    Texture depth{1, 0x1000, 640, 360, 1, 1, 1, VK_FORMAT_D32_SFLOAT}, twin{2, 0x1000, 640, 360, 1, 1, 1, VK_FORMAT_R16G16_UINT, 0x14},
        target{3, 0x1000, 640, 360, 1, 1, 1, VK_FORMAT_R8G8B8A8_UNORM}, big{4, 0x2000, 2560, 1440, 1, 1, 1, VK_FORMAT_D32_SFLOAT},
        bigtwin{5, 0x2000, 2560, 1440, 1, 1, 1, VK_FORMAT_R16G16_UINT, 0x14};
    target.first_render_frame = 7;
    add(&depth), add(&twin), add(&target), add(&big), add(&bigtwin);
    depth_twin_flush(c);
    CHECK(rec.empty() && !depth_twin_pending(&twin));   // (nothing drawn)
    for (int i = 0; i < 50; i++) depth_twin_note(&depth, 0, 0);   // (a pass's end at every mesh draw)
    CHECK(rec.empty() && depth_twin_pending(&twin) && !depth_twin_pending(&target) && !depth_twin_pending(&depth));
    depth_twin_flush(c);
    CHECK(rec == "brbwb" && twin.copies == 1 && !target.copies && from_w == 640 && to_w == 640 && twin.uploaded && !twin.image_empty);
    depth_twin_flush(c);
    CHECK(twin.copies == 1 && !depth_twin_pending(&twin));   // (once)
    // the twin gone, and made again after the barrier: copied before its first read, and only then
    drop(&twin), depth_twin_note(&depth, 0, 0), depth_twin_flush(c), depth_twin_flush(c);
    CHECK(rec == "brbwb");
    Texture again{6, 0x1000, 640, 360, 1, 1, 1, VK_FORMAT_R16G16_UINT, 0x14};
    add(&again);
    CHECK(depth_twin_pending(&again));
    depth_twin_read(c, 0x9999);
    CHECK(!again.copies);
    depth_twin_read(c, 0x1000);
    CHECK(again.copies == 1 && !depth_twin_pending(&again));
    // (v0.8.92) the lights' shadow maps drawn between the barrier and that read do not push it out, nor cost a copy or a lookup
    Texture lights[20];
    drop(&again), depth_twin_note(&depth, 0, 0), depth_twin_flush(c);
    for (int i = 0; i < 20; i++)
        lights[i] = Texture{100u + i, 0x10000u + 0x100u * i, 384, 384, 1, 1, 1, VK_FORMAT_D32_SFLOAT}, add(&lights[i]),
        depth_twin_note(&lights[i], 0, 0), depth_twin_flush(c);
    Texture third{7, 0x1000, 640, 360, 1, 1, 1, VK_FORMAT_R16G16_UINT, 0x14};
    add(&third);
    depth_twin_flush(c);
    CHECK(!third.copies && depth_twin_pending(&third));   // (looked for once, at its own barrier: the read sees to it)
    depth_twin_read(c, 0x1000);
    CHECK(third.copies == 1 && !depth_twin_pending(&third));
    depth_twin_note(&depth, 0, 0), depth_twin_flush(c);
    CHECK(third.copies == 2);   // (drawn anew: at the barrier again)
    drop(&third), add(&again);
    // the depth target gone before its copy, a big one, another level: nothing
    depth_twin_note(&depth, 0, 0), drop(&depth), depth_twin_flush(c);
    CHECK(again.copies == 1 && !depth_twin_pending(&again));
    depth_twin_note(&big, 0, 0), depth_twin_flush(c);
    CHECK(!bigtwin.copies && !depth_twin_pending(&bigtwin));
    add(&depth), depth_twin_note(&depth, 1, 0), depth_twin_note(&depth, 0, 1), depth_twin_flush(c);
    CHECK(again.copies == 1);
    return bad;
}
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default="clang++")
    a = ap.parse_args()
    texture = (ROOT / "gpu/vk/vk_texture.cpp").read_text(encoding="utf-8")
    draw = (ROOT / "gpu/vk/vk_draw.cpp").read_text(encoding="utf-8")
    replay = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")
    twin = between(texture, "namespace {\nbool depth_twin_on() {", "namespace {\nstd::atomic<int64_t> st_pass_relaxed")
    with tempfile.TemporaryDirectory() as tmp:
        src, exe = Path(tmp) / "t.cpp", Path(tmp) / "t"
        src.write_text(SHIM + twin + DRIVER, encoding="utf-8")
        subprocess.run([a.cxx, "-std=c++20", "-O1", str(src), "-o", str(exe)], check=True)
        if subprocess.run([str(exe)]).returncode:
            raise SystemExit("FAIL: a depth picture's copy for the game's reads")
    if "if (ps.depth_tex && (ps.written & (1u << 8))) depth_twin_note(" not in block(draw, "void end_pass(VkCommandBuffer cmd) {"):
        raise SystemExit("FAIL: end_pass does not note the depth it drew")
    if draw.count("depth_twin_read(cmd, twin_to_read), twin_to_read = 0;") != 2:
        raise SystemExit("FAIL: a draw or a dispatch does not have the depth copied before it reads it")
    # (v0.8.92: every way a descriptor's texture is found asks, the memo's hits and misses too; v0.8.90 asked in the last alone)
    build = block(draw, "void build_descriptors(const NvnState& s, const Program& p) {")
    if build.count("twin_to_read = ") != 4 or build.count("depth_twin_pending(") != 4:
        raise SystemExit("FAIL: a texture bound without a look at its depth still to be copied")
    memo = between(build, "if (tm_mode == 1 && !is_table) {", "uint32_t prev_handle = 0;")
    if not 0 < memo.find("depth_twin_pending(hr.sampled_tex)") < memo.find("texture_view_of(handle, vt, ViewUse::Sample") < memo.find("depth_twin_pending(tex)"):
        raise SystemExit("FAIL: the descriptors' memo binds a depth's twin as it is")
    barrier = between(replay, "        case NOP_BARRIER: {", "        // ---- work ----")
    if not 0 <= barrier.find("end_pass(cmd);") < barrier.find("depth_twin_flush(cmd);") < barrier.find("game_fragment_barrier(cmd, bits)"):
        raise SystemExit("FAIL: the game's barrier does not copy the depths drawn before it")
    print("PASS: a depth picture's texels reach the texture the game reads them from: once, at its barrier, or before the first read")


if __name__ == "__main__":
    main()
