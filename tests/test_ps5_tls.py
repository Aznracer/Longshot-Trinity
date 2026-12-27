"""A thread's own variables on the console (host/ps5/tls_fast.c; no game, no console): this PC's thread_locals emulated as the console's
build has them, found by the thread pointer. What they hold is what compiler-rt's way gives: initial values, one's own, new ones after the
destructors, none of a dead thread's; with every slot taken, with more variables than a table holds, and while the switch is turned. And
that the console's build has the file and the calls it needs. `cost` says what a lookup takes both ways."""
import argparse
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CLANG = ROOT / "tools/llvm/bin/clang"   # (the build's own: gcc has no -femulated-tls)


def build_has_it():
    host = (ROOT / "host/ps5/win32_ps5.c").read_text(encoding="utf-8")   # (ps5/build.py compiles every .c of host/ps5)
    entry = host[host.index("static void *thread_trampoline(void *p) {"):]
    assert 0 < entry.find("hos_ps5_tls_thread_starts();") < entry.index("r->fn(r->arg)"), "a host thread's first act"
    main = (ROOT / "host/hos_main.c").read_text(encoding="utf-8")
    assert "hos_ps5_tls_start(" in main, "the start after the settings"
    replay = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")
    body = replay[replay.index("void replay_thread_main() {"):][:900]
    assert "hos_ps5_tls_pin(512 << 10);" in body, "the render thread says where its stack is"


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--cc", default=str(CLANG) if CLANG.exists() else "clang")
    a = p.parse_args()
    build_has_it()
    wraps = "-Wl," + ",".join(f"--wrap={n}" for n in ("malloc", "calloc", "realloc", "free"))
    small = ["-DTLS_SLOTS=8"]
    clang, gcc = [a.cc, "-femulated-tls", "-fuse-ld=lld"], ["gcc", "-DBY_HAND"]
    kinds = [("plain", clang, [], [("values", {}), ("churn", {}), ("rounds", {}), ("rounds", {"LATE": "4"}), ("rounds", {"LATE": "6"}), ("left", {}), ("switch", {}), ("pin", {}), ("pin", {"BY_SELF": "1"}),
                                 ("values", {"BEFORE": "1"}), ("churn", {"BEFORE": "1"}), *[(r, {"BY_SELF": "1", **e}) for r, e in
                                 (("values", {}), ("churn", {}), ("rounds", {"LATE": "6"}), ("left", {}), ("switch", {}))]]),
             ("small", clang, [*small, "-DTLS_VARS=8"], [("values", {"WANT_NO_SLOT": "1"}), ("churn", {}), ("rounds", {}), ("rounds", {"LATE": "6"}), ("switch", {}), ("churn", {"BY_SELF": "1"})]),
             ("tsan", gcc, ["-g", "-fsanitize=thread"], [("values", {}), ("pin", {}), ("churn", {}), ("rounds", {"LATE": "2"}), ("switch", {}),
                                                         ("churn", {"BY_SELF": "1"}), ("switch", {"BY_SELF": "1"})]),
             ("tsan small", gcc, [*small, "-DTLS_VARS=8", "-g", "-fsanitize=thread"], [("churn", {}), ("switch", {})]),
             ("asan", gcc, ["-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"], [("values", {}), ("pin", {}), ("churn", {}), ("rounds", {}), ("left", {}), ("switch", {}), ("churn", {"BY_SELF": "1"}), ("left", {"BY_SELF": "1"})])]
    with tempfile.TemporaryDirectory(prefix="ps5-tls-") as tmp:
        made = []
        for name, cc, flags, runs in kinds:
            made.append((name, runs, subprocess.Popen(
                [*cc, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-variable", "-DPS5_TLS_TEST", *flags,
                 str(ROOT / "tests/ps5_tls_test.c"), wraps, "-pthread", "-o", str(Path(tmp) / name)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)))
        jobs = []
        for name, runs, c in made:
            said = c.communicate()[0]
            if c.returncode and "san" in name and "cannot find" in said:
                print(f"({name}: no such sanitizer here: left out)")
                continue
            assert c.returncode == 0, said
            jobs += [(name, r, env, subprocess.Popen([str(Path(tmp) / name), r], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)) for r, env in runs]
        bad = 0
        for name, r, env, j in jobs:
            out = j.communicate(timeout=100)[0]
            print(f"--- {name} {r} {' '.join(f'{k}={v}' for k, v in env.items())}: exit {j.returncode}\n{out}", end="")
            bad += j.returncode != 0
        for env in ({}, {"BY_SELF": "1"}):   # (alone: they are measurements)
            out = subprocess.run([str(Path(tmp) / "plain"), "cost"], env=env, capture_output=True, text=True, timeout=60)
            print(f"--- cost {env}: exit {out.returncode}\n{out.stdout}{out.stderr}", end="")
            bad += out.returncode != 0
        assert not bad


if __name__ == "__main__":
    main()
