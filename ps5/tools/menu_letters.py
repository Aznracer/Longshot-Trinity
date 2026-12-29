#!/usr/bin/env python3
"""The menu's Chinese, Japanese and Korean letters on the console, cut out of Noto Sans CJK (SIL Open Font License 1.1).

A title can read no font of the console's, and the game's own have only the letters its texts use: the Simplified Chinese menu had holes, and the Japanese one no letters at all
(a player's report, December 28, 2026). The whole fonts are 23 MB; the menu's letters are half of one, and are in the eboot (ps5/pylib/ui_fonts.py).

    python3 ps5/tools/menu_letters.py <the folder with NotoSansJP-, KR-, SC- and TC-Regular.otf>       (pip install fonttools; again whenever gpu/vk/menu_i18n.h has new letters:
                                                                                                        tests/test_ps5_cjk_fonts.py says so)
"""
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "third_party/fonts/noto-sans-cjk-menu"
FONTS = {"ja": "JP", "ko": "KR", "zh_Hans": "SC", "zh_Hant": "TC"}
NAMES = "日本語한국어简体中文繁體中文"   # (the languages' own names, which any menu shows)


def letters(lang):
    """All of a language's letters past ASCII in the menu's table"""
    text = (ROOT / "gpu/vk/menu_i18n.h").read_text(encoding="utf-8")
    at = text.index("inline constexpr Entry k%s[] = {" % lang)
    block = text[at:text.index("\n};", at)]
    return {c for s in re.findall(r'"((?:[^"\\]|\\.)*)"', block) for c in s if ord(c) >= 0x80} | set(NAMES)


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    for lang, name in FONTS.items():
        subprocess.run(["pyftsubset", str(Path(sys.argv[1]) / f"NotoSans{name}-Regular.otf"), "--text=" + "".join(sorted(letters(lang))),
                        f"--output-file={OUT / f'NotoSans{name}-Menu.otf'}", "--layout-features=", "--no-hinting", "--desubroutinize"], check=True)


if __name__ == "__main__":
    main()
