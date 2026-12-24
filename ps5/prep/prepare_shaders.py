#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
"""Prepare a title folder's shaders and pipelines on a computer, so that the PS5 does not at its first start.

  python3 ps5/prep/prepare_shaders.py --title <the PPSA99198 folder the builder made>

It prepares for the PS5 Pro. Linux: runs here. Windows: runs in WSL2. Mac: runs in a small Linux VM made with Lima.

The console's own renderer (this project's source, with the console's settings) and the console's own Vulkan driver, both built
for this machine, translate the title's shaders and build its pipelines, as the console's first start does. That start's two
folders, cache/ and radv-shader-cache/, are left in the title folder: copy them to the console with it. A second run goes on
from what is there. The builder runs this with --package, the two built already, and first with --setup, before its long build:
what this computer lacks is fetched and set up then (Lima, or a Linux of the builder's own in WSL2), or said to be missing.
ps5/prep/README.md says more."""
import argparse
import hashlib
import os
import platform
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
INPUTS = ("longshot_shaders.bin", "longshot_pipeline_states_shipped.bin", "longshot_env.txt", "longshot_options.ini")
OUTPUTS = ("cache", "radv-shader-cache")
SOURCES = ("VERSION", "gpu", "host", "game", "third_party", "ps5/builder", "ps5/pylib", "ps5/prep")   # (what the preparation is built from)
VM_WORK = "$HOME/trinity-prep"
# (what --package fetches, once, each checked against the SHA-256 here: Lima's own release, and Alpine Linux's smallest root folder,
# in which run.sh and what is beside it run as they are)
LIMA = "https://github.com/lima-vm/lima/releases/download/v2.3.2/lima-2.3.2-Darwin-%s.tar.gz"
LIMA_SHA256 = {"arm64": "40fcf4757d218735382c25ac69b82eb6cff87e85f55eb476352372080d92cf51",
               "x86_64": "ee8fdd7001c04ae27056b212cef451a5453fa9533858a2d74773dc8a179f9f6f"}
ALPINE = "https://dl-cdn.alpinelinux.org/alpine/v3.25/releases/x86_64/alpine-minirootfs-3.25.1-x86_64.tar.gz"
ALPINE_SHA256 = "b1382140c8e6c1b83d2aa7a1e2f1ea96d049110e9e75f79ea64af63ec0fa5a53"
DISTRO = "longshot-trinity"   # (the WSL Linux made here: wsl --unregister longshot-trinity takes it away)
QUIET = {"creationflags": 0x08000000} if os.name == "nt" else {}   # (no console window from the builder's)


def stop(why, code=1):
    print("prepare:", why, file=sys.stderr, flush=True)
    sys.exit(code)


def folder_mb(path):
    return sum(os.path.getsize(os.path.join(d, f)) for d, _, fs in os.walk(path) for f in fs) >> 20


def fetch(url, sha256, folder):
    """The file, downloaded once with the system's own curl (Windows 10 and macOS have it) and checked"""
    path = os.path.join(folder, url.rsplit("/", 1)[1])

    def good():
        h = hashlib.sha256()
        with open(path, "rb") as f:
            for block in iter(lambda: f.read(1 << 20), b""):
                h.update(block)
        return h.hexdigest() == sha256
    if os.path.isfile(path) and good():
        return path
    os.makedirs(folder, exist_ok=True)
    print("downloading " + url, flush=True)
    curl = os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "System32", "curl.exe") if os.name == "nt" else "/usr/bin/curl"
    try:
        r = subprocess.run([curl, "-fsSL", "--retry", "3", "--proto", "=https", "-o", path, url], stdin=subprocess.DEVNULL, **QUIET).returncode
    except OSError:
        r = 1
    if r or not os.path.isfile(path):
        stop("%s did not download: is this computer online?" % url)
    if not good():
        os.remove(path)
        stop("%s is not the file expected (its SHA-256 differs): not used" % url)
    return path


def package_arch(a):
    """What the carried preparation was built for: x86_64, or aarch64 in the Apple Silicon builder"""
    try:
        with open(os.path.join(a.package, "arch"), encoding="utf-8") as f:
            return f.read().strip()
    except OSError:
        return "x86_64"


def on_linux(title, a):
    if a.package:
        if platform.machine() not in ("x86_64", "AMD64"):
            stop("the builder's own preparation is for x86-64 Linux; this is %s" % platform.machine())
        if a.setup:
            return 0
        return subprocess.run(["sh", os.path.join(a.package, "run.sh"), title]).returncode
    return subprocess.run(["bash", os.path.join(HERE, "prep_linux.sh"), ROOT, title, os.path.expanduser(a.work)]).returncode


