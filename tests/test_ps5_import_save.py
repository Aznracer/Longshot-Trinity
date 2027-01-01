#!/usr/bin/env python3
"""A save put in import-save (Longshot Trinity v0.8.88, host/ps5/import_save.c), with made-up saves in a temp folder: found
from any emulator's layout, checked, the old one kept, taken once; and whole after a start cut at any of its moves.
As root (the console's title is not: these cases run it as another user, and are left out where the test can't) saves another program put there by hand: made the
game's own at the start, nothing deleted (v2.0.1). And another port's saves played where they are, by a link or HOS_PS5_SAVES (v2.0.2)."""
import datetime
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
UID = "5a3c9e1f0b7d24680000000000000001"
KEYS = (0x9811a3f7, 0xdfd840d3, 0xbd46f485, 0x23f3d75e, 0x27853bf7, 0x5ee50bed)
MAIN = r"""
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static int steps;
/* (every call that changes the disk is a step. CUT=n: killed before the nth, CUT=-n: after it; NODIR=1: a folder is not
   renamed; STAY=1: the drop folder neither) */
static int cut(int after) {
    const int at = getenv("CUT") ? atoi(getenv("CUT")) : 0;
    if (!after) steps++;
    if (at == (after ? -steps : steps)) _exit(9);
    return 1;
}
#define STEP(call) (cut(0), r = (call), cut(1), r)
static int test_rename(const char *a, const char *b) {
    struct stat st;
    int r;
    if ((getenv("NODIR") && lstat(a, &st) == 0 && S_ISDIR(st.st_mode)) || (getenv("STAY") && strstr(b, "imported-saves"))) return errno = EXDEV, -1;
    return STEP(rename(a, b));
}
/* (NOLSTAT=1: a console that refuses lstat) */
static int test_lstat(const char *a, struct stat *st) { return getenv("NOLSTAT") ? (errno = EPERM, -1) : lstat(a, st); }
static int test_mkdir(const char *a, int mode) { int r; return STEP(mkdir(a, mode)); }
static int test_unlink(const char *a) { int r; return STEP(unlink(a)); }
static int test_rmdir(const char *a) { int r; return STEP(rmdir(a)); }
static FILE *test_fopen(const char *a, const char *how) { FILE *r; if (*how != 'w') return fopen(a, how); return STEP(fopen(a, how)); }
#define rename test_rename
#define mkdir test_mkdir
#define lstat test_lstat
#define unlink test_unlink
#define rmdir test_rmdir
#define fopen test_fopen
#include "ps5/import_save.c"
void hos_ps5_notify(const char *text) { printf("%s\n", text); }
void hos_saves_share(const char *save, const char *work) { printf("share save=%s work=%s\n", save ? save : "-", work); }
int main(void) {
    const char *as = getenv("AS");   /* (the title's user, which is not the one the files were copied by) */
    if (as && (setgid((gid_t)atoi(as)) || setuid((uid_t)atoi(as)))) return 3;
    if (!hos_ps5_shared_saves()) { printf("refused\n"); return 0; }
    hos_ps5_import_save();
    return 0;
}
"""
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print("FAIL:", what)


def caption(when):
    head = bytearray(1392)
    head[:4] = b"\4\3\2\1"
    head[540:544] = struct.pack("<I", 1392)
    for i, (k, v) in enumerate(zip(KEYS, when.timetuple()[:6])):
        head[600 + 8 * i:608 + 8 * i] = struct.pack("<II", k, v)
    pic = b"\xff\xd8picture\n\r\n\xff\xd9"
    return bytes(head) + struct.pack("<I", len(pic)) + pic


def make(folder, tag, slots=(0, 1), loose=("account.sav", "option.sav")):
    for n in slots:
        s = folder / ("slot_%02d" % n)
        s.mkdir(parents=True)
        (s / "progress.sav").write_bytes(b"progress " + tag + b"%d" % n)
        (s / "caption.sav").write_bytes(caption(datetime.datetime(2026, 11, 20 - n, 12, 30, 5)))
    for f in loose:
        (folder / f).write_bytes(f.encode() + tag)


