# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Aznracer (Longshot Trinity)
"""Longshot Trinity Builder: the game's saves, to the console and back, over FTP. Standard library only.

    python -I saves.py list                          the saves found on this computer
    python -I saves.py import <folder or .zip> <console's IP> [port]
    python -I saves.py backup <folder> <console's IP> [port]

An import goes to /data/longshottrinity/import-save; the game (v0.8.88 on) takes it in at its next start and keeps the save there
was (host/ps5/import_save.c). Where the emulators keep their saves is scripts/longshot_saves.py's."""
import datetime
import ftplib
import importlib.util
import os
import re
import shutil
import sys
import tempfile
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))


def beside(name, *elsewhere):
    """a module by its path: the window runs with -I, which leaves its own folder out of the search path"""
    path = next(p for p in [os.path.join(HERE, name + ".py")] + [os.path.join(HERE, *e.split("/")) for e in elsewhere] if os.path.isfile(p))
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


console = beside("console")
known = beside("longshot_saves", "../../scripts/longshot_saves.py")

DROP = "/data/longshottrinity/import-save"
CONSOLE_SAVES = "/data/homebrew/%s/user/save" % console.TITLE_ID
SLOT = re.compile(r"slot_\d{2,3}$")
NOT_SAVES = {"save-work", "save-backup", "save-incoming"}
MAX_FILE = 4 << 20


class Fail(Exception):
    pass


def slots(folder):
    try:
        return sorted(n for n in os.listdir(folder) if SLOT.match(n) and os.path.isdir(os.path.join(folder, n)))
    except OSError:
        return []


def files(folder):
    """{name in the save: path} of a save folder's own files, whatever else lies there"""
    out = {n: os.path.join(folder, n) for n in ("account.sav", "option.sav") if os.path.isfile(os.path.join(folder, n))}
    for s in slots(folder):
        for n in ("caption.sav", "progress.sav"):
            p = os.path.join(folder, s, n)
            if os.path.isfile(p):
                out[s + "/" + n] = p
    return out


def content(folder):
    return {n: open(p, "rb").read() for n, p in files(folder).items() if os.path.getsize(p) <= MAX_FILE}


def find(folder):
    """every save folder in folder, itself included; copies of one save are one"""
    out = []
    for base, dirs, _ in os.walk(folder):
        dirs[:] = sorted(d for d in dirs if d not in NOT_SAVES and not d.startswith("."))
        if slots(base):
            dirs[:] = []
            if not any(content(base) == content(o) for o in out):
                out.append(base)
        elif os.path.relpath(base, folder).count(os.sep) > 12:
            dirs[:] = []
    return out


def check(folder):
    """what the game would refuse it for, said before it is sent"""
    have = files(folder)
    for s in slots(folder):
        if s + "/progress.sav" not in have:
            raise Fail("%s has no progress.sav: the save is not whole." % s)
    for n, p in have.items():
        size = os.path.getsize(p)
        if os.path.islink(p) or not 0 < size <= MAX_FILE:
            raise Fail("%s is not a save's file (%d bytes)." % (n, size))
        if n.endswith("/caption.sav"):
            data = open(p, "rb").read()
            if data[:4] == known.CAPTION_MAGIC and (len(data) < known.CAPTION_JPEG or known.u32le(data, known.CAPTION_CHECK) == known.CAPTION_JPEG_LEN
                                                    and known.CAPTION_JPEG + known.u32le(data, known.CAPTION_JPEG_LEN) != len(data)):
                raise Fail("%s is cut or damaged. Copy the save again from where it came from." % n)


def unzip(path, to):
    """a .zip's saves (nothing else in it, and nowhere but in to)"""
    try:
        with zipfile.ZipFile(path) as z:
            for i in z.infolist():
                parts = [p for p in i.filename.replace("\\", "/").split("/") if p]
                if i.is_dir() or not parts or parts[-1] not in ("account.sav", "option.sav", "caption.sav", "progress.sav"):
                    continue
                if any(p in ("..", ".") or ":" in p for p in parts) or i.file_size > MAX_FILE:
                    raise Fail("%s in the .zip is not a save's file." % i.filename)
                out = os.path.join(to, *parts)
                os.makedirs(os.path.dirname(out), exist_ok=True)
                with z.open(i) as f, open(out, "wb") as g:
                    shutil.copyfileobj(f, g)
    except (zipfile.BadZipFile, RuntimeError, NotImplementedError) as e:   # (RuntimeError: a password)
        raise Fail("The .zip could not be read (%s)." % e)