def on_windows(title, a):
    """In WSL2, on the Windows folders as it sees them. From the builder (--package): in a small Linux of its own, made once, and in
    WSL's default one where that cannot be made. From the source: in the default one, which has to be Ubuntu"""
    wsl = shutil.which("wsl")
    if not wsl:
        stop("this Windows has no WSL2, which the shaders are prepared in: Windows 10 version 2004 or later, or Windows 11, is needed")

    def call(*args, seconds=None):
        try:
            return subprocess.run([wsl, *args], capture_output=True, stdin=subprocess.DEVNULL, timeout=seconds, **QUIET)
        except subprocess.TimeoutExpired:
            return subprocess.CompletedProcess(args, 1, b"", b"")

    def runs(which):
        return call(*which, "-e", "true", seconds=180).returncode == 0
    which = []
    if a.package:
        mine = ["-d", DISTRO]
        if not runs(mine):
            home = os.path.join(os.environ.get("LOCALAPPDATA") or os.path.expanduser("~"), "LongshotTrinity")
            image = fetch(ALPINE, ALPINE_SHA256, home)
            print("setting up a small Linux of the builder's own in WSL2 (once)", flush=True)
            call("--unregister", DISTRO, seconds=120)   # (one left half made)
            call("--import", DISTRO, os.path.join(home, "linux"), image, "--version", "2", seconds=600)
        which = mine if runs(mine) else []
    if not which and not runs([]):
        if not a.package:
            stop("WSL2 has no Linux ready: in a terminal, wsl --install, restart the PC, and open Ubuntu once")
        # (WSL2 not turned on yet: Windows does it itself, once the player has said yes to its question)
        print("turning on WSL2: Windows asks for permission", flush=True)
        asked = subprocess.run(["powershell", "-NoProfile", "-Command",
                                "$p = Start-Process wsl.exe -ArgumentList '--install','--no-distribution' -Verb RunAs -Wait -PassThru; exit $p.ExitCode"],
                               capture_output=True, stdin=subprocess.DEVNULL, **QUIET).returncode == 0
        stop("Windows is turning on WSL2, which the shaders are prepared in: restart the PC, then press Build again" if asked else
             "WSL2 is needed to prepare the shaders and was not turned on: allow it when Windows asks, or run wsl --install "
             "--no-distribution in a terminal as administrator, then restart the PC")
    if a.setup:
        return 0

    def inside(path):
        path = path.replace("\\", "/")
        p = call(*which, "-e", "wslpath", "-a", path).stdout.decode("utf-8", "replace").strip()
        if not p.startswith("/") and path[1:3] == ":/":   # (a Linux with no wslpath: where WSL puts the drives)
            p = "/mnt/%s%s" % (path[0].lower(), path[2:])
        if not p.startswith("/") or call(*which, "-e", "test", "-e", p).returncode:
            stop("WSL does not see %s (a network drive?)" % path)
        return p
    if a.package:
        return subprocess.run([wsl, *which, "-e", "sh", inside(os.path.join(a.package, "run.sh")), inside(title)], stdin=subprocess.DEVNULL,
                              **QUIET).returncode
    return subprocess.run([wsl, "-e", "sh", "-c", 'bash "$1" "$2" "$3" "$HOME/.cache/longshot-trinity-prep"', "prep",
                           inside(os.path.join(HERE, "prep_linux.sh")), inside(ROOT), inside(title)]).returncode


def pipe(first, second):
    """first's output into second; whether both ended well"""
    p = subprocess.Popen(first, stdout=subprocess.PIPE)
    r = subprocess.run(second, stdin=p.stdout)
    p.stdout.close()
    return p.wait() == 0 and r.returncode == 0


