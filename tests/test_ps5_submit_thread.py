"""ps5/mesa-patches/0003-submit-thread.patch: the driver's submissions made by one thread, in order, each with a suspend point after it
sooner or later, the caller never held; with HOS_PS5_GPU_SUBMIT_THREAD=0 as before. The patch's own lines run over a stand-in system."""
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
patch = (ROOT / "ps5/mesa-patches/0003-submit-thread.patch").read_text(encoding="utf-8")
part = patch[patch.index("+++ b/src/amd/vulkan/winsys/ps5/radv_ps5_platform.c"):]
new = "\n".join(l[1:] for l in part.split("\n")[1:] if l[:1] in ("+", " ") and not l.startswith("+++"))
code = new[new.index("static uint64_t radv_ps5_submit_ns[5];"):]
code = code[:code.index("times[i] = p_atomic_xchg(&radv_ps5_submit_ns[i], 0);")] + "times[i] = p_atomic_xchg(&radv_ps5_submit_ns[i], 0);\n}\n"
with tempfile.TemporaryDirectory(prefix="submit-thread-") as d:
    (Path(d) / "submit.inc").write_text(code, encoding="utf-8")
    for extra in ([], ["-fsanitize=thread", "-g"]):
        exe = str(Path(d) / "t")
        subprocess.run(["gcc", "-std=gnu11", "-O1", "-Wall", "-Werror", *extra, "-I" + d, str(ROOT / "tests/ps5_submit_thread_test.c"), "-pthread", "-o", exe], check=True)
        for mode, env in (("handed", {}), ("before", {"HOS_PS5_GPU_SUBMIT_THREAD": "0"})):
            r = subprocess.run([exe, mode], env={**os.environ, **env}, capture_output=True, text=True, timeout=120)
            if r.returncode:
                sys.exit("FAIL %s %s: %s%s" % (mode, extra, r.stdout, r.stderr[-1500:]))
            if not extra: print(r.stdout.strip())
