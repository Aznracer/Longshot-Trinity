#!/usr/bin/env python3
"""The builder and the console over FTP (Longshot Trinity v0.8.88: ps5/builder/console.py, saves.py), against a small FTP server
in a temp folder: the title folder sent whole, folders and all (up to v0.8.87 "Send to PS5" stopped at the first file in a
folder); a save imported from a folder or a .zip, taken in by the game's own code; the console's saves backed up."""
import importlib.util
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


saves = load("saves", ROOT / "ps5" / "builder" / "saves.py")
game = load("import_test", ROOT / "tests" / "test_ps5_import_save.py")
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print("FAIL:", what)


class Server:
    """as the console's: anonymous, no NLST, no parents made, one connection for each file; hurt: a file it stores short"""
    def __init__(self, root, renames=True):
        self.root, self.renames, self.hurt, self.log = Path(root), renames, None, []
        self.sock = socket.create_server(("127.0.0.1", 0))
        self.port = self.sock.getsockname()[1]
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            c, _ = self.sock.accept()
            threading.Thread(target=self.serve, args=(c,), daemon=True).start()

    def serve(self, c):
        say = lambda t: c.sendall((t + "\r\n").encode())
        cwd, data, old = "/", None, None
        say("220 test")
        for line in c.makefile("r", encoding="utf-8", newline="\r\n"):
            cmd, _, arg = line.strip().partition(" ")
            cmd = cmd.upper()
            self.log.append((cmd, arg))
            at = self.root / os.path.normpath(os.path.join(cwd, arg)).lstrip("/")
            try:
                if cmd in ("USER", "PASS", "TYPE"): say("230 ok" if cmd != "TYPE" else "200 ok")
                elif cmd == "PASV":
                    data = socket.create_server(("127.0.0.1", 0))
                    p = data.getsockname()[1]
                    say("227 Entering Passive Mode (127,0,0,1,%d,%d)" % (p >> 8, p & 255))
                elif cmd == "CWD":
                    if not at.is_dir(): raise OSError
                    cwd = os.path.normpath(os.path.join(cwd, arg))
                    say("250 ok")
                elif cmd == "MKD": at.mkdir(), say('257 "x"')
                elif cmd == "RMD": at.rmdir(), say("250 ok")
                elif cmd == "DELE": at.unlink(), say("250 ok")
                elif cmd == "RNFR" and self.renames: at.stat(), say("350 to?"); old = at
                elif cmd == "RNTO": old.rename(at), say("250 ok")
                elif cmd == "QUIT": say("221 bye"); break
                elif cmd in ("LIST", "RETR", "STOR"):
                    out = b""
                    if cmd == "RETR": out = at.read_bytes()
                    if cmd == "LIST":
                        out = "".join("%s 1 0 0 %d Dec 24 17:25 %s\r\n" % ("drwxrwxrwx" if p.is_dir() else "-rw-rw-rw-", p.stat().st_size, p.name)
                                      for p in [at / ".", *at.iterdir()]).encode()
                    if cmd == "STOR" and not at.parent.is_dir(): raise OSError
                    say("150 go")
                    d, _ = data.accept()
                    if cmd == "STOR":
                        got = b"".join(iter(lambda: d.recv(1 << 16), b""))
                        at.write_bytes(got[:-1] if self.hurt and at.name == self.hurt else got)
                    else: d.sendall(out)
                    d.close(), data.close()
                    say("226 done")
                else: say("502 no")
            except OSError:
                say("550 no")
        c.close()


def fails(f, *words):
    try:
        f()
    except saves.Fail as e:
        check(all(w in str(e) for w in words), "%s in: %s" % (words, e))
        return
    check(False, "refused: %s" % (words,))


