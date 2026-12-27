#!/usr/bin/env python3
"""Where each write lies in what is pushed as one piece (gpu/vk/vk_draw.cpp push_packed, push_packed_delta; v1.4.8). A draw the short way (draw_runs.h run_send) leaves a program's
descriptors there without their places. The next draw of that program the whole way took them over and kept the places of the program before it; the one after, whose uniform buffers alone
were others, wrote them there: a buffer lay where the template has a texture, and the driver read its offset as one (Lake Hylia, v1.4.7: the render thread's helper faulted and the title
stood). The functions cut from the source, against the whole of the writes at each draw."""
import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HEAD = r'''
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>
typedef uint64_t VkBuffer, VkSampler, VkImageView, VkBufferView, VkDeviceSize;
typedef struct Cmd* VkCommandBuffer;
typedef struct Lay* VkPipelineLayout;
typedef const struct DescTemplate* VkDescriptorUpdateTemplate;   // (here a template is its program's)
enum VkPipelineBindPoint { VK_PIPELINE_BIND_POINT_GRAPHICS, VK_PIPELINE_BIND_POINT_COMPUTE };
enum VkDescriptorType { kImage = 1, kUniform = 6, kStorage = 7 };
#define VK_NULL_HANDLE 0
struct VkDescriptorBufferInfo { VkBuffer buffer; VkDeviceSize offset, range; };
struct VkDescriptorImageInfo { VkSampler sampler; VkImageView imageView; int imageLayout; };
struct VkWriteDescriptorSet {
    uint32_t dstBinding = 0, descriptorCount = 0;
    VkDescriptorType descriptorType = kUniform;
    const VkDescriptorImageInfo* pImageInfo = nullptr;
    const VkDescriptorBufferInfo* pBufferInfo = nullptr;
    const VkBufferView* pTexelBufferView = nullptr;
};
#define FINE_N(a, b) (void)0
struct DescTemplate {
    VkPipelineLayout layout = 0;
    VkDescriptorUpdateTemplate push_tpl[2]{};
    size_t data_bytes = 0;
    uint64_t sig = 0;
    mutable int8_t fits = -1;
};
struct Program { VkPipelineLayout layout; DescTemplate dt; std::vector<VkWriteDescriptorSet> writes; std::vector<VkDescriptorBufferInfo> bufs; std::vector<VkDescriptorImageInfo> imgs; };
static const DescTemplate* desc_template_for(const Program& p) { return &p.dt; }
struct DescWriter { std::vector<VkWriteDescriptorSet> writes; };
struct Pushed;
static std::vector<uint8_t> gpu;      // (what the driver was given last)
static VkDescriptorUpdateTemplate gpu_tpl;
static int sends;
static void push_packed_send(VkCommandBuffer, VkDescriptorUpdateTemplate tpl, Pushed& ps);
'''
TAIL = r'''
static void push_packed_send(VkCommandBuffer, VkDescriptorUpdateTemplate tpl, Pushed& ps) { gpu.assign(ps.packed, ps.packed + ps.packed_n), gpu_tpl = tpl, sends++; }
static std::vector<uint8_t> whole(const Program& p) {
    std::vector<uint8_t> v;
    for (const auto& w : p.writes) {
        const uint8_t* s = w.pBufferInfo ? (const uint8_t*)w.pBufferInfo : (const uint8_t*)w.pImageInfo;
        for (uint32_t k = 0; k < w.descriptorCount; k++) {
            v.insert(v.end(), s + k * 24, s + k * 24 + (w.pBufferInfo ? 24 : 20));
            if (!w.pBufferInfo) v.insert(v.end(), 4, 0);
        }
    }
    return v;
}
int main() {
    srand(11);
    std::vector<std::unique_ptr<Program>> ps;
    for (int i = 0; i < 6; i++) {   // (buffers, then textures, some of them arrays, a stage after another)
        auto p = std::make_unique<Program>();
        p->bufs.resize(64), p->imgs.resize(64);
        size_t b = 0, t = 0;
        for (int st = 0; st < 2; st++) {
            for (int k = 1 + rand() % 4; k; k--) { VkWriteDescriptorSet w; w.descriptorCount = 1, w.pBufferInfo = &p->bufs[b++]; p->writes.push_back(w); }
            for (int k = rand() % 4; k; k--) { VkWriteDescriptorSet w; w.descriptorType = kImage, w.descriptorCount = rand() % 3 ? 1 : 1 + rand() % 4, w.pImageInfo = &p->imgs[t], t += w.descriptorCount; p->writes.push_back(w); }
        }
        for (size_t k = 0; k < p->writes.size(); k++) p->writes[k].dstBinding = (uint32_t)k, p->dt.data_bytes += p->writes[k].descriptorCount * 24, p->dt.sig = desc_sig_step(p->dt.sig, (uint32_t)k, p->writes[k].descriptorCount, p->writes[k].descriptorType);
        p->layout = p->dt.layout = (VkPipelineLayout)(uintptr_t)(i + 1), p->dt.push_tpl[0] = &p->dt;
        ps.push_back(std::move(p));
    }
    const VkCommandBuffer cmd = (VkCommandBuffer)(uintptr_t)1;
    auto at = std::make_unique<Pushed>();
    Pushed& pd = *at;
    const Program* last = nullptr;   // (the draw before went the whole way with it: its uniform buffers alone may be looked at)
    int wrong = 0, deltas = 0, shorts = 0, full = 0;
    uint64_t next = 1;
    for (int n = 0; n < 200000; n++) {
        Program& p = *ps[rand() % 4 ? (last ? (size_t)(std::find_if(ps.begin(), ps.end(), [&](auto& q) { return q.get() == last; }) - ps.begin()) : 0) : rand() % ps.size()];
        const int way = rand() % 4;
        std::vector<uint32_t> dirty;
        for (size_t k = 0; k < p.writes.size(); k++)   // (its buffers move from draw to draw)
            if (p.writes[k].pBufferInfo && rand() % 2) const_cast<VkDescriptorBufferInfo*>(p.writes[k].pBufferInfo)[0] = {7, next++ * 0x200, 192}, dirty.push_back((uint32_t)k);
        if (way == 0) {   // (the short way: run_send)
            struct { uint32_t n; VkDescriptorUpdateTemplate tpl; std::vector<uint8_t> packed; } r{(uint32_t)(p.dt.data_bytes / 24), &p.dt, whole(p)};
            RUN_SEND
            last = nullptr, shorts++;
        } else {
            DescWriter wr{p.writes};
            const bool textures = last != &p || rand() % 3 == 0;
            if (textures)
                for (auto& w : p.writes)
                    if (w.pImageInfo && rand() % 2) const_cast<VkDescriptorImageInfo*>(w.pImageInfo)[0] = {3, 0x100000000ull + next++, 1};
            if (!textures && push_packed_delta(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p, wr, pd, dirty)) deltas++;
            else if (push_packed(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p, wr, pd)) full++;
            else wrong++, printf("not pushed at all\n");
            last = &p;
        }
        if (gpu_tpl != &p.dt || gpu != whole(p)) {
            if (!wrong++) printf("draw %d: what the driver has is not what the draw reads\n", n);
        }
    }
    printf("%d draws the short way, %d whole, %d of uniform buffers alone, %d sends, %d wrong\n", shorts, full, deltas, sends, wrong);
    return wrong || deltas < 1000 || shorts < 1000 || full < 1000;
}
'''


