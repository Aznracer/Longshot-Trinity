#!/usr/bin/env python3
"""One command for a test on the console: build, install, record the log, and sum it up.

    python3 trinity_run.py ~/Downloads/Longshot-Trinity-v1.4.6-test.patch
        builds it (ls_build.py in ~/nxnative), puts the new eboot.bin on the console, records the log until Ctrl+C,
        and writes a short summary beside the run before it: ~/trinity_v1.4.6.txt
    python3 trinity_run.py --log v1.4.6            only the log and its summary (the build is installed already)
    python3 trinity_run.py --install v1.4.6        installs a build made earlier, then the log
    python3 trinity_run.py --sum ~/klog_v146.txt   only the summary of a log there is

The summary has frame rates, times and memory by place, in the order you went: nothing of the game. Send that; the whole log only if it is asked for."""
import json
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


def build(patch):
    """The kit's own build, its words on the screen and in a file. The folder it made, and the version"""
    patch = os.path.abspath(os.path.expanduser(patch))
    if not os.path.isfile(patch):
        stop("No patch at %s" % patch)
    found = re.search(r"v\d+(?:\.\d+)+", os.path.basename(patch))
    version = found.group(0) if found else "test"
    kit = os.environ.get("NXNATIVE", os.path.join(HOME, "nxnative"))
    out = os.path.join(HOME, "Desktop", "Trinity-" + short(version))
    words = os.path.join(HOME, "ls_%s.txt" % short(version))
    print("Building %s. Its output goes to %s" % (version, words), flush=True)
    began = time.time()
    with open(words, "w") as f:
        p = subprocess.Popen([sys.executable, "ls_build.py", "--patch", patch, "--no-send", "--out", out], cwd=kit, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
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


def record(version):
    path = os.path.join(HOME, "klog_%s.txt" % short(version))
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


def read(path):
    """What a log says: a window for each 120 presents, by place, and the lines worth a look"""
    windows, at, now, out = [], "?", None, {"version": "?", "console": "", "units": [], "display": "", "made": [], "by": "", "parts": [], "low": None, "long": [], "said": {}, "ab": ""}
    seconds = 0.0
    with open(path, encoding="utf-8", errors="replace") as f:
        for s in f:
            if "[Longshot]" not in s and "[ps5]" not in s:
                continue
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
                now = {"at": at, "fps": fps, "draws": int(m.group(2))}
                windows.append(now)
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
            m = re.search(r"direct memory: \d+ MiB taken, (\d+) free", s)
            if m and seconds > 60:
                free = int(m.group(1))
                out["low"] = free if out["low"] is None else min(out["low"], free)
            m = re.search(r"a long frame: (\d+) ms, at ([\d.]+) s", s)
            if m:
                out["long"].append(int(m.group(1)))
            m = re.search(r"vk: (the GPU's own speed.*|the GPU's units: .*)", s)
            if m:
                out["units"].append(m.group(1).strip())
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
        if w["draws"] <= 300:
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
        if w["draws"] > 300:   # (menus, loads and films are left out)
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


def summary(path, version=None):
    log = read(path)
    version = log["version"] if log["version"] != "?" else version or "?"
    table = places(log)
    if not table:
        stop("No frames of play in %s" % path)
    try:
        with open(RUNS) as f:
            runs = json.load(f)
    except (OSError, ValueError):
        runs = []
    before = next((r for r in reversed(runs) if r["version"] != version), None)
    L = ["Longshot Trinity %s: %s, %s" % (version, log["console"] or "console not named", log["display"] or "display not named"), ""]
    L.append("%-24s %6s %6s %7s %7s %6s%s" % ("place", "fps", "low", "GPU ms", "thread", "draws", "   before (%s)" % before["version"] if before else ""))
    everything = [w for w in log["windows"] if w["draws"] > 300]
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
    if log["low"] is not None:
        L.append("the least free memory: %d MiB" % log["low"])
    if log["long"]:
        L.append("long frames, loads included: %d, the longest %d ms" % (len(log["long"]), max(log["long"])))
    if log["made"]:
        L.append("frame generation on (%s): a frame shown %.0f ms after the game handed it over on average, %.0f at most" % (log["by"] or "?", sum(a for a, _ in log["made"]) / len(log["made"]), max(b for _, b in log["made"])))
    for line in dict(log["parts"]).values():   # (each one's last)
        L.append(line)
    for line in ("\n".join(log["units"]), log["ab"] and "compared: " + log["ab"], log.get("ab_gpu", "")):
        if line:
            L += ["", line]
    if log["said"]:
        L += ["", "worth a look:"] + ["- %s (%d times): %s" % (k, n, "\n    ".join(s)) for k, (n, s) in log["said"].items()]
    text = "\n".join(L) + "\n"
    out = os.path.join(HOME, "trinity_%s.txt" % version)
    with open(out, "w") as f:
        f.write(text)
    runs = [r for r in runs if r["version"] != version][-11:] + [{"version": version, "places": table, "visits": route}]
    with open(RUNS, "w") as f:
        json.dump(runs, f)
    print("\n" + text)
    print("Saved to %s. Send that text; keep %s in case the whole log is asked for." % (out, path))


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
    elif len(a) == 1 and not a[0].startswith("-"):
        out, version = build(a[0])
        install(out)
    else:
        sys.exit(__doc__)
    summary(record(version), version)


if __name__ == "__main__":
    main()
