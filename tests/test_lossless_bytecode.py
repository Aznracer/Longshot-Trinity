#!/usr/bin/env python3
"""The player's own Lossless.dll of Lossless Scaling 3.3 and later (Longshot-Trinity #8): its shaders are there as Direct3D bytecode alone, and are made SPIR-V as they are read
(gpu/vk/lsfg/lossless_bytecode.cpp, dxbc_spirv.cpp). Nothing of Lossless Scaling is here: the DLL is made up, with small shaders of this test's own that bind what the real ones bind.

  python3 tests/test_lossless_bytecode.py [--cxx g++] [--spirv-val spirv-val]
"""
import argparse
import random
import re
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LIGHT = {int(a): tuple(int(x) for x in b.split(",")) for a, b in
         re.findall(r"\{(\d+), (\d+, \d+, \d+, \d+)\}", (ROOT / "gpu/vk/lsfg/lossless_bytecode.cpp").read_text(encoding="utf-8"))}


def op(code, *words, controls=0):
    return [code | controls << 11 | (len(words) + 1) << 24, *words]


def operand(kind, *index, mask=None, swizzle=None, one=None, half=False):
    """An operand of shader model 5's tokens: a destination has a mask, a source a swizzle or one component"""
    t = kind << 12 | len(index) << 20
    t |= 2 | (mask << 4 if mask is not None else 1 << 2 | sum("xyzw".index(c) << 4 + 2 * i for i, c in enumerate(swizzle)) if swizzle else 2 << 2 | one << 4 if one is not None else 0) \
        if mask is not None or swizzle or one is not None else 0
    return [t | 1 << 31, 1 | 1 << 14, *index] if half else [t, *index]


TEMP, IMM, SAMPLER, TEXTURE, CONSTANT, UAV, THREAD = 0, 4, 6, 7, 8, 30, 32


def literal(x):
    return [IMM << 12 | 1, struct.unpack("<I", struct.pack("<f", x))[0]]


def shader(constants, samplers, reads, writes, half):
    t = op(106, controls=1)
    for i in range(constants):
        t += op(89, *operand(CONSTANT, i, 3, swizzle="xyzw"))
    for i in range(samplers):
        t += op(90, *operand(SAMPLER, i))
    for i in range(reads):
        t += op(88, *operand(TEXTURE, i), 0x5555, controls=3)
    for i in range(writes):
        t += op(156, *operand(UAV, i), 0x5555, controls=3)
    t += op(95, *operand(THREAD, mask=3)) + op(104, 3) + op(155, 8, 8, 1)
    t += op(86, *operand(TEMP, 0, mask=3), *operand(THREAD, swizzle="xyxx"))                                   # utof r0.xy, vThreadID.xyxx
    t += op(54, *operand(TEMP, 2, mask=15, half=half), *operand(CONSTANT, 0, 0, swizzle="xyzw")) if constants else \
        op(56, *operand(TEMP, 2, mask=15, half=half), *operand(TEMP, 0, swizzle="xyxy"), *literal(0.5))      # mov r2, cb0[0] / mul r2, r0.xyxy, 0.5
    for i in range(reads):                                                                                     # sample_l r1, r0.xy, t#, s#, 0; add r2, r2, r1
        t += op(72, *operand(TEMP, 1, mask=15, half=half), *operand(TEMP, 0, swizzle="xyxx"), *operand(TEXTURE, i, swizzle="xyzw"), *operand(SAMPLER, i % samplers), *literal(0.0))
        t += op(0, *operand(TEMP, 2, mask=15, half=half), *operand(TEMP, 2, swizzle="xyzw", half=half), *operand(TEMP, 1, swizzle="xyzw", half=half))
    for i in range(writes):
        t += op(164, *operand(UAV, i, mask=15), *operand(THREAD, swizzle="xyyy"), *operand(TEMP, 2, swizzle="xyzw", half=half))
    t += op(62)
    words = [5 << 16 | 0x50, len(t) + 2] + t
    chunk = b"SHEX" + struct.pack("<I", len(words) * 4) + struct.pack("<%dI" % len(words), *words)
    head = 32 + 4
    return b"DXBC" + bytes(16) + struct.pack("<III", 1, head + len(chunk), 1) + struct.pack("<I", head) + chunk


