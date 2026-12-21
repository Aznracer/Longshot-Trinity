#!/usr/bin/env python3
"""The console's renderer play profile (Longshot Trinity v0.8.67, from Longshot Oberon).

1. host/pgo_rt.c writes a raw profile clang 18's llvm-profdata reads, with the counts as they were: a program compiled by clang 18
   (the console's) with -fprofile-instr-generate, linked without compiler-rt's profile library (as the console's title is:
   --no-dependent-libraries), pgo_rt.c in place of it, its file written and read back by llvm-profdata-18, each function's
   count what the program ran; and a profile made from it builds the same program with -fprofile-instr-use without a warning.
2. ps5/build.py's PS5_VK_PGO: off, gen (the counting flags and pgo_rt.c in the host's files) or a .profdata (the use flags, and
   the profile's contents in the objects' digest); an unknown file refused.
3. The kit: a counting kit's link flags take --no-dependent-libraries; kit.json says which.

Skipped (not failed) without clang-18 and llvm-profdata-18."""
import importlib.util
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

PROGRAM = r'''
#include <stdio.h>
#include <stdlib.h>
__attribute__((noinline)) int often(int x) { return x * 3 + 1; }
__attribute__((noinline)) int seldom(int x) { return x - 7; }
int main(int argc, char **argv) {
    int t = 0;
    for (int i = 0; i < 1000; i++) t += (i % 100) ? often(i) : seldom(i);
    void pgo_test_write(const char *path);
    pgo_test_write(argv[1]);
    printf("%d\n", t);
    return argc > 99;
}
'''

# (pgo_rt.c as it is, with a way to call its write; the Win32 calls it makes are host/posix's, here two stand-ins and the header)
WRAP = r'''
#include "pgo_rt.c"
void pgo_test_write(const char *path) { pgo_write(path); }
'''

SHIMS = r'''
#include <unistd.h>
#include <windows.h>
void Sleep(DWORD ms) { usleep(ms * 1000); }
HANDLE CreateThread(void *a, SIZE_T s, LPTHREAD_START_ROUTINE f, void *p, DWORD fl, DWORD *id) {
    (void)a, (void)s, (void)f, (void)p, (void)fl, (void)id;
    return 0;
}
DWORD GetFileAttributesA(LPCSTR path) { (void)path; return INVALID_FILE_ATTRIBUTES; }
BOOL DeleteFileA(LPCSTR path) { (void)path; return 0; }
'''


def profile_part():
    clang, prof = shutil.which("clang-18"), shutil.which("llvm-profdata-18")
    if not clang or not prof:
        print("test_ps5_vk_pgo: no clang-18 or llvm-profdata-18 here: the profile's format not checked")
        return []
    bad = []
    with tempfile.TemporaryDirectory() as d:
        d = Path(d)
        (d / "prog.c").write_text(PROGRAM)
        (d / "wrap.c").write_text(WRAP)
        (d / "shims.c").write_text(SHIMS)
        common = ["-O1", "-D_GNU_SOURCE", "-I" + str(ROOT / "host" / "posix"), "-I" + str(ROOT / "host")]
        gen = ["-fprofile-instr-generate", "-mllvm", "-disable-vp=true"]
        subprocess.run([clang] + common + gen + ["-c", str(d / "prog.c"), "-o", str(d / "prog.o")], check=True)
        # (the runtime itself not counted, as on the console, where it is a host file)
        r = subprocess.run([clang] + common + ["-Wno-unused-function", "-c", str(d / "wrap.c"), "-o", str(d / "wrap.o")],
                           capture_output=True, text=True)
        if r.returncode:
            print(r.stderr[-2000:])
            return ["pgo_rt.c did not build"]
        subprocess.run([clang] + common + ["-c", str(d / "shims.c"), "-o", str(d / "shims.o")], check=True)
        # (no -fprofile-instr-generate at the link: compiler-rt's profile library left out, pgo_rt.c's symbols in its place)
        r = subprocess.run([clang, str(d / "prog.o"), str(d / "wrap.o"), str(d / "shims.o"), "-lpthread", "-o", str(d / "prog")],
                           capture_output=True, text=True)
        if r.returncode:
            print(r.stderr[-2000:])
            return ["the program did not link with pgo_rt.c in place of compiler-rt's profile library"]
        raw = d / "vk.profraw"
        subprocess.run([str(d / "prog"), str(raw)], check=True, capture_output=True)
        r = subprocess.run([prof, "show", "--all-functions", "--counts", str(raw)], capture_output=True, text=True)
        if r.returncode:
            return ["llvm-profdata-18 refused the file: " + r.stderr.strip()[:300]]
        out = r.stdout
        # (often: 990 calls; seldom: 10; main: 1 entry)
        for name, count in (("often", "990"), ("seldom", "10")):
            block = out[out.find(name + ":"):]
            if name + ":" not in out or "Function count: " + count not in block[:400]:
                bad.append("%s's count not %s in:\n%s" % (name, count, out[:1500]))
        merged = d / "vk.profdata"
        subprocess.run([prof, "merge", "-o", str(merged), str(raw)], check=True)
        r = subprocess.run([clang] + common + ["-fprofile-instr-use=" + str(merged), "-Werror=profile-instr-unprofiled",
                                               "-Werror=profile-instr-out-of-date", "-c", str(d / "prog.c"),
                                               "-o", str(d / "use.o")], capture_output=True, text=True)
        if r.returncode:
            bad.append("the profile did not build the program: " + r.stderr[-600:])
    return bad


