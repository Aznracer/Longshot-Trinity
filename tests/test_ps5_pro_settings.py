"""host/ps5/pro_settings.h: a PS5 Pro's settings are the game's own, and the files in ps5/settings only show them.

Every line of the two files is behind a #, with the value the game has: from pro_settings.h, or, for a row of the menu, from
the first preset (tests/test_ps5_presets.py holds those values). Every setting of the header is in the file. The names set
by the game are taken as its own, so a line of either file goes over them, and the Pro is asked for before any is set.

    python -I -B tests/test_ps5_pro_settings.py
"""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ROWS = {"HOS_OUTPUT_RES", "HOS_DYNRES", "RX_VK_UPSCALE", "RX_VK_SHARPNESS", "HOS_FPS_MAX", "RX_VK_ANISO", "RX_VK_GRASS_DISTANCE"}
SWITCHES = {"HOS_PS5_HAPTICS", "RX_VK_LSFG_FLOW", "HOS_PS5_KEEP_4K", "HOS_PS5_SAVES"}   # (off by itself where it does not help, or by the picture's size: the line shows a value to try)


def main():
    header = (ROOT / "host/ps5/pro_settings.h").read_text(encoding="utf-8")
    at = header.index("pro_settings_remote[]")
    pair = re.compile(r'\{"([A-Z0-9_]+)", "([^"]+)"\}')
    pro, remote = dict(pair.findall(header[:at])), dict(pair.findall(header[at:]))
    files = [(ROOT / "ps5/settings" / n).read_text(encoding="utf-8") for n in ("longshot_env.txt", "longshot_env_remote.txt")]
    for text in files:
        assert all(line.startswith("#") or not line for line in text.splitlines()), "a line of ps5/settings is on: the game's menu would lose to it"
    shown, shown_remote = (dict(re.findall(r"^#([A-Z0-9_]+)=(\S+)$", text, re.M)) for text in files)
    assert {k: v for k, v in shown.items() if k not in ROWS | SWITCHES} == pro, "longshot_env.txt and pro_settings.h say different things"
    assert ROWS <= set(shown) and not ROWS & set(pro), "a menu row is set at every start"
    assert shown["HOS_OUTPUT_RES"] == "3840x2160" and shown_remote == {**remote, "HOS_OUTPUT_RES": "3840x2160"}
    env_menu = (ROOT / "host/ps5/env_menu.h").read_text(encoding="utf-8")
    rows = env_menu[env_menu.index("static const char *const rows[]"):]
    assert set(re.findall(r'"([A-Z0-9_]+)"', rows[:rows.index("};")])) == ROWS
    main_c = (ROOT / "host/hos_main.c").read_text(encoding="utf-8")
    assert main_c.count("platform_is_pro() == 1) pro_defaults(") == 2 and "from_us[i] = 0;" in main_c
    print("test_ps5_pro_settings: OK (%d settings)" % len(pro))


if __name__ == "__main__":
    main()
