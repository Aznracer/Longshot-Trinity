# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Aznracer (Longshot Trinity); connect() is PS5 Longshot Plus's
"""Longshot Trinity Builder: the console over FTP, for the title folder (app.py) and the saves (saves.py)."""
import errno
import ftplib
import io
import os
import sys

TITLE_ID = "PPSA99198"
PAYLOAD_PORTS = {7070, 9020, 9021, 9090}


def connect(host, port, said=lambda text: None):
    """The console's FTP server: at the port asked for, else at the two it is usually at"""
    candidates = [] if port in PAYLOAD_PORTS else [port]
    candidates += [c for c in (2121, 1337) if c not in candidates]
    last = None
    for cand in candidates:
        try:
            ftp = ftplib.FTP()
            ftp.connect(host, cand, timeout=5)
            ftp.login()
            if cand != port:
                said("Connected via auto-detected FTP port %d…" % cand)
            ftp.sock.settimeout(60)
            ftp.timeout = 60
            ftp.voidcmd("TYPE I")
            return ftp
        except Exception as exc:
            last = exc
    if port in PAYLOAD_PORTS:
        raise ConnectionError("Port %d is a payload receiver, not an FTP server. Enable FTP Server in etaHEN / Itemzflow / Prospero Mgr "
                              "(or inject ftpsrv.elf) so port 2121 or 1337 is active." % port)
    if sys.platform == "darwin" and getattr(last, "errno", None) == errno.EHOSTUNREACH:
        # (what macOS answers a program that may not reach the home network, whatever is there)
        raise ConnectionError("The Mac did not let this program reach the console. Check that the console is on and its address is right, then "
                              "System Settings > Privacy & Security > Local Network: turn on Longshot Trinity Builder (or the terminal), and try again.")
    raise last


def close(ftp):
    try:
        ftp.quit()
    except ftplib.all_errors:
        ftp.close()


def make_folders(ftp, path):
    at = ""
    for part in path.strip("/").split("/"):
        at += "/" + part
        try:
            ftp.mkd(at)
        except ftplib.error_perm:   # (it is there; a folder that can't be made fails at its first file)
            pass


def listing(ftp, path):
    """[(name, is a folder)], or None when there is no such folder (no NLST on the console's server)"""
    lines = []
    try:
        ftp.cwd(path)
        ftp.retrlines("LIST", lines.append)
    except ftplib.error_perm:
        return None
    out = []
    for line in lines:
        cols = line.split(None, 8)
        if len(cols) == 9 and cols[0][0] in "d-" and cols[8] not in (".", ".."):
            out.append((cols[8], cols[0][0] == "d"))
    return out


def files_under(ftp, path):
    """every file under path, relative to it, or None when it is not there"""
    here = listing(ftp, path)
    if here is None:
        return None
    out = []
    for name, folder in here:
        out += [name + "/" + f for f in files_under(ftp, path + "/" + name) or []] if folder else [name]
    return sorted(out)


def remove(ftp, path):
    """a folder and all it holds, when it is there"""
    here = listing(ftp, path)
    if here is None:
        return
    for name, folder in here:
        if folder:
            remove(ftp, path + "/" + name)
        else:
            ftp.delete(path + "/" + name)
    ftp.cwd("/")
    ftp.rmd(path)


def read(ftp, path):
    data = io.BytesIO()
    ftp.retrbinary("RETR " + path, data.write)
    return data.getvalue()


def send_folder(ftp, folder, root, last=(), keep=(), progress=lambda sent, total: None, said=lambda text: None):
    """folder's files into root on the console, the ones named in last at the end; one named in keep only where there is none"""
    there = {n for n, _ in listing(ftp, root) or ()} & set(keep)
    for n in sorted(there):
        said("the console's own %s is kept" % n)
    files = []
    for base, _, names in os.walk(folder):
        for n in names:
            p = os.path.join(base, n)
            files.append((p, os.path.relpath(p, folder).replace(os.sep, "/")))
    files = [f for f in files if f[1] not in there]
    files.sort(key=lambda f: (f[1] in last, f[1]))
    total = sum(os.path.getsize(p) for p, _ in files)
    sent, made = 0, set()
    for path, rel in files:
        to = root + ("/" + rel.rsplit("/", 1)[0] if "/" in rel else "")
        if to not in made:
            make_folders(ftp, to)
            made.add(to)
        said("sending " + rel)
        with open(path, "rb") as f:
            def block(b):
                nonlocal sent
                sent += len(b)
                progress(sent, total)
            ftp.storbinary("STOR " + root + "/" + rel, f, blocksize=1 << 20, callback=block)
