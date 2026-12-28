"""Longshot Trinity Builder, the window."""
import importlib.util
import os
import signal
import subprocess
import sys

from PyQt6.QtCore import QSettings, Qt, QThread, QUrl, pyqtSignal
from PyQt6.QtGui import QDesktopServices, QFont, QIcon, QPixmap, QTextCursor
from PyQt6.QtWidgets import (QApplication, QCheckBox, QComboBox, QFileDialog, QFrame, QGridLayout, QHBoxLayout, QLabel,
                             QLineEdit, QMenu, QMessageBox, QPlainTextEdit, QProgressBar, QPushButton, QSpinBox, QVBoxLayout, QWidget)

HERE = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location("saves", os.path.join(HERE, "saves.py"))   # (by its path: python -I)
saves = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(saves)
PIPELINE = os.environ.get("LONGSHOT_PS5_PIPELINE", os.path.join(HERE, "pipeline.py"))
STEPS = ["Reading the game's program", "Translating the game's code", "Compiling for the console", "Linking", "Making the title folder",
         "Listing the game's shaders"]
PREPARE_STEP = "Preparing the shaders on this computer"   # (shown and run when it is chosen: ps5/prep)
ABOUT = {
    1: "A few seconds.",
    2: "5 to 15 minutes. About 2 GB of memory, more to go faster where it is free.",
    3: "The long step: 30 to 60 minutes on a 6-core PC; 1 to 2 hours with Memory to use at 2 or 3 GB.",
    4: "Under a minute.",
    5: "A few seconds.",
    6: "A minute or two.",
    7: "It uses every core and can take a while.",
}

# (the colours of the title's own picture: near black with red in it, cream for the words, the knot's red for what is lit)
STYLE = """
QWidget { background-color: #100608; color: #F3E9E2; font-size: 13px; }
QFrame#Card { background-color: #1A0A0D; border: 1px solid #421D23; border-radius: 10px; }
QLabel { background: transparent; }
QCheckBox { background: transparent; spacing: 8px; }
QCheckBox::indicator { width: 14px; height: 14px; border: 1px solid #8C706E; border-radius: 4px; background-color: #100608; }
QCheckBox::indicator:checked { background-color: #D81F2C; border-color: #D81F2C; }
QCheckBox::indicator:disabled { border-color: #421D23; }
QCheckBox:disabled { color: #8C706E; }
QLabel#FieldLabel { color: #DCCBC5; font-weight: 600; }
QLabel#SubTitle { color: #AE9491; font-size: 12px; }
QLabel#Badge { background-color: #3A0E14; color: #FF8A84; border: 1px solid #EE3B42; border-radius: 6px; padding: 3px 8px; font-weight: bold; font-size: 11px; }
QLineEdit, QComboBox, QSpinBox { background-color: #100608; color: #FBF3EE; border: 1px solid #421D23; border-radius: 6px; padding: 5px 10px; min-height: 24px; selection-background-color: #C41A26; }
QLineEdit:focus, QComboBox:focus, QSpinBox:focus { border: 1px solid #EE3B42; }
QLineEdit:disabled, QComboBox:disabled, QSpinBox:disabled { background-color: #1A0A0D; color: #8C706E; }
QComboBox::drop-down { border: none; width: 24px; }
QComboBox QAbstractItemView { background-color: #1A0A0D; color: #FBF3EE; border: 1px solid #421D23; selection-background-color: #C41A26; }
QPushButton { background-color: #2A1216; color: #F3E9E2; border: 1px solid #421D23; border-radius: 6px; padding: 6px 14px; min-height: 24px; font-weight: 600; }
QPushButton:hover { background-color: #421D23; border-color: #AE9491; }
QPushButton:disabled { background-color: #1A0A0D; color: #624746; border-color: #2A1216; }
QPushButton#PrimaryBtn { background-color: #C41A26; color: #FFFFFF; border: 1px solid #EE3B42; padding: 7px 22px; }
QPushButton#PrimaryBtn:hover { background-color: #EE3B42; }
QPushButton#StopBtn { background-color: #2A1216; color: #FFB4AE; border: 1px solid #7A2A30; padding: 7px 22px; }
QPushButton#StopBtn:hover { background-color: #4A1A20; }
QPushButton#SendBtn { background-color: #238636; color: #FFFFFF; border: 1px solid #2EA043; }
QPushButton#SendBtn:hover { background-color: #2EA043; }
QPushButton#SendBtn:disabled { background-color: #1A0A0D; color: #624746; border-color: #2A1216; }
QProgressBar { background-color: #100608; border: 1px solid #421D23; border-radius: 6px; height: 12px; text-align: center; color: transparent; }
QProgressBar::chunk { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #8E0F1A, stop:0.75 #E8242F, stop:1 #FF6A62); border-radius: 5px; }
QPlainTextEdit { background-color: #0A0304; color: #DCCBC5; border: 1px solid #421D23; border-radius: 6px; padding: 6px; }
QCheckBox { color: #DCCBC5; spacing: 8px; }
"""


