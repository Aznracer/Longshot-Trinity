"""Check that PS5 CJK ImGui fallback font paths (/app0/fonts/ and /app0/w/Fonts/) are registered without disturbing PC paths, and (v1.5.0) that the title brings every letter of its own
Chinese, Japanese and Korean menus with it: third_party/fonts/noto-sans-cjk-menu, made by ps5/tools/menu_letters.py, against gpu/vk/menu_i18n.h."""
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


sys.path.insert(0, str(ROOT / "ps5/tools"))
import menu_letters  # noqa: E402


def letters_of(font: Path) -> set:
    """The characters an OpenType font maps (its cmap's formats 4 and 12)"""
    b = font.read_bytes()
    at = next(struct.unpack(">I", b[12 + 16 * i + 8:12 + 16 * i + 12])[0] for i in range(struct.unpack(">H", b[4:6])[0]) if b[12 + 16 * i:12 + 16 * i + 4] == b"cmap")
    out = set()
    for i in range(struct.unpack(">H", b[at + 2:at + 4])[0]):
        t = at + struct.unpack(">I", b[at + 4 + 8 * i + 4:at + 4 + 8 * i + 8])[0]
        kind = struct.unpack(">H", b[t:t + 2])[0]
        if kind == 12:
            for k in range(struct.unpack(">I", b[t + 12:t + 16])[0]):
                lo, hi, _ = struct.unpack(">III", b[t + 16 + 12 * k:t + 28 + 12 * k])
                out |= set(range(lo, hi + 1))
        elif kind == 4:
            n = struct.unpack(">H", b[t + 6:t + 8])[0] // 2
            ends = struct.unpack(f">{n}H", b[t + 14:t + 14 + 2 * n])
            starts = struct.unpack(f">{n}H", b[t + 16 + 2 * n:t + 16 + 4 * n])
            out |= {c for lo, hi in zip(starts, ends) for c in range(lo, hi + 1) if hi != 0xFFFF}
    return out


def main() -> int:
    src = (ROOT / "gpu/vk/vk_imgui.cpp").read_text(encoding="utf-8")
    if "#ifdef __PROSPERO__" not in src:
        raise SystemExit("FAIL: gpu/vk/vk_imgui.cpp missing #ifdef __PROSPERO__ guard for PS5 CJK fonts")

    expected = {
        '"ja"': ("/app0/fonts/NotoSansCJK-Regular.ttc", "/app0/fonts/YuGothM.ttc", "/app0/w/Fonts/YuGothM.ttc", r"%WINDIR%\\Fonts\\YuGothM.ttc"),
        '"zh-Hans"': ("/app0/fonts/NotoSansCJK-Regular.ttc", "/app0/fonts/msyh.ttc", "/app0/w/Fonts/msyh.ttc", r"%WINDIR%\\Fonts\\msyh.ttc"),
        '"zh-Hant"': ("/app0/fonts/NotoSansCJK-Regular.ttc", "/app0/fonts/msjh.ttc", "/app0/w/Fonts/msjh.ttc", r"%WINDIR%\\Fonts\\msjh.ttc"),
        '"ko"': ("/app0/fonts/NotoSansCJK-Regular.ttc", "/app0/fonts/malgun.ttf", "/app0/w/Fonts/malgun.ttf", r"%WINDIR%\\Fonts\\malgun.ttf"),
    }
    for lang, needles in expected.items():
        pos = src.index("{" + lang + ",")
        end = src.index("}},", pos)
        entry = src[pos:end]
        for needle in needles:
            if needle not in entry:
                raise SystemExit(f"FAIL: entry {lang} missing {needle!r}")
        if "CJK_LINUX" not in entry:
            raise SystemExit(f"FAIL: entry {lang} lost CJK_LINUX fallback")

    fonts = (ROOT / "ps5/pylib/ui_fonts.py").read_text(encoding="utf-8")
    for lang, name in menu_letters.FONTS.items():
        have = letters_of(menu_letters.OUT / f"NotoSans{name}-Menu.otf")
        missing = {c for c in menu_letters.letters(lang) if ord(c) not in have} - set(menu_letters.NAMES)
        if missing or len(have) < 400:
            raise SystemExit(f"FAIL: NotoSans{name}-Menu.otf lacks {''.join(sorted(missing))!r}: run ps5/tools/menu_letters.py")
        symbol = "longshot_font_" + lang.lower()
        if f'("{symbol}", "noto-sans-cjk-menu/NotoSans{name}-Menu.otf")' not in fonts or f'{{"{lang.replace("_", "-")}", {symbol}, {symbol}_size}}' not in src:
            raise SystemExit(f"FAIL: {symbol} is not compiled in or not used")
    if src.index("Noto Sans, the menu's letters") > src.index("for (const char* g : f.game)"):
        raise SystemExit("FAIL: the game's own font comes before the menu's letters: words of two designs")

    print("ok: PS5 /app0/fonts and /app0/w/Fonts CJK fallbacks present alongside Windows/Linux paths")
    return 0


if __name__ == "__main__":
    sys.exit(main())