def tree(folder):
    return {str(p.relative_to(folder)): p.read_bytes() for p in folder.rglob("*") if p.is_file()} if folder.exists() else {}


class Console:
    def __init__(self, tmp, exe, own=True):
        self.root = Path(tempfile.mkdtemp(dir=tmp))
        self.exe, self.data, self.app = exe, self.root / "data", self.root / "app0"
        self.drop, self.save = self.data / "import-save", self.app / "user" / "save" / UID
        self.data.mkdir(), self.app.mkdir()
        if own:
            make(self.save, b"OWN", (0, 1, 2))
        self.own = tree(self.save)

    def start(self, **env):
        self.cut = False
        r = subprocess.run([self.exe], cwd=self.root, env=dict(os.environ, **env), capture_output=True, text=True)
        check(r.returncode in (0, 9), "exit %d: %s" % (r.returncode, r.stderr))
        self.cut = r.returncode == 9
        return r.stdout

    def backups(self):
        b = self.app / "user" / "save-backup"
        return [tree(p) for p in sorted(b.iterdir()) if p.is_dir()] if b.exists() else []

    def leftovers(self):
        return [p.name for p in (self.app / "user").glob("save-incoming*")]


GAME = 65534


def owned(path, user, folders=0o755, files=0o644):
    for p in [path] + list(path.rglob("*")):
        os.chown(p, user, user)
        os.chmod(p, folders if p.is_dir() else files)


def by_hand(tmp, exe, new, want):
    """Files of another program's, as the game's own user finds them"""
    at = Path(tmp)
    while at != at.parent:   # (the test's folder, open to that user)
        if at.stat().st_uid == os.geteuid():
            at.chmod(at.stat().st_mode | 0o055)
        at = at.parent

    def console(own=True):
        c = Console(tmp, exe, own)
        for p in (c.root, c.data, c.app):
            p.chmod(0o777)
        if own:
            owned(c.app / "user", GAME)
        return c

    def writable(c, name):
        r = subprocess.run([sys.executable, "-I", "-c", "import os, sys\nos.setgid(%d), os.setuid(%d)\n"
                            "for d, _, fs in os.walk(sys.argv[1]):\n    open(os.path.join(d, 'x'), 'wb').close(), os.unlink(os.path.join(d, 'x'))\n"
                            "    for f in fs: open(os.path.join(d, f), 'rb+').close()" % (GAME, GAME), str(c.app / "user" / "save")], capture_output=True, text=True)
        check(r.returncode == 0, name + ": the game writes it: " + r.stderr[-200:])

    asides = lambda c: [tree(p) for p in sorted(c.app.rglob("*.before-*"))]   # noqa: E731
    hand = {"the save's folder": lambda c: owned(c.save, 0), "user/save": lambda c: owned(c.app / "user" / "save", 0), "the user folder": lambda c: owned(c.app / "user", 0),
            "one file": lambda c: os.chown(c.save / "slot_00" / "progress.sav", 0, 0), "one slot": lambda c: owned(c.save / "slot_01", 0)}
    for name, make_hand in hand.items():
        c = console()
        make_hand(c)
        said = c.start(AS=str(GAME))
        check(tree(c.save) == c.own and "the game's own now" in said, "%s by hand: the save is as it was: %s" % (name, said))
        check(len(asides(c)) == 1 and any(k.endswith("option.sav") for k in asides(c)[0]), "%s by hand: what was copied in is kept" % name)
        writable(c, name + " by hand")
        check(not c.leftovers() and c.start(AS=str(GAME)) == "" and len(asides(c)) == 1, "%s by hand: once" % name)
        # an import over it, at the same start
        c = console()
        make_hand(c)
        shutil.copytree(new, c.drop), owned(c.drop, 0)
        said = c.start(AS=str(GAME))
        check(tree(c.save) == want and "Save imported: 2 slots" in said, "%s by hand, and a save sent: %s" % (name, said))
        writable(c, name + " by hand, and a save sent")
        check("mported" not in c.start(AS=str(GAME)), "%s by hand, and a save sent: once" % name)
    # what was taken before stays known in the new user folder
    c = console()
    shutil.copytree(new, c.drop)
    c.start(STAY="1")
    (c.save / "slot_00" / "progress.sav").write_bytes(b"played on")
    owned(c.app / "user", 0)
    c.start(AS=str(GAME), STAY="1")
    check(c.drop.exists() and (c.save / "slot_00" / "progress.sav").read_bytes() == b"played on", "the user folder by hand: a save taken before is not taken again")
    # one the game may not even read; its own is never touched
    c = console()
    owned(c.save, 0, 0o700, 0o600)
    said = c.start(AS=str(GAME))
    check("can't be read" in said and not c.save.exists() and len(asides(c)) == 1, "a save not to be read: put aside, and said: " + said)
    writable(c, "a save not to be read")
    c = console()
    shutil.copytree(new, c.drop), owned(c.drop, 0, 0o700, 0o600)
    said = c.start(AS=str(GAME))
    check("can't be read" in said and tree(c.save) == c.own and not asides(c), "a sent save not to be read: said: " + said)
    shutil.rmtree(c.drop), shutil.copytree(new, c.drop), owned(c.drop, 0, 0o755, 0o600)
    said = c.start(AS=str(GAME))
    check("another program's" in said and tree(c.save) == c.own, "a sent save's files not to be read: said: " + said)
    # the working copy of another build's; the title folder itself closed
    c = console()
    make(c.app / "user" / "save-work" / UID, b"WORK"), owned(c.app / "user" / "save-work", 0)
    c.start(AS=str(GAME))
    check(tree(c.save) == c.own and not (c.app / "user" / "save-work").exists(), "a working copy by hand: put aside")
    c = console()
    owned(c.app / "user", 0), c.app.chmod(0o755)
    said = c.start(AS=str(GAME))
    check("full rights (777)" in said and tree(c.save) == c.own, "nothing can be moved: said, nothing changed: " + said)
    # a start cut at any step
    cuts = 0
    for name in ("the save's folder", "the user folder"):
        for sign in (1, -1):
            n = 0
            while True:
                n += 1
                c = console()
                hand[name](c)
                c.start(CUT=str(sign * n), AS=str(GAME))
                if not c.cut:
                    break
                cuts += 1
                c.start(AS=str(GAME))
                at = "%s by hand, cut at %d" % (name, sign * n)
                check(tree(c.save) == c.own or c.own in [tree(p) for p in c.app.rglob(UID)], at + ": the save is whole somewhere")
                check(tree(c.save) == c.own, at + ": and in its place")
                writable(c, at)
                shutil.rmtree(c.root)
    check(cuts > 30, "cuts tried by hand: %d" % cuts)


