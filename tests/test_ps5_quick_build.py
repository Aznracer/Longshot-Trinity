"""A test build makes only what changed: ps5/tools/trinity_run.py and ps5/builder/pipeline.py, with a stand-in compiler.

What a build makes of the game stays for the next version: one work folder, the newest version's taken over the first time;
an object's key names no folder, so a kit or a work folder in another place compiles nothing, a changed unit compiles
alone, and a key from before v1.5.0 is taken; the shader lists are made again only when the game file or what they are
made from changed. ls_build.py is told to keep the builder it packaged while only the kit is new, and runs as it did
otherwise.

    python -I -B tests/test_ps5_quick_build.py
"""
import contextlib
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import stat
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def quiet(fn, *args):
    with contextlib.redirect_stdout(io.StringIO()) as said:
        r = fn(*args)
    return r, said.getvalue()


def work_folder(run, top):
    run.HOME, run.WORK = str(top), str(top / "Trinity-work")
    for n, age in (("v104", 100), ("v105", 200)):
        gen = top / "Desktop" / ("Trinity-" + n) / "longshot-ps5-work" / "lift" / "gen"
        gen.mkdir(parents=True)
        (gen / "lift.key").write_text(n)
        os.utime(gen / "lift.key", (age, age))
    new = top / "Desktop" / "Trinity-v106"
    quiet(run.one_work_folder, str(new))
    for d in (new, top / "Desktop" / "Trinity-v105", top / "Trinity-work"):
        at = d if d.name == "Trinity-work" else d / "longshot-ps5-work"
        assert (at / "lift" / "gen" / "lift.key").read_text() == "v105", at
    quiet(run.one_work_folder, str(new))
    quiet(run.one_work_folder, str(top / "Desktop" / "Trinity-v107"))
    assert (top / "Desktop" / "Trinity-v107" / "longshot-ps5-work" / "lift" / "gen" / "lift.key").read_text() == "v105"
    older = top / "Desktop" / "Trinity-v104" / "longshot-ps5-work"   # (an older build's of its own, as v1.5.0's from before v1.0.0: put aside, and the one of all versions used)
    quiet(run.one_work_folder, str(older.parent))
    assert older.is_symlink() and (older / "lift" / "gen" / "lift.key").read_text() == "v105" and Path(str(older) + ".old").is_dir()
    newer = top / "Desktop" / "Trinity-v108" / "longshot-ps5-work"   # (a newer one: left as it is)
    (newer / "lift" / "gen").mkdir(parents=True)
    (newer / "lift" / "gen" / "lift.key").write_text("v108")
    quiet(run.one_work_folder, str(newer.parent))
    assert not newer.is_symlink() and not Path(str(newer) + ".old").exists()


def packaging(run, top):
    top.mkdir()
    script = top / "ls_build.py"
    script.write_text("import os\n" + run.PACKAGE + "print(1)\n")
    quiet(run.quick_package, str(top))
    text = script.read_text()
    assert text.count(run.PACKAGE.strip()) == 1 and run.QUICK in text and text.endswith("print(1)\n")
    quiet(run.quick_package, str(top))
    assert script.read_text() == text
    # run: packaged, then kept with the new kit, then packaged again when the builder changed
    dist = top / "dist"
    (dist / "kit").mkdir(parents=True)
    (dist / "kit" / "kit.json").write_text("one")
    app = dist / "builder" / "macos-arm64" / "LongshotTrinityBuilder-AppleSilicon.app" / "Contents" / "Resources"
    calls, tree = [], ["a"]

    def package(args, **kw):
        calls.append(args)
        import shutil
        shutil.rmtree(dist / "builder", ignore_errors=True)
        shutil.copytree(dist / "kit", app / "kit")
    import shutil
    import subprocess
    names = dict(os=os, shutil=shutil, subprocess=subprocess, dist=str(dist), SRC=str(top), py="py", env={}, run=package, out=lambda a, cwd=None: a[-1] + tree[0])
    for want, kit, builder in ((1, "one", "a"), (1, "two", "a"), (2, "three", "b"), (2, "four", "b")):
        (dist / "kit" / "kit.json").write_text(kit)
        tree[0] = builder
        quiet(exec, compile(run.QUICK, "quick", "exec"), dict(names))
        assert len(calls) == want and (app / "kit" / "kit.json").read_text() == kit, (kit, len(calls))