def dll(resources):
    """A Windows DLL (PE32+) with one section: the resources, RCDATA by number"""
    ids = sorted(resources)
    base, at_file = 0x1000, 0x400
    names = 16 + 8                                   # (the types: one; then the numbers' directory)
    langs = names + 16 + 8 * len(ids)
    leaves = langs + 24 * len(ids)
    data = leaves + 16 * len(ids)
    out, body = bytearray(struct.pack("<IIHHHHII", 0, 0, 0, 0, 0, 1, 10, 1 << 31 | names)), bytearray()
    out += struct.pack("<IIHHHH", 0, 0, 0, 0, 0, len(ids))
    for i, n in enumerate(ids):
        out += struct.pack("<II", n, 1 << 31 | langs + 24 * i)
    for i, n in enumerate(ids):
        out += struct.pack("<IIHHHHII", 0, 0, 0, 0, 0, 1, 1033, leaves + 16 * i)
    for n in ids:
        out += struct.pack("<IIII", base + data + len(body), len(resources[n]), 0, 0)
        body += resources[n] + bytes(-len(resources[n]) % 16)
    out += body
    optional = struct.pack("<H", 0x20B) + bytes(110) + struct.pack("<IIIIII", 0, 0, 0, 0, base, len(out)) + bytes(8 * 13)
    pe = b"PE\0\0" + struct.pack("<HHIIIHH", 0x8664, 1, 0, 0, 0, len(optional), 0x2022) + optional
    pe += b".rsrc\0\0\0" + struct.pack("<IIII", len(out), base, len(out), at_file) + bytes(16)
    front = b"MZ" + bytes(0x3A) + struct.pack("<I", 0x40) + pe
    return front + bytes(at_file - len(front)) + bytes(out)


STUB = """#pragma once
#include <cstdint>
#include <cstddef>
using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t; using u64 = uint64_t; using f32 = float;
"""
MAIN = r"""
#include <cstdio>
#include "lossless_bytecode.h"
#include "lsfg_translate.h"
// <dll> <folder for the modules>: as vk_framegen.cpp lsfg_ready() asks: the SPIR-V, else the bytecode
int main(int, char** v) {
    lsfg::ShaderModules m;
    std::string why;
    lsfg::LosslessStatus s = lsfg::LoadShaderModules(v[1], m);
    const bool old = s == lsfg::LosslessStatus::Ok;
    if (s == lsfg::LosslessStatus::MissingShaders) s = lsfg::LoadBytecodeShaders(v[1], m, why);
    printf("%s %d %zu %s\n", old ? "spirv" : "bytecode", (int)s, m.size(), why.c_str());
    for (const auto& [id, words] : m) {
        const lsfg::SpirvInfo i = lsfg::DescribeSpirv(words);
        if (!i.valid || i.entry_point != "main") return 1;
        if (FILE* f = v[2] ? fopen((std::string(v[2]) + "/" + std::to_string(id) + ".spv").c_str(), "wb") : nullptr) fwrite(words.data(), 4, words.size(), f), fclose(f);
    }
    return m.size() != (s == lsfg::LosslessStatus::Ok ? lsfg::PerformanceShaderIds().size() : 0);
}
"""