def python_exe():
    exe = sys.executable
    if os.name == "nt" and os.path.basename(exe).lower() == "pythonw.exe":
        console = os.path.join(os.path.dirname(exe), "python.exe")
        if os.path.exists(console):
            return console
    return exe


class Build(QThread):
    line = pyqtSignal(str)
    ended = pyqtSignal(int)

    def __init__(self, args):
        super().__init__()
        self.args = args
        self.proc = None
        self.failed_to_start = ""

    def run(self):
        if os.name == "nt":
            si = subprocess.STARTUPINFO()
            si.dwFlags |= subprocess.STARTF_USESHOWWINDOW
            si.wShowWindow = 0
            kw = {"startupinfo": si, "creationflags": subprocess.CREATE_NEW_CONSOLE}
        else:
            kw = {"start_new_session": True}
        env = dict(os.environ, PYTHONUTF8="1", PYTHONDONTWRITEBYTECODE="1")
        try:
            self.proc = subprocess.Popen([python_exe()] + self.args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                         stdin=subprocess.DEVNULL, env=env, **kw)
        except OSError as e:
            self.failed_to_start = str(e)
            self.ended.emit(-1)
            return
        for raw in self.proc.stdout:
            self.line.emit(raw.decode("utf-8", "replace").rstrip("\r\n"))
        self.ended.emit(self.proc.wait())

    def stop(self):
        p = self.proc
        if not p or p.poll() is not None:
            return
        try:
            if os.name == "nt":
                subprocess.run(["taskkill", "/T", "/F", "/PID", str(p.pid)], capture_output=True, creationflags=subprocess.CREATE_NO_WINDOW)
            else:
                os.killpg(p.pid, signal.SIGKILL)
        except OSError:
            p.kill()


class Sender(QThread):
    progress = pyqtSignal(int, int)
    said = pyqtSignal(str)
    ended = pyqtSignal(str)

    def __init__(self, folder, host, port):
        super().__init__()
        self.folder, self.host, self.port = folder, host, port

    def run(self):
        try:
            title = os.path.basename(self.folder.rstrip("/\\"))
            ftp = saves.console.connect(self.host, self.port, self.said.emit)
            saves.console.send_folder(ftp, self.folder, "/data/homebrew/" + title, ("eboot.bin", "sce_sys/param.json"),
                                      ("longshot_env.txt", "longshot_env_remote.txt"),   # (the player's settings: the builder's are a first start's)
                                      lambda sent, total: self.progress.emit(sent >> 10, max(1, total >> 10)), self.said.emit)
            saves.console.close(ftp)
            self.ended.emit("")
        except Exception as e:
            self.ended.emit("%s: %s" % (type(e).__name__, e))


