#!/usr/bin/env python3
"""Fixes of the shader translator that came from PC Longshot, with its own checks of them:

- tests/water_volume_test.cpp: the red line on the Market's street (#4366, DanGM): the pass over real IR;
- tests/mesh_primitive_header_test.cpp: the Phantom Ganon paintings' strokes (#3913, llun): the header read from where a mesh stage names it;
- the far trees from Death Mountain's summit (#3950, llun): how many task workgroups a draw of the mesh fallback keeps, and that both stages and the
  renderer's buffer go by it. (tests/test_mesh_fallback_layout.py runs spirv-val over the stages themselves.)

    python -I -B tests/test_pc_shader_fixes.py --headers <SPIRV-Headers/include> [--cxx clang++]
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}", "--headers", "{spirv_headers}"]
ROOT = Path(__file__).resolve().parents[1]
VK = ROOT / "gpu" / "vk"
CHECK = r"""
#pragma once
#include <cstdio>
#include <cstdlib>
#include <vector>
struct NamedTest { const char* name; void (*run)(); };
inline std::vector<NamedTest>& cases() { static std::vector<NamedTest> all; return all; }
struct Add { Add(const char* n, void (*f)()) { cases().push_back({n, f}); } };
inline int failed = 0;
inline const char* now = "";
#define JOIN2(a, b) a##b
#define JOIN(a, b) JOIN2(a, b)
#define TEST_CASE(name) static void JOIN(case_, __LINE__)(); static Add JOIN(add_, __LINE__){name, JOIN(case_, __LINE__)}; static void JOIN(case_, __LINE__)()
#define SUBCASE(name)
#define CAPTURE(x) (void)(x)
#define CHECK(...) do { if (!(__VA_ARGS__)) failed++, std::printf("%s: line %d: %s\n", now, __LINE__, #__VA_ARGS__); } while (0)
#define CHECK_FALSE(...) CHECK(!(__VA_ARGS__))
#define REQUIRE(...) do { if (!(__VA_ARGS__)) { std::printf("%s: line %d: %s\n", now, __LINE__, #__VA_ARGS__); std::exit(1); } } while (0)
int main() {
    for (const NamedTest& c : cases()) now = c.name, c.run();
    std::printf("%zu cases, %d failed\n", cases().size(), failed);
    return failed != 0;
}
"""


def cut(text, a, b):
    i = text.index(a)
    return text[i:text.index(b, i)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--headers", required=True)
    ap.add_argument("--cxx", default=shutil.which("clang++") or "g++")
    args = ap.parse_args()
    shader = (VK / "vk_shader.cpp").read_text(encoding="utf-8")
    cuts = {
        "water_volume_setup": cut(shader, "                frt.previous_stage_stores = vs->program.info.stores;", "                frt.force_early_z ="),
        "mesh_primitive_header_parse": cut(shader, "    c.early_fragment_tests = st == 1 && ctl[0x5b] != 0;", "    using Shader::Ampere::Instruction;"),
        "mesh_primitive_header_given": cut(shader, "        Env menv{s, mesh, Shader::Stage::Mesh};", "        auto mesh_t = translate("),
    }
    mutants = [
        ("water_volume_test", "water_volume_setup", "Shader::Optimization::WaterVolumeFrontPass(fs->program);", "(void)fs;"),
        ("mesh_primitive_header_test", "mesh_primitive_header_given", "prim ? prim->sph : mesh.has_primitive_header ? mesh.primitive_header : nullptr", "prim ? prim->sph : nullptr"),
        ("mesh_primitive_header_test", "mesh_primitive_header_parse", "area.size() - prim_at >= prim_size &&", "area.size() - prim_at >= sizeof c.primitive_header &&"),
        ("mesh_primitive_header_test", "mesh_primitive_header_parse", "(prim_word & 0x1f) == 1 && ((prim_word >> 10) & 0xf) == 4", "true"),
        ("mesh_primitive_header_test", "mesh_primitive_header_parse", "if (st == 7 && prim_size", "if (prim_size"),
    ]
    sources = sorted((VK / "eden/shader_recompiler/frontend/ir").rglob("*.cpp"))
    flags = ["-std=c++23", "-include", str(VK / "compat" / "longshot_env.h"), "-O1", "-w", "-DNDEBUG",
             *(x for h in ("algorithm", "cstdio", "cstdlib", "cstring", "functional", "string", "vector") for x in ("-include", h)),
             *("-I" + str(p) for p in (VK, VK / "compat", ROOT / "gpu/compat", VK / "eden", ROOT / "gpu/third_party/suyu", VK / "sirit/include", args.headers))]
    with tempfile.TemporaryDirectory() as td:
        d = Path(td)
        (d / "check.h").write_text(CHECK, encoding="utf-8")

        def compiled(src):
            obj = d / (re.sub(r"\W", "_", str(src.relative_to(VK))) + ".o")
            return obj, subprocess.run([args.cxx, *flags, "-c", str(src), "-o", str(obj)], capture_output=True, text=True)

        with ThreadPoolExecutor(os.cpu_count()) as pool:
            objs = list(pool.map(compiled, sources))
        for obj, r in objs:
            if r.returncode:
                sys.exit("FAIL: %s does not compile\n%s" % (obj.name, r.stderr[-2000:]))

        def run(test, name, changed):
            at = d / name
            (at / "cut").mkdir(parents=True)
            for c, text in changed.items():
                (at / "cut" / (c + ".inc")).write_text(text, encoding="utf-8")
            own = [str(o) for o, _ in objs] if test == "water_volume_test" else []
            made = subprocess.run([args.cxx, *flags, "-I", str(at), "-I", str(d), str(ROOT / "tests" / (test + ".cpp")), *own, "-o", str(at / "t"), "-pthread"],
                                  capture_output=True, text=True)
            if made.returncode:
                sys.exit("FAIL: %s does not build\n%s" % (test, made.stderr[:3000]))
            return subprocess.run([str(at / "t")], capture_output=True, text=True)

        for test in ("water_volume_test", "mesh_primitive_header_test"):
            r = run(test, test, cuts)
            if r.returncode:
                sys.exit("FAIL: %s\n%s" % (test, r.stdout))
        for i, (test, c, a, b) in enumerate(mutants):
            assert cuts[c].count(a) == 1, (c, a)
            if not run(test, "mutant%d" % i, {**cuts, c: cuts[c].replace(a, b)}).returncode:
                sys.exit("FAIL: not caught: %s for %s" % (b, a))

        # the task workgroups a draw keeps
        head = (VK / "eden/shader_recompiler/backend/spirv/emit_spirv.h").read_text(encoding="utf-8")
        rule = cut(head, "constexpr u32 MESH_FALLBACK_CAPACITY = 65535;", "// (longshot) the records buffer: a VkDrawIndirectCommand")
        (d / "g.cpp").write_text("#include <cstdint>\nusing u32 = std::uint32_t;\nusing u64 = std::uint64_t;\n" + rule + r"""
