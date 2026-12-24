# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
"""The console's renderer (gpu/vk, as ps5/build.py compiles it for the PS5: __PROSPERO__, its flags, its sources) built for
Linux as longshot-prep, to prepare the console's shaders on a PC through the console's RADV built for Linux.

  python3 build_prep.py --root <Plus tree> --deps <folder with vulkanheaders, spirv-headers, vma, zstd> --out <folder>
        [--jobs N] [--only substr,...] [--opt -O2]

Only what the compile needs differs from the console's: the host's target (no -march=znver2), -fPIC, the FreeBSD headers'
Linux stand-ins (fake/). Every switch and every #ifdef __PROSPERO__ is the console's."""
import argparse
import concurrent.futures
import hashlib
import os
import platform
import subprocess
import sys

ap = argparse.ArgumentParser()
ap.add_argument("--root", required=True)
ap.add_argument("--deps", required=True)
ap.add_argument("--out", required=True)
ap.add_argument("--jobs", type=int, default=os.cpu_count() or 2)
ap.add_argument("--only", default="")
ap.add_argument("--opt", default="-O2")
ap.add_argument("--cxx", default="clang++")
ap.add_argument("--keep-going", action="store_true")
ap.add_argument("--cc", default="clang")
ap.add_argument("--zstd-lib", default="", help="libzstd.a (default: the system's -lzstd)")
a = ap.parse_args()

ROOT = os.path.abspath(a.root)
VK = os.path.join(ROOT, "gpu", "vk")
POSIX = os.path.join(ROOT, "host", "posix")
PS5 = os.path.join(ROOT, "host", "ps5")
HERE = os.path.dirname(os.path.abspath(__file__))
D = os.path.abspath(a.deps)
OBJ = os.path.join(os.path.abspath(a.out), "obj")
os.makedirs(OBJ, exist_ok=True)
def headers():
    """what every object is made of beside its own .cpp: the headers, shaders and tables it includes. A new one of any builds all again"""
    h = hashlib.sha1()
    for top in (os.path.join(ROOT, "gpu"), os.path.join(ROOT, "host"), os.path.join(ROOT, "game"), os.path.join(ROOT, "third_party", "imgui"),
                os.path.join(ROOT, "third_party", "lsfg"), HERE):
        for d, dirs, files in os.walk(top):
            dirs.sort()
            for f in sorted(files):
                if f.endswith((".h", ".hpp", ".inc", ".def", ".inl")):
                    h.update(os.path.relpath(os.path.join(d, f), ROOT if top != HERE else HERE).encode() + open(os.path.join(d, f), "rb").read())
    return h.hexdigest()


HEADERS = headers()
sys.path.insert(0, os.path.join(ROOT, "ps5", "pylib"))
import translator_files   # noqa: E402  (the stamp the console's renderer has: ps5/build.py's)

STAMP = translator_files.stamp(VK)

# (a CPU that is not x86-64, the Mac's VM: the console's x86 instructions answered by prep_arch.h, and char signed as it is on
# x86 (unsigned on ARM): the translator reads bytes as char, and the console's answers are the signed ones)
SIGNED = [] if platform.machine() in ("x86_64", "AMD64") else ["-fsigned-char"]
ARCH = [] if not SIGNED else SIGNED + ["-include", os.path.join(HERE, "prep_arch.h")]
COMMON = ARCH + ["-ffp-contract=off", "-DA64_HOST_BASE=0x1000000000ULL", "-fno-omit-frame-pointer", "-g0", "-Wno-everything",
          "-D__PROSPERO__=1", "-fPIC", "-I" + os.path.join(HERE, "fake")]