def cut(src, start, end):
    i = src.index(start)
    return src[i:src.index(end, i) + len(end)]


def program(src, runs):
    pushed = cut(src, "struct Pushed {\n", "\n};\n")
    step = cut(src, "inline uint64_t desc_sig_step(", "\n}\n")
    pack = cut(src, "inline size_t pack_writes(", "\n}\n")
    one = cut(src, "bool push_packed(VkCommandBuffer cmd", "\n}\n")
    delta = cut(src, "bool push_packed_delta(", "\n}\n")
    send = re.search(r"    if \(p\.push\) \{\n(        std::memcpy\(pd\.packed, r\.packed.*?push_packed_send\(cmd, r\.tpl, pd\);\n)", runs, re.S).group(1)
    return HEAD + pushed + step + pack + one + delta + TAIL.replace("RUN_SEND", send.replace("r.packed,", "r.packed.data(),"))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default="c++")
    a = ap.parse_args()
    src = (ROOT / "gpu/vk/vk_draw.cpp").read_text(encoding="utf-8")
    runs = (ROOT / "gpu/vk/draw_runs.h").read_text(encoding="utf-8")

    def run(text):
        with tempfile.TemporaryDirectory() as d:
            c, exe = Path(d) / "t.cpp", Path(d) / "t"
            c.write_text(program(text, runs), encoding="utf-8")
            subprocess.run([a.cxx, "-std=c++20", "-O1", "-w", "-fsanitize=address,undefined", str(c), "-o", str(exe)], check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True)

    r = run(src)
    print(r.stdout, end="")
    if r.returncode:
        print(r.stderr[-1500:])
        sys.exit("FAIL")
    # (as it was until v1.4.7: the places of the program before kept, and taken)
    old = src
    for line in KEEPS:
        assert old.count(line) == 1, line
        old = old.replace(line, "")
    if not run(old).returncode:
        sys.exit("FAIL: with the places of the program before, nothing went wrong")
    print("PASS")


KEEPS = [
    "        std::memcpy(ps.packed_at, at, (wr.writes.size() + 1) * sizeof at[0]);   // (v1.4.8: their places too. Those kept were of the program before, where a draw the short way had left these)\n",
    "    if (wr.writes.size() > Pushed::kPackedWrites || ps.packed_at[wr.writes.size()] != ps.packed_n) return false;   // (not these writes' places)\n",
]
if __name__ == "__main__":
    main()