def shared(tmp, exe, new):
    """Another port's saves, played where they are"""
    def console(own=True):
        c = Console(tmp, exe, own)
        c.other = c.root / "data" / "homebrew" / "PPSA93339" / "user"
        make(c.other / "save" / UID, b"OBERON", (0, 3))
        c.its = tree(c.other / "save" / UID)
        return c

    def link(c, name, to):
        at = c.app / name
        at.parent.mkdir(parents=True, exist_ok=True)
        if at.exists():
            at.rename(at.with_name(at.name + "-kept"))
        at.symlink_to(os.path.abspath(to), target_is_directory=True)

    ways = {"user/save": lambda c: link(c, "user/save", c.other / "save"), "user/save/" + UID: lambda c: link(c, "user/save/" + UID, c.other / "save" / UID),
            "user": lambda c: link(c, "user", c.other)}
    for name, make_link in ways.items():
        for env in ({}, {"NOLSTAT": "1"}):
            c = console()
            make_link(c)
            shutil.copytree(new, c.drop)
            said = c.start(**env)
            at = "%s is a link, %s: " % (name, env)
            check("share save=- work=app0/user/shared\n" in said, at + "played there: " + said)
            check("A copy of it as it was is in user/save-backup/" in said and tree(c.other / "save" / UID) == c.its, at + "its files are as they were: " + said)
            check(c.backups() == [c.its], at + "a copy of them is made")
            check("Save not imported" in said and c.drop.exists(), at + "an import over them is refused: " + said)
            check((c.app / name).is_symlink(), at + "the link stays")
            shutil.rmtree(c.drop)
            (c.app / "user" / "shared" / "save-work").mkdir(parents=True)
            said = c.start(**env)
            check((c.app / "user" / "shared" / "save-work").is_dir(), at + "a write to finish stays for the same saves")
            check("Playing" not in said and "share save" in said and len(c.backups()) == 1, at + "said and copied once: " + said)
    # by the setting: a title, its folder, its user folder, that one's save, the save itself
    for say in ("PPSA93339", "data/homebrew/PPSA93339", "data/homebrew/PPSA93339/user/", "data/homebrew/PPSA93339/user/save", "data/homebrew/PPSA93339/user/save/" + UID):
        c = console()
        said = c.start(HOS_PS5_SAVES=say)
        check("share save=data/homebrew/PPSA93339/user work=app0/user/shared\n" in said, "HOS_PS5_SAVES=%s: %s" % (say, said))
        check(tree(c.save) == c.own and c.backups() == [c.its] and tree(c.other / "save" / UID) == c.its, "HOS_PS5_SAVES=%s: this title's own stays" % say)
        check("share" not in c.start() and "share" not in c.start(HOS_PS5_SAVES="0"), "HOS_PS5_SAVES off: its own again")
        check("A copy" in c.start(HOS_PS5_SAVES=say) and len(c.backups()) == 2, "HOS_PS5_SAVES on again: a new copy of them")
    c = console()
    check("share" not in c.start(HOS_PS5_SAVES="app0") and "share" not in c.start(HOS_PS5_SAVES="app0/user"), "this title itself: nothing to share")
    # one that has not been played yet
    c = console()
    shutil.rmtree(c.other / "save" / UID)
    link(c, "user/save", c.other / "save")
    said = c.start()
    check("share save=-" in said and "A copy" not in said and (c.other / "save" / UID).is_dir(), "no save there yet: begun there: " + said)
    # refused, and said, and never this title's own instead
    for why, hurt, env in (("isn't there", lambda c: (link(c, "user/save", c.other / "save"), shutil.rmtree(c.other)), {}),
                           ("isn't there", lambda c: (link(c, "user", c.other), shutil.rmtree(c.other)), {}),
                           ("wrong folder", lambda c: link(c, "user/save", c.other), {}),
                           ("wrong folder", lambda c: link(c, "user/save", c.other / "save" / UID), {}),
                           ("no save folder there", lambda c: None, {"HOS_PS5_SAVES": "PPSA00000"}),
                           ("no save folder there", lambda c: None, {"HOS_PS5_SAVES": "data/homebrew"})):
        c = console()
        hurt(c)
        before = tree(c.root)
        said = c.start(**env)
        check("refused" in said and why in said and "share save" not in said and tree(c.root) == before, "%s: refused, nothing changed: %s" % (why, said))
    if os.geteuid() != 0:
        return
    at = Path(tmp)
    while at != at.parent:   # (the test's folder, open to the game's user)
        if at.stat().st_uid == 0:
            at.chmod(at.stat().st_mode | 0o055)
        at = at.parent
    for rights, ok in (((0o755, 0o644), False), ((0o777, 0o666), True)):
        c = console()
        link(c, "user/save", c.other / "save")
        for p in (c.root, c.data, c.app, c.app / "user"):
            p.chmod(0o777)
        owned(c.other, 0, *rights)
        said = c.start(AS=str(GAME))
        check(("share save=- work=app0/user/shared" in said) if ok else ("full rights (777)" in said and "refused" in said), "another user's, %s: %s" % (ok, said))
        check(tree(c.other / "save" / UID) == c.its, "another user's: as they were")


