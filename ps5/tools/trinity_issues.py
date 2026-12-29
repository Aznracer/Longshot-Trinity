#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
"""GitHub issues from the terminal: read them, and post answers from a file.

    python3 trinity_issues.py                    the open issues, a line each; all of their words go to ~/Downloads/trinity_issues.txt
    python3 trinity_issues.py 7                  issue 7 and its comments
    python3 trinity_issues.py reply answers.md   shows each answer in the file and asks before it posts it
    python3 trinity_issues.py reply answers.md 1 7       only those
    python3 trinity_issues.py notes              the newest version's release on GitHub gets the text of RELEASE_NOTES.md as it is there now; shows what changes
                                                 and asks first

The file has a heading for each answer, and under it the answer as it is to appear:

    ## #7 Credits
    Thank you! ...

    ## #2 Chinese letters [after v1.5.0, close]
    Fixed in v1.5.0 ...

[after v1.5.0]: not offered before that release is on GitHub. [close]: the issue is closed with the answer. An answer that is there already is left
out, so the same file can be used again. Reading needs no login. Posting takes gh's login where gh is installed and logged in, else the one git
pushes to GitHub with (git asks the keychain for it). It goes to api.github.com alone, and is neither shown nor written anywhere.
"""
import base64
import difflib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

REPO = "Aznracer/Longshot-Trinity"
API = "https://api.github.com/repos/" + REPO
SAVE = os.path.expanduser("~/Downloads/trinity_issues.txt")


class Stop(Exception):
    pass


def curl(config, url):
    """curl told all of it on standard input: a login is not among its arguments, which other programs can read"""
    lines = ['url = "%s"' % url, 'header = "Accept: application/vnd.github+json"', "silent", "show-error", "max-time = 60",
             'write-out = "\\n%{http_code}"'] + config
    r = subprocess.run(["curl", "-K", "-"], input="\n".join(lines) + "\n", capture_output=True, text=True, encoding="utf-8")
    if r.returncode:
        raise Stop("GitHub could not be reached: " + r.stderr.strip())
    body, _, code = r.stdout.rpartition("\n")
    return int(code), (json.loads(body) if body.strip() else None)


def get(path, missing_ok=False):
    code, data = curl([], API + path)
    if code == 404 and missing_ok:
        return None
    if code in (403, 429):
        raise Stop("GitHub lets a computer without a login ask 60 times an hour, and that is used up. Try again later.")
    if code != 200:
        raise Stop("GitHub answered %d for %s: %s" % (code, path, (data or {}).get("message", "")))
    return data


def every(path):
    out, page = [], 1
    while True:
        some = get("%s%sper_page=100&page=%d" % (path, "&" if "?" in path else "?", page))
        out += some
        if len(some) < 100:
            return out
        page += 1


def login():
    if shutil.which("gh"):
        r = subprocess.run(["gh", "auth", "token", "--hostname", "github.com"], capture_output=True, text=True)
        if r.returncode == 0 and re.fullmatch(r"\w+", r.stdout.strip()):
            return r.stdout.strip()
    # (no question of git's own in the terminal: without a login it is to say so here)
    env = dict(os.environ, GIT_TERMINAL_PROMPT="0", GIT_ASKPASS="true", SSH_ASKPASS="true")
    r = subprocess.run(["git", "credential", "fill"], input="protocol=https\nhost=github.com\n\n", capture_output=True, text=True, env=env)
    m = re.search(r"^password=(\w+)$", r.stdout, re.M)
    if not m:
        raise Stop("No login for GitHub was found. Over SSH the keychain is locked at first: run this, then try again:\n\n"
                   "  security unlock-keychain ~/Library/Keychains/login.keychain-db")
    return m.group(1)


def send(token, method, path, data, needs=("write in issues", "Issues: Read and write")):
    with tempfile.TemporaryDirectory() as tmp:
        f = os.path.join(tmp, "body.json")
        with open(f, "w", encoding="utf-8") as h:
            json.dump(data, h)
        code, got = curl(['request = "%s"' % method, 'header = "Authorization: Bearer %s"' % token,
                          'header = "Content-Type: application/json"', 'data-binary = "@%s"' % f], API + path)
    if code in (200, 201):
        return got
    if code == 401:
        raise Stop("GitHub does not take this login any more (401).")
    if code in (403, 404):
        raise Stop("This login may push, but not %s (%d). At github.com/settings/tokens give it %s (a classic\n"
                   "token: repo). Or, with no token at all:\n\n  brew install gh\n  gh auth login --web" % (needs[0], code, needs[1]))
    raise Stop("GitHub answered %d: %s" % (code, (got or {}).get("message", "")))


def answers(text):
    """[(number, title, words, release or None, close)] of a file of answers"""
    out = []
    parts = re.split(r"^## +#(\d+)\b[ \t]*(.*)$", text.replace("\r\n", "\n"), flags=re.M)
    for i in range(1, len(parts), 3):
        title, release, close = parts[i + 1].strip(), None, False
        m = re.search(r"\s*\[([^\]]*)\]$", title)
        if m:
            for word in (w.strip() for w in m.group(1).split(",")):
                a = re.fullmatch(r"after (v[\w.]+)", word)
                if a:
                    release = a.group(1)
                elif word == "close":
                    close = True
                else:
                    raise Stop("#%s: [%s] is not known: it is [after v1.5.0], [close] or both" % (parts[i], word))
            title = title[:m.start()]
        words = parts[i + 2].strip()
        if not words:
            raise Stop("#%s has no words under its heading" % parts[i])
        out.append((int(parts[i]), title, words, release, close))
    return out


