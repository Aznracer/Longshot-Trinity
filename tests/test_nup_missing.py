"""A game file that is not on the PS5, or was not copied whole (host/ps5/nup_romfs.c nup_romfs_short, host/hos_main.c): the title says so on the screen instead of staying at
"Starting the game". The reader over packages written here; and where the start calls it."""
import argparse
import importlib.util
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cc", "gcc"]
ROOT = Path(__file__).resolve().parents[1]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--cc", default="gcc")
    a = ap.parse_args()
    spec = importlib.util.spec_from_file_location("nup_double_slash", ROOT / "tests/test_nup_double_slash.py")
    synth = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(synth)
    with tempfile.TemporaryDirectory(prefix="nup-missing-") as tmp:
        d = Path(tmp)
        synth.synth_nup(d / "list.nup")
        head = (d / "list.nup").read_bytes()   # (its one file, 6 bytes, is said to lie right behind it)
        (d / "whole.nup").write_bytes(head + b"voices")
        (d / "longer.nup").write_bytes(head + b"voices and more")
        (d / "cut.nup").write_bytes(head + b"vo")
        (d / "cut_in_the_list.nup").write_bytes(head[: len(head) // 2])
        exe = d / ("t.exe" if sys.platform == "win32" else "t")
        r = subprocess.run([a.cc, "-std=gnu11", "-O1", "-Wall", str(ROOT / "tests/nup_missing_test.c"), "-lzstd", "-o", str(exe)], capture_output=True, text=True)
        if r.returncode:
            if "zstd.h" in r.stderr:
                print("SKIP: no zstd headers on this PC")
                return
            raise SystemExit(r.stderr)
        end = len(head) + 6
        for name, want in (("whole", "0 of %d" % end), ("longer", "0 of %d" % end), ("cut", "4 of %d" % end), ("list", "6 of %d" % end), ("cut_in_the_list", "none"), ("not_there", "none")):
            got = subprocess.run([str(exe), str(d / (name + ".nup"))], capture_output=True, text=True).stdout.strip()
            assert got == want, "%s: %r, not %r" % (name, got, want)
    main_c = (ROOT / "host/hos_main.c").read_text(encoding="utf-8")
    at = main_c.index("if (nup_romfs_open(nup) || ((nup = hos_ps5_nup_on_drive()) != NULL && nup_romfs_open(nup))) {")
    block = main_c[at:main_c.index("if (!hos_user_dir) hos_user_dir = beside_user;", at)]
    order = [block.index(p) for p in ("nup_romfs_short(&of)", "hos_ps5_notify(note);", "} else if (GetFileAttributesA(beside_romfs) == INVALID_FILE_ATTRIBUTES) {", "hos_ps5_nup_trouble()", "hos_ps5_notify(note);\n                        Sleep(1500);", "hos_ps5_exit(1);")]
    assert order == sorted(order), "a start with no game file does not say so and close"
    print("PASS: a missing or cut-off game file is told")


if __name__ == "__main__":
    main()
