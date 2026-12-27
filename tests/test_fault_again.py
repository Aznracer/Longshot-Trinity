#!/usr/bin/env python3
"""A fault that nothing ends the title for (host/posix/win32_posix.c fault_again, v1.4.8): twice it is let be, as before; the third time the thread stands still, quit_watch
(host/ps5/win32_ps5.c) is told, and where that does not end the title in ten seconds the thread asks the console itself. Another fault in between begins the count anew."""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HEAD = r'''
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static jmp_buf out;
static int slept, asked, said, bad;
#define CHECK(c) do { if (!(c)) bad++, printf("line %d: %s\n", __LINE__, #c); } while (0)
static uintptr_t hos_ps5_exe_base(void) { return 0x400000; }
'''
TAIL = r'''
int sceKernelUsleep(unsigned us) { slept += (int)(us / 1000); if (asked) longjmp(out, 1); return 0; }
int sceSystemServiceLoadExec(const char *path, const char *const *argv) { CHECK(!strcmp(path, "exit") && !argv && slept == 10000 && hos_ps5_fault_ends); asked++; return 0; }
void hos_ps5_klog_now(const char *fmt, ...) { said++; }
static int stands(int sig, uintptr_t rip, uintptr_t addr) { if (setjmp(out)) return 1; fault_again(sig, rip, addr); return 0; }
int main(void) {
    CHECK(!stands(11, 0x500000, 0x10) && !stands(11, 0x500000, 0x10));
    CHECK(!stands(11, 0x500000, 0x20) && !stands(11, 0x500000, 0x20));      /* (another address) */
    CHECK(!stands(11, 0x500004, 0x20) && !stands(11, 0x500004, 0x20));      /* (another instruction) */
    CHECK(!said && !slept && !hos_ps5_fault_ends);
    CHECK(stands(11, 0x500004, 0x20) && said == 1 && asked == 1 && hos_ps5_fault_ends);
    return bad != 0;
}
'''
ap = argparse.ArgumentParser()
ap.add_argument("--cc", default="cc")
a = ap.parse_args()
src = (ROOT / "host/posix/win32_posix.c").read_text(encoding="utf-8")
i = src.index("int sceKernelUsleep(unsigned microseconds);\nint sceSystemServiceLoadExec(")
cut = src[i:src.index("\n}\n", i) + 3]
watch = (ROOT / "host/ps5/win32_ps5.c").read_text(encoding="utf-8")
w = watch[watch.index("static void *quit_watch("):]
w = w[:w.index("\n}\n")]
assert "if (__atomic_load_n(&hos_ps5_fault_ends, __ATOMIC_ACQUIRE)) {" in w and "hos_ps5_exit(3);" in w, "quit_watch closes the title"
handler = src[src.index("static void on_signal("):]
assert handler.index("fault_again(sig,") < handler.index("previous[sig];"), "asked before the signal goes on to whoever had it"
with tempfile.TemporaryDirectory() as d:
    c, exe = Path(d) / "t.c", Path(d) / "t"
    c.write_text(HEAD + cut + TAIL, encoding="utf-8")
    subprocess.run([a.cc, "-w", "-O1", str(c), "-o", str(exe)], check=True)
    r = subprocess.run([str(exe)], capture_output=True, text=True)
print(r.stdout, end="")
sys.exit("FAIL" if r.returncode else print("PASS"))
