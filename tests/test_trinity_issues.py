#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
"""ps5/tools/trinity_issues.py against a GitHub of its own: what it reads, what it posts, and that a login is not among a program's arguments.

python3 -I -B tests/test_trinity_issues.py"""
import contextlib
import importlib.util
import io
import base64
import json
import os
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("trinity_issues", ROOT / "ps5/tools/trinity_issues.py")
t = importlib.util.module_from_spec(spec)
spec.loader.exec_module(t)

issues = {n: {"number": n, "title": title, "user": {"login": who}, "created_at": "2026-12-28T10:00:00Z", "state": "open", "body": body, "comments": 0}
          for n, title, who, body in [(1, "PS5 Pro turns off", "Bel", "It goes off."), (2, "Letters", "zhm", "Boxes \u4e2d"), (7, "Credits", "Jorge", "A line")]}
comments = {n: [] for n in issues}
asked, releases, refuse = [], set(), []
release = {"id": 77, "body": "\r\nHD rumble \u4e2d\r\n\r\nShaders: Mac\r\n", "html_url": "https://github.com/x/releases/v1.5.0"}


class GitHub(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def answer(self, code, data):
        body = json.dumps(data).encode()
        self.send_response(code)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        path = self.path.split("?")[0]
        asked.append(("GET", path, self.headers.get("Authorization")))
        if path == "/issues":
            return self.answer(200, [i for i in issues.values() if i["state"] == "open"])
        if path.startswith("/releases/tags/"):
            return self.answer(200, release) if path.rsplit("/", 1)[1] in releases else self.answer(404, {"message": "Not Found"})
        if path == "/contents/RELEASE_NOTES.md":
            return self.answer(200, {"content": base64.encodebytes("# v1.5.0\n\nHD rumble \u4e2d\n\nShaders: Mac and Windows\n".encode()).decode()})
        n = int(path.split("/")[2])
        if n not in issues:
            return self.answer(404, {"message": "Not Found"})
        self.answer(200, comments[n] if path.endswith("/comments") else issues[n])

    def written(self):
        path, data = self.path, json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        asked.append((self.command, path, self.headers.get("Authorization")))
        if refuse:
            return self.answer(refuse[0], {"message": "no"})
        n = int(path.split("/")[2])
        if path == "/releases/77":
            release.update(data)
            return self.answer(200, release)
        if self.command == "PATCH":
            issues[n].update(state=data["state"])
            return self.answer(200, issues[n])
        comments[n].append({"body": data["body"].replace("\n", "\r\n"), "user": {"login": "Aznracer"}, "created_at": "2026-12-28T12:00:00Z"})
        issues[n]["comments"] += 1
        self.answer(201, {"html_url": "https://github.com/x/issues/%d#c" % n})

    do_POST = do_PATCH = written


def run(f, *a, **k):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        try:
            f(*a, **k)
        except t.Stop as e:
            return out.getvalue(), str(e)
    return out.getvalue(), ""


server = HTTPServer(("127.0.0.1", 0), GitHub)
threading.Thread(target=server.serve_forever, daemon=True).start()
for name in ("http_proxy", "https_proxy", "HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY", "all_proxy"):
    os.environ.pop(name, None)
t.API = "http://127.0.0.1:%d" % server.server_port

with tempfile.TemporaryDirectory() as tmp:
    t.SAVE = tmp + "/issues.txt"
    # git and gh as the player's computer has them: gh logged out, git with the keychain's login
    for name, words in (("gh", "exit 1"), ("git", 'cat > /dev/null; [ -e "%s/locked" ] || printf "username=A\\npassword=ghp_secret1\\n"' % tmp)):
        Path(tmp, name).write_text("#!/bin/sh\n%s\n" % words)
        os.chmod(Path(tmp, name), 0o755)
    os.environ["PATH"] = tmp + os.pathsep + os.environ["PATH"]
    ran = []
    real = t.subprocess.run
    t.subprocess.run = lambda args, **k: (ran.append(args), real(args, **k))[1]

    out, _ = run(t.listing)
    assert "* #1   PS5 Pro turns off (Bel)" in out and "3 open" in out and "\u4e2d" in Path(t.SAVE).read_text(encoding="utf-8"), out

    f = tmp + "/answers.md"
    Path(f).write_text('Notes.\n\n## #7 Credits\nThank you!\n\n- one "quoted" \\ line\n- \u4e2d\n\n## #2 Letters [after v1.5.0, close]\nFixed.\n', encoding="utf-8")
    assert t.answers(Path(f).read_text(encoding="utf-8")) == [(7, "Credits", 'Thank you!\n\n- one "quoted" \\ line\n- \u4e2d', None, False),
                                                              (2, "Letters", "Fixed.", "v1.5.0", True)]
    out, _ = run(t.reply, f, [], ask=lambda _: "n")
    assert "Left out." in out and "#2 waits for v1.5.0" in out and not any(a[0] == "POST" for a in asked), out
    out, _ = run(t.reply, f, [], ask=lambda _: "y")
    assert "Posted: " in out and comments[7][0]["body"].replace("\r\n", "\n") == 'Thank you!\n\n- one "quoted" \\ line\n- \u4e2d', out
    out, _ = run(t.reply, f, [], ask=lambda _: "y")
    assert "#7 has this answer already." in out and len(comments[7]) == 1, out
    releases.add("v1.5.0")
    questions = []
    out, _ = run(t.reply, f, [2], ask=lambda q: (questions.append(q), "y")[1])
    assert issues[2]["state"] == "closed" and issues[7]["state"] == "open" and "close #2" in questions[0], out
    # a login goes with what is written alone, and never as an argument
    assert all((a[2] == "Bearer ghp_secret1") == (a[0] != "GET") for a in asked), asked
    assert not any("ghp_secret1" in part for args in ran for part in args), ran

    out, _ = run(t.listing)
    assert "  #7   Credits" in out and "* #1" in out and "2 open" in out, out
    Path(f).write_text("## #1 Off\nTry this\n")
    refuse.append(403)
    assert "not write in issues" in run(t.reply, f, [], ask=lambda _: "y")[1]
    refuse.clear()
    out, questions = run(t.notes, ask=lambda _: "n")   # (the release's text: what changes is shown, and asked about)
    assert "-Shaders: Mac\n+Shaders: Mac and Windows" in out and "HD rumble" not in out and "Left as it is." in out and release["body"].endswith("Mac\r\n"), out
    refuse.append(403)
    assert "not change releases" in run(t.notes, ask=lambda _: "y")[1]
    refuse.clear()
    out, _ = run(t.notes, ask=lambda _: "y")
    assert "Changed: https://" in out and release["body"] == "\nHD rumble \u4e2d\n\nShaders: Mac and Windows\n", (out, release)
    assert "has this text already" in run(t.notes)[0]
    releases.clear()
    assert "v1.5.0 is not released on GitHub yet" in run(t.notes)[1]
    releases.add("v1.5.0")
    Path(tmp, "locked").touch()
    assert "unlock-keychain" in run(t.reply, f, [], ask=lambda _: "y")[1] and not comments[1]
    assert "No answer in the file for #9" in run(t.reply, f, [9])[1]
    Path(f).write_text("## #1 Off [soon]\nTry this\n")
    assert "[soon] is not known" in run(t.reply, f, [])[1]
print("PASS: issues read without a login; answers asked about, posted once, after their release, and closed where the file says so")
