#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
"""Prepare a title folder's shaders and pipelines on a computer, so that the PS5 does not at its first start.

  python3 ps5/prep/prepare_shaders.py --title <the PPSA99198 folder the builder made>

It prepares for the PS5 Pro. Linux: runs here. Windows: runs in WSL2 (wsl --install). Mac: runs in a small Linux VM made with
Lima (brew install lima).

The console's own renderer (this project's source, with the console's settings) and the console's own Vulkan driver, both built
for this machine, translate the title's shaders and build its pipelines, as the console's first start does. That start's two
folders, cache/ and radv-shader-cache/, are left in the title folder: copy them to the console with it. A second run goes on
from what is there. The builder runs this with --package, the two built already. ps5/prep/README.md says more."""
import argparse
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
QUIET = {"creationflags": 0x08000000} if os.name == "nt" else {}   # (no console window from the builder's)


def stop(why, code=1):
    print("prepare:", why, file=sys.stderr, flush=True)
    sys.exit(code)


def folder_mb(path):
    return sum(os.path.getsize(os.path.join(d, f)) for d, _, fs in os.walk(path) for f in fs) >> 20


def on_linux(title, a):
    if a.package:
        if platform.machine() not in ("x86_64", "AMD64"):
            stop("the builder's own preparation is for x86-64 Linux; this is %s" % platform.machine())
        return subprocess.run(["sh", os.path.join(a.package, "run.sh"), title]).returncode
    return subprocess.run(["bash", os.path.join(HERE, "prep_linux.sh"), ROOT, title, os.path.expanduser(a.work)]).returncode


def on_windows(title, a):
    """In WSL's default Linux, on the Windows folders as it sees them"""
    wsl = shutil.which("wsl")
    if not wsl:
        stop("WSL2 is needed on Windows: in a terminal, wsl --install, then restart the PC")
    try:
        ready = subprocess.run([wsl, "-e", "true"], capture_output=True, timeout=120, stdin=subprocess.DEVNULL, **QUIET).returncode == 0
    except subprocess.TimeoutExpired:
        ready = False
    if not ready:
        stop("WSL2 has no Linux ready: in a terminal, wsl --install, restart the PC, and open Ubuntu once")

    def inside(path):
        r = subprocess.run([wsl, "-e", "wslpath", "-a", path.replace("\\", "/")], capture_output=True, stdin=subprocess.DEVNULL, **QUIET)
        p = r.stdout.decode("utf-8", "replace").strip()
        if r.returncode or not p.startswith("/"):
            stop("WSL does not see %s (a network drive?)" % path)
        return p
    if a.package:
        return subprocess.run([wsl, "-e", "sh", inside(os.path.join(a.package, "run.sh")), inside(title)], stdin=subprocess.DEVNULL, **QUIET).returncode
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
    if not shutil.which("limactl"):
        stop("Lima is needed on a Mac, for a small Linux VM: brew install lima (https://lima-vm.io)")
    arm = platform.machine() == "arm64"
    if a.package and arm and not os.path.exists("/Library/Apple/usr/libexec/oah/libRosettaRuntime"):
        stop("Rosetta is needed: softwareupdate --install-rosetta")

    def lima(*args):
        return subprocess.run(["limactl", *args], capture_output=True, text=True).stdout.strip()

    def shell(cmd):
        return ["limactl", "shell", "--workdir", "/", a.vm, "bash", "-lc", cmd]

    if a.vm not in lima("list", "-q").split():
        cpus = os.cpu_count() or 8
        memory = max(6, min((os.sysconf("SC_PAGE_SIZE") * os.sysconf("SC_PHYS_PAGES") >> 30) - 6, 24))
        print("making the Linux VM '%s': %d CPUs, %d GB of memory (a few minutes, once)" % (a.vm, cpus, memory), flush=True)
        if subprocess.run(["limactl", "create", "--tty=false", "--name", a.vm, "--cpus", str(cpus), "--memory", str(memory), "--disk", "60",
                           "--vm-type", "vz"] + (["--rosetta"] if arm else []) + ["template://ubuntu-24.04"]).returncode:
            stop("the VM was not made")
    if lima("list", a.vm, "--format", "{{.Status}}") != "Running" and subprocess.run(["limactl", "start", "--tty=false", a.vm]).returncode:
        stop("the VM did not start")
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
    if not came and not rc:
        stop("the two folders did not come back from the VM")
    return rc


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--title", required=True, help="the title folder the builder made (it has longshot_shaders.bin)")
    ap.add_argument("--package", help="the driver and renderer built already (prep_linux.sh --pack): nothing is built here")
    ap.add_argument("--work", default="~/.cache/longshot-trinity-prep", help="Linux: where the driver and renderer are built and kept")
    ap.add_argument("--vm", default="trinity-prep", help="Mac: the Lima VM's name (made when it is not there)")
    a = ap.parse_args()
    title = os.path.abspath(os.path.expanduser(a.title))
    if not os.path.isfile(os.path.join(title, "longshot_shaders.bin")):
        stop("no longshot_shaders.bin in %s: give the title folder the builder made" % title)
    if a.package:
        a.package = os.path.abspath(a.package)
        if not os.path.isfile(os.path.join(a.package, "run.sh")):
            stop("no preparation at %s" % a.package)
    t0 = time.time()
    rc = {"darwin": on_mac, "win32": on_windows}.get(sys.platform, on_linux)(title, a)
    if rc:
        sys.exit(rc)
    for n in OUTPUTS:
        print("%s/: %d MB" % (n, folder_mb(os.path.join(title, n))))
    print("done in %.0f minutes. Copy cache/ and radv-shader-cache/ to /data/homebrew/%s/ on the PS5, in place of those there"
          % ((time.time() - t0) / 60, os.path.basename(title)))


if __name__ == "__main__":
    main()
