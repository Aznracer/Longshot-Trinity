#!/usr/bin/env python3
"""One command for a test on the console: build, install, record the log, and sum it up.

    python3 trinity_run.py ~/Downloads/Longshot-Trinity-v1.4.7-test.patch
        builds it (ls_build.py in ~/nxnative), puts the new eboot.bin on the console, records the log until Ctrl+C,
        and writes a short summary beside the run before it: ~/trinity_v1.4.7.txt
    python3 trinity_run.py --log v1.4.7            only the log and its summary (the build is installed already)
    python3 trinity_run.py --install v1.4.7        installs a build made earlier, then the log
    python3 trinity_run.py --sum ~/klog_v147.txt   only the summary of a log there is
    python3 trinity_run.py --shaders v2.0.0        makes a build's shaders on this computer (some ten minutes; the PS5 takes an hour)
        and copies them to the console. Made already, they are only copied
    python3 trinity_run.py --test64 off            ends the trial of v2.0.2's second test: the console's own shaders go back in their place, and the others go
    python3 trinity_run.py --fresh <patch>         builds and installs it, then plays once as a new player: with the settings and the list of shaders one
        gets, not those your console learned. Yours are kept and put back after the run (buttons, debug tools and autosave stay as you have them).
        --fresh v2.0.1 does it with a build that is installed already
    python3 trinity_run.py --mine                  puts your own settings back, had such a run ended early
    python3 trinity_run.py --profile <patch>       records a new play profile first: a build that counts what the renderer
        does (slower to play), 10 to 15 minutes of play, the profile made from it, then the build made with it, as above
    python3 trinity_run.py --profile-take <patch>  the same from the play on: the counting build is installed and was played

The summary has frame rates, times and memory by place, in the order you went. A test build measures itself where the most is in view, for some seconds: what the graphics
chip's passes took, and where the busiest processor thread's time went, by the names of the port's own functions. Nothing of the game. Send that; the whole log only if it is
asked for."""
import bisect
import collections
import glob
import hashlib
import json
import lzma
import os
import re
import subprocess
import sys
import time

PS5 = os.environ.get("PS5_IP", "192.168.1.18")
FOLDER = "/data/homebrew/PPSA99198/"
HOME = os.path.expanduser("~")
RUNS = os.path.join(HOME, ".trinity_runs.json")
PLACES = {"HyruleField": "Hyrule Field/L. Hylia", "KokiriForest": "Kokiri Forest", "KakarikoVillage": "Kakariko", "SacredForestMeadow": "Sacred Grove", "LakeHylia": "Lake Hylia"}


def stop(text):
    sys.exit("\n" + text)


def short(version):
    return version.replace(".", "")


def place_name(at):
    first = at.split("_")[0]
    return PLACES.get(first, first)


def pro_check(kit):
    """ls_build.py looks for a PS5 Pro's settings among the lines of the longshot_env.txt the builder wrote. Since v1.5.0 the game has them itself and every line is behind a #:
    it is told to look for none, the old file kept beside it. And it looks for the Pro's attribute3, which is another since v2.0.1 (VRR): either is right, as an older version can be built too"""
    path = os.path.join(kit, "ls_build.py")
    with open(path, encoding="utf-8") as f:
        was = f.read()
    now = re.sub(r"^PRO_ENV = \{[^}\n]*\}.*$", "PRO_ENV = {}   # (Longshot Trinity v1.5.0: the game's own, host/ps5/pro_settings.h)", was, flags=re.M)
    now = re.sub(r", \d+/\d+ MiB, \d+ textures\)", ")", now)
    settings_too = now != was
    now = re.sub(r"^PRO_ATTRIBUTE3 = 0x8540040\b", "PRO_ATTRIBUTE3 = 0x8440040", now, flags=re.M)
    now = now.replace('param.get("attribute3") != PRO_ATTRIBUTE3', 'param.get("attribute3") not in (PRO_ATTRIBUTE3, 0x8540040)')
    if now != was:
        kept = path + (".before-v201" if os.path.exists(path + ".before-v106") else ".before-v106")
        with open(kept, "w", encoding="utf-8") as f:
            f.write(was)
        with open(path, "w", encoding="utf-8") as f:
            f.write(now)
        print("ls_build.py %s (the one before: %s)" % ("no longer looks for the PS5 Pro's settings in the file: the game has them" if settings_too else "knows v2.0.1's title flags, for VRR", os.path.basename(kept)))


WORK = os.path.join(HOME, "Trinity-work")   # (one for every version: what a build makes of the game, ~8 GB)
PACKAGE = 'run([py, "-I", os.path.join(SRC, "ps5", "builder", "package.py"), "--system", "macos-arm64", "--folder-only"], cwd=SRC, env=env)\n'
QUICK = '''# (Longshot Trinity v1.5.0: the builder made last time is used again with this build's kit, unless something of the builder itself changed: trinity_run.py put this here)
def builder_of(where):
    trees = [out(["git", "rev-parse", "HEAD:" + d], cwd=SRC) for d in ("builder", "ps5/builder", "ps5/sce_sys", "ps5/deps/PS5_Vulkan", "third_party")]
    return "\\n".join(trees) if all(trees) else ""
_top = os.path.join(dist, "builder", "macos-arm64")
_kit = os.path.join(_top, "LongshotTrinityBuilder-AppleSilicon.app", "Contents", "Resources", "kit")
_mark, _now = os.path.join(_top, "packaged-from.txt"), builder_of(SRC)
if _now and os.path.isdir(_kit) and os.path.exists(_mark) and open(_mark).read() == _now:
    print("the builder is the one made before; only its kit is new")
    shutil.rmtree(_kit)
    if subprocess.run(["/bin/cp", "-Rc", os.path.join(dist, "kit"), _kit], capture_output=True).returncode != 0:
        shutil.rmtree(_kit, ignore_errors=True)
        shutil.copytree(os.path.join(dist, "kit"), _kit, symlinks=True)
else:
    ''' + PACKAGE + '''    if _now:
        with open(_mark, "w") as f:
            f.write(_now)
'''


def quick_package(kit):
    """ls_build.py made the whole builder app again for every build: told to keep it while only the kit changed"""
    path = os.path.join(kit, "ls_build.py")
    with open(path, encoding="utf-8") as f:
        was = f.read()
    if QUICK in was or was.count(PACKAGE) != 1:
        return
    now = was.replace(PACKAGE, QUICK)
    try:
        compile(now, path, "exec")
    except SyntaxError:
        return
    with open(path, "w", encoding="utf-8") as f:
        f.write(now)
    print("ls_build.py keeps the builder it made while only the kit changes")


def one_work_folder(out):
    """What a build makes of the game (its translation, 494 compiled files, its shader lists) in one folder for every version: a new version's folder began with none of it, and
    made it all again. The newest version's own is taken over the first time"""
    link = os.path.join(out, "longshot-ps5-work")
    if os.path.islink(link) and os.path.isdir(link):
        return
    if not os.path.isdir(WORK):
        made = [d for d in glob.glob(os.path.join(HOME, "Desktop", "Trinity-v*", "longshot-ps5-work")) if not os.path.islink(d) and os.path.isfile(os.path.join(d, "lift", "gen", "lift.key"))]
        if made:
            newest = max(made, key=lambda d: os.path.getmtime(os.path.join(d, "lift", "gen", "lift.key")))
            os.rename(newest, WORK)
            os.symlink(WORK, newest)
            print("What earlier builds made of the game is in %s now, for every version (from %s)" % (WORK, os.path.basename(os.path.dirname(newest))))
        else:
            os.makedirs(WORK)
    os.makedirs(out, exist_ok=True)
    if os.path.islink(link):   # (to a folder that is gone)
        os.remove(link)
    key = os.path.join("lift", "gen", "lift.key")
    if os.path.isdir(link) and os.path.isfile(os.path.join(WORK, key)) and not (
            os.path.isfile(os.path.join(link, key)) and os.path.getmtime(os.path.join(link, key)) > os.path.getmtime(os.path.join(WORK, key))):
        os.rename(link, link + ".old")   # (v1.5.0 was a test's name once, before v1.0.0: what that one made of the game is no use now)
        print("%s.old is of an older build with this version's name: it can be deleted" % link)
    if not os.path.lexists(link):   # (this version built before with its own, newer: that one is used)
        os.symlink(WORK, link)


