"""ps5/mesa-patches/0009-gpu-progress.patch: how far the GPU is, asked by a thread that loses its processor between its two reads while others hand work over and the
GPU does it. The patch's own function is right wherever that happens; the one before it was not, and its count stayed wrong."""
import re
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
patch = (ROOT / "ps5/mesa-patches/0009-gpu-progress.patch").read_text(encoding="utf-8")
hunk = re.split(r"^@@ .*$", patch[patch.index("+++ b/"):], flags=re.M)[1].strip("\n").split("\n")
sides = {side: "\n".join(l[1:] for l in hunk if l[:1] in (" ", sign)) for side, sign in (("new", "+"), ("old", "-"))}
REST = """
   uint64_t known = p_atomic_read(&queue->completed_seq);
   while (completed > known) {
      const uint64_t seen = p_atomic_cmpxchg(&queue->completed_seq, known, completed);
      if (seen == known) { known = completed; break; }
      known = seen;
   }
   return known;
}
"""
answers = {}
with tempfile.TemporaryDirectory(prefix="gpu-progress-") as d:
    for side, code in sides.items():
        code = code[code.index("uint64_t\nradv_ps5_queue_poll"):]
        end = code.index(";", code.index("const uint64_t completed =")) + 1
        (Path(d) / (side + ".inc")).write_text("static " + code[:end] + REST, encoding="utf-8")
        exe = str(Path(d) / side)
        subprocess.run(["gcc", "-std=gnu11", "-O1", "-Wall", "-Werror", "-I" + d, '-DPOLL="%s.inc"' % side, str(ROOT / "tests/ps5_gpu_progress_test.c"), "-o", exe], check=True)
        answers[side] = subprocess.run([exe], capture_output=True, text=True, timeout=60).stdout.strip()
        print(side, answers[side])
assert answers["new"].startswith("0 of "), "the count goes wrong with the patch"
assert not answers["old"].startswith("0 of "), "the test does not see what the patch is for"
print("PASS")