def objects(pipe, top):
    clang = top / "clang"
    top.mkdir()
    clang.write_text("#!%s\nimport sys\na = sys.argv[1:]\nif a == ['--version']:\n    print('stand-in 1')\nelse:\n    open(a[a.index('-o') + 1], 'w').write('made')\n    open(%r, 'a').write(a[a.index('-c') + 1] + '\\n')\n"
                     % (sys.executable, str(top / "made.txt")))
    clang.chmod(clang.stat().st_mode | stat.S_IEXEC)
    info = {"target_flags": ["-isysroot", "{kit}/sdk"], "game_flags": ["-I", "{gen}/rt"], "ir_flags": ["-O1"], "hot_opt": "-O2", "game_files": ["table.c"]}

    def work(name):
        gen = top / name / "lift" / "gen"
        (gen / "rt").mkdir(parents=True)
        (gen / "rt" / "a64.h").write_text("h")
        for u in ("lifted_0.ll", "lifted_1.ll", "lifted_hot_0.ll", "table.c"):
            (gen / u).write_text(u)
        return top / name, gen

    def made(work_dir, kit="kit-a"):
        (top / "made.txt").write_text("")
        quiet(pipe.compile_game, str(top / kit), info, str(work_dir), str(work_dir / "lift" / "gen"), str(clang), 2)
        return sorted(os.path.basename(l) for l in (top / "made.txt").read_text().split())
    first, gen = work("Trinity-v1")
    assert len(made(first)) == 4 and made(first) == []
    second = top / "Trinity-v2"
    os.rename(first, second)
    assert made(second, "kit-b") == [], "another folder compiles the game again"
    (second / "lift" / "gen" / "lifted_1.ll").write_text("changed")
    assert made(second) == ["lifted_1.ll"]
    # a key from before: the flags with their folders
    unit = second / "lift" / "gen" / "lifted_0.ll"
    base = hashlib.sha1((" ".join(info["target_flags"] + info["game_flags"] + info["ir_flags"] + [info["hot_opt"]]) + "stand-in 1").encode() + hashlib.sha1(b"a64.hh").digest()).hexdigest()
    old = hashlib.sha1(base.encode() + ("-isysroot %s/sdk -O1" % (top / "kit-a")).encode() + unit.read_bytes()).hexdigest()
    key = second / "obj" / "game_lifted_0.o.key"
    new = key.read_text()
    key.write_text(old)
    assert made(second) == [] and key.read_text() == new


def lists(pipe, top):
    kit, app, work = top / "kit", top / "app", top / "work"
    for d in (kit, app, work):
        d.mkdir(parents=True)
    (kit / "kit.json").write_text(json.dumps({"lists_key": "k1"}))
    game = top / "oot.nup"
    game.write_text("game")
    calls = []

    def run(cmd, env=None, what=""):
        calls.append(1)
        out = Path(cmd[cmd.index("--out") + 1])
        (out / "prompts").mkdir(exist_ok=True)
        (out / "prompts" / "External.bfotf").write_text(str(len(calls)))
        for n in pipe.LISTS[:2]:
            (out / n).write_text(str(len(calls)))
    pipe.run = run
    go = lambda to: quiet(pipe.shader_lists, str(kit), str(work), str(game), str(to), "builder", 1)
    go(app)
    other = top / "other"
    other.mkdir()
    go(other)
    assert len(calls) == 1 and (other / "longshot_shaders.bin").read_text() == "1" and (other / "prompts" / "External.bfotf").read_text() == "1"
    (kit / "kit.json").write_text(json.dumps({"lists_key": "k2"}))
    go(other)
    assert len(calls) == 2 and (other / "longshot_shaders.bin").read_text() == "2"
    game.write_text("another game")
    go(other)
    assert len(calls) == 3
    (kit / "kit.json").write_text("{}")   # (a kit from before: made each time)
    go(other), go(other)
    assert len(calls) == 5


def main():
    run, pipe = load("trinity_run", ROOT / "ps5/tools/trinity_run.py"), load("pipeline", ROOT / "ps5/builder/pipeline.py")
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        work_folder(run, td / "home")
        packaging(run, td / "ls")
        objects(pipe, td / "objects")
        lists(pipe, td / "lists")
    assert '"lists_key": lists.hexdigest()' in (ROOT / "ps5/builder/make_kit.py").read_text(encoding="utf-8")
    print("test_ps5_quick_build: OK")


if __name__ == "__main__":
    main()