def same(a, b):
    return " ".join((a or "").split()) == " ".join((b or "").split())


def show(issue, comments):
    owner = REPO.split("/")[0]
    out = ["#%d %s" % (issue["number"], issue["title"]),
           "%s, %s, %s" % (issue["user"]["login"], issue["created_at"][:10], issue["state"]), "", (issue["body"] or "").strip()]
    for c in comments:
        out += ["", "--- %s, %s%s" % (c["user"]["login"], c["created_at"][:10], " (you)" if c["user"]["login"] == owner else ""), "",
                (c["body"] or "").strip()]
    return "\n".join(out).replace("\r\n", "\n")


def comments_of(issue):
    return every("/issues/%d/comments" % issue["number"]) if issue["comments"] else []


def listing():
    owner = REPO.split("/")[0]
    found = sorted(every("/issues?state=open"), key=lambda i: i["number"])
    if not found:
        return print("No open issues.")
    texts, waiting = [], 0
    for i in found:
        comments = comments_of(i)
        last = comments[-1]["user"]["login"] if comments else i["user"]["login"]
        waiting += last != owner
        print("%s #%-3d %s (%s)%s" % (" " if last == owner else "*", i["number"], i["title"], i["user"]["login"],
                                     ", a pull request" if "pull_request" in i else ""))
        texts.append(show(i, comments))
    with open(SAVE, "w", encoding="utf-8") as h:
        h.write(("\n\n" + "=" * 60 + "\n\n").join(texts) + "\n")
    print("\n%d open; * the last word is not yours: %d. All of their words: %s" % (len(found), waiting, SAVE))


def reply(path, only, ask=input):
    with open(os.path.expanduser(path), encoding="utf-8") as h:
        found = answers(h.read())
    if not found:
        raise Stop("No answers in %s: each needs a heading like  ## #7 Credits" % path)
    lost = set(only) - {a[0] for a in found}
    if lost:
        raise Stop("No answer in the file for " + ", ".join("#%d" % n for n in sorted(lost)))
    token, out = None, {}
    for number, _, words, release, close in found:
        if only and number not in only:
            continue
        if release and release not in out:
            out[release] = get("/releases/tags/" + release, missing_ok=True) is not None
        if release and not out[release]:
            print("#%d waits for %s, which is not on GitHub yet." % (number, release))
            continue
        issue = get("/issues/%d" % number)
        if any(same(c["body"], words) for c in comments_of(issue)):
            print("#%d has this answer already." % number)
            continue
        close = close and issue["state"] == "open"
        print("\n%s\n#%d %s (%s)\n%s\n%s\n" % ("=" * 40, number, issue["title"], issue["user"]["login"], "-" * 40, words))
        a = ask("Post this%s? y, n or q to stop: " % (" and close #%d" % number if close else " on #%d" % number)).strip().lower()
        if a in ("q", "quit"):
            break
        if a not in ("y", "yes"):
            print("Left out.")
            continue
        token = token or login()
        got = send(token, "POST", "/issues/%d/comments" % number, {"body": words})
        print("Posted: " + got["html_url"])
        if close:
            send(token, "PATCH", "/issues/%d" % number, {"state": "closed", "state_reason": "completed"})
            print("#%d is closed." % number)


def notes(ask=input):
    """The release's text made what RELEASE_NOTES.md says on GitHub now (the release's own workflow leaves the file's first line out, .github/workflows/builder-release.yml)"""
    first, _, body = base64.b64decode(get("/contents/RELEASE_NOTES.md")["content"]).decode("utf-8").replace("\r\n", "\n").partition("\n")
    version = first.lstrip("# ").strip()
    release = get("/releases/tags/" + version, missing_ok=True) if re.fullmatch(r"v[\w.]+", version) else None
    if not release:
        raise Stop("%s is not released on GitHub yet: its release takes RELEASE_NOTES.md as it is then." % (version or "RELEASE_NOTES.md's version"))
    before = (release.get("body") or "").replace("\r\n", "\n")
    if same(before, body):
        return print("%s's release has this text already." % version)
    print("%s's release, what changes in its text:\n" % version)
    for line in difflib.unified_diff(before.strip().split("\n"), body.strip().split("\n"), lineterm="", n=0):
        if not line.startswith(("---", "+++", "@@")):
            print(line)
    if ask("\nChange it? y or n: ").strip().lower() not in ("y", "yes"):
        return print("Left as it is.")
    got = send(login(), "PATCH", "/releases/%d" % release["id"], {"body": body}, ("change releases", "Contents: Read and write"))
    print("Changed: " + got["html_url"])


def main(args):
    if not args:
        return listing()
    if args == ["notes"]:
        return notes()
    if args[0] == "reply" and len(args) > 1 and all(re.fullmatch(r"#?\d+", a) for a in args[2:]):
        return reply(args[1], [int(a.lstrip("#")) for a in args[2:]])
    if len(args) == 1 and re.fullmatch(r"#?\d+", args[0]):
        issue = get("/issues/" + args[0].lstrip("#"))
        return print(show(issue, comments_of(issue)))
    print(__doc__.strip())


if __name__ == "__main__":
    try:
        main(sys.argv[1:])
    except Stop as e:
        sys.exit(str(e))
    except (KeyboardInterrupt, EOFError):
        sys.exit("\nStopped: nothing more is posted.")