class SaveJob(QThread):
    """A save sent to the console, or its saves copied here (saves.py)"""
    said = pyqtSignal(str)
    ended = pyqtSignal(bool, str)

    def __init__(self, what, path, host, port):
        super().__init__()
        self.what, self.path, self.host, self.port = what, path, host, port

    def run(self):
        try:
            if self.what == "import":
                n = saves.import_save(self.path, self.host, self.port, self.said.emit)
                self.ended.emit(True, "The save is on the console (%d slot%s).\n\nStart Longshot Trinity to finish: close it first if it is "
                                      "running. It keeps your old save in user/save-backup. This needs Longshot Trinity v0.8.88 or later "
                                      "on the console." % (n, "" if n == 1 else "s"))
            else:
                folder, n = saves.backup(self.path, self.host, self.port, self.said.emit)
                self.ended.emit(True, "Your saves are backed up (%d slot%s) in:\n\n%s" % (n, "" if n == 1 else "s", folder))
        except saves.Fail as e:
            self.ended.emit(False, str(e))
        except Exception as e:
            self.ended.emit(False, "%s: %s\n\nIs the console on, with its FTP server running, at this address and port?" % (type(e).__name__, e))


def _builder_version():
    for rel in ("../VERSION", "VERSION"):
        vp = os.path.join(os.path.dirname(os.path.abspath(__file__)), rel)
        if os.path.isfile(vp):
            v = open(vp).read().strip()
            if v:
                return v if v.startswith("v") else f"v{v}"
    try:
        v = subprocess.check_output(
            ["git", "describe", "--tags", "--abbrev=0"],
            cwd=os.path.dirname(os.path.abspath(__file__)),
            stderr=subprocess.DEVNULL,
        ).decode().strip()
        if v:
            return v if v.startswith("v") else f"v{v}"
    except Exception:
        pass
    return "development"