def bindings(words):
    """What is bound at 0, 1, 2...: c a constant buffer, s a sampler, r a picture read, w one written"""
    kind, to, var, where = {}, {}, {}, {}
    i = 5
    while i < len(words):
        n, o = words[i] >> 16, words[i] & 0xFFFF
        w = words[i:i + n]
        if o == 30: kind[w[1]] = "c"
        if o == 26: kind[w[1]] = "s"
        if o == 25: kind[w[1]] = "w" if w[7] == 2 else "r"
        if o == 32: to[w[1]] = w[3]
        if o == 59: var[w[2]] = w[1]
        if o == 71 and w[2] == 33: where[w[1]] = w[3]
        if o == 71 and w[2] == 34: assert w[3] == 0
        i += n
    at = {b: kind[to[var[v]]] for v, b in where.items()}
    assert sorted(at) == list(range(len(at)))
    return "".join(at[b] for b in range(len(at)))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--cxx", default=shutil.which("clang++") or "g++")
    p.add_argument("--spirv-val", default=shutil.which("spirv-val"))
    a = p.parse_args()
    chain = (ROOT / "third_party/lsfg/lossless_dll.h").read_text(encoding="utf-8")
    assert "MIPMAPS = 255" in chain and "GENERATE = 256" in chain and sorted(LIGHT) == [255, 256, *range(280, 303)], "the chain's shaders are others"
    ready = (ROOT / "gpu/vk/vk_framegen.cpp").read_text(encoding="utf-8")
    ready = ready[ready.index("bool lsfg_ready() {"):]
    assert ready.index("lsfg::LoadShaderModules(") < ready.index("status == lsfg::LosslessStatus::MissingShaders") < ready.index("lsfg::LoadBytecodeShaders(") < ready.index("be->Create(")
    with tempfile.TemporaryDirectory() as d:
        d = Path(d)
        (d / "stub").mkdir(), (d / "out").mkdir()
        (d / "stub/lsfg_vk.h").write_text(STUB, encoding="utf-8")
        (d / "main.cpp").write_text(MAIN, encoding="utf-8")
        exe = d / "t"
        subprocess.run([a.cxx, "-std=c++20", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I", str(d / "stub"), "-I", str(ROOT / "gpu/vk/lsfg"), "-I", str(ROOT / "third_party/lsfg"),
                        str(d / "main.cpp"), str(ROOT / "gpu/vk/lsfg/lossless_bytecode.cpp"), str(ROOT / "gpu/vk/lsfg/dxbc_spirv.cpp"), str(ROOT / "third_party/lsfg/lossless_dll.cpp"),
                        str(ROOT / "third_party/lsfg/lsfg_translate.cpp"), "-o", str(exe)], check=True)

        def ask(file, out=None):
            (d / "Lossless.dll").write_bytes(file)
            r = subprocess.run([str(exe), str(d / "Lossless.dll")] + ([str(out)] if out else []), capture_output=True, text=True, timeout=120)
            assert r.returncode == 0, "%s%s" % (r.stdout, r.stderr[-1500:])
            return r.stdout.strip()

        for half in (False, True):
            new = {n: shader(*s, half) for n, s in LIGHT.items()}
            assert ask(dll({**new, 7: b"another resource"}), d / "out") == "bytecode 0 25"
            for n, s in LIGHT.items():
                f = d / "out" / ("%d.spv" % n)
                code = f.read_bytes()
                words = struct.unpack("<%dI" % (len(code) // 4), code)
                assert bindings(words) == "".join(c * k for c, k in zip("csrw", s)), n   # (the order of the chain's layouts, lsfg_common.cpp LsfgPass)
                if a.spirv_val:
                    subprocess.run([a.spirv_val, "--target-env", "vulkan1.3", str(f)], check=True)
        # (a DLL with the SPIR-V, 3.2.2's and before: read as ever, whatever bytecode is beside it)
        old = {n + 49: (d / "out" / ("%d.spv" % n)).read_bytes() for n in LIGHT}
        assert ask(dll({**new, **old})) == "spirv 0 25"
        # (what is no such DLL says why, and is no crash)
        assert re.match(r"bytecode 4 0 no shader 290 as bytecode", ask(dll({n: s for n, s in new.items() if n != 290})))
        assert re.match(r"bytecode 5 0 shader 285 binds 1/2/5/1, not 1/2/4/1", ask(dll({**new, 285: shader(1, 2, 5, 1, False)})))
        assert ask(b"no DLL at all") .startswith("bytecode 3 0")
        good, rng = dll(new), random.Random(8)
        for k in range(150):
            bad = bytearray(good[:rng.randrange(1, len(good))] if k % 3 == 0 else good)
            for _ in range(rng.randrange(1, 12)):
                bad[rng.randrange(len(bad))] = rng.randrange(256)
            ask(bytes(bad))
    print("PASS: a Lossless.dll with bytecode alone gives the chain's 25 shaders%s, one with SPIR-V is read as before, and damaged ones are refused" % ("" if a.spirv_val else " (no spirv-val)"))


if __name__ == "__main__":
    main()
