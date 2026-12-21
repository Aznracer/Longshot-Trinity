#!/usr/bin/env python3
"""The game's BC textures to 4096 and the size caps' totals (gpu/vk/vk_texture.cpp, Longshot Trinity v0.8.66).

capped_note compiled from the source beside a stand-in for logf and fed textures: each counted once by its GPU address and format
(made again after eviction: the same one); the ASTC, BC and "kept whole" totals and their MB; a line at the 1st, 2nd, 5th, 10th and
every 10th of a kind. In the source: the BC loop by RX_VK_TEX_MAX_DIM_BC, 4096 on the console and never under RX_VK_TEX_MAX_DIM,
RX_VK_TEX_MAX_DIM elsewhere; what RX_VK_TEX_MAX_DIM alone would have left reckoned by the old rule; decoded ASTC still by
RX_VK_TEX_MAX_DIM; the memory-short caps not counted."""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def cut(src, start):
    i = src.index(start)
    j = src.index("\n}\n", i) + 3
    return src[i:j]


HARNESS = r'''
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>
static std::vector<std::string> lines;
static void logf(const char* f, ...) {
    char b[1024];
    va_list a;
    va_start(a, f);
    vsnprintf(b, sizeof b, f, a);
    va_end(a);
    lines.push_back(b);
}
FN
#define MB (1ull << 20)
int main() {
    int bad = 0;
    // a 3072 BC3 texture kept whole (the old cap left it at 1536: 12 MB against 3): BC kept whole 1, 9 MB more
    capped_note(0x1000, 0x50, false, 0, 0, 0, false, 0, 0, 9 * MB, 2048, 4096);
    // the same one made again after eviction: not counted again, no line
    capped_note(0x1000, 0x50, false, 0, 0, 0, false, 0, 0, 9 * MB, 2048, 4096);
    // an ASTC 4096 decoded: capped at 2048 (85 MB as RGBA8 at full size, 21 kept)
    capped_note(0x2000, 0x8b, true, 1, 85 * MB, 21 * MB, false, 0, 0, 0, 2048, 4096);
    // an 8192 BC texture over 4096 too: capped, 64 MB full, 16 kept
    capped_note(0x3000, 0x50, false, 0, 0, 0, true, 64 * MB, 16 * MB, 0, 2048, 4096);
    // under every cap: nothing
    capped_note(0x4000, 0x50, false, 0, 0, 0, false, 0, 0, 0, 2048, 4096);
    if (lines.size() != 3) printf("lines: %zu, want 3\n", lines.size()), bad++;
    const std::string& last = lines.back();
    for (const char* want : {"ASTC over 2048: 1 (21 MB as RGBA8, 85 at full size", "BC over 4096: 1 (16 MB, 64 at full size)",
                             "between 2048 and 4096: 1, 9 MB more than at 2048"})
        if (last.find(want) == std::string::npos) printf("missing \"%s\" in: %s\n", want, last.c_str()), bad++;
    // nine more BC kept whole: lines at the 2nd, 5th and 10th only
    lines.clear();
    for (uint64_t i = 0; i < 9; i++) capped_note(0x10000 + i * 0x100, 0x50, false, 0, 0, 0, false, 0, 0, 1 * MB, 2048, 4096);
    if (lines.size() != 3) printf("lines over 10: %zu, want 3\n", lines.size()), bad++;
    if (lines.empty() || lines.back().find("between 2048 and 4096: 10, 18 MB more") == std::string::npos)
        printf("the 10th: %s\n", lines.empty() ? "" : lines.back().c_str()), bad++;
    // the same address in another format: another texture
    lines.clear();
    capped_note(0x1000, 0x51, false, 0, 0, 0, false, 0, 0, 1 * MB, 2048, 4096);
    if (lines.size() != 0) printf("the 11th told\n"), bad++;
    printf(bad ? "FAILED\n" : "ok\n");
    return bad != 0;
}
'''


def main():
    bad = []
    src = (ROOT / "gpu/vk/vk_texture.cpp").read_text()
    fn = cut(src, "void capped_note(")
    with tempfile.TemporaryDirectory() as d:
        c = Path(d) / "t.cpp"
        c.write_text(HARNESS.replace("FN", fn))
        exe = Path(d) / "t"
        r = subprocess.run(["c++", "-std=c++17", "-O1", "-Wall", "-o", str(exe), str(c)], capture_output=True, text=True)
        if r.returncode:
            print(r.stderr[-3000:])
            bad.append("the harness did not build")
        else:
            r = subprocess.run([str(exe)], capture_output=True, text=True)
            sys.stdout.write(r.stdout)
            if r.returncode:
                bad.append("capped_note's totals")

    create = src[src.index("Texture* create(const Key& key"):]
    create = create[:create.index("if (!texture_size_ok(")]
    m = re.search(r"static const uint32_t bc_max_dim = \[&\] \{(.*?)\}\(\);", create, re.S)
    if not m:
        bad.append("no RX_VK_TEX_MAX_DIM_BC")
    else:
        b = m.group(1)
        if not re.search(r"#ifdef __PROSPERO__\s*const uint32_t def = std::max\(max_dim, 4096u\);\s*#else\s*const uint32_t def = max_dim;", b):
            bad.append("RX_VK_TEX_MAX_DIM_BC: 4096 on the console, never under RX_VK_TEX_MAX_DIM; RX_VK_TEX_MAX_DIM elsewhere")
        if 'getenv("RX_VK_TEX_MAX_DIM_BC")' not in b:
            bad.append("RX_VK_TEX_MAX_DIM_BC not read")
    if "(std::max(x.width, x.height) >> x.skip) > bc_max_dim" not in create:
        bad.append("the game's BC textures not under RX_VK_TEX_MAX_DIM_BC")
    if "(std::max(x.width, x.height) >> skip_bc_old) > max_dim" not in create:
        bad.append("what RX_VK_TEX_MAX_DIM alone would have left not reckoned")
    astc_loop = "bytes_at(x.skip) > skip_from &&\n               (std::max(x.width, x.height) >> x.skip) > max_dim)"
    if astc_loop not in create:
        bad.append("decoded ASTC no longer under RX_VK_TEX_MAX_DIM")
    a, p, n = create.index("const uint32_t skip_astc = x.skip;"), create.find("x.pressed = true"), create.index("capped_note(t->gpu")
    if not (create.index(astc_loop) < a < p < n):
        bad.append("the ASTC cap's levels not taken before the memory-short ones")
    if bad:
        for x in bad:
            print("test_ps5_bc_cap:", x)
        return 1
    print("test_ps5_bc_cap: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
