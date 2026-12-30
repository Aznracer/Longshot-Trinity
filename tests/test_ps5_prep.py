"""ps5/prep (the console's shaders prepared on a PC or Mac) is still what the console does: its default settings are
host/hos_main.c's, every console call the renderer makes has a stand-in, the driver's revision is read from the kit's script,
and the tool's own refusals come before any work."""
import pathlib
import re
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
PREP = ROOT / "ps5" / "prep"
# (how many compute pipelines the console compiles at once, for its memory: nothing of what is compiled)
CONSOLE_ALONE = {"RX_VK_COMPUTE_AT_ONCE"}


def read(p):
    return (ROOT / p).read_text(encoding="utf-8", errors="replace")


def no_comments(s):
    return re.sub(r"//[^\n]*", "", re.sub(r"/\*.*?\*/", "", s, flags=re.S))


def defaults(text):
    block = no_comments(text)
    block = block[block.index("static const char *const defaults[][2] = {"):]
    return dict(re.findall(r'\{"(\w+)", "([^"]*)"\}', block[:block.index("};")]))


def main():
    bad = []
    console, prep = defaults(read("host/hos_main.c")), defaults(read("ps5/prep/prep_main.c"))
    for k in sorted(console.keys() | prep.keys()):
        if k not in CONSOLE_ALONE and console.get(k) != prep.get(k):
            bad.append(f"{k}: the console's default is {console.get(k)}, ps5/prep/prep_main.c has {prep.get(k)}")
    asked = set()
    for p in (ROOT / "gpu" / "vk").rglob("*"):
        if p.suffix in (".cpp", ".h") and p.name != "vk_heap_who.cpp":   # (the console's heap alone: not compiled for a computer)
            asked |= set(re.findall(r"\b(hos_ps5_\w+)\s*\(", no_comments(p.read_text(encoding="utf-8", errors="replace"))))
    host = no_comments(read("ps5/prep/prep_host.cpp"))
    here = set(re.findall(r"^[\w ]+[ *]+(hos_ps5_\w+)\(", host, re.M))
    if not here:
        bad.append("no console calls found in ps5/prep/prep_host.cpp")
    bad += [f"{f}: the renderer calls it and ps5/prep/prep_host.cpp has no stand-in" for f in sorted(asked - here)]
    if not re.search(r"^MESA_REV=[0-9a-f]{40}$", read("ps5/builder/build_kit.sh"), re.M):
        bad.append("ps5/builder/build_kit.sh has no MESA_REV line for ps5/prep/prep_linux.sh to read")
    subprocess.run(["bash", "-n", str(PREP / "prep_linux.sh")], check=True)
    subprocess.run(["sh", "-n", str(PREP / "run.sh")], check=True)
    # (the builder's window: every widget its layout names is made; a missing one kept Plus's v0.3.6 source from opening)
    app = read("ps5/builder/app.py")
    init = app[app.index("class Window(QWidget)"):app.index("    def show_steps")]
    bad += [f"ps5/builder/app.py: {w} is put in the window and never made"
            for w in sorted(set(re.findall(r"add(?:Widget|Layout)\((\w+)\b", init))) if not re.search(rf"\b{w} = ", init) and w not in ("lbl", "self")]
    with tempfile.TemporaryDirectory() as d:
        r = subprocess.run([sys.executable, str(PREP / "prepare_shaders.py"), "--title", d], capture_output=True, text=True)
        if r.returncode == 0 or "no longshot_shaders.bin" not in r.stderr:
            bad.append("prepare_shaders.py takes a folder with no shader list")
    if bad:
        sys.exit("FAIL\n" + "\n".join(bad))
    print(f"ok: {len(prep)} settings and {len(asked)} console calls as the console has them")


main()