static_assert(MeshFallbackTaskGroups(32, 32) == 16384 && MeshFallbackTaskGroups(32, 800) == 5242);   // (the summit asks for 2671 to 2896)
static_assert(MeshFallbackTaskGroups(32, 1 << 16) == 2048 && MeshFallbackTaskGroups(1, 4096) == 65535 && MeshFallbackTaskGroups(0, 0) == 65535);   // (never fewer than before)
constexpr bool room() {
    for (u32 t = 1; t <= 128; t++)
        for (u32 w = 1; w <= 4096; w += 7) {
            const u64 last = u64{MESH_FALLBACK_PAYLOAD_BASE} + u64{MeshFallbackTaskGroups(t, w)} * w;
            if (last * 4 != MeshFallbackPayloadBytes(t, w) || u64{MeshFallbackTaskGroups(t, w)} * t < MESH_FALLBACK_CAPACITY) return false;
        }
    return MESH_FALLBACK_PAYLOAD_BASE >= MESH_FALLBACK_CAPACITY;
}
static_assert(room());
int main() {}
""", encoding="utf-8")
        subprocess.run([args.cxx, "-std=c++20", "-fconstexpr-steps=100000000" if "clang" in args.cxx else "-fconstexpr-ops-limit=1000000000", str(d / "g.cpp"), "-o", str(d / "g")], check=True)
        mesh = (VK / "eden/shader_recompiler/backend/spirv/emit_spirv_mesh.cpp").read_text(encoding="utf-8")
        draw = (VK / "vk_draw.cpp").read_text(encoding="utf-8")
        assert mesh.count("ctx.Const(MESH_FALLBACK_PAYLOAD_BASE)") == 2, "the task stage and the mesh stage do not have the payloads in the same place"
        assert "MeshFallbackTaskGroups(ctx.mesh_threads, ctx.mesh_info.payload_words)" in mesh
        assert "MeshFallbackPayloadBytes(p.fallback_task_threads, p.fallback_payload_words)" in draw
        assert re.search(r"OpAtomicUMin\(ctx\.U32\[1\], dispatch,.*?MESH_FALLBACK_CAPACITY\)", mesh, re.S), "the mesh dispatch can pass the map"
    print("PASS: PC Longshot's shader fixes: the water pass, the per-primitive header, the task workgroups; %d changes caught" % len(mutants))


if __name__ == "__main__":
    main()
