"""The game's .nup on a USB drive or extended storage (Longshot Trinity v1.0.1, host/ps5/game_on_drive.h): which drives are looked at and in what order, how deep, that a file counts by
its head and not its name, that a full drive does not hold the start up; and that the console's own folders come first and the message names the drive."""
import argparse
import os
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cc", "{cc}"]
ROOT = Path(__file__).resolve().parents[1]
CODE = r"""
#include "game_on_drive.h"
int main(int argc, char **argv) {
    GameOnDrive g = {0, 0};
    char out[1024] = "";
    if (argc > 3) {   /* (why there is none: <data> <the title's folder>) */
        game_file_trouble(argv[2], argv[3], out, sizeof out);
        puts(out);
        return 0;
    }
    const int found = argc > 1 && game_on_drive(&g, argv[1], out, sizeof out);
    printf("%d %d %s\n", found, g.drives, out);
    return 0;
}
"""
GAME = 0x0400486024DEC000


def package(*ids):
    """A package's head as builder/crates/game-files/src/nup.rs has it: the titles' ids are numbers at 0xb0, 0x40 bytes apart"""
    b = bytearray(0xB0 + 0x40 * len(ids) + 100)
    b[0:4], b[0x80:0x84] = b"NUP\x01", b"TOC\x01"
    struct.pack_into("<I", b, 0x84, len(ids))
    for i, n in enumerate(ids):
        struct.pack_into("<Q", b, 0xB0 + 0x40 * i, n)
    return bytes(b)


