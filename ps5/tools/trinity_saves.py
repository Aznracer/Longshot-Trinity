#!/usr/bin/env python3
"""Longshot Trinity's saves on the PS5: copied to this computer, and put back.

    python3 trinity_saves.py                 a backup, in ~/Trinity-saves/<date and time>
    python3 trinity_saves.py --back          puts the newest backup back, at the game's next start (the save it has now is kept)
    python3 trinity_saves.py --back <folder> puts that one back

Close the game first, both ways."""
import ftplib
import os
import sys
import time

PS5 = os.environ.get("PS5_IP", "192.168.1.18")
USER = "/data/homebrew/PPSA99198/user"
DROP = "/data/longshottrinity/import-save"
KEPT = os.path.join(os.path.expanduser("~"), "Trinity-saves")
LEAVE = {"temp"}   # (the game's own scratch folder)
PART = "_NOT-WHOLE"
LOCK = ".lock"   # (an empty file the game holds while it runs, for itself alone: the PS5 gives it to no one, and the game makes it again)


def connect():
    last = None
    for port in (2121, 1337):
        try:
            ftp = ftplib.FTP()
            ftp.connect(PS5, port, timeout=8)
            ftp.login()
            ftp.sock.settimeout(60)
            ftp.timeout = 60
            ftp.voidcmd("TYPE I")
            return ftp
        except Exception as e:
            last = e
    sys.exit("The PS5's FTP server does not answer at %s (%s). Turn FTP on, then try again. Nothing was changed." % (PS5, last))


def listing(ftp, path):
    """[(name, a folder, size)], or None when there is no such folder"""
    lines = []
    try:
        ftp.cwd(path)
        ftp.retrlines("LIST", lines.append)
    except ftplib.error_perm:
        return None
    out = []
    for line in lines:
        c = line.split(None, 8)
        if len(c) == 9 and c[0][0] in "d-" and c[8] not in (".", ".."):
            out.append((c[8], c[0][0] == "d", int(c[4]) if c[4].isdigit() else -1))
    return out


def files_under(ftp, path, at=""):
    out = []
    for name, folder, size in listing(ftp, path) or []:
        if folder:
            if at or name not in LEAVE:
                out += files_under(ftp, path + "/" + name, at + name + "/")
        elif not name.endswith(LOCK):
            out.append((at + name, size))
    return sorted(out)


def backup(ftp):
    files = files_under(ftp, USER)
    if not files:
        sys.exit("No saves at %s on the PS5. Nothing was changed." % USER)
    done = os.path.join(KEPT, time.strftime("%Y-%m-%d_%H-%M-%S"))
    to = done + PART   # (its name says so until every file is here and whole)
    total, refused = 0, []
    for rel, size in files:
        p = os.path.join(to, *rel.split("/"))
        os.makedirs(os.path.dirname(p), exist_ok=True)
        try:
            with open(p, "wb") as f:
                ftp.retrbinary("RETR %s/%s" % (USER, rel), f.write, blocksize=1 << 20)
        except ftplib.error_perm as e:
            os.remove(p)
            refused.append("%s (%d bytes): %s" % (rel, size, e))
            continue
        got = os.path.getsize(p)
        if size >= 0 and got != size:
            sys.exit("NOT SAVED: %s is %d bytes here and %d on the PS5. Is the game closed? Run it again." % (rel, got, size))
        total += got
    if refused:
        sys.exit("NOT WHOLE: the PS5 did not give these files. The other %d are in %s\n    %s" % (len(files) - len(refused), to, "\n    ".join(refused)))
    if files_under(ftp, USER) != files:
        sys.exit("NOT SURE: the saves changed on the PS5 meanwhile. Close the game and run it again.")
    os.rename(to, done)
    to = done
    print("Backed up: %d files, %.1f MB, every one whole\n    %s" % (len(files), total / 1e6, to))
    return to


def remove(ftp, path):
    """a folder and all in it, when it is there"""
    here = listing(ftp, path)
    if here is None:
        return
    for name, folder, _ in here:
        if folder:
            remove(ftp, path + "/" + name)
        else:
            ftp.delete(path + "/" + name)
    ftp.cwd("/")
    ftp.rmd(path)


def saves_in(folder):
    """the save folder of a backup: the one with slot_NN/progress.sav, not the game's work copies"""
    root = os.path.join(folder, "save")
    for base, dirs, _ in os.walk(root if os.path.isdir(root) else folder):
        dirs[:] = sorted(d for d in dirs if d not in ("save-work", "save-backup", "save-incoming"))
        if any(d.startswith("slot_") and os.path.isfile(os.path.join(base, d, "progress.sav")) for d in dirs):
            return base


def back(ftp, folder):
    """through the game's own import (/data/longshottrinity/import-save): it checks the save, puts it in place as its own files, and keeps the one there was"""
    save = saves_in(folder)
    if not save:
        sys.exit("No save in %s. Nothing was changed." % folder)
    files = sorted(os.path.relpath(os.path.join(b, n), save).replace(os.sep, "/") for b, _, names in os.walk(save) for n in names if n.endswith(".sav"))
    remove(ftp, DROP)   # (only the import folder: one sent before and never taken in)
    made = set()
    for rel in files:
        parts = (DROP + "/" + rel).strip("/").split("/")[:-1]
        for i in range(1, len(parts) + 1):
            at = "/" + "/".join(parts[:i])
            if at not in made:
                made.add(at)
                try:
                    ftp.mkd(at)
                except ftplib.error_perm:
                    pass
        with open(os.path.join(save, *rel.split("/")), "rb") as f:
            ftp.storbinary("STOR %s/%s" % (DROP, rel), f, blocksize=1 << 20)
    want = [(rel, os.path.getsize(os.path.join(save, *rel.split("/")))) for rel in files]
    if files_under(ftp, DROP) != want:
        sys.exit("NOT SENT WHOLE. Do not start the game yet: run it again.")
    slots = len({rel.split("/")[0] for rel in files if rel.startswith("slot_")})
    print("Sent: %d save slots, every file whole, from\n    %s\nNow start the game. It puts the save back itself, says \"Save imported\" on the screen, and keeps the save it had." % (slots, folder))


def main():
    a = sys.argv[1:]
    if a and a[0] == "--back" and len(a) <= 2:
        if len(a) == 2:
            folder = os.path.abspath(os.path.expanduser(a[1]))
        else:
            there = sorted(n for n in (os.listdir(KEPT) if os.path.isdir(KEPT) else []) if os.path.isdir(os.path.join(KEPT, n)) and not n.endswith(PART))
            if not there:
                sys.exit("No backup in %s. Nothing was changed." % KEPT)
            folder = os.path.join(KEPT, there[-1])
        if not os.path.isdir(folder):
            sys.exit("No such folder: %s. Nothing was changed." % folder)
        return back(connect(), folder)
    if a:
        sys.exit(__doc__)
    backup(connect())


if __name__ == "__main__":
    try:
        main()
    except (ftplib.Error, OSError, EOFError) as e:
        sys.exit("STOPPED: %s. Your saves on the PS5 were not touched. Send this line." % e)
