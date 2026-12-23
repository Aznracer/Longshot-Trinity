#!/usr/bin/env python3
"""Which textures went (Longshot Trinity v0.8.75, from PC Longshot 4.3's #4274): vk_texture.cpp's gone_note and texture_still_resolved
beside a full log of what went when. A texture that went since a look at it is never taken as there, over the 16 bits of the numbers and
of the generations wrapping; one that did not is, but for the rare two that share a slot. And TexGetMemo's exact look with it."""
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))
from srccut import between, block  # noqa: E402

CPP = r'''
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <vector>
static uint64_t destroy_gen = 1;
struct Texture { uint32_t id; };
GONE
MEMO
int main() {
    std::mt19937 r(3);
    const auto n = [&](uint32_t k) { return r() % k; };
    std::vector<uint32_t> log{0, 0};   // (what went at each generation)
    std::map<uint32_t, uint64_t> went;
    uint64_t all_at = 0;
    struct Look { uint32_t id; uint64_t since; };
    std::vector<Look> looks(400);   // (the last ten kept long: past what 16 bits of generations tell)
    uint32_t next_id = 1;
    std::vector<uint32_t> live;
    static TexGetMemo memo;
    std::map<uint32_t, Texture> textures;
    long yes = 0, no = 0, spare = 0, wrong = 0, hits = 0;
    const auto key = [](uint32_t k) { TexGetKey t{}; t.gpu = 0x1000ull * k, t.width = 64, t.height = 64, t.depth = 1, t.levels = 1; return t; };
    std::map<uint32_t, uint32_t> at_key;   // (the texture each address has now)
    for (long step = 0; step < 3000000; step++) {
        if (n(3) == 0) {   // (one made, at an address of its own or of one that went)
            const uint32_t k = 1 + n(1500);
            if (!at_key.count(k)) { const uint32_t id = next_id; next_id += 1 + (n(50) == 0 ? n(4000) : 0); textures[id] = {id}, at_key[k] = id; }
        }
        if (n(4) == 0 && !at_key.empty()) {
            auto it = at_key.lower_bound(1 + n(1500));
            if (it != at_key.end()) { gone_note(it->second), log.push_back(it->second), went[it->second] = destroy_gen; textures[it->second].id = 0; at_key.erase(it); }
        }
        if (n(200000) == 0) gone_note(kGoneAll), log.push_back(kGoneAll), all_at = destroy_gen;
        Look& l = looks[n(400)];
        if (l.id) {
            const auto w = went.find(l.id);
            const bool gone = all_at > l.since || (w != went.end() && w->second > l.since);
            const bool says = texture_still_resolved(l.id, l.since, destroy_gen);
            if (says && gone) wrong++;
            else if (says) yes++;
            else if (gone) no++;
            else spare++;
        }
        if (n(3) == 0 && !at_key.empty() && (&l < &looks[390] || !l.id || n(300) == 0)) { auto it = at_key.lower_bound(1 + n(1500)); if (it != at_key.end()) l = {it->second, destroy_gen}; }
        {   // (the memo: what it gives is the texture at that address now)
            const uint32_t k = 1 + n(n(4) ? 100 : 1500);
            Texture* got = memo.lookup_exact(key(k), destroy_gen, texture_still_resolved);
            const auto it = at_key.find(k);
            if (got) { hits++; if (it == at_key.end() || got != &textures[it->second]) wrong++; }
            else if (it != at_key.end()) memo.store_exact(key(k), &textures[it->second], it->second, destroy_gen, texture_still_resolved);
        }
    }
    printf("%llu generations, %u numbers: %ld there, %ld gone, %ld looked up again for nothing, %ld wrong; the memo gave %ld\n", (unsigned long long)destroy_gen, next_id, yes, no, spare, wrong, hits);
    return wrong ? 1 : destroy_gen < 200000 || next_id < 200000 || !hits || spare > yes / 20 ? 2 : 0;
}
'''


def main():
    tx = (ROOT / "gpu/vk/vk_texture.cpp").read_text(encoding="utf-8")
    bt = (ROOT / "gpu/vk/tex_btree_get_fast.h").read_text(encoding="utf-8")
    gone = between(tx, "constexpr uint32_t kGoneAll = 0xFFFFFFFFu", "/// (`completed`: the newest submission")
    gone += block(tx, "bool texture_still_resolved(uint32_t id, uint64_t since, uint64_t now) {")
    memo = bt[bt.index("struct TexGetKey {"):]
    memo = memo[:memo.index("struct TexGetMemo {")] + block(bt, "struct TexGetMemo {") + ";\n"
    for need in ("tex_get_memo.lookup_exact(mk, destroy_gen, texture_still_resolved)", "tex_get_memo.store_exact(mk, tex, tex->id, destroy_gen, texture_still_resolved);"):
        if need not in tx:
            raise SystemExit("FAIL: texture_get does not ask: " + need)
    # every texture taken out of the cache was noted as gone (destroy_later) by then
    if "gone_note(tex.id);" not in block(tx, "void destroy_later(Texture& tex, uint64_t completed) {"):
        raise SystemExit("FAIL: destroy_later does not note the texture")
    parts = tx.split("textures.erase(it)")
    for i, p in enumerate(parts[:-1]):
        if "destroy_later(" not in p[-6000:]:
            raise SystemExit("FAIL: a texture taken out of the cache with no destroy_later before (place %d)" % i)
    with tempfile.TemporaryDirectory() as d:
        c, exe = Path(d) / "t.cpp", Path(d) / "t"
        for name, text, want in (("as it is", gone, 0), ("generations compared the wrong way", gone.replace("after > (uint16_t)(now - since)", "after >= (uint16_t)(now - since)"), 1),
                                 ("kGoneAll left out", gone.replace("if (gone_all_at.load(std::memory_order_acquire) > since) return false;", ""), 1),
                                 ("no bound on the generations", gone.replace("now - since >= 32768", "false"), 1)):
            c.write_text(CPP.replace("GONE", text).replace("MEMO", memo), encoding="utf-8")
            b = subprocess.run(["g++", "-std=c++20", "-O2", "-w", str(c), "-o", str(exe)], capture_output=True, text=True)
            if b.returncode:
                raise SystemExit("FAIL: does not build\n" + b.stderr[:2500])
            r = subprocess.run([str(exe)], capture_output=True, text=True)
            if want == 0:
                print(r.stdout.strip())
            if r.returncode != want:
                raise SystemExit("FAIL: %s: %d, not %d\n%s" % (name, r.returncode, want, r.stdout))
    print("PASS: a texture that went is never taken as there")


if __name__ == "__main__":
    main()