def build(patch, count=False):
    """The kit's own build, its words on the screen and in a file. The folder it made, and the version. count: one that counts what the renderer does, for a play profile"""
    patch = os.path.abspath(os.path.expanduser(patch))
    if not os.path.isfile(patch):
        stop("No patch at %s" % patch)
    found = re.search(r"v\d+(?:\.\d+)+", os.path.basename(patch))
    version = found.group(0) if found else "test"
    kit = os.environ.get("NXNATIVE", os.path.join(HOME, "nxnative"))
    pro_check(kit)
    out = os.path.join(HOME, "Desktop", "Trinity-" + short(version))
    try:   # (the build is the same without these, only longer)
        quick_package(kit)
        one_work_folder(out)
    except OSError as e:
        print("(the quick way could not be set up: %s)" % e)
    words = os.path.join(HOME, "ls_%s.txt" % short(version))
    print("Building %s%s. Its output goes to %s" % (version, ", the one that counts" if count else "", words), flush=True)
    began = time.time()
    with open(words, "w") as f:
        p = subprocess.Popen([sys.executable, "ls_build.py", "--patch", patch, "--no-send", "--out", out] + (["--vk-pgo", "count"] if count else []), cwd=kit, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        for line in iter(p.stdout.readline, b""):
            text = line.decode("utf-8", "replace")
            f.write(text)
            sys.stdout.write(text)
            sys.stdout.flush()
    if p.wait():
        with open(words) as f:
            last = f.read().split("\n")[-45:]
        stop("The build stopped. Send these last lines (the whole is in %s):\n\n%s" % (words, "\n".join(last)))
    print("Built in %d minutes" % round((time.time() - began) / 60))
    return out, version


def eboot(out):
    usual = os.path.join(out, "PPSA99198", "eboot.bin")
    if os.path.isfile(usual):
        return usual
    for d, _, files in os.walk(out):
        if "eboot.bin" in files:
            return os.path.join(d, "eboot.bin")
    stop("No eboot.bin under %s" % out)


def install(out):
    path = eboot(out)
    input("\nClose the game on the PS5, then press Enter to install... ")
    # (Apple's own curl and nc: macOS keeps other programs off the local network in a session over SSH)
    r = subprocess.run(["/usr/bin/curl", "-sS", "-T", path, "ftp://%s:2121%seboot.bin" % (PS5, FOLDER)])
    if r.returncode:
        stop("The console did not take it (curl %d): is its FTP server on?" % r.returncode)
    print("Installed (%d MB)" % (os.path.getsize(path) >> 20))
    title_flags(os.path.dirname(path))


def attribute3(text):
    try:
        return json.loads(text.decode("utf-8-sig") if isinstance(text, bytes) else text).get("attribute3")
    except (ValueError, AttributeError):
        return None


def title_flags(title):
    """sce_sys/param.json, where the build asks the console for something else than the title folder there does (v2.0.1: VRR). The console keeps what it read when the
    title was registered, so it is registered again: ShadowMountPlus's own Uninstall leaves the folder, and its next scan puts the title back"""
    name = "sce_sys/param.json"
    path = os.path.join(title, name)
    if not os.path.isfile(path):
        return
    with open(path, "rb") as f:
        new = f.read()
    was = attribute3(fetch(name))
    if was == attribute3(new):
        return
    send(name, new)
    print("\nThis build asks the PS5 for something new (VRR), so it has to register the game once more. Your saves and shaders stay:\n"
          "  1. On your phone or Mac open http://%s:10101 (ShadowMountPlus)\n"
          "  2. Library, Longshot Trinity, Uninstall. NOT \"Delete source\": that one deletes the folder\n"
          "  3. Wait half a minute, or press Rescan, until the game is on the home screen again" % PS5)
    input("Then press Enter... ")


SHADERS = ("cache", "radv-shader-cache")


def source_folder():
    """The source the last build was made from (ls_build.py's), or None"""
    there = [d for d in (os.path.join(HOME, "LongshotPlus_src_local"), os.path.join(HOME, "Desktop", "LongshotPlus_src"))
             if os.path.isfile(os.path.join(d, "ps5", "prep", "prepare_shaders.py"))]
    return max(there, key=lambda d: os.path.getmtime(os.path.join(d, ".git", "HEAD")) if os.path.exists(os.path.join(d, ".git", "HEAD")) else 0) if there else None


def shaders_made(title):
    """Whether the title folder has its shaders, made after it was"""
    made = os.path.join(title, "cache", "longshot_programs.zst.idx")
    return (all(os.path.isdir(os.path.join(title, d)) for d in SHADERS) and os.path.isfile(made) and
            os.path.getmtime(made) >= os.path.getmtime(os.path.join(title, "longshot_shaders.bin")))


OWN_LIST = os.path.join("cache", "longshot_pipeline_states.bin")


def own_list(title):
    """The pipelines play on the console met beyond the shipped lists: its own list goes into the preparation, so that they are made here too. Without it (the
    console off, or none yet) all that the build ships is made"""
    r = subprocess.run(["/usr/bin/curl", "-sS", "--connect-timeout", "5", "ftp://%s:2121%s%s" % (PS5, FOLDER, OWN_LIST)], capture_output=True)
    if r.returncode or not r.stdout.startswith(b"HKSTATE"):
        print("(the console's own list of pipelines was not there to be read: what the build ships is made)")
        return
    os.makedirs(os.path.join(title, "cache"), exist_ok=True)
    with open(os.path.join(title, OWN_LIST), "wb") as f:
        f.write(r.stdout)
    print("The console's own list of pipelines goes in too (%d KB)" % (len(r.stdout) >> 10))


def shaders(version):
    """A build's shaders and pipelines: made here (ps5/prep), then copied to the console"""
    title = os.path.dirname(eboot(os.path.join(HOME, "Desktop", "Trinity-" + short(version))))
    if shaders_made(title):
        print("The shaders of %s are made already: they are only copied" % version)
    else:
        source = source_folder()
        if not source:
            stop("The build's source is not on this computer: build it first.")
        own_list(title)
        if subprocess.run([sys.executable, os.path.join(source, "ps5", "prep", "prepare_shaders.py"), "--title", title]).returncode:
            stop("The shaders were not made. Send the last lines above. The PS5 can make them itself at the game's start.")
    input("\nClose the game on the PS5 and leave its FTP server on, then press Enter to copy them... ")
    copy_shaders(title)


def copy_shaders(title):
    files = sorted(os.path.relpath(os.path.join(d, f), title) for n in SHADERS for d, _, fs in os.walk(os.path.join(title, n)) for f in fs)
    total, gone, began = sum(os.path.getsize(os.path.join(title, f)) for f in files), 0, time.time()
    print("%.1f GB to copy" % (total / 1e9), flush=True)
    for f in files:
        size = os.path.getsize(os.path.join(title, f))
        while subprocess.run(["/usr/bin/curl", "-sS", "--ftp-create-dirs", "-T", os.path.join(title, f), "ftp://%s:2121%s%s" % (PS5, FOLDER, f)]).returncode:
            if input("The console did not take %s. Turn its FTP server on, then press Enter (or type q to stop) " % f).strip().lower() == "q":
                stop("Stopped after %d%%: the same command copies them again." % (100 * gone // max(1, total)))
        gone += size
        print("%3d%%  %s (%d MB)" % (100 * gone // max(1, total), f, size >> 20), flush=True)
    print("The console has the shaders (%d seconds). The game goes straight in at its next start." % (time.time() - began))


KEPT = os.path.join(HOME, ".trinity_my_settings")
SETTINGS = ("longshot_env.txt", "longshot_env_remote.txt", "longshot_options.ini")
# (of the player's own menu rows these stay in a run with a new player's settings: how it is played, not how it looks or runs)
OWN_ROWS = ("options_version", "debug_tools", "autosave", "layout_preset", "button_prompts", "pad_", "key_", "toggle_", "fps_counter", "controller_", "invert_", "camera_speed",
            "stick_", "vibration", "rumble", "motion_", "volume", "menu_")


def fetch(name):
    """A file of the title folder, None where there is none; the run ends here where the console does not answer"""
    r = subprocess.run(["/usr/bin/curl", "-sS", "ftp://%s:2121%s%s" % (PS5, FOLDER, name)], capture_output=True)
    if r.returncode in (0, 78, 19, 9):   # (78, 19: no such file)
        return r.stdout if r.returncode == 0 else None
    stop("The console did not answer (curl %d): is its FTP server on? %s" % (r.returncode, r.stderr.decode("utf-8", "replace").strip()))


def send(name, data):
    r = subprocess.run(["/usr/bin/curl", "-sS", "-T", "-", "ftp://%s:2121%s%s" % (PS5, FOLDER, name)], input=data)
    return r.returncode == 0 and (fetch(name) or b"") == data


def own_rows(options):
    rows = [l for l in options.decode("utf-8", "replace").splitlines() if l.startswith(OWN_ROWS)]
    return ("\n".join(rows) + "\n").encode()


def fresh_on(out):
    """The settings of the build's own folder on the console, the player's kept here first"""
    if os.path.isdir(KEPT):
        stop("Your settings from an earlier run like this are still kept here: python3 %s --mine puts them back first." % sys.argv[0])
    mine = {n: fetch(n) for n in SETTINGS}
    if not mine["longshot_env.txt"] or not mine["longshot_options.ini"]:
        stop("Your settings could not be read from the console, so nothing was changed.")
    new = {}
    for n in SETTINGS[:2]:
        with open(os.path.join(out, "PPSA99198", n), "rb") as f:
            new[n] = f.read()
    new["longshot_env.txt"] += b"\n# (for this run's log alone: the memory and processor lines)\nHOS_PS5_CPU=1\n"
    new["longshot_options.ini"] = own_rows(mine["longshot_options.ini"])
    os.makedirs(KEPT + ".new", exist_ok=True)
    for n, data in mine.items():
        if data is not None:
            with open(os.path.join(KEPT + ".new", n), "wb") as f:
                f.write(data)
    os.rename(KEPT + ".new", KEPT)
    for n, data in new.items():
        if not send(n, data):
            print("The console did not take %s." % n)
            mine_back()
            sys.exit(1)
    print("The console has a new player's settings now; yours are kept in %s" % KEPT)
    fresh_list()


# (v2.0.1) What the console learned of its shaders by being played on: a new player's has the whole prepared list instead, and nothing had shown how the game runs with that
LEARNED = ("cache/longshot_pipelines.bin", "cache/longshot_pipelines.bin.built")
LIST_KEPT = KEPT + ".list"


def there(*commands):
    """FTP commands to the console, one after the other; a * before one: it may fail. Whether they all went through"""
    r = subprocess.run(["/usr/bin/curl", "-sS", "-o", os.devnull] + [x for c in commands for x in ("-Q", c)] + ["ftp://%s:2121/" % PS5], capture_output=True)
    return r.returncode == 0


# (v2.0.2) Its second test had the pixel shaders run in 64 lanes, with a set of shaders of their own beside the console's: no faster (13.0 ms a frame for 13.1 in Hyrule Field)
LANES = "RX_VK_FRAG_WAVE64"


def lanes_off(env):
    """The console's longshot_env.txt without the line, whatever else it says"""
    return ("\n".join(l for l in (env or b"").decode("utf-8", "replace").splitlines() if not re.match(r"\s*#?\s*%s=" % LANES, l)) + "\n").encode()


def test64_off():
    input("Close the game on the PS5 and turn its FTP server on, then press Enter... ")
    for n in SHADERS:
        if there("RNFR %s%s.32" % (FOLDER, n)):
            there("RNFR %s%s" % (FOLDER, n), "RNTO %s%s.64" % (FOLDER, n))
            if not there("RNFR %s%s.32" % (FOLDER, n), "RNTO %s%s" % (FOLDER, n)):
                stop("The console did not take %s back. The same command goes on from there." % n)
    env = fetch("longshot_env.txt")
    if env and not send("longshot_env.txt", lanes_off(env)):
        stop("The console did not take longshot_env.txt. The same command goes on from there.")
    print("The console has its own shaders back, and the line is gone")
    left = 0
    for n in SHADERS:   # (the other set, 3 GB: what this computer made and sent)
        for made in glob.glob(os.path.join(HOME, "Desktop", "Trinity-*", "PPSA99198-64", n)):
            for d, _, files in os.walk(made, topdown=False):
                at = os.path.join(FOLDER + n + ".64", os.path.relpath(d, made)).replace("/.", "")
                there(*["*DELE %s/%s" % (at, f) for f in files], "*RMD " + at)
        left += there("RNFR %s%s.64" % (FOLDER, n))
    print("The others are deleted" if not left else "What is left of the others can go: cache.64 and radv-shader-cache.64 in %s" % FOLDER)


def fresh_list():
    lists = [p for p in glob.glob(os.path.join(HOME, "Desktop", "Trinity-*", "PPSA99198", LEARNED[0])) if os.path.getsize(p) > 1 << 20]
    if not lists:
        print("(The prepared shader list is not on this computer, so this run keeps the one your console learned)")
        return
    with open(LIST_KEPT, "w") as f:   # (before anything changes there: --mine puts it back from any point on)
        f.write("the console's own shader list is beside the other as *.mine\n")
    own, built = (FOLDER + n for n in LEARNED)
    if not there("*DELE %s.mine" % own, "RNFR " + own, "RNTO %s.mine" % own):
        os.remove(LIST_KEPT)
        print("(The console's own shader list could not be set aside: this run keeps it)")
        return
    there("*DELE %s.mine" % built, "*RNFR " + built, "*RNTO %s.mine" % built)
    newest = max(lists, key=os.path.getmtime)
    if subprocess.run(["/usr/bin/curl", "-sS", "-T", newest, "ftp://%s:2121%s" % (PS5, own)]).returncode:
        list_back()
        print("(The console did not take the prepared shader list: this run keeps its own)")
        return
    print("The console has a new player's shader list now (%d MB). Its first start goes through it once, about half a minute" % (os.path.getsize(newest) >> 20))


def list_back():
    if not os.path.exists(LIST_KEPT):
        return
    own, built = (FOLDER + n for n in LEARNED)
    while not there("RNFR %s.mine" % own, "*DELE " + own, "RNFR %s.mine" % own, "RNTO " + own):   # (asked for first: nothing goes if it is not there)
        if input("The console did not take its shader list back. Turn its FTP server on, then press Enter (or type q to stop) ").strip().lower() == "q":
            stop("It is still beside the other, as longshot_pipelines.bin.mine: python3 %s --mine puts it back." % sys.argv[0])
    there("*DELE " + built, "*RNFR %s.mine" % built, "*RNTO " + built)
    os.remove(LIST_KEPT)
    print("The shader list your console learned is back")


def mine_back():
    list_back()
    if not os.path.isdir(KEPT):
        stop("There are no settings of yours kept here: the console has them.")
    left = sorted(os.listdir(KEPT))
    while left:
        for n in list(left):
            with open(os.path.join(KEPT, n), "rb") as f:
                if send(n, f.read()):
                    left.remove(n)
        if left and input("The console did not take %s. Turn its FTP server on, then press Enter (or type q to stop) " % ", ".join(left)).strip().lower() == "q":
            stop("Your settings are still kept in %s: python3 %s --mine puts them back." % (KEPT, sys.argv[0]))
    done = KEPT + "." + time.strftime("%Y%m%d-%H%M%S")
    os.rename(KEPT, done)
    print("Your own settings are back on the console (a copy stays in %s)" % done)


def lines_on(text):
    """An env file's lines that do something: [(name, value)]"""
    return re.findall(r"^\s*([A-Z][A-Z0-9_]*)=(.*?)(?:\s+#.*)?\s*$", text, re.M)


SHIPPED_BEFORE = {("HOS_OUTPUT_RES", "2560x1440"), ("RX_VK_SHARPNESS", "70")}   # (what the files said before v2.0.0's native 4K: Trinity's, not the player's)


def settings_moved(text, new, main=""):
    """The player's env file as the build's own, every line of it behind a #, with the player's lines that say something else than the game does under it. None: nothing to move.
    main: the build's longshot_env.txt, for the values longshot_env_remote.txt says again"""
    shown = dict(re.findall(r"^#([A-Z][A-Z0-9_]*)=(\S+)$", main + "\n" + new, re.M))
    mine = lines_on(text)
    if lines_on(new) or not shown or not any(shown.get(k) == v for k, v in mine):
        return None
    kept = [(k, v) for k, v in dict(mine).items() if shown.get(k) != v and (k, v) not in SHIPPED_BEFORE]
    return new.rstrip("\n") + "\n" + ("\n# ---- Yours, kept from the file before ----\n" + "".join("%s=%s\n" % kv for kv in kept) if kept else ""), kept


def settings(out, version):
    """(v1.5.0: the game has its settings itself, and its menu changes them) The console's env files, whose lines went over the menu at every start, for the build's own"""
    main = ""
    for n in SETTINGS[:2]:
        path = os.path.join(out, "PPSA99198", n)
        if not os.path.isfile(path):
            continue
        with open(path, encoding="utf-8") as f:
            new = f.read()
        mine = fetch(n)
        moved = settings_moved(mine.decode("utf-8", "replace"), new, main) if mine else None
        main = main or new
        if not moved:
            continue
        kept = os.path.join(HOME, n.replace(".txt", "") + ".before-" + version + ".txt")
        if not os.path.exists(kept):
            with open(kept, "wb") as f:
                f.write(mine)
        if send(n, moved[0].encode()):
            print("%s: every line is behind a # now, as the game has these settings itself (yours is kept in %s)%s" % (
                n, kept, "; left on, as they differ: " + ", ".join("%s=%s" % kv for kv in moved[1]) if moved[1] else ""))
        else:
            print("The console did not take %s: the one it has still works, over the game's menu" % n)


def record(version):
    path, old = os.path.join(HOME, "klog_%s.txt" % short(version)), os.path.join(HOME, "samples_%s.txt" % short(version))
    if os.path.isfile(old):   # (of a run before this one)
        os.remove(old)
    print("\nRecording to %s\nStart the game and play your route. Press Ctrl+C here when you are done." % path, flush=True)
    lines = 0
    with open(path, "wb") as f:
        p = subprocess.Popen(["/usr/bin/nc", PS5, "3232"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        try:
            place = ""
            for line in iter(p.stdout.readline, b""):
                f.write(line)
                lines += 1
                m = re.search(rb"\] map: (\S+)", line)
                if m and m.group(1) != place:
                    place = m.group(1)
                    print("  %s" % place_name(place.decode("utf-8", "replace")), flush=True)
            print("The console closed the log" if lines else "No log came: is the console on, and its klog server?")
        except KeyboardInterrupt:
            print()
        finally:
            p.terminate()
    return path


RAW = os.path.join(HOME, "trinity_vk.profraw")
ON_CONSOLE = "/data/longshottrinity/vk.profraw"


def recording():
    """The counting build's recording on the console, brought over: its digest, or None (none there, or cut short)"""
    if os.path.isfile(RAW):
        os.remove(RAW)
    r = subprocess.run(["/usr/bin/curl", "-sS", "--retry", "2", "-o", RAW, "ftp://%s:2121%s" % (PS5, ON_CONSOLE)], stderr=subprocess.DEVNULL)
    if r.returncode or not os.path.isfile(RAW) or os.path.getsize(RAW) < 1 << 20:
        return None
    with open(RAW, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def take_profile(version, before):
    """The recording made into the profile that the next build takes (ls_build.py's, in its VM), and a copy to send"""
    while True:
        input("\nClose the game on the PS5, then press Enter to fetch the recording... ")
        now = recording()
        if now and now != before:
            break
        print("No %srecording on the console (%s). It is written every 30 seconds while the counting build runs: is that one installed, was it played, and is the FTP server on?" % ("new " if now else "", ON_CONSOLE))
    copy = os.path.join(HOME, "Downloads", "trinity_profile_%s.xz" % short(version))
    with open(RAW, "rb") as f, lzma.open(copy, "wb") as to:
        to.write(f.read())
    print("The recording: %.1f MB, a copy to send in %s" % (os.path.getsize(RAW) / 1e6, copy))
    os.environ["PATH"] = "/opt/homebrew/bin" + os.pathsep + os.environ.get("PATH", "")
    made = "$HOME/trinity_vk.profdata"   # (where ls_build.py looks)
    todo = "p=$(command -v llvm-profdata-18 || command -v llvm-profdata) && $p merge -o %s.new '%s' && mv -f %s.new %s && $p show %s | tail -4" % (made, RAW, made, made, made)
    try:
        ok = subprocess.run(["limactl", "shell", "--workdir", "/", "kit", "bash", "-lc", todo]).returncode == 0
    except OSError:
        ok = False
    if not ok:
        stop("The recording could not be made into a profile. It may have been cut short as the game closed: start the game for a minute, close it, and run this again with --profile-take in place of "
             "--profile. If it says the same again, send %s." % copy)
    return copy


def with_profile(patch, played):
    """A new play profile, then the build made with it"""
    copy = None
    if not played:
        out, version = build(patch, True)
        before = recording()   # (one of an earlier version may lie there)
        install(out)
        print("\nThis build counts what the renderer does, so it runs slower than the real one: that is as it should be. Play 10 to 15 minutes, the places that matter most.")
        record(version + "count")
        copy = take_profile(version, before)
    else:
        found = re.search(r"v\d+(?:\.\d+)+", os.path.basename(patch))
        copy = take_profile(found.group(0) if found else "test", None)
    print("\nNow the build made with that profile.")
    out, version = build(patch)
    print("\nSend %s along with this run's summary: it goes into the release." % copy)
    return out, version


def functions(link_map):
    """The build's functions by where they start: (starts, (size, name))"""
    seen, row = {}, re.compile(r"^\s*([0-9a-f]+)\s+[0-9a-f]+\s+([0-9a-f]+)\s+\d+ {17}(\S.*)$")   # (an address, the same, a size, an alignment, a name far to the right)
    with open(link_map, errors="replace") as f:
        for line in f:
            m = row.match(line)
            if m and int(m.group(2), 16):
                seen.setdefault(int(m.group(1), 16), (int(m.group(2), 16), m.group(3).strip()))
    starts = sorted(seen)
    return starts, [seen[x] for x in starts]


def plain(n):
    """A function's name without its types and arguments; the game's own have none"""
    if re.match(r"f_[0-9a-f]+$", n) or n.startswith("longshot_rs") or "lift" in n[:12]:
        return "(the game)"
    n = re.sub(r"\(anonymous namespace\)::|mkwvk::", "", n)
    depth, cut = 0, len(n)
    for i, c in enumerate(n):
        depth += (c == "<") - (c == ">")
        if c == "(" and depth <= 0 and i:
            cut = i
            break
    return n[:cut][:90]


def profile(samples, link_map):
    """Where the sampled thread's time went (host/ps5/win32_ps5.c HOS_PS5_SAMPLE)"""
    starts, names = functions(link_map)

    def named(x):
        if x >= 0x7f0000000:
            return "(the system)", 0
        i = bisect.bisect_right(starts, x) - 1
        return ("(not named)", 0) if i < 0 or x >= starts[i] + names[i][0] else (plain(names[i][1]), x - starts[i])

    total, own, under, by, at = 0, collections.Counter(), collections.Counter(), collections.Counter(), collections.defaultdict(collections.Counter)
    with open(samples, errors="replace") as f:
        for line in f:
            p = line.split()
            if len(p) < 3:
                continue
            n = int(p[0])
            total += n
            if p[2] == "other":
                own["(not kept)"] += n
                continue
            chain = [named(int(x, 16)) for x in p[2:]]
            own[chain[0][0]] += n
            at[chain[0][0]][chain[0][1] // 32 * 32] += n
            for c in {c for c, _ in chain}:
                under[c] += n
            if chain[0][0] == "(the system)":
                by[next((c for c, _ in chain if c not in ("(the system)", "(not named)")), "?")] += n   # (a word of its stack that is no address of the build's is passed over)
    if not total:
        return []
    out = ["", "== the render thread's time where the most is in view: %d samples; in the function itself, and with what it calls" % total]
    out += ["  %5.1f%%  %5.1f%%  %s" % (100.0 * n / total, 100.0 * under[fn] / total, fn) for fn, n in own.most_common(70)]
    out += ["  the system, called by: " + ", ".join("%s %.1f%%" % (c, 100.0 * n / total) for c, n in by.most_common(10))]
    for fn, _ in own.most_common(14):
        if not fn.startswith("("):
            out.append("  %s, where (its bytes from the start, %% of the thread): %s" % (fn, " ".join("+%x %.2f" % (o, 100.0 * k / total) for o, k in sorted(at[fn].most_common(28)))))
    return out


def faults(path, version):
    """Where the title crashed, by the build's names: each instruction that faulted, and the functions whose addresses lay on its stack. Nothing where it did not"""
    seen, stack = {}, ""
    with open(path, encoding="utf-8", errors="replace") as f:
        for s in f:
            m = re.search(r"unhandled signal (\d+) at eboot\+0x([0-9a-f]+), address (0x[0-9a-f]+) \((\w+)", s)
            if m:
                seen[m.groups()] = seen.get(m.groups(), 0) + 1
            m = re.search(r"the program's addresses on the stack \(eboot\+\):((?: 0x[0-9a-f]+)*)", s)
            if m and not stack:
                stack = m.group(1)
    if not seen:
        return []
    link_map = os.path.join(HOME, "Desktop", "Trinity-" + short(version).replace("fresh", ""), "longshot-ps5-work", "link", "longshot.map")
    named = lambda x: "eboot+%#x" % x
    if os.path.isfile(link_map):
        starts, names = functions(link_map)

        def named(x):
            i = bisect.bisect_right(starts, x) - 1
            return "%s +%#x" % (plain(names[i][1]), x - starts[i]) if i >= 0 and x < starts[i] + names[i][0] else ""
    L = ["", "IT CRASHED:"]
    for (signal, at, address, how), n in list(seen.items())[:4]:
        L.append("- signal %s, a %s at %s, %d times: %s (eboot+0x%s)" % (signal, how, address, n, named(int(at, 16)) or "not in the build's map", at))
    calls = [c for c in (named(int(x, 16)) for x in stack.split()) if c]
    if calls:
        L.append("  on its stack: " + ", ".join(calls[:14]))
    return L


def sampled(path, version):
    """The samples of the run this log is of, brought over once; and their names. Nothing where there are none, or no build to name them by"""
    kept = os.path.join(HOME, "samples_%s.txt" % short(version))
    link_map = os.path.join(HOME, "Desktop", "Trinity-" + short(version).replace("fresh", ""), "longshot-ps5-work", "link", "longshot.map")
    with open(path, encoding="utf-8", errors="replace") as f:
        if not any("samples written to /app0/ps5_samples.txt" in s for s in f):
            return []
    if not os.path.isfile(kept):
        r = subprocess.run(["/usr/bin/curl", "-sS", "--retry", "2", "-o", kept, "ftp://%s:2121%sps5_samples.txt" % (PS5, FOLDER)])
        if r.returncode or not os.path.isfile(kept):
            return ["", "(the thread's samples are on the console, and could not be fetched: is its FTP server on?)"]
    if not os.path.isfile(link_map):
        return ["", "(the thread was sampled, and the build's link map is not at %s: its names are left out)" % link_map]
    return profile(kept, link_map)


def holders(what, looks, version):
    """Who held the heap (or the buffers) at the last look, with what each had at the first, by the build's link map (gpu/vk/vk_heap_who.cpp)"""
    link_map = os.path.join(HOME, "Desktop", "Trinity-" + short(version).replace("fresh", ""), "longshot-ps5-work", "link", "longshot.map")
    if not os.path.isfile(link_map):
        return ["", "(who holds the %s is in the log, and the build's link map is not at %s: it is left out)" % (what, link_map)]
    starts, names = functions(link_map)
    passed = re.compile(r"^(?:__wrap_|__real_|ps5_heap_|operator new|std::|void std::|decltype|ralloc_|rzalloc_|linear_|util_dynarray_|_mesa_|vk_z?alloc|vk_default_|VmaMalloc|malloc|calloc|create_buffer|create_device_buffer|\(not named\)|\(the system\))")

    def named(x):
        if x >= 0x7f0000000:
            return "(the system)"
        i = bisect.bisect_right(starts, x) - 1
        return "(not named)" if i < 0 or x >= starts[i] + names[i][0] else plain(names[i][1])

    def by_chain(look):
        found = collections.Counter()
        for stack, mb in look["held"].items():
            chain = [named(x) for x in stack]
            kept = [c for c in chain if not passed.match(c)] or chain
            found[" < ".join(c for i, c in enumerate(kept) if not i or kept[i - 1] != c)[:330]] += mb
        return found

    first, last = looks[min(looks)], looks[max(looks)]
    then, now = by_chain(first), by_chain(last)
    out = ["", "== who holds the %s: MB at the last look (%s, %.0f minutes in) and at the first (%.0f minutes in), of the %d largest each time" % (what, place_name(last["at"]), last["s"] / 60, first["s"] / 60, len(last["held"]))]
    return out + ["  %6.1f  %6s  %s" % (mb, "%.1f" % then[c] if c in then else "-", c) for c, mb in now.most_common(32)]


def read(path):
    """What a log says: a window for each 120 presents, by place, and the lines worth a look"""
    windows, at, now, out = [], "?", None, {"keep": {}, "kept": "", "texels": None, "tails": None, "passed": None, "vrr": {"counts": [0, 0, 0, 0], "said": [], "console": ""}, "rests": [], "entries": "", "event": [], "snow": [], "met": [], "left": [], "left_by": {}, "event_on": False, "slim": "", "idle": [], "handed": "", "phases": [], "heap": [], "who": {}, "words": [], "version": "?", "console": "", "units": [], "tried": {}, "display": "", "made": [], "by": "", "parts": [], "low": None, "small": 0, "back_when": [], "haptics": [], "whose": [], "flicker": [], "pictures": [], "seen": {}, "cores": "", "reading": "", "common": "", "copies": "", "hidden": 0, "shown": [0, 0, 0], "loaded": -99.0, "undrawn": None, "targets": None, "compactions": 0, "touched": [], "long": [], "said": {}, "native": [], "steps": [], "ab": "", "passes": [], "stands": [], "clock": [], "slowest": [], "report": [], "late": [], "late_tidy": [0, 0], "back": [], "ahead": 0, "late_at": []}
    seconds, timed, block, left = 0.0, False, None, 0
    with open(path, encoding="utf-8", errors="replace") as f:
        for s in f:
            if "[AvControl" in s:   # (v2.0.1: whether the console takes VRR from the title, by its own word)
                m = re.search(r"unknown vrr parameter\((0x[0-9a-f]+)\)", s)
                if m and m.group(1) in ("0x8540040", "0x140040"):
                    out["vrr"]["console"] = "refused: the game is still registered with its old param.json (%s)" % m.group(1)
                elif re.search(r"\(GAME RUNNING\).*VRR:Type", s):
                    out["vrr"]["console"] = "taken"
                continue
            if "[Longshot]" not in s and "[ps5]" not in s:
                continue
            m = re.search(r"vk: VRR: frames shown at once (\d+), behind a refresh (\d+), at the TV's own 48 Hz (\d+); more than 20.8 ms after the one before (\d+)", s)
            if m:
                out["vrr"]["counts"] = [a + int(b) for a, b in zip(out["vrr"]["counts"], m.groups())]
                continue
            m = re.search(r"vk: VRR: (.*)|wsi/videoout: ((?:119.88 Hz|variable refresh|the output held).*)", s)
            if m:
                out["vrr"]["said"].append((m.group(1) or m.group(2)).strip())
            m = re.search(r"longshot (v[\d.]+)", s)
            if m and out["version"] == "?":
                out["version"] = m.group(1)
            m = re.search(r"\] map: (\S+)", s)
            if m:
                at = m.group(1)
            m = re.search(r"vk: \d+ presents, ([\d.]+) fps; a frame: (\d+) draws", s)
            if m:
                fps = float(m.group(1))
                seconds += 120 / max(fps, 0.1)
                now = {"at": at, "fps": fps, "draws": int(m.group(2)), "timed": timed, "event": out["event_on"]}
                windows.append(now)
                continue
            if "vk: the passes are timed " in s:   # (by the game itself, for some seconds: those windows are not counted)
                timed = "timed now" in s
                if timed and now:
                    out["looks"] = {"at": at, "draws": now["draws"]}
                continue
            if "vk: GPU pass timing, " in s:
                look = out.get("looks") or {"at": at, "draws": now["draws"] if now else 0}
                block, left = [], 260
                out["passes"].append((look["at"], look["draws"], block))
                continue
            if block is not None:
                m = re.search(r"vk:   ((?:  )?[mu] +[\w.]+ +[\d.]+ m?s.*|[mu] +[\d.]+ ms +[\d.]+ x.*| *[\d.]+ ms +[\d.]+ runs.*|[\d.]+ ms a frame in all.*|recordings' command buffers.*|upload command buffers.*|by kind.*|the \d+ (?:spans|programs).*|\d+ spans not timed.*)", s)
                if m:
                    block.append(re.sub(r" \((?:recordings' command|cb: m = |RX_VK_PASS|each timestamp).*", "", m.group(1).rstrip()))
                left -= 1
                if left <= 0:
                    block = None
                if m:
                    continue
            m = re.search(r"vk: GPU time ([\d.]+) ms a frame", s)
            if m and now:
                now["gpu"] = float(m.group(1))
            m = re.search(r"a frame's replay time \(ms\): submit ([\d.]+)", s)
            if m and now:
                now["thread"] = float(m.group(1))
            m = re.search(r"draws in a row \(RX_VK_DRAW_RUNS\): (\d+) draws a frame the short way, (\d+) plain", s)
            if m and now:
                now["short"], now["whole"] = int(m.group(1)), int(m.group(2))
            m = re.search(r"draws in a row, why each of the others went the whole way, a frame:(.*)", s)
            if m and now:
                now["whys"] = {k.strip(): int(v) for k, v in re.findall(r" (\D+?) (\d+)(?:,|$)", m.group(1).strip("\n"))}
            m = re.search(r"the render thread's core runs at ([\d.]+) GHz \(([\d.]+) at the least", s)
            if m:
                out["clock"].append((float(m.group(1)), float(m.group(2)), now["draws"] if now else 0))
            m = re.search(r"direct memory: \d+ MiB taken, (\d+) free|textures' governor: \d+ texels at most now.*?: (\d+) MiB free|memory short \((\d+) MiB free\)|room ahead: (\d+) MiB free", s)   # (every 5 s; and where a warp ran short between)
            if m and seconds > 60:
                free = int(next(x for x in m.groups() if x))
                out["low"] = free if out["low"] is None else min(out["low"], free)
            m = re.search(r"textures' governor: (\d+) texels at most now \(was (\d+)\)", s)
            if m and int(m.group(2)) == 0:   # (from their own size to a smaller one: 0 is no limit)
                out["small"] += 1
            m = re.search(r"the game's main thread stood still for (\d+) ms, .*", s)
            if m:
                out["stands"].append((int(m.group(1)), place_name(at), m.group(0), now is not None and now["draws"] > 1000))
            m = re.search(r"vk: status: \d+ frames, the slowest ([\d.]+) ms", s)
            if m and now and now["draws"] > 300:   # (each 600 frames of play: the slowest, and what the log itself cost the thread that draws, v1.0.0)
                out["slowest"].append(float(m.group(1)))
                m = re.search(r"the log's own work on this thread ([\d.]+) ms at most", s)
                if m:
                    out["report"].append(float(m.group(1)))
            m = re.search(r"vk: late frames: (\d+) of \d+, ([\d.]+) ms.*?render thread ([\d.]+) ms.*?uploads ([\d.]+) for ([\d.]+) MB, programs and pipelines ([\d.]+)\).*?main thread ([\d.]+) on a core, ([\d.]+) blocked", s)
            if m:
                out["late"].append([float(x) for x in m.groups()])
                m = re.search(r"at presents ([\d ]+) of 600", s)
                out["late_at"] += [int(x) for x in m.group(1).split()] if m else []
                m = re.search(r"; (\d+) of them within 3 frames of the game's texture heap tidied up \((\d+) times\)", s)
                if m:
                    out["late_tidy"] = [x + int(y) for x, y in zip(out["late_tidy"], m.groups())]
            m = re.search(r"textures let go since the last such line: (\d+); (\d+) made again \(\d+ MB\), (\d+) of them", s)
            if m:
                out["back"].append([int(x) for x in m.groups()])
                m = re.search(r"want of memory (\d+), (\d+) of those made again; the others came back within 5 s (\d+), 10 s (\d+), 20 s (\d+), 40 s (\d+), 60 s (\d+)", s)
                if m:   # (v1.0.4: which rule let them go, and how soon the others came back)
                    out["back_when"].append([int(x) for x in m.groups()])
            m = re.search(r"frame interpolation: (\d+) frames shown on time, (\d+) late .*?7-9 \d+, 9-12 \d+, 12-17 (\d+), 17-25 (\d+), over 25 (\d+)", s)
            if m and now and now["draws"] > 300:   # (v1.0.5: what the display showed, a refresh late or more; and how many of them soon after a load)
                n = sum(int(x) for x in m.groups()[2:])
                out["shown"][0] += int(m.group(1)) + int(m.group(2))
                out["shown"][1] += n
                out["shown"][2] += n if seconds - out["loaded"] < 12 else 0
            if "vk: a load of " in s:
                out["loaded"] = seconds
            m = re.search(r"of the prepared ones let go so far (\d+) were drawn and (\d+) never; (\d+) not prepared", s)
            if m:
                out["undrawn"] = [int(x) for x in m.groups()]
            m = re.search(r"render target images: (\d+) reused from the pool, (\d+) made new", s)
            if m:
                out["targets"] = [int(x) for x in m.groups()]
            m = re.search(r"mem: (\d+) MB of new memory touched in (\d+) steps within (\d+) ms", s)
            if m and now and now["draws"] > 300:
                out["touched"].append([int(x) for x in m.groups()] + [at])
            m = re.search(r"\] ((?:haptics|vibration): .*)", s)   # (v1.5.0: HD rumble)
            if m:
                out["haptics"].append(m.group(1).strip())
            m = re.search(r"\] ((?:env: \d+ of \d+ settings are|env: \S+: \S+ left out: the menu|menu: (?:a first start|an options file from before|\S+ is the menu's from now on)).*)", s)   # (v1.5.0: whose the settings are)
            if m:
                out["whose"].append(m.group(1).strip())
            if "[ps5] restart: " in s or "started again by the title itself" in s:
                out["whose"].append(s.split("] ", 1)[1].strip())
            m = re.search(r"vk: flicker \d+: (frame \d+ (?:black|a little).*)", s)   # (v1.5.0: gpu/vk/vk_flicker.cpp)
            if m:
                out["flicker"].append((at, m.group(1).strip()))
            m = re.search(r"vk: flicker \d+, as shown: (a frame .*)", s)
            if m:
                out["flicker"].append((at, "on the screen, " + m.group(1).strip()))
            m = re.search(r"vk: flicker, as shown: of (\d+) frames made in between (\d+) were a little lighter or darker than both around them, of (\d+) of the game's own (\d+)", s)
            if m:
                k = out["seen"].setdefault(at, [0, 0, 0, 0])
                for i in range(4):
                    k[i] += int(m.group(i + 1))
            m = re.search(r"the frames before, in and after it: \S*?(\w+\.png)\s*$", s)
            if m:
                out["pictures"].append(m.group(1))
            m = re.search(r"the game read much while it played: (.*)", s)
            if m:
                out["reading"] = m.group(1).strip()
            m = re.search(r"the threads' cores, while it read: (.*)", s)
            if m:
                out["cores"] = m.group(1).strip()
            m = re.search(r"vk: a core kept for the game's workers \(HOS_VCORE_KEEP\), in turn, (while it reads the next place|else), (as before|kept): (.*)", s)
            if m:   # (v1.5.1: each line has all so far)
                out["keep"][m.group(1), m.group(2)] = m.group(3).strip()
            m = re.search(r"vk: a core kept for the game's workers while it reads the next place \(HOS_VCORE_KEEP\): (.*)", s)
            if m:
                out["kept"] = m.group(1).strip()
            m = re.search(r"vk: textures laid out beside the render thread .*?: (\d+) pieces, (\d+) MB, ([\d.]+) ms of the helpers' and ([\d.]+) of its own, ([\d.]+) ms waited for them .*?sent (\d+) MB, the longest at an end ([\d.]+) ms", s)
            if m:   # (v1.5.1: a line for every 600 frames that had some)
                k, x = out["texels"] or [0, 0, 0.0, 0.0, 0.0, 0, 0.0], [float(v) for v in m.groups()]
                out["texels"] = [a + b for a, b in zip(k[:5], x[:5])] + [max(k[5], x[5]), max(k[6], x[6])]
            m = re.search(r"vk: an early start \(RX_VK_EARLY_START, 600 presents\): (\d+) frames begun", s)
            if m:   # (v2.0.0: how many frames were begun early, and how many of those waited at their tail)
                out["tails"] = [a + b for a, b in zip(out["tails"] or [0, 0, 0.0, 0], (int(m.group(1)), 0, 0.0, 0))]
            m = re.search(r"vk: an early start, the frame's tail .*?: (\d+) frames stopped .*?, ([\d.]+) ms each; (\d+) of them", s)
            if m and out["tails"]:
                n = int(m.group(1))
                out["tails"] = [a + b for a, b in zip(out["tails"], (0, n, n * float(m.group(2)), int(m.group(3))))]
            m = re.search(r"vk: an early start: the signal taken from behind registrations in (\d+) frames; .*? a submit (\d+) times, a texture's texels (\d+), a move (\d+), another signal (\d+); .*? (\d+) times", s)
            if m:   # (v2.0.1)
                out["passed"] = [a + int(b) for a, b in zip(out["passed"] or [0] * 6, m.groups())]
            m = re.search(r"the signal did not come where frames waited for it at their tails: none waits there for (\d+) s", s)
            if m:
                out["rests"].append(int(m.group(1)))
            m = re.search(r"\] (snow: an enemy here: \w+|snow: this build has no hook.*|grass: .*)", s)
            if m:
                out["met"].append(m.group(1).replace("snow: an enemy here: ", ""))
            m = re.search(r"vk: a draw left out at (frame \d+, its pipeline not there yet.*)", s)
            if m:
                out["left"].append("%s: %s" % (place_name(at), m.group(1)))
            m = re.search(r"vk: a frame: ([\d.]+) draws left out \(not ready\), ([\d.]+) waits for shaders or pipelines \(([\d.]+) ms\)", s)
            if m and at != "?":
                was = out["left_by"].get(at, (0, 0.0, 0.0))
                out["left_by"][at] = (was[0] + 1, was[1] + float(m.group(1)), was[2] + float(m.group(3)))
            m = re.search(r"vk: Christmas event: (.*)", s)
            if m:   # (v2.0.0: gpu/vk/vk_festive.cpp. A window it was switched in counts for neither side)
                if "the console's day" in m.group(1) and m.group(1).endswith(": on") != out["event_on"]:
                    out["event_on"] = m.group(1).endswith(": on")
                    now = None
                if m.group(1).startswith("the snow on the ground, at "):   # (every ten seconds: the last of each kind of number is what counts)
                    out["snow"].append(m.group(1))
                elif len(out["event"]) < 40 and m.group(1) not in out["event"]:
                    out["event"].append(m.group(1))
                continue
            m = re.search(r"vk: pipeline cache: (\d+ entries, \d+ MB, stayed in the file) \([^)]*\); (.*)", s)
            if m:   # (v2.0.0: gpu/vk/pcache_entries.h)
                out["entries"] = m.group(1) + "; " + m.group(2)
            m = re.search(r"vk: pipeline cache: (its entries are copied into memory: .*)", s)
            if m:
                out["entries"] = m.group(1)
            m = re.search(r"direct memory: \d+ MiB taken, (\d+) free .*the guest window keeps (\d+) MiB of decommitted units", s)
            if m:   # (what the game gave back and nobody has yet)
                out["idle"].append((int(m.group(1)), int(m.group(2)), at))
            m = re.search(r"vk: that long frame by phase \(ms\): (.*)", s)
            if m:
                out["phases"].append({k.strip(): float(v) for k, v in re.findall(r"([a-z ]+) ([\d.]+)", m.group(1))})
            m = re.search(r"kept units: (\d+ MiB of short runs given to the heap's list so far)", s)
            if m:
                out["handed"] = m.group(1)
            m = re.search(r"vk: programs in play \([^)]*\): (the lowered words of \d+ stages.*)", s)
            if m:
                out["slim"] = m.group(1).strip()
            m = re.search(r"vk: the heap: (\d+) MB mapped, (\d+) of it free in large blocks and (\d+) of those given back; (\d+) MB held", s)
            if m:   # (v2.0.0, a test build's: gpu/vk/vk_heap_who.cpp)
                out["heap"].append((seconds, at) + tuple(int(x) for x in m.groups()))
            m = re.search(r"vk: who holds the (heap|buffers), look (\d+), \d+: ([\d.]+) MB in \d+ noted: ([0-9a-f ]+)", s)
            if m:
                out["who"].setdefault(m.group(1), {}).setdefault(int(m.group(2)), {"at": at, "s": seconds, "held": {}})["held"][tuple(int(x, 16) for x in m.group(4).split())] = float(m.group(3))
            m = re.search(r"the game's word late(?:: (\d+) frames until .*? looks; |, )(.*)", s)
            if m and m.group(1):   # (v1.5.1, host/late_signal.h: four lines a run of late frames)
                out["words"].append((int(m.group(1)), place_name(at), [m.group(0)]))
            elif m and out["words"]:
                out["words"][-1][2].append(m.group(2))
            m = re.search(r"vk: a load: (\d+ textures \(\d+ MB\) that every place draws stay.*)", s)
            if m:
                out["common"] = m.group(1).strip()
            m = re.search(r"vk: present: (\d+x\d+), .*the Insert menu's HDR 2, HDR10 swapchain (\w+): (.*)", s)
            if m:   # (HDR at Native: whether the game gives its own HDR picture then, or its SDR one)
                out["native"].append("the game's own HDR picture" if "(Native)" in m.group(3) else "still the SDR picture" + ("" if m.group(2) == "yes" else ", the screen SDR"))
            m = re.search(r"vk: the upscaler by the load: rung (\d+) of \d+, (.*?) at (\d+)% .*?: ([\d.]+) fps, the GPU at ([\d.]+) ms", s)
            if m:
                out["steps"].append((at, m.group(3), m.group(4), m.group(5)))
            m = re.search(r"sound queue: (a sound to stop waited.*)", s)
            if m:
                out["copies"] = m.group(1).strip()
            m = re.search(r"VRAM compaction (\d+) begins", s)
            if m:
                out["compactions"] = int(m.group(1))
            m = re.search(r"compute dispatches run with the 3D's render enable off.*?, (\d+) in all", s)
            if m:
                out["hidden"] = max(out["hidden"], int(m.group(1)))
            m = re.search(r"textures ahead: (\d+) prepared so far", s)
            if m:
                out["ahead"] = max(out["ahead"], int(m.group(1)))
            m = re.search(r"a long frame: (\d+) ms, at ([\d.]+) s", s)
            if m:
                out["long"].append(int(m.group(1)))
            m = re.search(r"vk: (the GPU's own speed.*|the GPU's units: .*)", s)
            if m:
                out["units"].append(m.group(1).strip())
            m = re.search(r"vk: ((the game's upscaler [0-9a-f]{16}, timed|the game's upscaler: \d+ matrix|the game's upscaler [0-9a-f]{16} with its|the game's upscaler [0-9a-f]{16}, one frame|the game's upscaler [0-9a-f]{16}, the same frame|software matrix multiplies two at a time|where the threads run, tried in turn, |where the threads run: not|the threads' cores|the end of a frame, the picture to the screen, timed|the end of a frame, the picture to the screen:|the end of a frame, one picture|the end of a frame, frame generation).*)", s)
            if m:   # (what the build tried in play, v1.4.9: each one's last, and every picture compared)
                many = m.group(2).endswith(("one frame", "the same frame", "one picture"))
                out["tried"][(m.group(2), len(out["tried"]) if many else 0)] = m.group(1).strip()
            m = re.search(r"frame interpolation by: (.*)", s)
            if m:
                out["by"] = m.group(1).strip()
            m = re.search(r"the game's frame presented ([\d.]+) ms after it was handed over \(([\d.]+) at most", s)
            if m:
                out["made"].append((float(m.group(1)), float(m.group(2))))
            m = re.search(r"vk: (barriers \(RX_VK_BARRIER_LEAN\).*|parts \(RX_VK_PART_PLAN\).*|draws in a row, tables of textures.*|draws in a row, what was new.*|dispatches in a row.*|programs read ahead of their loads.*|programs: \d+ compute programs with many.*|frame interpolation: \d+ made frames left out where.*)", s)
            if m:
                out["parts"].append((re.sub(r"[\d.]+", "", m.group(1))[:40], m.group(1).strip()))
            m = re.search(r"ps5: display (\d+x\d+) at (\d+) mHz", s)
            if m and not out["display"]:
                out["display"] = "%s at %d Hz" % (m.group(1), round(int(m.group(2)) / 1000))
            m = re.search(r"console: (a PS5 Pro|a base PS5)", s)
            if m:
                out["console"] = m.group(1)
            if re.search(r"\bab: ", s) and "frames" in s:
                out["ab"] = s.split("ab: ", 1)[1].strip()
            m = re.search(r"GPU time by the A/B's side so far.*", s)
            if m:
                out["ab_gpu"] = m.group(0)
            for name, what in (("the graphics chip was lost", r"device lost|DEVICE_LOST"), ("out of graphics memory", r"out of device memory|OUT_OF_DEVICE"),
                               ("the title ran out of memory", r"bad_alloc|closes itself under .* now|memory floor reached"), ("a crash", r"access violation|SIGSEGV|unhandled exception|fatal signal"),
                               ("a self-check found a difference", r"would have differed|was not what the render thread found")):
                if re.search(what, s) and "floor: the title closes itself under" not in s:
                    found = out["said"].setdefault(name, [0, []])
                    found[0] += 1
                    if len(found[1]) < 4:
                        found[1].append(re.sub(r"^(?:\[[^\]]*\] ?)*", "", s.strip())[:640])
    out["windows"] = windows
    return out


def numbers(ws):
    """Of some windows: their frame rate, that of the slowest twentieth, graphics' and the render thread's ms a frame, and the most draws"""
    fps, gpu, thread = sorted(w["fps"] for w in ws), [w["gpu"] for w in ws if "gpu" in w], [w["thread"] for w in ws if "thread" in w]
    return {"n": len(ws), "fps": sum(fps) / len(fps), "low": fps[len(fps) // 20], "gpu": sum(gpu) / len(gpu) if gpu else 0, "thread": sum(thread) / len(thread) if thread else 0, "draws": max(w["draws"] for w in ws)}


def visits(log):
    """The places in the order they were gone to: neighbouring windows of one map"""
    rows = []
    for w in log["windows"]:
        if w["draws"] <= 300 or w["timed"]:
            continue
        if not rows or rows[-1]["at"] != w["at"]:
            rows.append({"at": w["at"], "ws": []})
        rows[-1]["ws"].append(w)
    out = []
    for r in rows:
        ws = r["ws"]
        if len(ws) < 3:
            continue
        out.append(dict(numbers(ws), at=r["at"]))
    return out


def places(log):
    by = {}
    for w in log["windows"]:
        if w["draws"] > 300 and not w["timed"]:   # (menus, loads and films are left out)
            by.setdefault(w["at"], []).append(w)
    return {at: numbers(ws) for at, ws in by.items()}


def held(windows):
    """What the windows under 58 fps waited for: a thread or a GPU that takes nearly all of a frame's 16.7 ms, or neither (a load, an arrival, a film)"""
    rows = {}
    slow = [w for w in windows if w["fps"] < 58 and "gpu" in w and "thread" in w]
    for w in slow:
        a, b = w["thread"] > 15.2, w["gpu"] > 15.2
        by = rows.setdefault("the render thread and graphics" if a and b else "the render thread" if a else "graphics" if b else "neither (loads, arrivals)", {})
        by[place_name(w["at"])] = by.get(place_name(w["at"]), 0) + 1
    said = ["%s %d (%s)" % (k, sum(by.values()), ", ".join("%s %d" % x for x in sorted(by.items(), key=lambda x: -x[1])[:4])) for k, by in sorted(rows.items(), key=lambda x: -sum(x[1].values()))]
    return "under 58 fps for %d of %d windows%s" % (len(slow), len(windows), ", held by " + "; ".join(said) if said else "")


def heaviest(windows):
    """The views with the most draws: what the render thread and graphics take there, and why draws go the long way"""
    ws = sorted((w for w in windows if "thread" in w and "gpu" in w), key=lambda w: -w["draws"])[:12]
    mean = lambda k: sum(w[k] for w in ws if k in w) / max(1, sum(k in w for w in ws))
    if not ws:
        return ""
    line = "the %d heaviest windows (%s): %.1f fps, %.0f draws, the render thread %.1f ms, graphics %.1f ms" % (len(ws), ", ".join(sorted({place_name(w["at"]) for w in ws})), mean("fps"), mean("draws"), mean("thread"), mean("gpu"))
    whys, n = {}, sum("whys" in w for w in ws)
    for w in ws:
        for k, v in w.get("whys", {}).items():
            whys[k] = whys.get(k, 0) + v / n
    if any("short" in w for w in ws):
        line += "; draws the short way %.0f, the whole way %.0f: %s" % (mean("short"), mean("whole"), ", ".join("%s %.0f" % x for x in sorted(whys.items(), key=lambda x: -x[1])[:7]))
    return line


def pictures(names, version):
    """The three pictures of each of the first flickers (gpu/vk/vk_flicker.cpp), brought over from the title's folder: where they are now"""
    to, got = os.path.join(HOME, "Downloads", "flicker_" + short(version)), []
    for n in list(dict.fromkeys(names))[:30]:
        try:
            data = fetch("flicker/" + n)
        except SystemExit:   # (the console is off by now: the summary is worth more)
            return ["on the console, in %sflicker" % FOLDER]
        if data:
            os.makedirs(to, exist_ok=True)
            with open(os.path.join(to, n), "wb") as f:
                f.write(data)
            got.append(n)
    if not got:
        return []
    import zipfile
    with zipfile.ZipFile(to + ".zip", "w") as z:
        for n in got:
            z.write(os.path.join(to, n), n)
    return ["%s.zip, %d of them (and in %s)" % (to, len(got), to)]


def summary(path, version=None):
    log = read(path)
    version = log["version"] if log["version"] != "?" else version or "?"
    table = places(log)
    crashed = faults(path, version)
    if not table:
        if crashed:
            print("\n".join(crashed) + "\n")
        stop("No frames of play in %s" % path)
    try:
        with open(RUNS) as f:
            runs = json.load(f)
    except (OSError, ValueError):
        runs = []
    before = next((r for r in reversed(runs) if r["version"] != version), None)
    L = ["Longshot Trinity %s: %s, %s" % (version, log["console"] or "console not named", log["display"] or "display not named")] + crashed + [""]
    L.append("%-24s %6s %6s %7s %7s %6s%s" % ("place", "fps", "low", "GPU ms", "thread", "draws", "   before (%s)" % before["version"] if before else ""))
    everything = [w for w in log["windows"] if w["draws"] > 300 and not w["timed"]]
    route, seen = visits(log), {}
    for k, t in enumerate(route):   # (against the same visit of the run before: the second one of a place with its second)
        at = t["at"]
        seen[at] = seen.get(at, 0) + 1
        old = [v for v in (before or {}).get("visits", []) if v["at"] == at]
        old = old[seen[at] - 1] if len(old) >= seen[at] else before["places"].get(at) if before and not old else None
        L.append("%-24s %6.1f %6.1f %7.1f %7.1f %6d%s" % (("%d %s" % (k + 1, place_name(at)))[:24], t["fps"], t["low"], t["gpu"], t["thread"], t["draws"], "   %.1f fps, GPU %.1f" % (old["fps"], old["gpu"]) if old else ""))
    fps = [w["fps"] for w in everything]
    heavy = [w["fps"] for w in everything if w["draws"] >= 4000]
    L += ["", "all of it: %.1f fps on average, at 55 or more %.0f%% of the time" % (sum(fps) / len(fps), 100.0 * sum(f >= 55 for f in fps) / len(fps))]
    if heavy:
        L.append("the heaviest views (4,000 draws and more): %.1f fps" % (sum(heavy) / len(heavy)))
    L += [held(everything), heaviest(everything)]
    if log["clock"]:
        busy = [c for c in log["clock"] if c[2] >= 3400] or log["clock"]
        L.append("the processor (the render thread's core): %.2f GHz on average, %.2f where much is in view, %.2f at the least" % (
            sum(c[0] for c in log["clock"]) / len(log["clock"]), sum(c[0] for c in busy) / len(busy), min(c[1] for c in log["clock"])))
    if log["low"] is not None:
        L.append("the least free memory: %d MiB; new textures made small for a moment for want of it: %d times" % (log["low"], log["small"]))
    if log["slowest"]:
        s = sorted(log["slowest"])
        L.append("the slowest frame of each 10 s: %.0f ms in the middle of them, %.0f in the calmest quarter, %.0f in the worst%s" % (
            s[len(s) // 2], s[len(s) // 4], s[len(s) * 3 // 4], "; the log's own work %.1f ms at most in a frame" % max(log["report"]) if log["report"] else ""))
    if log["back"]:
        gone, back, soon = (sum(x[i] for x in log["back"]) for i in range(3))
        L.append("textures let go to save memory: %d, %d of them loaded again, %d within a minute" % (gone, back, soon))
    if log["back_when"]:
        w = [sum(x[i] for x in log["back_when"]) for i in range(7)]
        L.append("    for a load, an area or want of memory %d, %d of them loaded again; the others came back within 5 s %d, 10 s %d, 20 s %d, 40 s %d, a minute %d" % tuple(w))
    if log["undrawn"] and sum(log["undrawn"]):
        L.append("    of those prepared and let go since %d were drawn, %d never; %d not prepared, as they were for nothing twice" % tuple(log["undrawn"]))
    if log["touched"]:
        L.append("new memory for the game in play: %d MB in %d steps (%s)" % (sum(x[0] for x in log["touched"]), sum(x[1] for x in log["touched"]),
                 ", ".join(sorted({PLACES.get(x[3], x[3]) for x in log["touched"]}))))
    if log["targets"]:
        L.append("render targets: %d used again, %d made new; the textures' memory tidied up %d times" % (log["targets"][0], log["targets"][1], log["compactions"]))
    if log["hidden"]:
        L.append("hidden compute work that runs now, as on the console: %d jobs" % log["hidden"])
    if log["ahead"]:
        L.append("textures loaded during loading screens, before they were needed: %d" % log["ahead"])
    if log["shown"][0]:
        L.append("frames you saw (frame generation on): %d, late by a refresh or more: %d, %d of them in the first seconds after a load" % tuple(log["shown"]))
    if log["late"]:
        n = sum(x[0] for x in log["late"])
        L.append("frames late by a refresh (21 to 33 ms): %d; in each on average the render thread %.1f ms of work (uploads %.1f for %.1f MB, programs %.1f), the game's main thread %.1f on a core, %.1f blocked"
                 % ((n,) + tuple(sum(x[0] * x[i] for x in log["late"]) / n for i in range(2, 8))))
        spots = collections.Counter(x % 300 // 10 * 10 for x in log["late_at"]).most_common(4)   # (what is done every 300 or 600 presents gathers in one spot)
        if spots:
            L.append("    where in each 300 presents: " + ", ".join("%d to %d: %d" % (at, at + 9, k) for at, k in spots) + " of %d" % len(log["late_at"]))
        apart = [b - a for a, b in zip(log["late_at"], log["late_at"][1:]) if 0 < b - a <= 310]   # (what is done once a second makes them 60 or 61 presents apart, or twice that)
        L.append("    one second apart, or a few whole seconds: %d of %d pairs in a row" % (sum(1 for x in apart if min(x % 60.6, 60.6 - x % 60.6) < 1.6), len(apart)))
        if log["late_tidy"][1]:
            L.append("    within 3 frames of the game's texture heap tidied up: %d; it was tidied up %d times" % tuple(log["late_tidy"]))
    if log["long"]:
        L.append("long frames, loads included: %d, the longest %d ms" % (len(log["long"]), max(log["long"])))
    if log["haptics"]:
        L += ["vibration:"] + ["    " + x for x in dict.fromkeys(log["haptics"])]
    if log["whose"]:
        L += ["settings:"] + ["    " + x[:200] for x in dict.fromkeys(log["whose"])]
    if log["flicker"]:
        L += ["parts of the picture black, lighter or darker for one frame: %d lines, the first of each place:" % len(log["flicker"])]
        for place in dict.fromkeys(at for at, _ in log["flicker"]):
            mine = [x for at, x in log["flicker"] if at == place]
            L += ["    %s (%d): %s" % (place_name(place), len(mine), x) for x in ([x for x in mine if not x.startswith("on the screen")][:3] + [x for x in mine if x.startswith("on the screen")][:2])]
        L += ["    pictures: %s" % x for x in pictures(log["pictures"], version)]
    if log["seen"]:
        L += ["on the screen, a little lighter or darker than the frames around them:"] + [
            "    %s: %.1f%% of the frames made in between, %.1f%% of the game's own" % (place_name(at), 100 * k[1] / max(k[0], 1), 100 * k[3] / max(k[2], 1)) for at, k in log["seen"].items()]
    if log["native"]:
        L.append("HDR at Native: " + ", then ".join(dict.fromkeys(log["native"])))
    if log["steps"]:
        L.append("Dynamic resolution, %d steps: %s" % (len(log["steps"]), "; ".join("%s%% in %s (%s fps, the GPU %s ms)" % (r, place_name(at), f, g) for at, r, f, g in log["steps"][:8])))
    if log["keep"]:
        L.append("a core kept for the game's workers, and not, in turn:")
        for r, name in (("while it reads the next place", "while the next place is read"), ("else", "the rest of play")):
            L += ["    %s, %s: %s" % (name, k, log["keep"][r, k]) for k in ("as before", "kept") if (r, k) in log["keep"]]
    if log["kept"]:
        L.append("a core kept for the game's workers while it reads the next place: " + log["kept"])
    if log["texels"]:
        L.append("textures laid out beside the render thread: %d pieces, %d MB; %.0f ms by the helpers, %.0f by itself, %.0f waited; at most %d MB before one send, %.1f ms there" % tuple(log["texels"]))
    if log["tails"]:
        L.append("frames begun before the game's signal: %d; %d of them waited at their tail, %.1f ms each, %d for nothing" % (log["tails"][0], log["tails"][1], log["tails"][2] / max(log["tails"][1], 1), log["tails"][3]))
        if log["passed"]:
            L.append("    the signal was taken from behind registrations in %d; at a tail a submit stood before it %d times, a texture's texels %d, a move %d, another signal %d, a thread that waited %d" % tuple(log["passed"]))
        if log["rests"]:
            L.append("    none waited for a while after three of those, %d times: %s s" % (len(log["rests"]), ", ".join(map(str, log["rests"][:12]))))
    v = log["vrr"]
    if v["said"]:
        L.append("VRR: the console: %s; frames shown at once %d, behind a refresh %d, at the TV's own 48 Hz %d; more than 20.8 ms after the one before %d" % ((v["console"] or "no word",) + tuple(v["counts"])))
        L += ["    " + l for l in list(dict.fromkeys(v["said"]))[:12]]
    if log["left_by"]:
        L.append("objects missing from a picture, their pipeline not there yet, a frame (and ms waited for pipelines): " + ", ".join(
            "%s %.2f (%.2f)" % (place_name(k), v[1] / v[0], v[2] / v[0]) for k, v in sorted(log["left_by"].items(), key=lambda i: -i[1][1])))
        L += ["    " + l for l in log["left"][:12]]
    if log["event"]:
        L += ["Christmas event: " + l for l in log["event"]]
        if log["met"]:
            L.append("enemies met while the event looked for its hats, and the grass: " + ", ".join(dict.fromkeys(log["met"])))
        L += ["Christmas event, %s: %s" % (when, l) for when, l in (("its first look", log["snow"][:1]), ("halfway", log["snow"][len(log["snow"]) // 2:][:1]), ("the last", log["snow"][-1:])) for l in l]
        for at in dict.fromkeys(w["at"] for w in log["windows"]):
            side = [[w for w in log["windows"] if w["at"] == at and w["event"] == on and not w["timed"] and w.get("gpu")] for on in (True, False)]
            if all(len(s) >= 2 for s in side):
                mean = lambda s, k: sum(w[k] for w in s) / len(s)
                L.append("Christmas event in %s: with it %.1f fps, graphics chip %.1f ms a frame (%d looks); without %.1f fps, %.1f ms (%d)" % (
                    place_name(at), mean(side[0], "fps"), mean(side[0], "gpu"), len(side[0]), mean(side[1], "fps"), mean(side[1], "gpu"), len(side[1])))
    if log["entries"]:
        L.append("the pipeline cache: " + log["entries"])
    if log["slim"]:
        L.append("programs: " + log["slim"])
    if log["phases"]:
        of = log["phases"]
        L.append("the %d long frames' work by phase, ms on average: %s" % (len(of), ", ".join("%s %.1f" % (k, sum(x.get(k, 0) for x in of) / len(of)) for k in sorted(of[0], key=lambda k: -sum(x.get(k, 0) for x in of)))))
    if log["idle"]:
        idle, tight = sorted(x[1] for x in log["idle"]), min(log["idle"])
        L.append("memory the game gave back and nobody used: %d MB in the middle of the run's %d looks, %d at most, %d where the least was free (%d MB, %s)%s" % (
            idle[len(idle) // 2], len(idle), idle[-1], tight[1], tight[0], place_name(tight[2]), "; " + log["handed"] if log["handed"] else ""))
    if log["heap"]:
        step = max(1, len(log["heap"]) // 8)
        L.append("the heap, MB in use (minutes in): " + ", ".join("%d (%.0f)" % (mapped - given, s / 60) for s, _, mapped, _, given, _ in log["heap"][::step] + log["heap"][-1:]))
    if log["words"]:
        L.append("the game's word that a frame's data is there came late in %d runs of frames, the longest:" % len(log["words"]))
        for frames, place, lines in sorted(log["words"], key=lambda x: -x[0])[:6]:   # (who was on the cores then: in the log itself)
            L += ["    %s: %s" % (place, lines[0].split("; the main thread:")[0])]
    for k, name in (("reading", "the next place read in play"), ("cores", "    the threads' cores meanwhile"), ("common", "kept over loads"), ("copies", "sounds")):
        if log[k]:
            L += ["%s: %s" % (name, log[k])]
    if log["stands"]:
        play = sorted((x for x in log["stands"] if x[3]), key=lambda x: -x[0])
        L.append("the game's main thread stood still for 25 ms or more %d times, %d of them in play%s" % (len(log["stands"]), len(play), ", the longest:" if play else ""))
        L += ["    %s: %s" % (x[1], x[2]) for x in play[:5]]
    if log["made"]:
        L.append("frame generation on (%s): a frame shown %.0f ms after the game handed it over on average, %.0f at most" % (log["by"] or "?", sum(a for a, _ in log["made"]) / len(log["made"]), max(b for _, b in log["made"])))
    for line in dict(log["parts"]).values():   # (each one's last)
        L.append(line)
    for line in ("\n".join(log["units"]), log["ab"] and "compared: " + log["ab"], log.get("ab_gpu", "")):
        if line:
            L += ["", line]
    if log["tried"]:
        L += ["", "what this build tried as it was played:"] + ["- " + x for x in log["tried"].values()]
    if log["said"]:
        L += ["", "worth a look:"] + ["- %s (%d times): %s" % (k, n, "\n    ".join(s)) for k, (n, s) in log["said"].items()]
    P = []
    for at, draws, block in log["passes"]:
        P += ["", "== the graphics chip in %s, %d draws a frame:" % (place_name(at), draws)] + block
    for what in log["who"]:
        P += holders(what, log["who"][what], version)
    P += sampled(path, version)
    text = "\n".join(L + P) + "\n"
    out = os.path.join(HOME, "trinity_%s.txt" % version)
    with open(out, "w") as f:
        f.write(text)
    runs = [r for r in runs if r["version"] != version][-11:] + [{"version": version, "places": table, "visits": route}]
    with open(RUNS, "w") as f:
        json.dump(runs, f)
    print("\n" + "\n".join(L) + "\n")
    if P:
        print("(and %d lines on the graphics chip's passes and the render thread: in the file)" % len(P))
    print("Saved to %s. Send that file; keep %s in case the whole log is asked for." % (out, path))


def main():
    a = sys.argv[1:]
    if not a or a[0] in ("-h", "--help"):
        sys.exit(__doc__)
    if a[0] == "--sum" and len(a) == 2:
        return summary(os.path.expanduser(a[1]))
    if a[0] in ("--log", "--install") and len(a) == 2:
        version = a[1] if a[1].startswith("v") else "v" + a[1]
        if a[0] == "--install":
            install(os.path.join(HOME, "Desktop", "Trinity-" + short(version)))
            settings(os.path.join(HOME, "Desktop", "Trinity-" + short(version)), version)
    elif a[0] in ("--profile", "--profile-take") and len(a) == 2:
        out, version = with_profile(a[1], a[0] == "--profile-take")
        install(out)
    elif a[0] == "--shaders" and len(a) == 2:
        return shaders(a[1] if a[1].startswith("v") else "v" + a[1])
    elif a == ["--test64", "off"]:
        return test64_off()
    elif a == ["--mine"]:
        input("Close the game on the PS5, then press Enter... ")
        return mine_back()
    elif a[0] == "--fresh" and len(a) == 2:
        if os.path.exists(os.path.expanduser(a[1])):
            out, version = build(a[1])
            install(out)
        else:   # (a version: installed already)
            version = a[1] if a[1].startswith("v") else "v" + a[1]
            out = os.path.join(HOME, "Desktop", "Trinity-" + short(version))
            input("Close the game on the PS5 and turn its FTP server on, then press Enter... ")
        fresh_on(out)
        try:
            summary(record(version + "fresh"), version + "fresh")
        finally:
            input("\nClose the game on the PS5, then press Enter to put your own settings back... ")
            mine_back()
        return
    elif len(a) == 1 and not a[0].startswith("-"):
        out, version = build(a[0])
        install(out)
        settings(out, version)
    else:
        sys.exit(__doc__)
    summary(record(version), version)


if __name__ == "__main__":
    main()