class Window(QWidget):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("Longshot Trinity Builder")
        icon_path = os.path.join(HERE, "longshot.png")
        if os.path.exists(icon_path):
            self.setWindowIcon(QIcon(icon_path))
        self.settings = QSettings("PS5_Longshot", "Builder")
        self.proc = None
        self.sender = None
        self.save_job = None
        self.built = ""
        self.stopping = False
        self.error = ""
        self.current = 0

        header_row = QHBoxLayout()
        header_row.setSpacing(14)
        if os.path.exists(icon_path):
            logo = QLabel()
            logo.setPixmap(QPixmap(icon_path).scaled(54, 54, Qt.AspectRatioMode.KeepAspectRatio, Qt.TransformationMode.SmoothTransformation))
            header_row.addWidget(logo)

        title_col = QVBoxLayout()
        title_col.setSpacing(3)
        title_line = QHBoxLayout()
        head = QLabel("Longshot Trinity Builder")
        f = QFont(self.font())
        f.setPointSize(f.pointSize() + 6)
        f.setBold(True)
        head.setFont(f)
        badge = QLabel(f"{_builder_version()} • PS5 Fat / Slim & Pro")
        badge.setObjectName("Badge")
        title_line.addWidget(head)
        title_line.addWidget(badge)
        title_line.addStretch(1)
        sub = QLabel("Builds the PlayStation 5 title folder (PPSA99198) locally from your own copy of the game. Never share the output folder.")
        sub.setObjectName("SubTitle")
        sub.setWordWrap(True)
        title_col.addLayout(title_line)
        title_col.addWidget(sub)
        header_row.addLayout(title_col, 1)

        cfg_card = QFrame()
        cfg_card.setObjectName("Card")
        grid = QGridLayout(cfg_card)
        grid.setContentsMargins(16, 14, 16, 14)
        grid.setHorizontalSpacing(12)
        grid.setVerticalSpacing(10)

        def lbl(text):
            l = QLabel(text)
            l.setObjectName("FieldLabel")
            return l

        self.game = QLineEdit(self.settings.value("game", ""))
        self.game.setPlaceholderText("Select your game file (.nup)")
        self.game_pick = QPushButton("Choose…")
        self.game_pick.setFixedWidth(105)
        self.game_pick.clicked.connect(self.pick_game)
        grid.addWidget(lbl("Game file (.nup)"), 0, 0)
        grid.addWidget(self.game, 0, 1, 1, 3)
        grid.addWidget(self.game_pick, 0, 4)

        self.out = QLineEdit(self.settings.value("out", os.path.join(os.path.expanduser("~"), "Longshot-Trinity")))
        self.out.setPlaceholderText("Destination folder on this computer")
        self.out_pick = QPushButton("Choose…")
        self.out_pick.setFixedWidth(105)
        self.out_pick.clicked.connect(self.pick_out)
        grid.addWidget(lbl("Build into"), 1, 0)
        grid.addWidget(self.out, 1, 1, 1, 3)
        grid.addWidget(self.out_pick, 1, 4)

        self.model = QComboBox()
        self.model.addItem("Choose your console…", "")
        self.model.addItem("PS5 / PS5 Slim (Base 12 GB)", "base")
        self.model.addItem("PS5 Pro (Expanded 13.2 GB)", "pro")
        self.model.setCurrentIndex(max(0, self.model.findData(self.settings.value("model", ""))))

        self.memory = QComboBox()
        self.memory.addItem("Automatic (free RAM)", 0)
        for gb in (2, 3, 4, 6, 8, 12, 16):
            self.memory.addItem("%d GB" % gb, gb)
        self.memory.setCurrentIndex(max(0, self.memory.findData(int(self.settings.value("memory", 0)))))
        self.memory.setToolTip("The memory the build may take. Automatic: what is free, read again as it goes. A lower "
                               "figure builds on a computer with little memory, more slowly: 2 GB works, with other "
                               "programs closed. Choose lower if the build is stopped for want of memory.")

        self.jobs = QSpinBox()
        self.jobs.setRange(0, 64)
        self.jobs.setSpecialValueText("Auto cores")
        self.jobs.setValue(int(self.settings.value("jobs", 0)))
        self.jobs.setToolTip("Files compiled at once, at the most. Automatic: one fewer than this computer's cores; how many "
                             "run is decided by the memory (Memory to use).")

        grid.addWidget(lbl("Console model"), 2, 0)
        grid.addWidget(self.model, 2, 1)
        grid.addWidget(lbl("Memory / Cores"), 2, 2)
        mem_cores = QHBoxLayout()
        mem_cores.setSpacing(8)
        mem_cores.addWidget(self.memory, 1)
        mem_cores.addWidget(self.jobs)
        grid.addLayout(mem_cores, 2, 3, 1, 2)
        grid.setColumnStretch(1, 2)
        grid.setColumnStretch(3, 2)

        self.prepare = QCheckBox("Prepare shaders on this computer (PS5 Pro only)")
        self.prepare.setChecked(self.settings.value("prepare", "0") == "1")
        self.prepare.setToolTip("Does here what the console does at its first start, about an hour there. It takes this computer a while "
                                "too, and a few GB of disk. The builder sets up what it needs by itself, before the build starts: nothing on "
                                "Linux; on Windows, WSL2 (Windows asks for permission, and may want a restart); on a Mac, a small "
                                "Linux VM.")
        self.prepare.toggled.connect(self.show_prepare)
        self.model.currentIndexChanged.connect(self.show_prepare)
        grid.addWidget(self.prepare, 3, 1, 1, 4)

        prog_card = QFrame()
        prog_card.setObjectName("Card")
        steps_box = QVBoxLayout(prog_card)
        steps_box.setContentsMargins(16, 14, 16, 14)
        steps_box.setSpacing(6)
        self.steps = []
        for i, name in enumerate(STEPS + [PREPARE_STEP], 1):
            l = QLabel()
            l.setTextFormat(Qt.TextFormat.RichText)
            l.setWordWrap(True)
            self.steps.append(l)
            steps_box.addWidget(l)

        self.bar = QProgressBar()
        self.bar.setRange(0, 1)
        self.bar.setValue(0)
        steps_box.addSpacing(4)
        steps_box.addWidget(self.bar)

        self.status = QLabel("Ready — choose your .nup file and console profile, then press Build Title.")
        self.status.setStyleSheet("color: #F3C6BE; font-weight: 600;")
        self.status.setWordWrap(True)
        steps_box.addWidget(self.status)

        self.go = QPushButton("Build Title")
        self.go.setObjectName("PrimaryBtn")
        self.go.setDefault(True)
        self.go.clicked.connect(self.start_or_stop)
        self.open = QPushButton("Open Output Folder")
        self.open.clicked.connect(lambda: QDesktopServices.openUrl(QUrl.fromLocalFile(self.built)))
        self.open.setEnabled(False)
        self.details = QCheckBox("Show details")
        self.details.toggled.connect(self.show_details)
        buttons = QHBoxLayout()
        buttons.addWidget(self.details)
        buttons.addStretch(1)
        buttons.addWidget(self.open)
        buttons.addWidget(self.go)

        self.log = QPlainTextEdit()
        self.log.setReadOnly(True)
        self.log.setMaximumBlockCount(4000)
        mono = QFont("Menlo" if sys.platform == "darwin" else "monospace")
        mono.setStyleHint(QFont.StyleHint.Monospace)
        self.log.setFont(mono)
        self.log.setVisible(False)
        self.log.setMinimumHeight(120)

        self.ps5 = QLineEdit(self.settings.value("ps5", ""))
        self.ps5.setPlaceholderText("PS5 IP address (e.g. 192.168.1.50)")
        self.port = QSpinBox()
        self.port.setRange(1, 65535)
        self.port.setValue(int(self.settings.value("port", 2121)))
        self.send = QPushButton("Send to PS5")
        self.send.setObjectName("SendBtn")
        self.send.setEnabled(False)
        self.send.clicked.connect(self.start_send)

        send_row = QHBoxLayout()
        send_row.setSpacing(10)
        send_row.addWidget(lbl("PS5 FTP IP"))
        send_row.addWidget(self.ps5, 1)
        send_row.addWidget(lbl("Port"))
        send_row.addWidget(self.port)
        send_row.addWidget(self.send)
        self.send_note = QLabel("When the build is done: copy the title folder to <b>/data/homebrew</b> on the console yourself, "
                                "or send it from here with the console's FTP server running. Your game file goes to the console as "
                                "<b>/data/longshottrinity/oot.nup</b>, or stays on a USB drive (exFAT) that is left plugged in.")
        self.send_note.setWordWrap(True)
        self.send_note.setTextFormat(Qt.TextFormat.RichText)
        ftp_card = QFrame()   # (without it the window did not open: Plus's v0.3.6 source names it and never makes it)
        ftp_card.setObjectName("Card")
        ftp_box = QVBoxLayout(ftp_card)
        ftp_box.setContentsMargins(16, 14, 16, 14)
        ftp_box.setSpacing(8)
        ftp_box.addLayout(send_row)
        ftp_box.addWidget(self.send_note)
        self.save_in = QPushButton("Import a save…")
        self.save_in.setToolTip("A save from an emulator, a PC version, another Longshot or a dump of your own console, sent to the PS5. "
                                "The game takes it in at its next start and keeps the save there was.")
        self.save_in.clicked.connect(self.choose_save)
        self.save_out = QPushButton("Back up my saves…")
        self.save_out.setToolTip("Copies the saves from the PS5 to a folder on this computer.")
        self.save_out.clicked.connect(self.back_up_saves)
        save_row = QHBoxLayout()
        save_row.setSpacing(10)
        save_row.addWidget(lbl("Game saves"))
        save_row.addWidget(self.save_in)
        save_row.addWidget(self.save_out)
        save_row.addStretch(1)
        ftp_box.addLayout(save_row)

        box = QVBoxLayout(self)
        box.setContentsMargins(18, 16, 18, 16)
        box.setSpacing(12)
        box.addLayout(header_row)
        box.addWidget(cfg_card)
        box.addWidget(prog_card)
        box.addLayout(buttons)
        box.addWidget(self.log, 1)
        box.addWidget(ftp_card)
        self.resize(820, 650)
        self.setMinimumWidth(760)
        self.show_prepare()
        self.show_steps(0)

    def show_prepare(self, *_):
        """The choice is there for a PS5 Pro, its step shown while it is chosen"""
        pro = self.model.currentData() == "pro"
        self.prepare.setEnabled(pro)
        self.steps[-1].setVisible(pro and self.prepare.isChecked())

    def show_steps(self, current, failed=False, done=False):
        for i, l in enumerate(self.steps, 1):
            name = (STEPS + [PREPARE_STEP])[i - 1]
            if done or i < current:
                l.setText("<span style='color:#3FB950; font-weight:bold'>✓</span> <span style='color:#F3E9E2'>%s</span>" % name)
            elif i == current:
                mark = "<span style='color:#c0392b'>✗</span>" if failed else "<b>▸</b>"
                l.setText("%s <b>%s</b> <span style='color:gray'>%s</span>" % (mark, name, "" if failed else ABOUT.get(i, "")))
            else:
                l.setText("<span style='color:#624746'>○</span> <span style='color:#AE9491'>%s</span>" % name)
        self.current = current

    def pick_game(self):
        start = os.path.dirname(self.game.text()) or os.path.expanduser("~")
        path, _ = QFileDialog.getOpenFileName(self, "Your game file", start, "Game files (*.nup);;All files (*)")
        if path:
            self.game.setText(path)

    def pick_out(self):
        path = QFileDialog.getExistingDirectory(self, "Build into", self.out.text() or os.path.expanduser("~"))
        if path:
            self.out.setText(path)

    def busy(self, on):
        for w in (self.game, self.out, self.jobs, self.memory, self.model, self.prepare):
            w.setEnabled(not on)
        if not on:
            self.show_prepare()
        self.go.setText("Stop Build" if on else "Build Title")
        self.go.setObjectName("StopBtn" if on else "PrimaryBtn")
        self.go.style().unpolish(self.go)
        self.go.style().polish(self.go)

    def show_details(self, on):
        """The details shown or hidden, and the window's height with them: as tall as its rows ask and no taller than the
        screen, and back to what it was without them. Left alone, a window grown for the details kept that height when they
        were hidden again, and on a small screen (1280x800) its last row, Send to PS5, was under the taskbar."""
        self.log.setVisible(on)
        if self.isMaximized() or self.isFullScreen():
            return
        self.layout().activate()
        screen = self.screen().availableGeometry() if self.screen() else None
        frame = self.frameGeometry().height() - self.height()   # (the title bar and the borders)
        want = self.sizeHint().height() + (160 if on else 0)    # (room to read the details in, where the screen has it)
        if screen:
            want = min(want, screen.height() - frame)
        self.resize(self.width(), max(want, self.minimumSizeHint().height()))
        if screen and self.frameGeometry().bottom() > screen.bottom():
            self.move(self.x(), max(screen.top(), screen.bottom() - self.frameGeometry().height() + 1))

    def start_or_stop(self):
        if self.proc:
            if QMessageBox.question(self, "Stop the build?", "Stop the build? What it has done so far is kept: the next "
                                    "build goes on from there.") == QMessageBox.StandardButton.Yes and self.proc:
                self.stopping = True
                self.proc.stop()
            return
        game, out = self.game.text().strip(), self.out.text().strip()
        if not game or not os.path.exists(game):
            QMessageBox.warning(self, "No game file", "Choose your game file first: the .nup of your own copy of the game.")
            return
        if not out:
            QMessageBox.warning(self, "No folder", "Choose the folder to build into.")
            return
        model = self.model.currentData()
        if not model:
            QMessageBox.warning(self, "No console", "Choose your console: PS5 / PS5 Slim, or PS5 Pro.")
            return
        for k, v in (("game", game), ("out", out), ("jobs", self.jobs.value()), ("memory", self.memory.currentData()),
                     ("model", model), ("prepare", "1" if self.prepare.isChecked() else "0")):
            self.settings.setValue(k, v)
        os.makedirs(out, exist_ok=True)
        self.log.clear()
        self.built = ""
        self.stopping = False
        self.open.setEnabled(False)
        self.send.setEnabled(False)
        self.bar.setRange(0, 0)
        self.status.setStyleSheet("color: #F3C6BE; font-weight: 600;")
        self.status.setText("Building PS5 title folder…")
        self.show_steps(1)
        self.busy(True)
        args = ["-I", "-u", PIPELINE, "--game", game, "--out", out, "--model", model]
        if self.jobs.value():
            args += ["--jobs", str(self.jobs.value())]
        if self.memory.currentData():
            args += ["--memory", str(self.memory.currentData())]
        if model == "pro" and self.prepare.isChecked():
            args.append("--prepare-shaders")
        self.error = ""
        self.note = ""
        self.proc = Build(args)
        self.proc.line.connect(self.line)
        self.proc.ended.connect(self.finished)
        self.proc.start()

    def line(self, line):
        if line.startswith("@@step "):
            parts = line.split(" ", 3)   # (@@step <number> <of> <name>)
            if len(parts) > 1 and parts[1].isdigit():
                self.show_steps(int(parts[1]))
            if len(parts) > 3:
                self.status.setText(parts[3])
        elif line.startswith("@@progress "):
            nums = line.split()[1:3]
            if len(nums) == 2 and all(x.isdigit() for x in nums):
                a, b = int(nums[0]), int(nums[1])
                self.bar.setRange(0, max(1, b))
                self.bar.setValue(a)
        elif line.startswith("@@done "):
            self.built = line.split(" ", 1)[1].strip()
        elif line.startswith("@@note "):
            self.note = line.split(" ", 1)[1].strip()
            self.log.appendPlainText(self.note)
        elif line.startswith("@@error "):
            self.error = line.split(" ", 1)[1].strip()
        else:
            self.log.appendPlainText(line)

    def fail(self, text):
        self.show_steps(max(1, self.current), failed=True)
        self.bar.setRange(0, 1)
        self.bar.setValue(0)
        self.status.setStyleSheet("color: #F85149; font-weight: 600;")
        self.status.setText(text.split("\n")[0])
        self.details.setChecked(True)
        self.log.appendPlainText("\n" + text)
        self.log.moveCursor(QTextCursor.MoveOperation.End)

    def finished(self, code):
        if self.proc and self.proc.failed_to_start:
            self.error = "The builder's own Python did not start (%s): %s" % (python_exe(), self.proc.failed_to_start)
        if self.proc:
            self.proc.wait()
        self.proc = None
        self.busy(False)
        if self.built and code == 0:
            self.show_steps(len(STEPS) + 2, done=True)
            if self.note:   # (chosen, and not done: the console does it)
                self.steps[-1].setText("<span style='color:#D29922'>–</span> <span style='color:#AE9491'>%s</span>" % self.note)
            self.bar.setRange(0, 1)
            self.bar.setValue(1)
            self.status.setStyleSheet("color: #3FB950; font-weight: 600;")
            self.status.setText("Done! Your PS5 title folder is ready: %s" % self.built)
            self.open.setEnabled(True)
            self.send.setEnabled(True)
        elif self.stopping:
            self.show_steps(self.current, failed=True)
            self.bar.setRange(0, 1)
            self.bar.setValue(0)
            self.status.setStyleSheet("color: #D29922; font-weight: 600;")
            self.status.setText("Stopped. Build again to continue from where it stopped.")
        else:
            self.fail(getattr(self, "error", "") or "The build stopped (exit %d). Check the build log for details." % code)
        self.error = ""

    def console_address(self):
        host = self.ps5.text().strip()
        if not host:
            QMessageBox.warning(self, "No address", "Type the console's address: its IP on your network.")
            return None
        self.settings.setValue("ps5", host)
        self.settings.setValue("port", self.port.value())
        return host

    def choose_save(self):
        """What is on this computer first, then a folder or a .zip"""
        menu = QMenu(self)
        for name, path in saves.on_this_computer()[:12]:
            n = len(saves.slots(path))
            action = menu.addAction("%s: %d slot%s" % (name, n, "" if n == 1 else "s"))
            action.setToolTip(path)
            action.triggered.connect(lambda _, p=path: self.start_save("import", p))
        menu.setToolTipsVisible(True)
        if not menu.isEmpty():
            menu.addSeparator()
        menu.addAction("Choose a folder…").triggered.connect(self.pick_save_folder)
        menu.addAction("Choose a .zip…").triggered.connect(self.pick_save_zip)
        menu.exec(self.save_in.mapToGlobal(self.save_in.rect().bottomLeft()))

    def pick_save_folder(self):
        path = QFileDialog.getExistingDirectory(self, "The save's folder, or any folder above it", os.path.expanduser("~"))
        if path:
            self.start_save("import", path)

    def pick_save_zip(self):
        path, _ = QFileDialog.getOpenFileName(self, "A .zip with the save", os.path.expanduser("~"), "Zip files (*.zip)")
        if path:
            self.start_save("import", path)

    def back_up_saves(self):
        path = QFileDialog.getExistingDirectory(self, "Where to keep the copy", os.path.expanduser("~"))
        if path:
            self.start_save("backup", path)

    def start_save(self, what, path):
        host = self.console_address()
        if not host:
            return
        self.save_in.setEnabled(False)
        self.save_out.setEnabled(False)
        self.status.setStyleSheet("color: #F3C6BE; font-weight: 600;")
        self.status.setText("Sending the save to the console…" if what == "import" else "Copying the saves from the console…")
        self.save_job = SaveJob(what, path, host, self.port.value())
        self.save_job.said.connect(self.log.appendPlainText)
        self.save_job.ended.connect(lambda ok, text: self.save_ended(what, ok, text))
        self.save_job.start()

    def save_ended(self, what, ok, text):
        self.save_in.setEnabled(True)
        self.save_out.setEnabled(True)
        done, not_done = ("Save sent", "Save not sent") if what == "import" else ("Saves backed up", "Saves not backed up")
        self.status.setStyleSheet("color: %s; font-weight: 600;" % ("#3FB950" if ok else "#F85149"))
        self.status.setText(done + (": start the game to finish." if what == "import" else ".") if ok else not_done + ".")
        (QMessageBox.information if ok else QMessageBox.warning)(self, done if ok else not_done, text)

    def start_send(self):
        host = self.console_address()
        if not host:
            return
        self.send.setEnabled(False)
        self.go.setEnabled(False)
        self.status.setStyleSheet("color: #F3C6BE; font-weight: 600;")
        self.status.setText("Sending PPSA99198 to the console over FTP…")
        self.sender = Sender(self.built, host, self.port.value())
        self.sender.progress.connect(lambda a, b: (self.bar.setRange(0, b), self.bar.setValue(a)))
        self.sender.said.connect(self.log.appendPlainText)
        self.sender.ended.connect(self.sent)
        self.sender.start()

    def sent(self, error):
        self.send.setEnabled(True)
        self.go.setEnabled(True)
        if error:
            self.status.setStyleSheet("color: #F85149; font-weight: 600;")
            self.status.setText("Not sent: %s" % error)
            QMessageBox.warning(self, "Not sent", "The folder was not sent to the console.\n\n%s\n\nIs the console on, with its "
                                "FTP server running, at this address and port?" % error)
        else:
            self.status.setStyleSheet("color: #3FB950; font-weight: 600;")
            self.status.setText("Sent! %s is now in /data/homebrew on your PS5." % os.path.basename(self.built))

    def closeEvent(self, e):
        if self.proc:
            if QMessageBox.question(self, "Stop the build?", "A build is running. Stop it and close?") != QMessageBox.StandardButton.Yes:
                e.ignore()
                return
            self.proc.stop()
            self.proc.wait(5000)
        if self.save_job and self.save_job.isRunning():   # (a few seconds: let it end)
            self.save_job.wait(90000)
        e.accept()


def main():
    app = QApplication(sys.argv)
    app.setStyle("Fusion")
    app.setStyleSheet(STYLE)
    app.setApplicationName("Longshot Trinity Builder")
    w = Window()
    w.show()
    if "--self-test" in sys.argv:
        from PyQt6.QtCore import QTimer
        result = {"code": 1}
        log = []
        check = Build(["-I", "-u", PIPELINE, "--check"])
        check.line.connect(lambda line: (log.append(line), print(line, flush=True)))
        check.ended.connect(lambda code: (result.update(code=0 if code == 0 and any(l == "@@done check" for l in log) else 1), app.quit()))
        QTimer.singleShot(200, check.start)
        QTimer.singleShot(240000, app.quit)
        app.exec()
        check.wait(5000)
        print("self-test: the window opened (%dx%d), the check %s" % (w.width(), w.height(), "passed" if result["code"] == 0 else "FAILED"), flush=True)
        return result["code"]
    return app.exec()


if __name__ == "__main__":
    sys.exit(main())