def on_mac(title, a):
    os.environ["PATH"] += os.pathsep + "/opt/homebrew/bin" + os.pathsep + "/usr/local/bin"
    os.environ["COPYFILE_DISABLE"] = "1"   # (no ._ files in the tars)
    arm = platform.machine() == "arm64"
    if not shutil.which("limactl"):
        if not a.package:
            stop("Lima is needed on a Mac, for a small Linux VM: brew install lima (https://lima-vm.io)")
        # (the builder: Lima's own release, in a folder of the builder's, nothing installed)
        machine = "arm64" if arm else "x86_64"
        home = os.path.expanduser("~/.longshot-trinity")
        lima_home = os.path.join(home, "lima-2.3.2")
        if not os.access(os.path.join(lima_home, "bin", "limactl"), os.X_OK):
            archive = fetch(LIMA % machine, LIMA_SHA256[machine], home)
            shutil.rmtree(lima_home, ignore_errors=True)
            os.makedirs(lima_home)
            if subprocess.run(["/usr/bin/tar", "-xzf", archive, "-C", lima_home]).returncode:
                shutil.rmtree(lima_home, ignore_errors=True)
                stop("Lima did not unpack into %s" % lima_home)
            os.remove(archive)
        os.environ["PATH"] = os.path.join(lima_home, "bin") + os.pathsep + os.environ["PATH"]
    # (Rosetta runs x86-64 programs in an ARM Mac's VM: for a preparation built for those alone. The Apple Silicon builder has its own)
    rosetta = os.path.exists("/Library/Apple/usr/libexec/oah/libRosettaRuntime")
    if a.package and arm and package_arch(a) == "x86_64" and not rosetta:
        stop("Rosetta is needed: in Terminal, softwareupdate --install-rosetta")

    def lima(*args):
        return subprocess.run(["limactl", *args], capture_output=True, text=True).stdout.strip()

    def shell(cmd):
        return ["limactl", "shell", "--workdir", "/", a.vm, "bash", "-lc", cmd]

    if a.vm not in lima("list", "-q").split():
        cpus = os.cpu_count() or 8
        memory = max(6, min((os.sysconf("SC_PAGE_SIZE") * os.sysconf("SC_PHYS_PAGES") >> 30) - 6, 24))
        print("making the Linux VM '%s': %d CPUs, %d GB of memory (a few minutes, once)" % (a.vm, cpus, memory), flush=True)
        if subprocess.run(["limactl", "create", "--tty=false", "--name", a.vm, "--cpus", str(cpus), "--memory", str(memory), "--disk", "60",
                           "--vm-type", "vz"] + (["--rosetta"] if arm and rosetta else []) + ["template://ubuntu-24.04"]).returncode:
            stop("the VM was not made")
    if lima("list", a.vm, "--format", "{{.Status}}") != "Running" and subprocess.run(["limactl", "start", "--tty=false", a.vm]).returncode:
        stop("the VM did not start")
    if a.setup:   # (it is there and starts: put away until the build is done, which wants the memory)
        lima("stop", a.vm)
        return 0
    what, parts = (a.package, sorted(os.listdir(a.package))) if a.package else (ROOT, SOURCES)
    if not pipe(["tar", "--no-xattrs", "-C", what, "-cf", "-", *parts],
                shell("rm -rf %s/project && mkdir -p %s/project && tar -C %s/project -xf -" % ((VM_WORK,) * 3))):
        stop("the preparation did not go into the VM")
    names = [n for n in INPUTS + OUTPUTS if os.path.exists(os.path.join(title, n))]
    print("into the VM:", ", ".join(names), flush=True)
    if not pipe(["tar", "--no-xattrs", "-C", title, "-cf", "-", *names],
                shell("rm -rf %s/title && mkdir -p %s/title && tar -C %s/title -xf -" % ((VM_WORK,) * 3))):
        stop("the title's files did not go into the VM")
    rc = subprocess.run(shell("sh %s/project/run.sh %s/title" % ((VM_WORK,) * 2) if a.package else
                              "bash %s/project/ps5/prep/prep_linux.sh %s/project %s/title %s/work" % ((VM_WORK,) * 4))).returncode
    # (what is done comes back also when the preparation stopped half way: the next run goes on from it. Beside the title's
    # own folders first, in their place only once all of it is there)
    back = os.path.join(title, ".prep-back")
    shutil.rmtree(back, ignore_errors=True)
    os.makedirs(back)
    came = pipe(shell("cd %s/title && tar -cf - $(ls -d %s 2>/dev/null)" % (VM_WORK, " ".join(OUTPUTS))), ["tar", "-C", back, "-xf", "-"])
    if came:
        for n in OUTPUTS:
            if os.path.isdir(os.path.join(back, n)):
                shutil.rmtree(os.path.join(title, n), ignore_errors=True)
                os.rename(os.path.join(back, n), os.path.join(title, n))
    shutil.rmtree(back, ignore_errors=True)
    if a.package:   # (nothing left running once it is over)
        lima("stop", a.vm)
    if not came and not rc:
        stop("the two folders did not come back from the VM")
    return rc


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--title", help="the title folder the builder made (it has longshot_shaders.bin)")
    ap.add_argument("--package", help="the driver and renderer built already (prep_linux.sh --pack): nothing is built here")
    ap.add_argument("--setup", action="store_true", help="with --package: only see that this computer can prepare, and set up what it lacks")
    ap.add_argument("--work", default="~/.cache/longshot-trinity-prep", help="Linux: where the driver and renderer are built and kept")
    ap.add_argument("--vm", default="trinity-prep", help="Mac: the Lima VM's name (made when it is not there)")
    a = ap.parse_args()
    if not a.title and not (a.setup and a.package):
        ap.error("--title: the title folder the builder made")
    title = os.path.abspath(os.path.expanduser(a.title)) if a.title else ""
    if not a.setup and not os.path.isfile(os.path.join(title, "longshot_shaders.bin")):
        stop("no longshot_shaders.bin in %s: give the title folder the builder made" % title)
    if a.package:
        a.package = os.path.abspath(a.package)
        if not os.path.isfile(os.path.join(a.package, "run.sh")):
            stop("no preparation at %s" % a.package)
    t0 = time.time()
    rc = {"darwin": on_mac, "win32": on_windows}.get(sys.platform, on_linux)(title, a)
    if rc:
        sys.exit(rc)
    if a.setup:
        print("this computer can prepare the shaders")
        return
    for n in OUTPUTS:
        print("%s/: %d MB" % (n, folder_mb(os.path.join(title, n))))
    print("done in %.0f minutes. Copy cache/ and radv-shader-cache/ to /data/homebrew/%s/ on the PS5, in place of those there"
          % ((time.time() - t0) / 60, os.path.basename(title)))


if __name__ == "__main__":
    main()
