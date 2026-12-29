"""gpu/vk/menu/console_texts_ps5.h: the console's words for the menu's rows, and the rows only a PC has.

Every key there is a row's (a row renamed or taken out would leave the PC's words, or show again), no help names a PC's
things, and the Trinity theme is the console's, with the palette's texts readable: 4.5 to 1 on their grounds.

    python -I -B tests/test_ps5_menu_texts.py
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))
from menu_model_fixture import game_rows, module_rows  # noqa: E402

PC = re.compile(r"\b(PC|Windows|NVIDIA|RTX|F11|F1|Insert|Esc|Shift|Caps Lock|keyboard|mouse|monitor|window|RenHDrum)\b")


def luminance(rgb):
    part = [c / 255 for c in rgb]
    part = [c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4 for c in part]
    return 0.2126 * part[0] + 0.7152 * part[1] + 0.0722 * part[2]


def contrast(a, b):
    a, b = sorted((luminance(a), luminance(b)), reverse=True)
    return (a + 0.05) / (b + 0.05)


def main():
    text = (ROOT / "gpu/vk/menu/console_texts_ps5.h").read_text(encoding="utf-8")
    menu = (ROOT / "gpu/vk/vk_menu.cpp").read_text(encoding="utf-8")
    helps = {m.group(1): "".join(re.findall(r'"([^"]*)"', m.group(2))) for m in re.finditer(r'^\s{8}\{"([^"]+)",((?:\s*"[^"]*")+)\}', text, re.M)}
    hidden = re.findall(r'"([^"]+)"', text[text.index("inline bool hidden"):])
    keys = {r["key"].strip('"') for r in module_rows() + game_rows() if "key" in r} | set(re.findall(r'return "(\w+)";', menu[menu.index("const char* ini_key("):][:9000]))
    titles = set(re.findall(r'\{TAB_\w+, "([^"]+)"', menu))
    missing = [k for k in list(helps) + hidden if k not in keys and not (k.startswith("@") and k[1:] in titles)]
    slug = lambda t: re.sub(r"[^a-z0-9]+", "_", t.lower()).strip("_")
    missing = [k for k in missing if k not in {slug(t) for t in titles}]
    assert not missing, "no row has the key: %s" % missing
    assert len(helps) > 12 and len(hidden) > 12
    said = {k: PC.findall(v) for k, v in helps.items() if PC.search(v)}
    assert not said, "a PC's words on the console: %s" % said
    assert not set(helps) & set(hidden)
    # the theme
    ui = (ROOT / "gpu/vk/vk_ui.h").read_text(encoding="utf-8")
    theme = ui[ui.index("if (theme == kTrinity) {"):]
    theme = {k: tuple(int(x) for x in v.split(",")[:3]) for k, v in re.findall(r"(k\w+) = rgba\(([^)]*)\)", theme[:theme.index("return;")])}
    for ink, ground in (("kInk", "kCellDark"), ("kInk", "kCellName"), ("kInkBright", "kCellNameSel"), ("kInkBright", "kSelStart"), ("kInk", "kBox"), ("kSoft", "kBox"), ("kDim", "kCellDark"),
                        ("kGoldInk", "kGold"), ("kGoldInk", "kGoldHi"), ("kGoldHi", "kColumn"), ("kGoldHi", "kBox"), ("kAccent", "kBox"), ("kBannerInk", "kBannerTop"), ("kBannerInk", "kBanner"),
                        ("kInkBright", "kTabInset"), ("kInk", "kKeyCap"), ("kInk", "kKeyCapHi"), ("kInk", "kBar"), ("kInk", "kPanel"), ("kInk", "kListen")):
        assert contrast(theme[ink], theme[ground]) >= 4.5, "%s on %s: %.1f to 1" % (ink, ground, contrast(theme[ink], theme[ground]))
    header = (ROOT / "gpu/vk/vk_menu.h").read_text(encoding="utf-8")
    assert re.search(r"#ifdef __PROSPERO__\n    int menu_theme = 2;", header), "the console does not start with the Trinity theme"
    print("test_ps5_menu_texts: OK (%d texts, %d rows of a PC's)" % (len(helps), len(hidden)))


if __name__ == "__main__":
    main()
