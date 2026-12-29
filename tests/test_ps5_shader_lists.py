"""ps5/builder/shader_lists.py with one work folder for every version (Longshot Trinity v1.5.0): the prompts are drawn into the new version's title folder too. The builder keeps what it
drew by the path it wrote it to, so the next version's build kept 7 of 8 files, in the folder of the version before, and stopped with "prompts/ was not made". A stand-in for the builder
keeps its files the same way.

    python -I -B tests/test_ps5_shader_lists.py
"""
import contextlib
import importlib.util
import io
import os
import stat
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILDER = """#!%s
import json, os, sys
a = sys.argv[1:]
at = lambda k: a[a.index(k) + 1]
if a[1] == "index":
    sys.exit(0)
out, work = at("--out"), at("--prompts-work")
os.makedirs(os.path.join(out, "prompts"), exist_ok=True)
for n in ("longshot_shaders.bin", "longshot_pipeline_states_shipped.bin"):
    open(os.path.join(out, n), "w").close()
made = kept = 0
os.makedirs(work, exist_ok=True)
for n in ("External.bfotf", "hints.json"):
    stamp = os.path.join(work, n + ".stamp")
    if os.path.exists(stamp) and os.path.exists(json.load(open(stamp))):
        kept += 1
        continue
    path = os.path.join(out, "prompts", n)
    open(path, "w").close()
    json.dump(path, open(stamp, "w"))
    made += 1
print("%%d made, %%d kept" %% (made, kept))
"""


def main():
    spec = importlib.util.spec_from_file_location("shader_lists", ROOT / "ps5/builder/shader_lists.py")
    lists = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(lists)
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        builder, game, work = td / "builder", td / "game.nup", td / "work"
        builder.write_text(BUILDER % sys.executable)
        builder.chmod(builder.stat().st_mode | stat.S_IXUSR)
        game.write_text("x")
        (td / "src/assets/prompt_faces").mkdir(parents=True)

        def make(version):
            out = td / version / "PPSA99198"
            out.mkdir(parents=True, exist_ok=True)
            said = io.StringIO()
            with contextlib.redirect_stdout(said):
                lists.make(str(builder), str(td / "src"), str(game), str(work), str(out))
            assert sorted(os.listdir(out / "prompts")) == ["External.bfotf", "hints.json"], version
            return said.getvalue().strip()

        assert make("v1") == "2 made, 0 kept"
        assert make("v1") == "0 made, 2 kept"   # (the same folder: kept as before)
        assert make("v2") == "2 made, 0 kept"   # (v1's is still there)
        (work / "prompts" / ".for").unlink()    # (a work folder from before v1.5.0 says nothing)
        assert make("v3") == "2 made, 0 kept"
        assert make("v1") == "2 made, 0 kept"
    print("test_ps5_shader_lists: OK")


if __name__ == "__main__":
    main()