def main():
    with tempfile.TemporaryDirectory() as tmp:
        src, exe = Path(tmp) / "t.c", str(Path(tmp) / "t")
        src.write_text(MAIN)
        subprocess.run(["cc", "-std=gnu11", "-g", "-fsanitize=address,undefined", "-Wall", "-Werror", "-Wno-format-truncation", "-Wno-unused-result",
                        '-DIMPORT_DATA="data"', '-DIMPORT_APP="app0"', '-DTITLES="data/homebrew"', "-I", str(ROOT / "host"), "-o", exe, str(src)], check=True)
        new = Path(tmp) / "new"
        make(new, b"NEW")
        want = tree(new)
        # every place a player's save comes from
        for where in ("", "slots-of-a-dump", "nand/user/save/0000000000000000/FEDCBA9876543210FEDCBA9876543210/0400486024DEC000",
                      "nand/user/save/account/AB/0400486024DEC000/0", "profile/save/00112233", "user/save/" + UID, "save/" + UID):
            for own in (True, False):
                c = Console(tmp, exe, own)
                shutil.copytree(new, c.drop / where, dirs_exist_ok=True)
                (c.drop / ".DS_Store").write_bytes(b"mac"), (c.drop / where / "._account.sav").write_bytes(b"mac")
                if where.startswith("user"):   # (another Longshot's whole user folder: its working copy and backups are not its save)
                    make(c.drop / "user" / "save-work" / UID, b"WORK"), make(c.drop / "user" / "save-backup" / "x", b"OLD")
                said = c.start()
                check(tree(c.save) == want, "%s: the new save is in place" % where)
                check("Save imported: 2 slots" in said and ("save-backup" in said) == own, "%s: said so: %s" % (where, said))
                check(c.backups() == ([c.own] if own else []), "%s: the old save kept whole" % where)
                check(not c.drop.exists() and len(list((c.data / "imported-saves").iterdir())) == 1, "%s: taken once" % where)
                check(not c.leftovers(), "%s: nothing left behind" % where)
                (c.save / "slot_00" / "progress.sav").write_bytes(b"played on")
                check(c.start() == "" and (c.save / "slot_00" / "progress.sav").read_bytes() == b"played on", "%s: play goes on" % where)
        when = (c.save / "slot_01" / "progress.sav").stat().st_mtime
        check(when == datetime.datetime(2026, 11, 19, 12, 30, 5, tzinfo=datetime.timezone.utc).timestamp(), "a slot has its save's date")
        # nothing there, an empty folder, something else in it, the title folder's import-save
        c = Console(tmp, exe)
        check(c.start() == "" and tree(c.save) == c.own, "no folder: nothing happens")
        c.drop.mkdir(), (c.drop / "readme.txt").write_text("x")
        check(c.start() == "" and tree(c.save) == c.own and c.drop.exists(), "no save in it: nothing happens")
        shutil.copytree(new, c.app / "import-save")
        c.start()
        check(tree(c.save) == want and c.backups() == [c.own], "taken from the title folder too")
        # damaged ones, and two at once
        def cut_caption(d): p = d / "slot_00" / "caption.sav"; p.write_bytes(p.read_bytes()[:-3])
        def text_mode(d): p = d / "slot_01" / "caption.sav"; p.write_bytes(p.read_bytes().replace(b"\r\n", b"\n"))
        def short(d): p = d / "slot_01" / "caption.sav"; p.write_bytes(p.read_bytes()[:500])
        def tiny(d): (d / "slot_01" / "caption.sav").write_bytes(b"\4\3")
        def empty(d): (d / "slot_01" / "progress.sav").write_bytes(b"")
        def huge(d): (d / "slot_01" / "progress.sav").write_bytes(bytes((4 << 20) + 1))
        def missing(d): (d / "slot_01" / "progress.sav").unlink()
        def link(d): p = d / "slot_01" / "progress.sav"; p.unlink(); p.symlink_to("/etc/passwd")
        def two(d): make(d / "other", b"X"), [shutil.move(str(d / n), str(d / "one" / n)) for n in os.listdir(d) if n != "other" and ((d / "one").mkdir(exist_ok=True) or n != "one")]
        for hurt in (cut_caption, text_mode, short, empty, huge, missing, link, two):
            c = Console(tmp, exe)
            shutil.copytree(new, c.drop)
            hurt(c.drop)
            said = c.start()
            check("Save not imported" in said and tree(c.save) == c.own and c.drop.exists() and not c.backups() and not c.leftovers(),
                  "%s: refused, nothing changed: %s" % (hurt.__name__, said))
        c = Console(tmp, exe)
        shutil.copytree(new, c.drop)
        tiny(c.drop)
        c.start()   # (a header too short to judge)
        c = Console(tmp, exe)
        shutil.copytree(new, c.drop / "a"), shutil.copytree(new, c.drop / "b")
        c.start()
        check(tree(c.save) == want, "the same save twice is one")
        # slots alone: the player's settings stay; an unfinished write of the old save goes with it
        c = Console(tmp, exe)
        make(c.drop, b"NEW", loose=())
        (c.app / "user" / "save-work").mkdir()
        journal = c.app / "user" / "save-work" / (UID + ".journal")
        journal.write_text("R option.sav\nE\n")
        c.start()
        check((c.save / "option.sav").read_bytes() == b"option.savOWN" and not (c.save / "slot_02").exists(), "slots alone keep the settings")
        check(not journal.exists() and len(list((c.app / "user" / "save-backup").glob("*.journal"))) == 1, "the old save's unfinished write is not played over it")
        # a disk that renames no folder; a drop folder that can't be moved
        for env in ({"NODIR": "1"}, {"STAY": "1"}, {"NOLSTAT": "1"}):
            c = Console(tmp, exe)
            shutil.copytree(new, c.drop)
            said = c.start(**env)
            check("Save imported" in said and tree(c.save) == want and c.backups() == [c.own] and not c.leftovers(), "%s: imported: %s" % (env, said))
            (c.save / "slot_00" / "progress.sav").write_bytes(b"played on")
            check(c.start(**env) == "" and (c.save / "slot_00" / "progress.sav").read_bytes() == b"played on", "%s: not taken twice" % env)
            shutil.rmtree(c.drop, ignore_errors=True)
            make(c.drop, b"THIRD")
            c.start(**env)
            check((c.save / "slot_00" / "progress.sav").read_bytes() == b"progress THIRD0", "%s: another one is" % env)
        # a start cut at any step: the next one has the new save in place, and the old one is whole somewhere
        cuts = 0
        for own, with_journal, env in [(o, w, e) for o in (True, False) for w in (False, True) for e in ({}, {"NODIR": "1"}, {"STAY": "1"})]:
            for sign in (1, -1):
                n = 0
                while True:
                    n += 1
                    c = Console(tmp, exe, own)
                    shutil.copytree(new, c.drop)
                    journal = c.app / "user" / "save-work" / (UID + ".journal")
                    if with_journal:
                        journal.parent.mkdir(parents=True)
                        journal.write_text("E\n")
                    c.start(CUT=str(sign * n), **env)
                    if not c.cut:
                        break
                    cuts += 1
                    c.start(**env)
                    name = "cut at %d, own save %s, journal %s, %s" % (sign * n, own, with_journal, env)
                    check(tree(c.save) == want, name + ": the new save is in place")
                    check(not own or c.own in c.backups(), name + ": the old one is kept")
                    check(not c.leftovers() and not journal.exists(), name + ": nothing left behind")
                    (c.save / "slot_00" / "progress.sav").write_bytes(b"played on")
                    c.start(**env)
                    check((c.save / "slot_00" / "progress.sav").read_bytes() == b"played on", name + ": play goes on")
                    shutil.rmtree(c.root)
        check(cuts > 200, "cuts tried: %d" % cuts)
        shared(tmp, exe, new)
        if os.name == "posix" and os.geteuid() == 0:
            by_hand(tmp, exe, new, want)
        else:
            print("(not root: saves another program put there are not tried)")
    main_c = (ROOT / "host" / "hos_main.c").read_text(encoding="utf-8")
    order = [main_c.index(s) for s in ("    hos_ps5_migrate_old_id();", "    if (!hos_ps5_shared_saves()) {", "    hos_ps5_import_save();", "before anything writes there, --prepare-shaders too")]
    check(order == sorted(order), "before anything opens the saves, after an old title's are brought over")
    if bad:
        raise SystemExit("FAIL: %d" % len(bad))
    print("PASS: a dropped save is found, checked, put in place of the old one, which is kept, and taken once")


if __name__ == "__main__":
    sys.exit(main())