def main():
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        # the title folder
        ps5 = tmp / "ps5"
        ps5.mkdir()
        server = Server(ps5)
        built = tmp / "PPSA99198"
        for name in ("eboot.bin", "image.bin", "a/b/c/deep.bin", "sce_sys/param.json", "sce_sys/icon0.png", "zz/empty"):
            (built / name).parent.mkdir(parents=True, exist_ok=True)
            (built / name).write_bytes(b"" if name.endswith("empty") else name.encode() * 5000)
        ftp = saves.console.connect("127.0.0.1", server.port)
        seen = []
        saves.console.send_folder(ftp, str(built), "/data/homebrew/PPSA99198", ("eboot.bin", "sce_sys/param.json"),
                                  progress=lambda a, b: seen.append((a, b)))
        saves.console.close(ftp)
        check(game.tree(ps5 / "data" / "homebrew" / "PPSA99198") == game.tree(built), "the title folder is sent whole")
        check([a for c, a in server.log if c == "STOR"][-2:] == ["/data/homebrew/PPSA99198/eboot.bin", "/data/homebrew/PPSA99198/sce_sys/param.json"], "what starts it goes last")
        check(seen[-1][0] == seen[-1][1] == sum(len(d) for d in game.tree(built).values()), "the progress ends at the whole")
        settings = ps5 / "data" / "homebrew" / "PPSA99198" / "longshot_env.txt"
        for text in (b"the builder's", b"another build's"):   # (a first send, then an update: the player's settings stay)
            (built / "longshot_env.txt").write_bytes(text)
            ftp = saves.console.connect("127.0.0.1", server.port)
            saves.console.send_folder(ftp, str(built), "/data/homebrew/PPSA99198", keep=("longshot_env.txt",))
            saves.console.close(ftp)
            check(settings.read_bytes() == b"the builder's", "the settings are sent once, then kept")
        app = (ROOT / "ps5" / "builder" / "app.py").read_text(encoding="utf-8")
        check("saves.console.send_folder(ftp, self.folder" in app and "STOR" not in app, "the window sends with it")
        # a save, from everything a player has, taken in by the game's own code
        src, exe = tmp / "t.c", str(tmp / "t")
        src.write_text(game.MAIN)
        subprocess.run(["cc", "-std=gnu11", "-w", '-DIMPORT_DATA="data/longshottrinity"', '-DIMPORT_APP="data/homebrew/PPSA99198"', "-I", str(ROOT / "host"), "-o", exe, str(src)], check=True)
        emulator = tmp / "eden"
        save = emulator / "nand/user/save/0000000000000000/FEDCBA9876543210FEDCBA9876543210/0400486024DEC000"
        game.make(save, b"NEW")
        (save / ".DS_Store").write_bytes(b"x"), (save / "slot_00" / "notes.txt").write_bytes(b"x")
        want = {n: d for n, d in game.tree(save).items() if n.endswith(".sav")}
        zipped = tmp / "save.zip"
        with zipfile.ZipFile(zipped, "w", zipfile.ZIP_DEFLATED) as z:
            for n, d in game.tree(save).items():
                z.writestr("My save/" + n, d)
            z.writestr("__MACOSX/My save/._account.sav", b"x")
        for renames in (True, False):
            for source in (save, emulator, zipped):
                root = Path(tempfile.mkdtemp(dir=tmp))
                (root / "data").mkdir()
                own = root / "data/homebrew/PPSA99198/user/save" / game.UID
                game.make(own, b"OWN", (0, 1, 2))
                before = game.tree(own)
                left = root / "data/longshottrinity/import-save/old/slot_00"   # (an import the game never took)
                left.mkdir(parents=True), (left / "progress.sav").write_bytes(b"old")
                s = Server(root, renames)
                n = saves.import_save(str(source), "127.0.0.1", s.port)
                check(n == 2 and game.tree(root / "data/longshottrinity/import-save") == want, "%s: on the console, alone and whole" % source.name)
                said = subprocess.run([exe], cwd=root, capture_output=True, text=True).stdout
                check("Save imported: 2 slots" in said and game.tree(own) == want, "%s: the game takes it in: %s" % (source.name, said))
                check(game.tree(next((root / "data/homebrew/PPSA99198/user/save-backup").iterdir())) == before, "%s: the old one is kept" % source.name)
        folder, n = saves.backup(str(tmp), "127.0.0.1", s.port)
        check(n == 2 and game.tree(Path(folder) / game.UID) == want, "the console's saves are backed up")
        s.hurt = "progress.sav"
        fails(lambda: saves.import_save(str(save), "127.0.0.1", s.port), "did not arrive whole")
        check(not (root / "data/longshottrinity/import-save").exists(), "one that did not arrive whole does not stay")
        # refused before anything is sent
        n = len(s.log)
        nothing = tmp / "nothing"
        nothing.mkdir()
        fails(lambda: saves.import_save(str(nothing), "127.0.0.1", s.port), "no Ocarina of Time save")
        two = tmp / "two"
        shutil.copytree(save, two / "a"), game.make(two / "b", b"X")
        fails(lambda: saves.import_save(str(two), "127.0.0.1", s.port), "more than one", "a", "b")
        broken = tmp / "broken"
        shutil.copytree(save, broken)
        (broken / "slot_01" / "caption.sav").write_bytes((save / "slot_01" / "caption.sav").read_bytes()[:-2])
        fails(lambda: saves.import_save(str(broken), "127.0.0.1", s.port), "slot_01/caption.sav", "cut or damaged")
        (broken / "slot_01" / "progress.sav").unlink()
        fails(lambda: saves.import_save(str(broken), "127.0.0.1", s.port), "slot_01 has no progress.sav")
        for name in ("../../out/slot_00/progress.sav", "C:/slot_00/progress.sav"):
            with zipfile.ZipFile(tmp / "bad.zip", "w") as z:
                z.writestr(name, b"x")
            fails(lambda: saves.import_save(str(tmp / "bad.zip"), "127.0.0.1", s.port), "not a save's file")
        (tmp / "bad.zip").write_bytes(b"not a zip")
        fails(lambda: saves.import_save(str(tmp / "bad.zip"), "127.0.0.1", s.port), "could not be read")
        check(len(s.log) == n, "nothing sent of what is refused")
        empty = Server(nothing)
        fails(lambda: saves.backup(str(tmp), "127.0.0.1", empty.port), "no save on the console")
        # (a Mac that keeps programs off the home network says "no route to host")
        ftp_class, platform = saves.console.ftplib.FTP, sys.platform
        class Blocked(ftp_class):
            def connect(self, *a, **k): raise OSError(saves.console.errno.EHOSTUNREACH, "No route to host")
        try:
            saves.console.ftplib.FTP, sys.platform = Blocked, "darwin"
            saves.console.connect("127.0.0.1", 2121)
            check(False, "a blocked Mac connects")
        except ConnectionError as e:
            check("Local Network" in str(e), "what to turn on is said: %s" % e)
        finally:
            saves.console.ftplib.FTP, sys.platform = ftp_class, platform
        # the package carries what the window loads
        package = (ROOT / "ps5" / "builder" / "package.py").read_text(encoding="utf-8")
        check(all('"%s"' % f in package for f in ("console.py", "saves.py", "longshot_saves.py")), "packaged")
    if bad:
        raise SystemExit("FAIL: %d" % len(bad))
    print("PASS: the title folder and the saves go to the console and back whole")


if __name__ == "__main__":
    sys.exit(main())
