"""The console's start-up screen (gpu/vk/start_screen.h: the title's own background, the bar under it), drawn here as it is: Dear ImGui, the bundled fonts and a small rasterizer, no GPU.

- its first frame is the picture the console shows while the title is launched (ps5/sce_sys/pic1.dds), to a level of 255 on average (with Pillow that reads BC7; skipped without);
- the picture makes room for the words, the more there are, at every size of the menu's text, and comes back;
- the gradient's numbers are those the picture's knot and words were cut out with (ps5/tools/start_art.py), and the build compiles that file in (ps5/build.py);
- vk_menu.cpp draws it where the build has it, with the fade at its end, and vk_imgui.cpp lets the picture go when the screen is over.
"""
import argparse
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def numbers(text):
    return [float(x) for x in re.findall(r"(?<![\w.])\d+(?:\.\d+)?", text.replace("f,", ",").replace("f}", "}"))]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default="c++")
    ap.add_argument("--keep", help="a folder for the pictures")
    a = ap.parse_args()
    read = lambda p: (ROOT / p).read_text(encoding="utf-8")
    screen, tool, menu, ui, build = (read(p) for p in ("gpu/vk/start_screen.h", "ps5/tools/start_art.py", "gpu/vk/vk_menu.cpp", "gpu/vk/vk_imgui.cpp", "ps5/build.py"))
    mine = numbers(re.search(r"kStops\[\] = \{(.*?)\};", screen, re.S).group(1))
    theirs = numbers(re.search(r"^STOPS = \((.*?)\)   #", tool, re.S | re.M).group(1))
    assert mine == theirs and len(mine) == 40, (mine, theirs)
    box = [int(x) for x in re.search(r"^BOX = \((.*?)\)", tool, re.M).group(1).split(",")]
    assert "kArtX0 = %d, kArtY0 = %d, kArtX1 = %d, kArtY1 = %d," % tuple(box) in screen
    draw = menu[menu.index("void draw_startup(ui::Ctx& c) {"):menu.index("void startup_fade_to(float f)")]
    assert re.search(r"if \(ImTextureData\* art = ui::start_art\(\)\) \{.*?ui::start_screen::draw\(c, v, art->GetTexRef\(\), state, ImGui::GetIO\(\)\.DeltaTime\);\s*return fade\(\);", draw, re.S)
    assert re.search(r"startup_on\.store\(false.*?ui::start_art_done\(\);\s*return;", menu, re.S)
    assert ui.count("    art_go();\n") == 2 and "ImGui::UnregisterUserTexture(art_);" in ui
    assert 'start_art.write(os.path.join(gen_dir, "trinity_start_art.h"))' in build and '"trinity_start_art.h")) if os.path.exists(h)' in build
    sys.path.insert(0, str(ROOT / "ps5/pylib"))
    import start_art
    head = start_art.header()
    assert "#define TRINITY_START_ART 1" in head and "trinity_start_art[%d]" % (ROOT / "ps5/art/start_art.rgba.zst").stat().st_size in head
    cc = shutil.which("cc") or shutil.which("gcc")
    with tempfile.TemporaryDirectory(prefix="start-screen-") as d:
        d = Path(d)
        z, im = ROOT / "third_party/zstd/lib", ROOT / "third_party/imgui"
        jobs = [[cc, "-O1", "-w", "-DZSTD_DISABLE_ASM", f"-I{z}", f"-I{z / 'common'}", "-c", str(f), "-o", str(d / (f.stem + ".zo"))] for f in [*z.glob("common/*.c"), *z.glob("decompress/*.c")]]
        jobs += [[a.cxx, "-O1", "-w", "-std=c++20", f"-I{im}", "-c", str(im / (n + ".cpp")), "-o", str(d / (n + ".zo"))] for n in ("imgui", "imgui_draw", "imgui_tables", "imgui_widgets")]
        jobs += [[a.cxx, "-O2", "-std=c++20", "-Wall", "-Wno-unused", f"-I{im}", f"-I{z}", f"-I{ROOT / 'gpu/vk'}", f"-I{ROOT / 'gpu/vk/compat'}", "-c", str(ROOT / "tests/start_screen_test.cpp"), "-o", str(d / "t.zo")]]
        for j in jobs:
            subprocess.run(j, check=True)
        subprocess.run([a.cxx, *map(str, d.glob("*.zo")), "-o", str(d / "t")], check=True)
        out = Path(a.keep) if a.keep else d
        for w, h, size in ((1280, 720, 1), (1280, 720, 3), (1720, 720, 2), (1920, 1080, 2)):
            r = subprocess.run([str(d / "t"), str(ROOT), str(out), str(w), str(h), str(size)], capture_output=True, text=True, timeout=120)
            assert r.returncode == 0, "%dx%d, size %d: %s%s" % (w, h, size, r.stdout, r.stderr)
        try:
            from PIL import Image, ImageChops, ImageStat
            theirs = Image.open(ROOT / "ps5/sce_sys/pic1.dds").convert("RGB").resize((1920, 1080), Image.LANCZOS)
        except Exception as e:   # (no Pillow, or one that does not read BC7)
            theirs = None
            print("test_start_screen: the console's picture not compared (%s)" % e)
        if theirs:
            apart = ImageStat.Stat(ImageChops.difference(Image.open(out / "first.ppm").convert("RGB"), theirs)).mean
            assert max(apart) < 1.0, apart
    print("PASS: the start-up screen is the title's own picture, with the bar under it")


if __name__ == "__main__":
    main()