OOT, OTHER = package(GAME, GAME), package(0x0100000000010000)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cc", default=shutil.which("gcc") or shutil.which("clang") or "cc")
    a = ap.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        t = Path(tmp)
        (t / "t.c").write_text(CODE, encoding="utf-8")
        exe = t / "t"
        subprocess.run([a.cc, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror", "-Wno-format-truncation", "-I", str(ROOT / "host/ps5"), str(t / "t.c"), "-o", str(exe)], check=True)

        def look(files, folders=()):
            mnt = t / "mnt"
            shutil.rmtree(mnt, ignore_errors=True)
            mnt.mkdir()
            for d in folders:
                (mnt / d).mkdir(parents=True)
            for name, text in files.items():
                (mnt / name).parent.mkdir(parents=True, exist_ok=True)
                (mnt / name).write_bytes(text)
            out = subprocess.run([str(exe), str(mnt)], capture_output=True, text=True, check=True, timeout=60).stdout.rstrip("\n").split(" ", 2)
            return int(out[0]), int(out[1]), out[2].replace(str(mnt) + "/", "")

        assert look({}) == (0, 0, ""), "no drive"
        assert look({}, ["usb0", "ext0"]) == (0, 0, ""), "a place with nothing mounted counts as a drive"
        assert look({"usb0/holiday.jpg": b"x"}) == (0, 1, ""), "a drive without the game"
        assert look({"usb1/Zelda OoT [v131072].NUP": OOT})[2] == "usb1/Zelda OoT [v131072].NUP", "by its head, whatever its name"
        assert look({"usb0/oot.nup": OTHER, "usb0/games/switch/dump.nup": OOT})[2] == "usb0/games/switch/dump.nup", "another game's, then two folders deep"
        assert look({"usb0/a/b/c/dump.nup": OOT})[0] == 0, "three folders deep is not looked at"
        assert look({"usb0/dump.nup": OOT, "usb0/longshottrinity/oot.nup": OOT})[2] == "usb0/longshottrinity/oot.nup", "its own folder first"
        assert look({"ext1/oot.nup": OOT, "usb3/oot.nup": OOT})[1:] == (1, "ext1/oot.nup"), "the M.2 drive (ext1) before USB"
        assert look({"ext0/oot.nup": OOT, "usb3/oot.nup": OOT})[1:] == (1, "usb3/oot.nup"), "USB before extended storage"
        assert look({"ext1/homebrew/PPSA93339/oot.nup": OOT})[1:] == (1, "ext1/homebrew/PPSA93339/oot.nup"), "a title's folder on the M.2 drive"
        assert look({"usb0/.hidden/oot.nup": OOT, "usb0/$RECYCLE.BIN/oot.nup": OOT, "usb0/._oot.nup": OOT})[0] == 0, "hidden files, a Mac's ._ ones and the bin"
        assert look({"usb0/a.nup": package(0x0100000000010000, GAME + 0x800)})[2] == "usb0/a.nup", "the second title is the game's"
        assert look({"usb0/a.nup": OOT[:0x90], "usb0/b.nup": b"0400486024dec000" * 20, "usb0/c.nup": b""})[0] == 0, "cut off in the head, the id as text, and empty"
        # why there is none
        def why(files, data=True):
            for d in ("data", "app0"):
                shutil.rmtree(t / d, ignore_errors=True)
            (t / "app0").mkdir()
            if data:
                (t / "data").mkdir()
            for name, text in files.items():
                (t / name).parent.mkdir(parents=True, exist_ok=True)
                (t / name).write_bytes(text)
            return subprocess.run([str(exe), "why", str(t / "data"), str(t / "app0")], capture_output=True, text=True, check=True, timeout=60).stdout.strip()

        ours = "data/longshottrinity/"
        assert "can't see /data" in why({}, data=False) and "ShadowMountPlus" in why({}, data=False)
        assert "no .nup found" in why({}) and "/data/longshottrinity/oot.nup" in why({}) and "USB drive" in why({ours + "notes.txt": b"x"})
        assert why({ours + "Zelda.NSP": b"PFS0"}).startswith("Zelda.NSP is not a .nup")
        assert "is empty" in why({ours + "oot.nup": b""}) and "another game's" in why({ours + "oot.nup": OTHER}) and "not whole" in why({ours + "oot.nup": OOT})
        assert "is not a .nup inside" in why({"app0/oot.nup": b"PK\x03\x04 a zip"}) and "in the game's folder" in why({"app0/oot.nup": b"PK\x03\x04 a zip"})
        assert "is not a .nup inside" in why({ours + "Zelda.nsp": b"PFS0", ours + "oot.nup": b"PFS0...."}), "a .nup's own trouble goes first"
        assert "no .nup found" in why({ours + "._oot.nup": b"x"}), "a Mac's ._ file is no game"
        if os.geteuid() == 0:   # (root reads everything: as another user)
            why({ours + "oot.nup": OOT})
            (t / ours / "oot.nup").chmod(0o600), t.chmod(0o755)
            said = subprocess.run([str(exe), "why", str(t / "data"), str(t / "app0")], capture_output=True, text=True, user=65534, group=65534).stdout
            assert "does not let the game read it" in said and "777" in said, said
        many = {"usb0/photos/%05d.jpg" % i: b"" for i in range(4500)}
        assert look({**many, "usb1/oot.nup": OOT})[2] == "usb1/oot.nup", "a full drive, then the next"
    host = (ROOT / "host/ps5/win32_ps5.c").read_text(encoding="utf-8")
    nup = host[host.index("const char *hos_ps5_nup(void) {"):]
    nup = nup[:nup.index("\n}\n")]
    assert nup.index("scan_dirs[i], discovered") < nup.index("hos_ps5_nup_on_drive()"), "the console's own folders are not looked at first"
    assert host.count("nup_is_oot(out)") == 1, "the console's own folders tell the game by something else"
    main_c = (ROOT / "host/hos_main.c").read_text(encoding="utf-8")
    assert "nup_romfs_open(nup) || ((nup = hos_ps5_nup_on_drive()) != NULL && nup_romfs_open(nup))" in main_c, "a file inside that does not open keeps the drive's from being tried"
    for place in ('"/app0"', '"/data/homebrew/PPSA93339"', '"/data/lichii/roms/oot"'):
        assert place in nup, "%s is not looked in" % place
    print("PASS: the game's file on a USB drive")


if __name__ == "__main__":
    main()
