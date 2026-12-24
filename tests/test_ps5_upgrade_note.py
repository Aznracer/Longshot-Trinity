#!/usr/bin/env python3
"""ps5/tools/upgrade_note.py: only the eboot while nothing else changed, the shaders and where they go when they did; and
RELEASE_NOTES.md has the part."""
import contextlib
import importlib.util
import io
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main():
    spec = importlib.util.spec_from_file_location("upgrade_note", ROOT / "ps5" / "tools" / "upgrade_note.py")
    note = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(note)
    same = {"shaders": 1, "sce_sys/": 1, "framegen/": 1}
    note.sys = type("Sys", (), {"argv": ["x", "old"], "exit": sys.exit})
    said = []
    for now in (same, dict(same, shaders=2), dict(same, **{"framegen/": 2})):
        note.facts = lambda ref, now=now: ("v1.0.0", now if ref == "HEAD" else same)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            note.main()
        said.append(out.getvalue())
    ok = ("only `eboot.bin`" in said[0] and "Keep your shaders" in said[0] and "The shaders changed" in said[1]
          and "`cache/` and `radv-shader-cache/` to `/data/homebrew/PPSA99198/`" in said[1] and "`eboot.bin` and `framegen/`" in said[2])
    if not ok or "\n**Upgrading" not in (ROOT / "RELEASE_NOTES.md").read_text(encoding="utf-8"):
        raise SystemExit("FAIL: %s" % said)
    print("PASS: a release says what to replace on the console")


if __name__ == "__main__":
    sys.exit(main())