vfl = COMMON + ["-Dmkdir=hos_ps5_mkdir", "-I" + POSIX, "-D_GNU_SOURCE", "-include", "dlfcn.h", "-include", os.path.join(PS5, "win32_ps5.h"),
                "-include", "algorithm", "-include", "cstdio", "-include", "cstdlib", "-include", "cstring",
                "-include", "functional", "-include", "string", "-include", "vector",
                "-std=c++20", "-stdlib=libc++", a.opt, "-DNDEBUG", "-fexceptions", "-fcxx-exceptions", "-DVK_NO_PROTOTYPES",
                "-DMKWVK_BUILDING", "-DLONGSHOT_RELEASE", "-DMKWVK_INCLUDES=2",
                "-I" + os.path.join(VK, "compat"), "-I" + os.path.join(ROOT, "gpu", "compat"), "-I" + os.path.join(VK, "eden"),
                "-I" + os.path.join(ROOT, "gpu", "third_party", "suyu"),
                "-I" + os.path.join(VK, "sirit", "include"), "-I" + os.path.join(VK, "sirit", "src"),
                "-I" + os.path.join(D, "spirv-headers", "include"), "-I" + os.path.join(D, "spirv-headers", "include", "spirv", "unified1"),
                "-I" + os.path.join(D, "vulkanheaders", "include"), "-I" + VK, "-I" + os.path.join(HERE, "gen"),
                "-I" + os.path.join(D, "vma", "include")] + \
    (["-I" + os.path.join(D, "zstd", "lib")] if os.path.isdir(os.path.join(D, "zstd", "lib")) else [])
imgui = os.path.join(ROOT, "third_party", "imgui")
imgui_fl = ["-I" + imgui, "-DIMGUI_IMPL_VULKAN_NO_PROTOTYPES", "-DIMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS",
            "-DIMGUI_DISABLE_WIN32_FUNCTIONS", "-DIMGUI_DISABLE_DEMO_WINDOWS", "-DIMGUI_DISABLE_DEBUG_TOOLS"]
LSFG = os.path.join(ROOT, "third_party", "lsfg")
lsfg_fl = ["-DLONGSHOT_LSFG", "-I" + os.path.join(VK, "lsfg"), "-I" + LSFG]


def uses_rtti(path):
    try:
        t = open(path, encoding="utf-8", errors="replace").read()
    except OSError:
        return False
    return "dynamic_cast" in t or "typeid" in t


def vk_sources():
    out = []
    for sub in ("eden", os.path.join("sirit", "src")):
        for d, _, files in os.walk(os.path.join(VK, sub)):
            out += [os.path.join(d, f) for f in files if f.endswith(".cpp")]
    out += [os.path.join(VK, f) for f in os.listdir(VK) if f.endswith(".cpp")]
    for sub in ("menu", "texdecode"):
        d = os.path.join(VK, sub)
        out += [os.path.join(d, f) for f in os.listdir(d) if f.endswith(".cpp")] if os.path.isdir(d) else []
    return sorted(out)


jobs = []
for f in ("imgui.cpp", "imgui_draw.cpp", "imgui_tables.cpp", "imgui_widgets.cpp", "backends/imgui_impl_vulkan.cpp"):
    jobs.append((os.path.join(imgui, *f.split("/")), "vk_imgui_" + os.path.basename(f)[:-4] + ".o", vfl + imgui_fl))
for s in vk_sources():
    b = os.path.basename(s)
    if b in ("vk_ngx_msvc_rt.cpp", "vk_crash_window.cpp"):
        continue
    rel = os.path.relpath(s, os.path.join(ROOT, "gpu")).replace(os.sep, "_")[:-4]
    fl = vfl + (["-DLONGSHOT_SHADER_STAMP=0x%sull" % STAMP] if b == "vk_shader.cpp" else []) + \
        (lsfg_fl if b == "vk_framegen.cpp" else []) + \
        (imgui_fl if b in ("vk_imgui.cpp", "vk_menu.cpp", "reshade.cpp") else []) + (["-frtti"] if uses_rtti(s) else [])
    jobs.append((s, "vk_" + rel + ".o", fl))
for lsfg_dir in (os.path.join(VK, "lsfg"), LSFG):
    if os.path.isdir(lsfg_dir):
        for f in sorted(os.listdir(lsfg_dir)):
            if f.endswith(".cpp"):
                jobs.append((os.path.join(lsfg_dir, f), "lsfg_" + f[:-4] + ".o", vfl + lsfg_fl))
jobs.append((os.path.join(VK, "fsr4", "fsr411.cpp"), "fsr4_fsr411.o",
             vfl + ["-include", os.path.join(VK, "vk_loader.h"), "-I" + os.path.join(VK, "fsr4")]))
if a.only:
    keys = a.only.split(",")
    jobs = [j for j in jobs if any(k in j[0] for k in keys)]


