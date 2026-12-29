"""On the console the Frame generation row is off at first (v1.0.0) and Auto can be had: the row is the player's, not a variable set at every start.

host/hos_main.c set RX_VK_FRAMEGEN_MULT=2 among the console's defaults, and vk_menu.cpp read that variable as an override
of the options file with 2 as its least: the row went back to 2x at every start, and Auto (a frame for each of the display's
refreshes) could not be had by the menu, the file or the variable. Source checks, no game and no compiler.

python -I -B tests/test_ps5_framegen_fill.py
"""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main():
    host = (ROOT / "host" / "hos_main.c").read_text(encoding="utf-8")
    menu = (ROOT / "gpu" / "vk" / "vk_menu.cpp").read_text(encoding="utf-8")
    # (the row's own texts are in its module since the menu was split: gpu/vk/menu/framegen.cpp)
    row = (ROOT / "gpu" / "vk" / "menu" / "framegen.cpp").read_text(encoding="utf-8")
    header = (ROOT / "gpu" / "vk" / "vk_menu.h").read_text(encoding="utf-8")
    default = re.findall(r"\n\s*int framegen = (\d+);", header)
    shipped = "".join((ROOT / "ps5" / "settings" / n).read_text(encoding="utf-8") for n in ("longshot_env.txt", "longshot_env_remote.txt"))
    saved = re.search(r'fprintf\(f, "options_version=(\d+)\\n"\);', menu[menu.index("void save() {"):])
    checks = [
        ('{"RX_VK_FRAMEGEN_MULT", "2"}' not in host, "the console still sets RX_VK_FRAMEGEN_MULT=2 at every start"),
        (default == ["0"], "Frame generation is not off at first, on the console and elsewhere"),
        (not re.search(r"^#?\s*RX_VK_(FRAMEGEN|HDR)", shipped, re.M), "ps5/settings holds the Frame generation or HDR rows: a line there goes over the menu at every start"),
        ('{"RX_VK_AUTO_PRESET", "0"}' in (ROOT / "host" / "ps5" / "pro_settings.h").read_text(encoding="utf-8"), "a PS5 Pro's first start chooses an upscaler and a resolution of its own"),
        ('getenv("RX_VK_FRAMEGEN_MULT")) env_override(&opts.framegen, std::min(std::max(atoi(e), 1), 8))' in menu,
         "RX_VK_FRAMEGEN_MULT=1 is not Auto"),
        (bool(saved) and int(saved.group(1)) >= 7, "save() writes an options_version below 7"),
        (bool(re.search(r"#ifdef __PROSPERO__\n(?:\s*//[^\n]*\n)*\s*if \(version < 7\) opts\.framegen = 2;\n#endif", menu)),
         "an options file from before version 7 loses the console's 2x"),
        ('"Fill to %d fps"' in row and '"%dx (game at %d fps)"' in row,
         "the console's Frame generation values do not say what they do to the game's rate"),
    ]
    bad = [why for ok, why in checks if not ok]
    if bad:
        raise SystemExit("FAIL: " + "; ".join(bad))
    print("PASS: the console's Frame generation: off at first, Auto can be had, older files keep their 2x")


if __name__ == "__main__":
    main()
