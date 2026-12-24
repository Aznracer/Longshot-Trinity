#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
"""Compare the shader caches a PS5 made itself with those prepare_shaders.py made for the same title folder: whether the console
would find them.

  python3 ps5/prep/compare_caches.py --title <the prepared title folder> --ps5 <address> [--port 2121]
  python3 ps5/prep/compare_caches.py --title <the prepared title folder> --ps5-dir <a copy of the console's title folder>

From the PS5 only the two caches' index files are read: cache/longshot_programs.zst.idx (the translated programs: the
translator's stamp and each program's key) and radv-shader-cache/mesa_shader_cache_db/part*/mesa_cache.idx (the driver's
compiled shaders: each one's key)."""
import argparse
import glob
import os
import re
import struct
import subprocess
import sys
import tempfile

ap = argparse.ArgumentParser()
ap.add_argument("--title", required=True, help="the title folder prepare_shaders.py was run on")
ap.add_argument("--ps5", help="the PS5's address, for its FTP server")
ap.add_argument("--port", type=int, default=2121)
ap.add_argument("--ps5-dir", help="a copy of the PS5's title folder (its cache/ and radv-shader-cache/) instead of FTP")
a = ap.parse_args()
title = os.path.abspath(os.path.expanduser(a.title))
if not a.ps5 and not a.ps5_dir:
    ap.error("give --ps5 <address> or --ps5-dir <a copy of the console's title folder>")
if not os.path.isfile(os.path.join(title, "cache", "longshot_programs.zst.idx")):
    print("no prepared cache/ in", title)
    sys.exit(1)
print("computer:", title)


def programs(path):
    d = open(path, "rb").read()
    magic, version, stamp = struct.unpack_from("<IIQ", d, 0)
    if magic != 0x58495048:
        return None, set()
    keys = {struct.unpack_from("<Q", d, o)[0] for o in range(16, len(d) - 19, 20)}
    return stamp, keys


def driver(paths):
    keys = set()
    for p in paths:
        d = open(p, "rb").read()
        if d[:7] != b"MESA_DB":
            continue
        for o in range(20, len(d) - 27, 28):
            h, size, _, off = struct.unpack_from("<QIQQ", d, o)
            if h and size and off >= 20:
                keys.add(h)
    return keys


tmp = None
ps5 = a.ps5_dir
if not ps5:
    tmp = tempfile.mkdtemp()
    ps5 = tmp
    name = os.path.basename(title)
    base = "ftp://%s:%d/%%2Fdata/homebrew/%s/" % (a.ps5, a.port, name)

    def fetch(rel):
        out = os.path.join(tmp, rel)
        os.makedirs(os.path.dirname(out), exist_ok=True)
        return subprocess.run(["curl", "-sS", "--fail", "-o", out, base + rel]).returncode == 0

    if not fetch("cache/longshot_programs.zst.idx"):
        print("could not read the PS5's cache over FTP at %s:%d: start its FTP server, or copy the folder and use --ps5-dir" % (a.ps5, a.port))
        sys.exit(2)
    listing = subprocess.run(["curl", "-sS", "--list-only", base + "radv-shader-cache/mesa_shader_cache_db/"],
                             capture_output=True, text=True).stdout.split()
    for part in sorted(p for p in listing if re.fullmatch(r"part\d+", p)):
        fetch("radv-shader-cache/mesa_shader_cache_db/%s/mesa_cache.idx" % part)

ps_stamp, ps_prog = programs(os.path.join(ps5, "cache", "longshot_programs.zst.idx"))
own_stamp, own_prog = programs(os.path.join(title, "cache", "longshot_programs.zst.idx"))
ps_drv = driver(glob.glob(os.path.join(ps5, "radv-shader-cache", "mesa_shader_cache_db", "part*", "mesa_cache.idx")))
own_drv = driver(glob.glob(os.path.join(title, "radv-shader-cache", "mesa_shader_cache_db", "part*", "mesa_cache.idx")))

print()
print("translator stamp: PS5 %016x, computer %016x: %s" % (ps_stamp or 0, own_stamp or 0, "the same" if ps_stamp == own_stamp else "DIFFERENT"))


def line(what, ps, mac):
    both = len(ps & mac)
    pct = 100.0 * both / len(ps) if ps else 0.0
    print("%s: PS5 %d, computer %d, in both %d (%.1f%% of the PS5's found in the computer's)" % (what, len(ps), len(mac), both, pct))
    return pct


p1 = line("programs (translated shaders)", ps_prog, own_prog)
p2 = line("driver cache (compiled shaders)", ps_drv, own_drv)
print()
if ps_stamp == own_stamp and p1 > 99:
    print("verdict: the translated programs are the console's own (the same stamp, the same keys). The driver cache's share is only a")
    print("guide while the PS5 holds an older build's shaders too or is still compiling: copy cache/ and radv-shader-cache/ from the")
    print("title folder to the PS5 and start; a start that goes to the game without preparing says the driver's part is right too")
else:
    print("verdict: they differ: the title and this project are of different versions, or were made with other settings")