def compile_one(j):
    src, obj, fl = j
    o = os.path.join(OBJ, obj)
    key = hashlib.sha1((" ".join(fl) + a.cxx + HEADERS).encode() + open(src, "rb").read()).hexdigest()
    if os.path.exists(o) and os.path.exists(o + ".key") and open(o + ".key").read() == key:
        return (src, 0, "")
    r = subprocess.run([a.cxx] + fl + ["-c", src, "-o", o], capture_output=True, text=True)
    if r.returncode == 0:
        open(o + ".key", "w").write(key)
    return (src, r.returncode, r.stderr)


failed = 0
with concurrent.futures.ThreadPoolExecutor(a.jobs) as ex:
    for src, rc, err in ex.map(compile_one, jobs):
        if rc:
            failed += 1
            print("FAILED", os.path.relpath(src, ROOT))
            print("\n".join(l for l in err.splitlines() if "error" in l)[:3000])
print("prep: %d files, %d failed, stamp %s" % (len(jobs), failed, STAMP))
if failed or a.only:
    sys.exit(1 if failed else 0)

# ---- the tool: its own two files, the Linux host's Win32 layer (host/posix/win32_posix.c, as a Linux build has it), the
# renderer's objects ----
OUT = os.path.abspath(a.out)


def win32_posix_source():
    """host/posix/win32_posix.c as a Linux build has it; on a CPU that is not x86-64, its crash handler's register copy (the
    x86 machine context, a crash report's) left out: nothing of the shaders reads it"""
    src = os.path.join(POSIX, "win32_posix.c")
    if not ARCH:
        return src
    import re
    text = open(src, encoding="utf-8").read()
    start = text.index("#define HOS_FAULT_WRITE(uc) (((uc)->uc_mcontext.gregs[REG_ERR] & 2) != 0)")
    end = text.index("#endif", text.index("g[REG_RIP] = (greg_t)c->Rip;", start))
    text = text[:start] + ("#define HOS_FAULT_WRITE(uc) 0\n"
                           "static void context_from(CONTEXT *c, const ucontext_t *uc) { (void)uc; memset(c, 0, sizeof *c); }\n"
                           "static void context_to(ucontext_t *uc, const CONTEXT *c) { (void)uc; (void)c; }\n") + text[end:]
    out = os.path.join(OUT, "win32_posix_prep.c")   # (its quoted includes found through -I host/posix, as beside it)
    open(out, "w", encoding="utf-8").write(text)
    return out


own = [(os.path.join(HERE, "prep_main.c"), "prep_main.o", [a.cc, "-O1", "-g0"] + SIGNED),
       (os.path.join(HERE, "prep_host.cpp"), "prep_host.o", [a.cxx, "-std=c++20", "-stdlib=libc++", "-O1", "-g0", "-fPIC"] + SIGNED + ["-I" + VK,
                                                            "-I" + os.path.join(ROOT, "host")]),
       (win32_posix_source(), "win32_posix.o",
        [a.cc, "-O1", "-g0", "-fPIC"] + SIGNED + ["-D_GNU_SOURCE", "-DA64_HOST_BASE=0x1000000000ULL", "-I" + POSIX, "-I" + os.path.join(ROOT, "host"),
         "-I" + os.path.join(D, "vulkanheaders", "include"), "-Wno-everything"])]
for src, obj, cmd in own:
    r = subprocess.run(cmd + ["-c", src, "-o", os.path.join(OUT, obj)], capture_output=True, text=True)
    if r.returncode:
        print("FAILED", src)
        print(r.stderr[-3000:])
        sys.exit(1)
objs = [os.path.join(OUT, o) for _, o, _ in own] + sorted(os.path.join(OBJ, f) for f in os.listdir(OBJ) if f.endswith(".o"))
zstd = [a.zstd_lib] if a.zstd_lib else ["-lzstd"]
r = subprocess.run([a.cxx, "-stdlib=libc++", "-o", os.path.join(OUT, "longshot-prep")] + objs + zstd + ["-lpthread", "-ldl"], capture_output=True, text=True)
if r.returncode:
    print("the link failed:")
    print("\n".join(sorted(set(l for l in r.stderr.splitlines() if "undefined reference" in l)))[:4000] or r.stderr[-3000:])
    sys.exit(1)
print("prep: linked", os.path.join(OUT, "longshot-prep"))
