"""ps5/tools/trinity_run.py settings_moved: the console's env files from before v1.5.0 become the build's own, every line behind a #.

What the old files said and the game now does by itself is dropped, a line of the player's own is kept, and a file that is
the new one already, or has nothing of the old ones, is left alone. ls_build.py's look for the old lines is taken out.

    python -I -B tests/test_ps5_run_settings.py
"""
import importlib.util
from pathlib import Path
import tempfile

ROOT = Path(__file__).resolve().parents[1]
OLD = "# before\nHOS_PS5_DISPLAY=3840x2160\nHOS_OUTPUT_RES=2560x1440\nRX_VK_SHARPNESS=55  # mine\nHOS_FPS_MAX=60\nRX_VK_TEX_MAX_DIM=4096\nHOS_PS5_CPU=1\n"
OLD_REMOTE = "HOS_PS5_DISPLAY=1920x1080\nHOS_OUTPUT_RES=2560x1440\nRX_VK_TEX_MAX_DIM=4096\nHOS_PS5_RENDER_MB=2560\nHOS_FPS_MAX=60\n"


def main():
    spec = importlib.util.spec_from_file_location("trinity_run", ROOT / "ps5/tools/trinity_run.py")
    run = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(run)
    new, remote = ((ROOT / "ps5/settings" / n).read_text(encoding="utf-8") for n in ("longshot_env.txt", "longshot_env_remote.txt"))
    text, kept = run.settings_moved(OLD, new)
    assert kept == [("RX_VK_SHARPNESS", "55"), ("HOS_PS5_CPU", "1")] and run.lines_on(text) == kept and text.startswith(new.rstrip())
    text, kept = run.settings_moved(OLD_REMOTE, remote, new)
    assert not kept and not run.lines_on(text)
    assert run.settings_moved(new, new) is None and run.settings_moved(text, remote, new) is None and run.settings_moved("HOS_PS5_CPU=1\n", new) is None
    with tempfile.TemporaryDirectory() as td:
        kit = Path(td) / "ls_build.py"
        kit.write_text('A = 1\nPRO_ENV = {"HOS_PS5_RENDER_MB": "2560", "RX_VK_TEX_MAX_DIM": "4096"}\nB = "(attribute3 %#x, 2560/1000 MiB, 4096 textures)"\n', encoding="utf-8")
        run.pro_check(td)
        run.pro_check(td)
        now = kit.read_text(encoding="utf-8")
        assert "\nPRO_ENV = {}" in now and '"(attribute3 %#x)"' in now and "4096" in (Path(td) / "ls_build.py.before-v106").read_text(encoding="utf-8")
    # (the Pro's attribute3 in ls_build.py's last look: this version's and the one before are both right, once, and any other is not)
    with tempfile.TemporaryDirectory() as td:
        kit = Path(td) / "ls_build.py"
        look = 'PRO_ATTRIBUTE3 = 0x8540040\nPRO_ENV = {}\ndef bad(param):\n    return param.get("attribute3") != PRO_ATTRIBUTE3\n'
        kit.write_text(look, encoding="utf-8")
        (Path(td) / "ls_build.py.before-v106").write_text("the oldest", encoding="utf-8")
        run.pro_check(td)
        run.pro_check(td)
        said = {}
        exec(kit.read_text(encoding="utf-8"), said)
        import json
        ours = json.loads((ROOT / "ps5/sce_sys/param.json").read_text(encoding="utf-8"))["attribute3"]
        assert not said["bad"]({"attribute3": ours}) and not said["bad"]({"attribute3": 0x8540040}) and said["bad"]({"attribute3": 0x40040}) and said["bad"]({})
        assert (Path(td) / "ls_build.py.before-v106").read_text(encoding="utf-8") == "the oldest" and (Path(td) / "ls_build.py.before-v201").read_text(encoding="utf-8") == look
    print("test_ps5_run_settings: OK")


if __name__ == "__main__":
    main()
