"""vk_texture.cpp's texels_hand_over (Longshot Trinity v1.5.1), cut from the source: a level handed over in pieces to the helpers is laid out as one laid out whole is, for every block height,
texel sizes 1 to 16, odd widths and heights that end inside a GOB block, storage that ends with the last row, and bytes gathered in a scratch. Broken variants are caught."""
import argparse
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RUN_ALL_ARGS = ["--cxx", "{cxx}"]
FIXTURE = r'''
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <span>
#include "texel_pool.h"
#include "texture_tiles.h"
using namespace mkwvk;
typedef struct VmaAllocation_T* VmaAllocation;
struct Staging { void* buffer = nullptr; uint64_t offset = 0; uint8_t* data = nullptr; VmaAllocation allocation = nullptr; };
static void die(const char* what, int line) { printf("line %d: %s\n", line, what), fflush(stdout), _Exit(1); }
#define CHECK(x) do { if (!(x)) die(#x, __LINE__); } while (0)
/// (texdecode's, in plain words: x and y of a byte inside its GOB of 64 x 8 as the Switch 2 orders it, GOBs in columns of 1 << tile_h, columns side by side)
static void plain(uint8_t* out, const uint8_t* src, uint64_t src_n, uint64_t row, uint32_t height, uint32_t tile_h) {
    const uint64_t gobs = (row + 63) / 64;
    for (uint32_t y = 0; y < height; y++)
        for (uint64_t x = 0; x < row; x++) {
            const uint64_t block = (y / 8) >> tile_h, in = (y / 8) & ((1u << tile_h) - 1), gob = ((block * gobs + x / 64) << tile_h) + in, bx = x % 64, by = y % 8;
            const uint64_t at = gob * 512 + (by & 3) * 16 + (by >> 2) * 128 + (bx >> 4 & 1) * 64 + (bx >> 5) * 256 + (bx & 15);
            CHECK(at < src_n);
            out[y * row + x] = src[at];
        }
}
static std::atomic<int> pieces, refused;
static texel_pool::Pool* texel_helpers() {
    static texel_pool::Pool p(3, [](texel_pool::Job& j) {
        pieces++;
        if (!texture_tiles::unswizzle({j.out, j.out_n}, {j.src, j.src_n}, (uint64_t)j.width * j.bpb, j.height, j.tile_h)) refused++, plain(j.out, j.src, j.src_n, (uint64_t)j.width * j.bpb, j.height, j.tile_h);
        CHECK((uint64_t)(uintptr_t)j.memory == 77);
    }, nullptr);
    return p.ready() ? &p : nullptr;
}
@HANDOVER@
int main() {
    std::mt19937 rng(3);
    int split = 0;
    for (int k = 0; k < 260; k++) {
        const uint32_t tile_h = k % 6, bpb = 1u << (k % 5), width = 1 + rng() % (k % 9 ? 700 : 2100), height = 1 + rng() % (k % 9 ? 900 : 2300);
        const uint64_t row = (uint64_t)width * bpb, row_bytes = (row + 63) / 64 * (512ull << tile_h);
        const uint32_t rows_per = 8u << tile_h, rows = (height + rows_per - 1) / rows_per;
        std::vector<uint8_t> storage(row_bytes * rows), whole(row * height), out(row * height + 64, 0xCD), scratch;
        for (size_t i = 0; i + 4 <= storage.size(); i += 4) { const uint32_t v = rng(); std::memcpy(&storage[i], &v, 4); }
        plain(whole.data(), storage.data(), storage.size(), row, height, tile_h);
        const uint8_t* src = storage.data();
        if (k % 4 == 1) scratch = storage, src = scratch.data();
        Staging st{nullptr, 4096, out.data(), (VmaAllocation)(uintptr_t)77};
        const int before = pieces;
        const bool taken = texels_hand_over(st, whole.size(), src, storage.size(), scratch, bpb, width, height, 1, tile_h, 0, row_bytes);
        CHECK(taken == (whole.size() >= texel_pool::kLeast));
        if (!taken) continue;
        CHECK(k % 4 != 1 || scratch.empty());
        texel_helpers()->finish();
        split += pieces - before > 1;
        CHECK(!std::memcmp(out.data(), whole.data(), whole.size()));
        for (int i = 0; i < 64; i++) CHECK(out[whole.size() + i] == 0xCD);   // (nothing past its end)
    }
    CHECK(split > 20);
    printf("%d pieces, %d levels in several, %d by the plain way\nok\n", (int)pieces, split, (int)refused);
}
'''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default="clang++")
    cxx = shutil.which(ap.parse_args().cxx)
    if not cxx:
        raise SystemExit("no C++ compiler")
    text = (ROOT / "gpu/vk/vk_texture.cpp").read_text(encoding="utf-8")
    a = text.index("bool texels_hand_over(")
    cut = text[a:text.index("\n}\n", a) + 3]
    broken = [("the pieces' rows", "h = per == rows ? height : std::min(height - a * rows_per, per * rows_per)", "h = per * rows_per"), ("each piece's place in the storage", "(uint64_t)a * row_bytes, j.src_n", "(uint64_t)a * out_row, j.src_n"),
              ("gathered bytes left behind", "if (gathered) j.own = std::move(scratch), j.src = j.own.data();", "if (gathered) j.own.clear();"), ("each piece's place in the copy", "st.data + a * out_row", "st.data + a * row_bytes")]
    with tempfile.TemporaryDirectory(prefix="texel-pieces-") as tmp:
        def run(i, body):
            d = Path(tmp) / str(i)
            d.mkdir()
            (d / "t.cpp").write_text(FIXTURE.replace("@HANDOVER@", body), encoding="utf-8")
            subprocess.run([cxx, "-std=c++20", "-O1", "-g", "-fsanitize=address", "-mssse3", "-pthread", "-I", str(ROOT / "gpu/vk"), str(d / "t.cpp"), "-o", str(d / "t")], check=True, timeout=120)
            r = subprocess.run([str(d / "t")], capture_output=True, text=True, timeout=120)
            return r.returncode == 0 and r.stdout.endswith("ok\n"), r.stdout + r.stderr[:1500]
        good, said = run("good", cut)
        print(said, end="")
        if not good:
            raise SystemExit(1)
        for i, (what, old, new) in enumerate(broken):
            assert cut.count(old) == 1, what
            if run(i, cut.replace(old, new))[0]:
                raise SystemExit("not caught: " + what)
    print("PASS: levels laid out in pieces as whole, and %d broken variants caught" % len(broken))


if __name__ == "__main__":
    main()
