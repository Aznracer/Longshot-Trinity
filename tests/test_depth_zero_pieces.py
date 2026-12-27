#!/usr/bin/env python3
"""A depth texture's storage looked at a piece of 64 KB at a time (Longshot Trinity v1.4.2, gpu/vk/vk_texture.cpp RX_VK_DEPTH_ZERO): the loop cut from the source says "all
zero" exactly when the storage is, stops at the first piece that is not, and never reads a unit that has no memory yet (on the PS5 the read would give it some)."""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HEAD = r'''
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
static std::vector<uint8_t> store;
static std::vector<uint8_t> bare;   // (a unit of the storage without memory)
static uint64_t base, pieces, copied;
static int bad;
#define CHECK(c) do { if (!(c)) bad++, printf("line %d: %s\n", __LINE__, #c); } while (0)
static bool guest_untouched(uint64_t gpu, uint64_t n) {
    CHECK(n && n <= 65536 && gpu / 65536 == (gpu + n - 1) / 65536);
    return bare[gpu / 65536 - base / 65536];
}
static const uint8_t* guest_bytes(uint64_t gpu, uint64_t n, std::vector<uint8_t>&) {
    CHECK(!bare[gpu / 65536 - base / 65536]);
    pieces++, copied += n;
    return store.data() + (gpu - base);
}
struct { uint64_t gpu; bool uploaded, gpu_written; } tex;
static int dz_on = 1;
static bool wrote;
template <class T> static uint64_t gpu_wrote_into(const T&) { return wrote ? 7 : 0; }
static bool all_zero(uint64_t total) {
'''
TAIL = r'''
    return zero;
}
int main() {
    srand(7);
    int zeros = 0, not_zeros = 0;
    for (int k = 0; k < 3000; k++) {
        const uint64_t total = 1 + rand() % (20 * 65536);
        base = tex.gpu = (1ull << 40) + (uint64_t)(rand() % 40) * 512;
        store.assign(total, 0), bare.assign(total / 65536 + 3, 0);
        for (auto& b : bare) b = rand() % 3 == 0;
        uint64_t first = total;
        if (rand() % 3)
            for (int n = 1 + rand() % 3; n; n--) {
                const uint64_t at = rand() % 4 ? rand() % total : total - 1;
                if (!bare[(base + at) / 65536 - base / 65536]) store[at] = 1 + rand() % 255, first = std::min(first, at);
            }
        const bool want = first == total;
        pieces = copied = 0;
        CHECK(all_zero(total) == want);
        if (!want) CHECK(copied <= first + 65536);   // (nothing past the piece that says no)
        ++(want ? zeros : not_zeros);
    }
    CHECK(zeros > 500 && not_zeros > 500);
    printf("%d storages of zeros, %d with something\n", zeros, not_zeros);
    // (v1.4.8: what others left in a heap of render targets is not looked at, unless something of the GPU's is known to be there, or it was uploaded before)
    for (int k = 0; k < 64; k++) {
        store.assign(200000, 1), bare.assign(8, 0), pieces = 0;
        dz_on = k & 1 ? 2 : 1, tex.uploaded = k & 2, tex.gpu_written = k & 4, wrote = k & 8;
        base = tex.gpu = k & 16 ? (1ull << 40) + 4096 : 0x40000000;
        const bool left = dz_on == 2 && (k & 16) && !(k & 14);
        CHECK(all_zero(200000) == left && (pieces == 0) == left);
    }
    return bad != 0;
}
'''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default="c++")
    a = ap.parse_args()
    src = (ROOT / "gpu/vk/vk_texture.cpp").read_text(encoding="utf-8")
    i = src.index("            static thread_local std::vector<uint8_t> zs;\n")
    loop = src[i:src.index("            if (zero) {\n", i)]
    # (and the helper: only storage over 1 TB, on the console, both ends of the piece asked)
    h = src[src.index("bool guest_untouched(uint64_t gpu, uint64_t n) {"):]
    h = h[:h.index("\n}\n")]
    assert "if (gpu < (1ull << 40)) return false;" in h and "hos_ps5_unit_untouched((uintptr_t)p + n - 1)" in h
    assert src.count("guest_untouched(tex.gpu") == 2, "the check, and the rows gathered for the unpacking"
    with tempfile.TemporaryDirectory() as d:
        def run(text):
            c, exe = Path(d) / "t.cpp", Path(d) / "t"
            c.write_text(HEAD + text + TAIL, encoding="utf-8")
            subprocess.run([a.cxx, "-std=c++20", "-O1", "-fsanitize=address,undefined", "-o", str(exe), str(c)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=80)
            return r.returncode, r.stdout
        rc, out = run(loop)
        print(out[-600:], end="")
        if rc:
            return 1
        for old, new in (("if (guest_untouched(tex.gpu + at, n)) continue;", ""), ("65536 - (tex.gpu + at) % 65536", "65536"), ("for (; i < n && !acc; i++) acc |= q[i];", ""),
                         (" && !gpu_wrote_into(tex)", ""), (" && !tex.gpu_written", ""), ("tex.gpu >= (1ull << 40) && ", "")):
            assert loop.count(old) == 1, old
            if not run(loop.replace(old, new))[0]:
                print("NOT CAUGHT: " + old)
                return 1
    print("PASS: a depth texture's storage looked at in pieces, 6 broken variants caught")
    return 0


if __name__ == "__main__":
    sys.exit(main())
