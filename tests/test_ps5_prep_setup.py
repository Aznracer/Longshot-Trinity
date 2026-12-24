"""ps5/prep/prepare_shaders.py --setup and a run through it, on stand-ins for WSL, Lima and the downloads: what the builder sets up by
itself on Windows and a Mac, what it says when it cannot, and that the title's two folders come back.

    python3 tests/test_ps5_prep_setup.py"""
import argparse
import hashlib
import importlib.util
import os
import stat
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("prepare_shaders", ROOT / "ps5/prep/prepare_shaders.py")
ps = importlib.util.module_from_spec(spec)
sys.dont_write_bytecode = True
spec.loader.exec_module(ps)


def program(path, text):
    path.write_text("#!/bin/bash\n" + text, encoding="utf-8")
    path.chmod(path.stat().st_mode | stat.S_IXUSR)


# (a small WSL: the Linuxes it has are files in $WSL, "default" the default one; import=no: it is not turned on)
WSL = r"""echo "$*" >> "$WSL/calls"
which=default
case $1 in
--unregister) rm -f "$WSL/$2"; exit 0 ;;
--import) [ -e "$WSL/off" ] && exit 1; [ -s "$4" ] && [ "$5 $6" = "--version 2" ] && touch "$WSL/$2"; exit $? ;;
-d) which=$2; shift 2 ;;
esac
[ "$1" = -e ] || exit 1; shift
[ -e "$WSL/$which" ] || exit 1
if [ "$1" = wslpath ]; then [ -e "$WSL/no-wslpath" ] && exit 127; echo "$3"; exit 0; fi
exec "$@"
"""
LIMACTL = r"""echo "$*" >> "$LIMA/calls"
case $1 in
list) if [ "$2" = -q ]; then [ -e "$LIMA/vm" ] && echo trinity-prep; else cat "$LIMA/vm"; fi ;;
create) echo Stopped > "$LIMA/vm" ;;
start) echo Running > "$LIMA/vm" ;;
stop) echo Stopped > "$LIMA/vm" ;;
shell) grep -q Running "$LIMA/vm" || exit 1; shift 3; HOME=$LIMA/home exec "${@:2}" ;;
esac
"""


def said(f, *args):
    """what f stops with, or its answer"""
    err, sys.stderr = sys.stderr, open(os.devnull, "w")
    keep, ps.stop = ps.stop, lambda why, code=1: (_ for _ in ()).throw(RuntimeError(why))
    try:
        return f(*args)
    except RuntimeError as e:
        return str(e)
    finally:
        sys.stderr, ps.stop = err, keep


def main():
    with tempfile.TemporaryDirectory() as d:
        d = Path(d)
        (d / "bin").mkdir()
        package, title = d / "package", d / "a title"
        package.mkdir(), title.mkdir()
        (package / "run.sh").write_text('set -e\nmkdir -p "$1/cache" "$1/radv-shader-cache"\ncat "$1/longshot_shaders.bin" > "$1/cache/made"\n'
                                        'echo x > "$1/radv-shader-cache/made"\n')
        (package / "arch").write_text("x86_64\n")
        (title / "longshot_shaders.bin").write_text("the list")
        os.environ["PATH"] = str(d / "bin") + os.pathsep + os.environ["PATH"]
        fetched = []

        def fetch(url, sha, folder):
            assert len(sha) == 64 and url.startswith("https://"), url
            fetched.append(url)
            os.makedirs(folder, exist_ok=True)
            path = os.path.join(folder, "file")
            open(path, "w").write("x")
            return path
        real_fetch, ps.fetch = ps.fetch, fetch
        a = argparse.Namespace(package=str(package), setup=True, vm="trinity-prep", work="")

        def came():
            ok = (title / "cache/made").read_text() == "the list" and (title / "radv-shader-cache/made").exists()
            for n in ("cache", "radv-shader-cache"):
                for f in (title / n).iterdir(): f.unlink()
                (title / n).rmdir()
            return ok

        # ---- Windows
        program(d / "bin/wsl", WSL)
        program(d / "bin/powershell", 'echo "$*" >> "$WSL/asked"; [ ! -e "$WSL/refused" ]\n')

        def wsl(*files):
            w = Path(tempfile.mkdtemp(dir=d))
            for f in files: (w / f).touch()
            os.environ.update(WSL=str(w), LOCALAPPDATA=str(w / "local"))
            fetched.clear()
            return w
        w = wsl()
        assert ps.on_windows("", a) == 0 and (w / ps.DISTRO).exists() and fetched == [ps.ALPINE]          # (made, once)
        assert ps.on_windows("", a) == 0 and len(fetched) == 1
        a.setup = False
        assert ps.on_windows(str(title), a) == 0 and came()                                               # (and used)
        (w / "no-wslpath").touch()
        assert "does not see" in said(ps.on_windows, "Q:\\nowhere", a)
        a.setup = True
        w = wsl("off", "default")
        assert ps.on_windows("", a) == 0                                                                  # (the default Linux, where its own is not made)
        w = wsl("off")
        assert "restart the PC, then press Build again" in said(ps.on_windows, "", a) and "--no-distribution" in (w / "asked").read_text()
        w = wsl("off", "refused")
        assert "was not turned on" in said(ps.on_windows, "", a)
        os.rename(d / "bin/wsl", d / "bin/none")
        assert "no WSL2" in said(ps.on_windows, "", a)

        # ---- a Mac
        lima = d / "lima"
        (lima / "home").mkdir(parents=True)
        os.environ["LIMA"] = str(lima)
        ps.platform.machine = lambda: "arm64"
        program(d / "bin/limactl", LIMACTL)
        assert "Rosetta is needed" in said(ps.on_mac, "", a)                                              # (x86-64 programs)
        (package / "arch").write_text("aarch64\n")
        assert ps.on_mac("", a) == 0 and (lima / "vm").read_text() == "Stopped\n"                         # (its own: made, tried, put away)
        assert "--rosetta" not in (lima / "calls").read_text()
        a.setup = False
        assert ps.on_mac(str(title), a) == 0 and came() and (lima / "vm").read_text() == "Stopped\n"
        a.setup = True
        os.rename(d / "bin/limactl", d / "bin/none2")                                                     # (no Lima: the builder's own copy)
        os.environ.update(HOME=str(d / "home"), PATH=str(d / "bin") + ":/usr/bin:/bin")
        if not ps.shutil.which("limactl"):
            assert "did not unpack" in said(ps.on_mac, "", a) and fetched[-1] == ps.LIMA % "arm64"
            tree = d / "tree/bin"
            tree.mkdir(parents=True)
            os.rename(d / "bin/none2", tree / "limactl")
            tar = d / "lima.tgz"
            ps.subprocess.run(["tar", "-czf", str(tar), "-C", str(d / "tree"), "."], check=True)
            ps.fetch = lambda url, sha, folder: str(tar)
            assert ps.on_mac("", a) == 0 and (d / "home/.longshot-trinity/lima-2.3.2/bin/limactl").exists()

        # ---- a download that is not the file expected
        ps.fetch = real_fetch
        program(d / "bin/curl", "")
        f = d / "dl"
        f.mkdir()
        (f / "thing").write_bytes(b"right")
        assert ps.fetch("https://x/thing", hashlib.sha256(b"right").hexdigest(), str(f)) == str(f / "thing")
    print("ok: WSL2 and Lima set up by the builder, or what to do said")


main()
