"""host/ps5/klog_queue.c: a slow klog holds no thread of the game, and its lines come whole and in order. No console is needed."""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument("--cc", default="gcc")
a = ap.parse_args()
if "hos_ps5_klog_queue_start();" not in (ROOT / "host/ps5/platform.c").read_text(encoding="utf-8"):
    sys.exit("FAIL: platform.c does not start the queue")
with tempfile.TemporaryDirectory(prefix="klog-queue-") as d:
    for extra in ([], ["-fsanitize=address,undefined"]):
        exe = str(Path(d) / "t")
        subprocess.run([a.cc, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror", *extra, str(ROOT / "tests/ps5_klog_queue_test.c"), "-pthread",
                        "-o", exe], check=True)
        r = subprocess.run([exe], timeout=90)
        if r.returncode:
            sys.exit("FAIL")
