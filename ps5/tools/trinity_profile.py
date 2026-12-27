#!/usr/bin/env python3
"""Where the console's time went: the samples a Longshot Trinity title took of itself (HOS_PS5_SAMPLE), named with the link map its build left on this Mac.

    python3 trinity_profile.py                      the newest build on the Desktop, the console at 192.168.1.18
    python3 trinity_profile.py --out ~/Desktop/Trinity-v140

Writes ~/trinity_profile.txt and prints it: function names of the port and counts, nothing of the game."""
import argparse
import bisect
import collections
import glob
import os
import re
import subprocess
import sys

ap = argparse.ArgumentParser()
ap.add_argument("--out", help="the build's folder (default: the newest on the Desktop that has a link map)")
ap.add_argument("--samples", help="the samples, when they are on this Mac already")
ap.add_argument("--map", help="the link map, when it is somewhere else")
ap.add_argument("--ps5", default="192.168.1.18")
ap.add_argument("--port", type=int, default=2121)
ap.add_argument("--title", default="PPSA99198")
a = ap.parse_args()
home = os.path.expanduser("~")

if a.map:
    link_map = a.map
elif a.out:
    link_map = os.path.join(os.path.expanduser(a.out), "longshot-ps5-work", "link", "longshot.map")
else:
    found = glob.glob(os.path.join(home, "Desktop", "*", "longshot-ps5-work", "link", "longshot.map"))
    if not found:
        sys.exit("no build with a link map on the Desktop: give its folder with --out")
    link_map = max(found, key=os.path.getmtime)
if not os.path.exists(link_map):
    sys.exit("no link map at %s" % link_map)

samples = a.samples or os.path.join(home, "ps5_samples.txt")
if not a.samples:
    if os.path.exists(samples):
        os.remove(samples)
    url = "ftp://%s:%d/data/homebrew/%s/ps5_samples.txt" % (a.ps5, a.port, a.title)
    if subprocess.run(["/usr/bin/curl", "-sS", "--retry", "2", "-o", samples, url]).returncode or not os.path.exists(samples):
        sys.exit("no samples on the console: was HOS_PS5_SAMPLE set, and did the log say 'samples written'? Is the FTP server on?")

# the functions, by where they start (an address, the same, a size, an alignment, a name far to the right)
starts, names = [], []
row = re.compile(r"^\s*([0-9a-f]+)\s+[0-9a-f]+\s+([0-9a-f]+)\s+\d+ {17}(\S.*)$")
seen = {}
for line in open(link_map, errors="replace"):
    m = row.match(line)
    if m and int(m[2], 16):
        seen.setdefault(int(m[1], 16), (int(m[2], 16), m[3].strip()))
for at in sorted(seen):
    starts.append(at), names.append(seen[at])


def short(n):
    if re.match(r"f_[0-9a-f]+$", n) or n.startswith("longshot_rs") or "lift" in n[:12]:
        return "(the game)"
    n = re.sub(r"\(anonymous namespace\)::|mkwvk::", "", n)
    depth, cut = 0, len(n)
    for i, c in enumerate(n):
        if c == "<":
            depth += 1
        elif c == ">":
            depth -= 1
        elif c == "(" and depth <= 0 and i:
            cut = i
            break
    return n[:cut][:90]


def named(x):
    """(function, how far into it)"""
    if x >= 0x7f0000000:
        return "(the system)", 0
    i = bisect.bisect_right(starts, x) - 1
    if i < 0 or x >= starts[i] + names[i][0]:
        return "(not named)", 0
    return short(names[i][1]), x - starts[i]


threads = collections.defaultdict(lambda: [0, collections.Counter(), collections.defaultdict(collections.Counter), collections.Counter(), collections.Counter()])
for line in open(samples, errors="replace"):
    p = line.split()
    if len(p) < 3:
        continue
    n, t = int(p[0]), threads[p[1]]
    t[0] += n
    if p[2] == "other":
        t[1]["(not kept)"] += n
        continue
    chain = [int(x, 16) for x in p[2:]]
    fn, off = named(chain[0])
    t[1][fn] += n
    t[2][fn][off // 32 * 32] += n
    callers = []
    for x in chain:
        c = named(x)[0]
        if c not in callers:
            callers.append(c)
    for c in callers:
        t[3][c] += n   # (it or what it called)
    if fn == "(the system)" and len(chain) > 1:
        t[4][next((c for c in callers if c != "(the system)"), "?")] += n

out = []
say = out.append
say("Trinity profile; map: %s" % os.path.relpath(link_map, home))
most = max((t[0] for t in threads.values()), default=1)
say("threads by samples (a thread that waits is sampled too: '(the system)' is mostly waiting)")
for name, t in sorted(threads.items(), key=lambda kv: -(kv[1][0] - kv[1][1]["(the system)"]))[:16]:
    say("  %-28s %7d samples, %5.1f%% in code" % (name, t[0], 100.0 * (t[0] - t[1]["(the system)"]) / max(1, t[0])))


def thread(prefix, functions, offsets):
    for name, t in threads.items():
        if name != prefix or not t[0]:
            continue
        say("")
        say("== %s: %d samples" % (name, t[0]))
        say("  self    with what it calls")
        for fn, n in t[1].most_common(functions):
            say("  %5.1f%%  %5.1f%%  %s" % (100.0 * n / t[0], 100.0 * t[3][fn] / t[0], fn))
        if t[4]:
            say("  the system, called by: " + ", ".join("%s %.1f%%" % (c, 100.0 * n / t[0]) for c, n in t[4].most_common(8)))
        for fn, n in t[1].most_common(offsets):
            if fn.startswith("("):
                continue
            say("  %s, where (its bytes from the start, %% of the thread): %s" % (
                fn, " ".join("+%x %.2f" % (o, 100.0 * k / t[0]) for o, k in sorted(t[2][fn].most_common(28)))))


# (the renderer's threads by what they run: a console's sampler does not always know their names)
def of(*marks):
    best, who = 0, None
    for name, t in threads.items():
        n = sum(k for fn, k in t[3].items() if any(re.search(m, fn) for m in marks))
        if n > best:
            best, who = n, name
    return who


roles = [("mkw_vk_replay", 60, 10, (r"^replay", r"^draw\b", r"^draw_run")), ("mkw_vk_recorder", 16, 2, (r"ecorder.*(run|main|loop)", r"^rec_", r"^radv_")),
         ("mkw_vk_draws_ahead", 14, 2, (r"ahead",))]
busy = sorted((n for n in threads if not n.startswith("sead")), key=lambda n: -(threads[n][0] - threads[n][1]["(the system)"]))
done = set()
for prefix, functions, offsets, marks in roles:
    who = next((n for n in threads if n.startswith(prefix)), None) or of(*marks)
    if who and who not in done:
        done.add(who)
        thread(who, functions, offsets)
for who in busy[:4]:   # (and the busiest, whatever they are)
    if who not in done:
        done.add(who)
        thread(who, 24, 2)
text = "\n".join(out) + "\n"
with open(os.path.join(home, "trinity_profile.txt"), "w") as f:
    f.write(text)
print(text)
print("written to ~/trinity_profile.txt")
