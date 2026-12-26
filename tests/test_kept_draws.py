"""The draws never left out of a frame (gpu/vk/kept_draws.h, vk_draw.cpp may_be_left_out): a character's and one over the whole picture get their pipeline at
once, and a character's new textures are not put off. The real functions with stand-ins, each rule broken, and where they are called. No GPU, no game."""
import argparse
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))
from srccut import block

CODE = r"""
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include "kept_draws.h"
#define CHECK(x) do { if (!(x)) { printf("FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)
namespace kept_draws = mkwvk::kept_draws;
struct nvn_p_bind_buf { uint64_t addr = 0; uint32_t size = 0; };
struct nvn_va_st { uint32_t fmt = 0; };
struct NvnState { nvn_p_bind_buf ubo[2][16]{}; int nvattr = 0; nvn_va_st vattr[16]{}; };
struct DrawArgs { bool mesh = false, indexed = true; uint64_t indirect = 0; int64_t count = 3000; };
struct Targets { int n = 1; uint32_t width = 2560, height = 1440; bool kept = true; };
struct Program { uint64_t key = 7; };
bool targets_persistent(const Targets& at) { return at.kept; }
int lines = 0;
void logf(const char*, ...) { lines++; }
enum VkShaderStageFlagBits { VK_SHADER_STAGE_VERTEX_BIT = 1, VK_SHADER_STAGE_FRAGMENT_BIT = 16, VK_SHADER_STAGE_COMPUTE_BIT = 32 };
%CODE%
int main(int argc, char** argv) {
    const int mode = argc > 1 ? atoi(argv[1]) : 3;
    NvnState link;   // (a mesh with 60 bones)
    link.nvattr = 8, link.ubo[0][3] = {0x1000, 60 * 48}, link.vattr[6].fmt = 5;
    NvnState behind = link;   // (the scene's buffer at 3, the bones at 4)
    behind.ubo[0][3] = {0x1000, 16960}, behind.ubo[0][4] = {0x2000, 20 * 48};
    NvnState rock;
    rock.nvattr = 5, rock.ubo[0][3] = {0x1000, 256};
    NvnState stale = rock;    // (bones left at 4 by the draw before, and no joint)
    stale.nvattr = 7, stale.ubo[0][4] = {0x2000, 20 * 48};
    const DrawArgs d;
    Targets at;
    const Program p;
    CHECK(character_draw(link, d) == ((mode & 1) != 0) && character_draw(behind, d) == ((mode & 1) != 0));
    CHECK(!character_draw(rock, d) && !character_draw(stale, d));
    DrawArgs mesh = d, loose = d, screen = d, four = d;
    mesh.mesh = true, loose.indexed = false, screen.count = 3, four.count = 6;
    CHECK(!character_draw(link, mesh) && !character_draw(link, loose));
    NvnState none = link;
    none.ubo[0][3] = {0, 60 * 48};
    CHECK(!character_draw(none, d));
    none.ubo[0][3] = {0x1000, 0};
    CHECK(!character_draw(none, d));
    CHECK(may_be_left_out(link, d, at, p) == !(mode & 1));
    CHECK(may_be_left_out(rock, d, at, p));                                                       // (a rock: a frame late)
    CHECK(may_be_left_out(rock, screen, at, p) == !(mode & 2) && may_be_left_out(rock, four, at, p) == !(mode & 2));
    Targets small = at, made = at, depth = at;
    small.width = 512, made.kept = false, depth.n = 0;
    CHECK(may_be_left_out(rock, screen, small, p) && may_be_left_out(rock, screen, depth, p));    // (a shadow, a small picture)
    DrawArgs many = screen;
    many.indirect = 0x5000;
    CHECK(may_be_left_out(rock, many, at, p));
    CHECK(!may_be_left_out(rock, d, made, p) && !may_be_left_out(link, d, made, p));              // (nothing there to show in its place)
    const int before = lines;
    for (int i = 0; i < 100; i++) (void)may_be_left_out(link, d, at, p);
    CHECK(lines <= before + 6);
    draw_of_character = false;
    CHECK(texture_stage(VK_SHADER_STAGE_FRAGMENT_BIT) == VK_SHADER_STAGE_FRAGMENT_BIT && texture_stage(VK_SHADER_STAGE_COMPUTE_BIT) == VK_SHADER_STAGE_COMPUTE_BIT);
    draw_of_character = true;
    CHECK(texture_stage(VK_SHADER_STAGE_FRAGMENT_BIT) == VK_SHADER_STAGE_COMPUTE_BIT);
    puts("OK");
}
"""
BROKEN = {
    "bones left by another draw": ("bones_at_4 && joint_at_6 && attributes >= 7", "bones_at_4"),
    "any buffer a palette": ("size >= 48 && size % 48 == 0", "size >= 48"),
    "the scene's buffer hides the bones": (" || (bones_at_4 && joint_at_6 && attributes >= 7)", ""),
    "a small picture kept too": ("width >= 640 && height >= 360", "true"),
    "a depth pass kept too": ("colours >= 1 && ", ""),
    "a character left out": ("if (!character && !((kept_draws_mode()", "if (!((kept_draws_mode()"),
    "what has no earlier picture left out": ("if (!targets_persistent(at)) return false;", ""),
}


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--cxx", default=shutil.which("clang++") or shutil.which("g++") or "c++")
    a = ap.parse_args()
    draw = (ROOT / "gpu/vk/vk_draw.cpp").read_text(encoding="utf-8")
    header = (ROOT / "gpu/vk/kept_draws.h").read_text(encoding="utf-8")
    fn = block(draw, "void draw(VkCommandBuffer cmd, NvnState& s, const DrawArgs& d) {")
    assert "const bool may_skip = !always_wait && may_be_left_out(s, d, at, p) && !writes_memory(p);" in fn
    assert "!quick_pipeline(*pe, p, s, at, topo, !may_skip)" in fn, "one not left out asks the driver's cache at once"
    assert fn.index("draw_of_character = character_draw(s, d);") < fn.index("build_descriptors(s, p);")
    textures = block(draw, "void build_descriptors(const NvnState& s, const Program& p) {")
    assert "st.vk_stage != VK_SHADER_STAGE_COMPUTE_BIT;" not in textures and textures.count("texture_stage(st.vk_stage) != VK_SHADER_STAGE_COMPUTE_BIT") == 2
    code = "\n".join(block(draw, m) for m in ("int kept_draws_mode() {", "bool character_draw(const NvnState& s, const DrawArgs& d) {",
                                              "bool may_be_left_out(const NvnState& s, const DrawArgs& d, const Targets& at, const Program& p) {"))
    code += "\nthread_local bool draw_of_character = false;\n" + draw[draw.index("VkShaderStageFlagBits texture_stage("):].split("\n", 1)[0]
    with tempfile.TemporaryDirectory(prefix="kept-draws-") as d:
        def run(body, head, modes=(3,)):
            (Path(d) / "kept_draws.h").write_text(head, encoding="utf-8")
            src, exe = Path(d) / "t.cpp", Path(d) / ("t.exe" if sys.platform == "win32" else "t")
            src.write_text(CODE.replace("%CODE%", body), encoding="utf-8")
            subprocess.run([a.cxx, "-std=c++20", "-O1", "-w", "-I", d, str(src), "-o", str(exe)], check=True)
            for m in modes:
                import os
                r = subprocess.run([str(exe), str(m)], capture_output=True, text=True, timeout=60, env={**os.environ, "RX_VK_KEEP_DRAWS": str(m)})
                if r.returncode or r.stdout != "OK\n":
                    return "mode %d: %s" % (m, r.stdout)
            return ""

        why = run(code, header, (0, 1, 2, 3))
        assert not why, why
        for what, (old, new) in BROKEN.items():
            assert code.count(old) + header.count(old) == 1, what
            assert run(code.replace(old, new), header.replace(old, new)), "not caught: " + what
    print("PASS: the draws never left out of a frame, and %d broken variants caught" % len(BROKEN))


if __name__ == "__main__":
    main()