def on_this_computer():
    """[(program, save folder)]: what the game's emulators and PC versions have here"""
    out = []
    for program in [known.LONGSHOT, known.HOOKSHOT] + known.EMULATORS:
        places = known.folders(program)
        if sys.platform == "darwin":   # (a Mac's data folder, where longshot_saves.py has Linux's)
            data = known.expand("{data}") + os.sep
            places += [os.path.expanduser("~/Library/Application Support/") + p[len(data):] for p in places if p.startswith(data)]
        for folder in places:
            for path in known.find_saves(folder).values() if os.path.isdir(folder) else ():
                if slots(path) and path not in [p for _, p in out]:
                    out.append((program.display, path))
    return out


def import_save(source, host, port, said=lambda text: None):
    """source, a folder or .zip with one save in it, to the console. How many slots it has"""
    with tempfile.TemporaryDirectory() as tmp:
        folder = source
        if os.path.isfile(source):
            folder = os.path.join(tmp, "zip")
            os.makedirs(folder)
            unzip(source, folder)
        found = find(folder)
        if not found:
            raise Fail("There is no Ocarina of Time save in it. A save is a folder with slot_00, slot_01 and the like, each with a progress.sav.")
        if len(found) > 1:
            raise Fail("There is more than one save in it. Choose the folder of the one you want:\n" +
                       "\n".join(os.path.relpath(f, folder) for f in found[:8]))
        check(found[0])
        clean = os.path.join(tmp, "save")   # (its own files alone)
        for name, path in files(found[0]).items():
            os.makedirs(os.path.dirname(os.path.join(clean, name)), exist_ok=True)
            shutil.copy2(path, os.path.join(clean, name))
        ftp = console.connect(host, port, said)
        try:
            # (whole under another name first: the game never finds half a save, whenever it is started)
            part = DROP + ".sending"
            console.remove(ftp, part)
            console.remove(ftp, DROP)
            to = part
            console.send_folder(ftp, clean, to, said=said)
            try:
                ftp.rename(part, DROP)
            except ftplib.error_perm:   # (a server that renames nothing)
                console.remove(ftp, part)
                console.send_folder(ftp, clean, DROP, said=said)
            for path, rights in [(DROP, "777")] + [(DROP + "/" + s, "777") for s in slots(clean)] + [(DROP + "/" + n, "666") for n in files(clean)]:
                try:   # (the game's to read and to move away, whoever the FTP server writes as; a server without it is as before)
                    ftp.sendcmd("SITE CHMOD %s %s" % (rights, path))
                except ftplib.Error:
                    break
            for name, data in content(clean).items():
                if console.read(ftp, DROP + "/" + name) != data:
                    console.remove(ftp, DROP)
                    raise Fail("%s did not arrive whole, so the save was taken off the console again. Try once more." % name)
        finally:
            console.close(ftp)
        return len(slots(clean))


def backup(into, host, port, said=lambda text: None):
    """the console's saves into a new folder in into: (the folder, how many slots)"""
    ftp = console.connect(host, port, said)
    try:
        names = console.files_under(ftp, CONSOLE_SAVES)
        if not names:
            raise Fail("There is no save on the console yet (%s)." % CONSOLE_SAVES)
        folder = os.path.join(into, "Longshot Trinity saves " + datetime.datetime.now().strftime("%Y-%m-%d %H.%M.%S"))
        os.makedirs(folder)
        try:
            for name in names:
                if any(p in ("..", ".") or "\\" in p or ":" in p for p in name.split("/")):
                    raise Fail("%s is no name for a save's file." % name)
                said("reading " + name)
                path = os.path.join(folder, *name.split("/"))
                os.makedirs(os.path.dirname(path), exist_ok=True)
                with open(path, "wb") as f:
                    f.write(console.read(ftp, CONSOLE_SAVES + "/" + name))
        except BaseException:
            shutil.rmtree(folder, ignore_errors=True)
            raise
        return folder, sum(len(slots(f)) for f in find(folder))
    finally:
        console.close(ftp)


def main(argv):
    if argv[:1] == ["list"] and len(argv) == 1:
        for name, path in on_this_computer():
            print("%s: %s (%d slots)" % (name, path, len(slots(path))))
        return 0
    if len(argv) not in (3, 4) or argv[0] not in ("import", "backup"):
        print(__doc__)
        return 2
    port = int(argv[3]) if len(argv) > 3 else 2121
    try:
        if argv[0] == "import":
            n = import_save(argv[1], argv[2], port, print)
            print("%d slots sent. Start the game (close it first if it is running): it takes the save in and keeps your old one." % n)
        else:
            print("%s: %d slots" % backup(argv[1], argv[2], port, print))
    except (Fail, OSError, EOFError, ftplib.Error) as e:
        print("saves: %s" % e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