def load_build():
    spec = importlib.util.spec_from_file_location("ps5_build_for_test", ROOT / "ps5" / "build.py")
    b = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(b)
    return b


def build_part():
    bad = []
    try:
        b = load_build()
    except SystemExit as e:
        return ["ps5/build.py did not load here: %s" % e]
    except Exception as e:   # (its imports may need the kit: the source is read instead)
        b = None
        print("test_ps5_vk_pgo: ps5/build.py not loaded here (%s): its source read" % type(e).__name__)
    if b:
        saved = os.environ.get("PS5_VK_PGO")
        try:
            os.environ.pop("PS5_VK_PGO", None)
            if b.vk_pgo() != "" or b.vk_pgo_flags() != ([], ""):
                bad.append("PS5_VK_PGO unset: not off")
            os.environ["PS5_VK_PGO"] = "gen"
            fl, dg = b.vk_pgo_flags()
            if b.vk_pgo() != "gen" or "-fprofile-instr-generate" not in fl or dg != "pgo-gen":
                bad.append("PS5_VK_PGO=gen: not the counting flags")
            with tempfile.NamedTemporaryFile(suffix=".profdata", delete=False) as f:
                f.write(b"one")
            os.environ["PS5_VK_PGO"] = f.name
            fl, dg = b.vk_pgo_flags()
            if not any(x == "-fprofile-instr-use=" + f.name for x in fl) or not dg.startswith("pgo-use-"):
                bad.append("PS5_VK_PGO=<file>: not the use flags")
            with open(f.name, "wb") as g:
                g.write(b"two")
            if b.vk_pgo_flags()[1] == dg:
                bad.append("PS5_VK_PGO=<file>: the digest does not follow the profile's contents")
            os.unlink(f.name)
            os.environ["PS5_VK_PGO"] = "/nowhere/x.profdata"
            try:
                b.vk_pgo()
                bad.append("PS5_VK_PGO=<a file that is not there>: not refused")
            except SystemExit:
                pass
        finally:
            if saved is None:
                os.environ.pop("PS5_VK_PGO", None)
            else:
                os.environ["PS5_VK_PGO"] = saved
    src = (ROOT / "ps5" / "build.py").read_text()
    if 'if vk_pgo() == "gen":   # (v0.8.67: the counters\' writer, in a counting title only)\n        skip.discard("pgo_rt.c")' not in src:
        bad.append("ps5/build.py: pgo_rt.c not in a counting title's host files")
    if "pgo_fl, pgo_digest = vk_pgo_flags() if not lib else ([], \"\")" not in src or "vk_digest + pgo_digest" not in src:
        bad.append("ps5/build.py: the renderer's own files not built with PS5_VK_PGO, or their digest without it")
    kit = (ROOT / "ps5" / "builder" / "make_kit.py").read_text()
    if 'if b.vk_pgo() == "gen":' not in kit or 'flags["flags"].append("--no-dependent-libraries")' not in kit:
        bad.append("make_kit.py: a counting kit's link without --no-dependent-libraries")
    if '"vk_pgo":' not in kit:
        bad.append("make_kit.py: kit.json does not say which profile")
    main = (ROOT / "host" / "hos_main.c").read_text()
    if "void hos_pgo_start(void) __attribute__((weak));" not in main or "if (hos_pgo_start) hos_pgo_start();" not in main:
        bad.append("hos_main.c: the counting title's writer not started once the env file is read")
    return bad


def main():
    bad = profile_part() + build_part()
    if bad:
        for x in bad:
            print("test_ps5_vk_pgo:", x)
        return 1
    print("test_ps5_vk_pgo: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
