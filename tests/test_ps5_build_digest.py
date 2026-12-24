#!/usr/bin/env python3
"""ps5/build.py compiles a file again when one it includes changes: every kind of file the sources include is in tree_digest
(game/sites.def was not: v0.8.88's new hook was linked with the host's old list of them)."""
import ast
import hashlib
import os
import re
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main():
    tree = ast.parse((ROOT / "ps5" / "build.py").read_text(encoding="utf-8"))
    fn = next(n for n in tree.body if isinstance(n, ast.FunctionDef) and n.name == "tree_digest")
    space = {"hashlib": hashlib, "os": os}
    exec(compile(ast.Module([fn], []), "build.py", "exec"), space)
    seen = ast.literal_eval(fn.args.kw_defaults[0])
    missing = set()
    for top in ("host", "game", "builder/rt", "gpu/vk", "gpu/render", "gpu/compat"):
        for p in (ROOT / top).rglob("*"):
            if p.suffix in (".c", ".cpp", ".h", ".hpp", ".inc") and p.is_file():
                for name in re.findall(r'^\s*#\s*include\s+"([^"]+)"', p.read_text(encoding="utf-8", errors="replace"), re.M):
                    if not name.endswith(seen):
                        missing.add(name)
    if missing:
        raise SystemExit("FAIL: a change of these compiles nothing again: %s" % ", ".join(sorted(missing)))
    with tempfile.TemporaryDirectory() as d:
        f = Path(d) / "sites.def"
        f.write_text("one")
        before = space["tree_digest"](d)
        f.write_text("two")
        if space["tree_digest"](d) == before:
            raise SystemExit("FAIL: a new hook in sites.def does not compile the host's list of them again")
    print("PASS: every kind of included file is watched")


if __name__ == "__main__":
    sys.exit(main())
