#!/usr/bin/env python3
"""Two short looks into a Longshot Trinity title that is installed already: what the graphics chip does in a frame, pass by pass, and where the busiest processor
thread's time goes. Some six minutes, the game started twice.

    python3 trinity_measure.py            both
    python3 trinity_measure.py --gpu      the graphics chip alone
    python3 trinity_measure.py --cpu      the processor alone

Each needs a setting in longshot_env.txt on the console. It is put there before the game starts and taken out again at the end, whatever happens in between (the file as it
was is kept in ~/.trinity_env_before until then). The result is ~/trinity_measure.txt: names of the port's own functions, sizes of passes, times. Nothing of the game."""
import os
import re
import subprocess
import sys

PS5 = os.environ.get("PS5_IP", "192.168.1.18")
FOLDER = "ftp://%s:2121/data/homebrew/PPSA99198/" % PS5
HOME = os.path.expanduser("~")
KEPT = os.path.join(HOME, ".trinity_env_before")
RESULT = os.path.join(HOME, "trinity_measure.txt")
PLACES = {"HyruleField": "Hyrule Field", "KokiriForest": "Kokiri Forest"}


def stop(text):
    sys.exit("\n" + text)


# (Apple's own curl and nc: macOS keeps other programs off the local network in a session over SSH)
def get(name):
    r = subprocess.run(["/usr/bin/curl", "-sS", "--retry", "2", FOLDER + name], capture_output=True)
    if r.returncode:
        stop("The console did not give %s (curl %d): is its FTP server on?" % (name, r.returncode))
    return r.stdout


def put(name, data):
    r = subprocess.run(["/usr/bin/curl", "-sS", "--retry", "2", "-T", "-", FOLDER + name], input=data)
    return r.returncode == 0


def klog():
    p = subprocess.Popen(["/usr/bin/nc", PS5, "3232"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    try:
        for line in iter(p.stdout.readline, b""):
            yield line.decode("utf-8", "replace").rstrip()
    finally:
        p.terminate()


def with_lines(env, lines):
    """The settings with these in them, each once and last"""
    names = {l.split("=")[0] for l in lines}
    kept = [l for l in env.decode("utf-8", "replace").splitlines() if l.split("=")[0].strip() not in names]
    return ("\n".join(kept + lines) + "\n").encode()


def back():
    """The settings as they were"""
    with open(KEPT, "rb") as f:
        env = f.read()
    while not (put("longshot_env.txt", env) and get("longshot_env.txt") == env):
        input("The settings could not be put back: is the console's FTP server on? Press Enter to try again... ")
    os.remove(KEPT)
    print("Your settings are back as they were.")


def set_lines(lines):
    with open(KEPT, "rb") as f:
        env = f.read()
    if not put("longshot_env.txt", with_lines(env, lines)):
        stop("The console did not take the settings: is its FTP server on?")


def gpu(lines):
    """Two reports of the pass timing in each place, the last one of each kept"""
    found, block, left, at, draws, fps = {}, None, 0, "?", 0, 0.0
    for s in lines:
        m = re.search(r"\] map: ([A-Za-z]+)", s)
        if m:
            at = m.group(1)
            if at in PLACES and at not in found:
                print("  %s: stand still where the most is in view" % PLACES[at], flush=True)
        m = re.search(r"vk: \d+ presents, ([\d.]+) fps; a frame: (\d+) draws", s)
        if m:
            fps, draws = float(m.group(1)), int(m.group(2))
        if "vk: GPU pass timing on" in s:
            print("  the timing is on", flush=True)
        elif "vk: GPU pass timing, " in s:
            block, left = [], 90
        elif block is not None:
            m = re.search(r"vk:   (.*)", s)
            if m:
                block.append(m.group(1))
            left -= 1
            rows = sum(1 for b in block if re.match(r"[mu] +[\d.]+ ms +[\d.]+ x", b))
            if rows >= 25 or left <= 0:
                if at in PLACES and draws > 1500 and rows:
                    n = found.get(at, (0,))[0] + 1
                    found[at] = (n, draws, fps, block)
                    print("  %s measured %s (%d draws)" % (PLACES[at], "once: stay a little" if n == 1 else "twice: that is enough here", draws), flush=True)
                    if all(found.get(p, (0,))[0] >= 2 for p in PLACES):
                        break
                block = None
    return found


def cpu(lines):
    for s in lines:
        if "samples written to" in s:
            print("  done", flush=True)
            return True
        if "[ps5] sampling" in s or "samples: " in s:
            print("  " + s[-80:], flush=True)
    return False


def session(what, lines, run, how):
    set_lines(lines)
    print("\n%s\n%s\nWatching the console's log. Ctrl+C ends it early." % (what, how), flush=True)
    result = None
    try:
        result = run(klog())
    except KeyboardInterrupt:
        print()
    input("Close the game on the PS5, then press Enter... ")
    return result


def main():
    a = sys.argv[1:]
    if any(x not in ("--gpu", "--cpu") for x in a):
        sys.exit(__doc__)
    both = not a
    if os.path.exists(KEPT):
        print("A measurement before this one did not end: its settings are taken out first.")
        back()
    env = get("longshot_env.txt")
    if b"=" not in env:
        stop("longshot_env.txt on the console is empty or not there")
    with open(KEPT, "wb") as f:
        f.write(env)
    out = []
    try:
        input("Close the game on the PS5 if it runs, then press Enter... ")
        if both or "--gpu" in a:
            found = session("1. The graphics chip.", ["RX_VK_PASS_TIMING=1"], gpu,
                            "Start the game. Stand still for half a minute in Hyrule Field with the most in view, then at the entrance of Kokiri Forest.\n"
                            "The frame rate is lower while it measures.") or {}
            for at, (n, draws, fps, block) in found.items():
                out += ["== the graphics chip in %s: %d draws, %.1f fps while it was timed" % (PLACES[at], draws, fps)] + ["  " + b for b in block] + [""]
            if not found:
                print("No timing came.")
        if both or "--cpu" in a:
            done = session("2. The processor." if both else "The processor.", ["HOS_PS5_SAMPLE=busy,60"], cpu,
                           "Start the game and stand still at the entrance of Kokiri Forest, the forest in view, for a minute or two.")
            naming = os.path.join(os.path.dirname(os.path.abspath(__file__)), "trinity_profile.py")
            if done and os.path.isfile(naming):
                r = subprocess.run([sys.executable, naming], capture_output=True, text=True)
                out += ["== the processor", r.stdout or r.stderr]
            elif done:
                print("The samples are on the console: trinity_profile.py is not beside this script, so they are not named.")
    finally:
        back()
    if not out:
        stop("Nothing was measured.")
    with open(RESULT, "w") as f:
        f.write("\n".join(out) + "\n")
    print("\nSaved to %s. Attach that file." % RESULT)


if __name__ == "__main__":
    main()
