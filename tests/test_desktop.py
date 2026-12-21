"""Real Qt + C-worker + C-server interoperability test; isolated temporary DB.

Run from the repo root: python -m unittest discover -s tests -p test_desktop.py -v
On Windows this uses Ubuntu2 for C binaries, while Qt renders natively/offscreen.
"""
import json
import os
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
import socket
import subprocess
import tempfile
import time
import unittest
import sys
import uuid
from pathlib import Path
from PySide6.QtWidgets import QApplication
from PySide6.QtCore import Qt, QPoint, QTimer
from PySide6.QtTest import QTest
from desktop.main import ChessWindow
from desktop.widgets.board_2d import square
from desktop.widgets.settings_dialog import SettingsDialog
from desktop.core.theme_manager import ThemeManager

ROOT = Path(__file__).resolve().parents[1]


class DesktopFlow(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.temp = tempfile.TemporaryDirectory(prefix="chess-desktop-")
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            cls.port = probe.getsockname()[1]
        cls.prefix = ["wsl", "-d", os.environ.get("CHESS_WSL_DISTRO", "Ubuntu2"), "--"] if os.name == "nt" else []
        cls.db = f"/tmp/chess-desktop-{uuid.uuid4().hex}.db" if os.name == "nt" else str(Path(cls.temp.name) / "test.db")
        cls.log = open(ROOT / "build" / "desktop-test-server.log", "w", encoding="utf-8")
        cls.server = subprocess.Popen(cls.prefix + ["./build/chess-server", "127.0.0.1", str(cls.port), cls.db], cwd=ROOT, stdout=cls.log, stderr=cls.log)
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline:
            try:
                with socket.create_connection(("127.0.0.1", cls.port), .3):
                    break
            except OSError:
                time.sleep(.1)
        else:
            raise RuntimeError("Temporary test server did not start")

    @classmethod
    def tearDownClass(cls):
        if os.name == "nt":
            subprocess.run(cls.prefix + ["pkill", "-f", f"^./build/chess-server 127.0.0.1 {cls.port} "], check=False)
        else:
            cls.server.terminate()
        cls.server.wait(timeout=10)
        cls.log.close()
        cls.temp.cleanup()

    def wait_for(self, predicate, message="condition", seconds=15):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            self.app.processEvents()
            if predicate():
                return
            QTest.qWait(20)
        self.fail("Timed out: " + message)

    def click_move(self, window, uci):
        board = window.match.board
        self.wait_for(lambda: board.interactive and bool(board.legal), "legal moves " + uci)
        rect = board.board_rect()
        size = rect.width() / 8
        for text in (uci[:2], uci[2:4]):
            idx = square(text)
            view = 63 - idx if board.flipped else idx
            pos = QPoint(int(rect.x() + (view % 8 + .5) * size), int(rect.y() + (view // 8 + .5) * size))
            QTest.mouseClick(board, Qt.LeftButton, pos=pos)
            self.app.processEvents()

    def test_full_flow(self):
        windows = []
        exceptions = []
        previous_hook = sys.excepthook
        sys.excepthook = lambda *args: exceptions.append(args)
        try:
            for i, name in enumerate(("QtWhite", "QtBlack", "QtViewer")):
                w = ChessWindow(Path(self.temp.name) / f"config-{i}.json")
                w.settings.set(sound=False)
                w.auth.name.setText(name)
                w.auth.port.setValue(self.port)
                w.resize(1360, 860)
                w.show()
                windows.append(w)
            a, b, viewer = windows
            events = [[], [], []]
            for w, collection in zip(windows, events):
                w.transport.event.connect(collection.append)
            a.grab().save(str(ROOT / "build" / "desktop-auth.png"))
            # Account registration, logout and login all use the same production C worker.
            a.auth.password.setText("test-password-123")
            a.authenticate(2)
            self.wait_for(lambda: a.connected, "registration")
            a.disconnect()
            self.wait_for(lambda: not a.connected, "logout")
            a.auth.password.setText("test-password-123")
            a.authenticate(1)
            b.authenticate(0)
            viewer.authenticate(0)
            self.wait_for(lambda: all(w.connected for w in windows), "login and guest")
            self.assertIs(a.stack.currentWidget(), a.lobby)
            self.wait_for(lambda: a.lobby.players.count() == 3, "lobby population")
            a.grab().save(str(ROOT / "build" / "desktop-lobby.png"))
            a.send("CHALLENGE", target="QtBlack", time_control="3+2", fen="")
            self.wait_for(lambda: b.lobby.invites.count() == 1, "invite")
            b.lobby.invites.setCurrentRow(0)
            b.lobby.respond_invite("ACCEPT")
            self.wait_for(lambda: a.playing and b.playing, "match")
            self.assertIs(a.stack.currentWidget(), a.match)
            self.assertFalse(a.auth.isVisible())
            self.assertFalse(a.lobby.isVisible())
            self.assertNotEqual(a.match.bottom_clock.text(), "∞")
            self.assertEqual(a.match.board.width() >= 500, True)
            viewer.send("WATCH_JOIN", room_id=a.room)
            self.wait_for(lambda: viewer.watching, "UDP subscription")
            # Changing settings must not replace the live connection or C worker.
            pid = a.transport.process.processId()
            settings = SettingsDialog(a.settings, a)
            a.settings.set(theme="wood", pieces="neo", coordinates=False)
            self.app.processEvents()
            self.assertEqual(a.transport.process.processId(), pid)
            self.assertEqual(ThemeManager(a.settings.path).data["theme"], "wood")
            settings.close()
            a.resize(1024, 700)
            self.app.processEvents()
            self.assertEqual(a.match.board.width(), a.match.board.height())
            self.assertEqual(a.match.eval.height(), a.match.board.height())
            a.resize(1360, 860)
            self.app.processEvents()
            a.settings.set(theme="green", pieces="classic", coordinates=True)
            a.send("CHAT", room_id=a.room, channel="match", text="Good luck <script>")
            self.wait_for(lambda: "Good luck <script>" in b.match.chat.toPlainText(), "match chat")
            for w, uci, ply in [(a, "f2f3", 1), (b, "e7e5", 2), (a, "g2g4", 3), (b, "d8h4", 4)]:
                self.click_move(w, uci)
                self.wait_for(lambda: a.state.get("ply", 0) >= ply, uci)
            self.wait_for(lambda: not a.playing and not b.playing, "checkmate")
            QTest.qWait(200)
            self.assertEqual(a.match.board.check_square, square("e1"))
            self.assertFalse(a.match.board.interactive)
            self.wait_for(lambda: any(e.get("type") == "UDP_STATE" for e in events[2]), "UDP delivery")
            a.grab().save(str(ROOT / "build" / "desktop-checkmate.png"))
            pgns = []
            a.show_pgn = pgns.append
            a.send("EXPORT_PGN", game_id=a.room)
            self.wait_for(lambda: bool(pgns), "PGN export")
            self.assertIn("0-1", pgns[0])
            a.send("REPLAY", game_id=a.room)
            self.wait_for(lambda: a.replaying and len(a.replay) == 5, "replay")
            a.replay_at(4)
            self.assertEqual(a.match.board.state["board"][square("h4")], "q")
            a.settings.set(language="en")
            self.assertEqual(a.match.draw.text(), "Draw")
            a.leave_match()
            a.send("AI_START", difficulty="easy", color="white", time_control="untimed", fen="")
            self.wait_for(lambda: a.playing and a.state.get("mode") == "vs_ai", "AI start")
            self.click_move(a, "e2e4")
            self.wait_for(lambda: a.state.get("ply", 0) >= 2, "AI response")
            a.send("RESIGN", room_id=a.room)
            self.wait_for(lambda: not a.playing, "AI resignation")
            a.leave_match()
            a.send("AI_START", difficulty="easy", color="white", time_control="untimed",
                   fen="7k/P7/8/8/8/8/7p/7K w - - 0 1")
            self.wait_for(lambda: a.playing and a.match.board.state["board"][square("a7")] == "P", "custom FEN")
            def choose_promotion():
                popup = QApplication.activePopupWidget()
                if popup:
                    popup.setActiveAction(popup.actions()[3])
                    QTest.keyClick(popup, Qt.Key_Return)
            QTimer.singleShot(200, choose_promotion)
            self.click_move(a, "a7a8n")
            self.wait_for(lambda: a.state["board"][square("a8")] == "N", "underpromotion popup")
            a.send("RESIGN", room_id=a.room)
            self.wait_for(lambda: not a.playing, "finish promotion game")
            # Endpoint errors return to auth and permit retry, rather than freezing buttons.
            viewer.leave_match()
            viewer.disconnect()
            self.wait_for(lambda: not viewer.connected, "viewer logout")
            viewer.auth.password.setText("wrong-password")
            viewer.auth.name.setText("QtWhite")
            viewer.authenticate(1)
            self.wait_for(lambda: "AUTH_FAILED" in viewer.auth.error.text(), "authentication error")
            self.wait_for(lambda: viewer.auth.login.isEnabled(), "retry after error")
            viewer.auth.name.setText("QtViewerAgain")
            viewer.authenticate(0)
            self.wait_for(lambda: viewer.connected, "guest retry")
            self.assertFalse(exceptions, repr(exceptions))
        finally:
            sys.excepthook = previous_hook
            for w in windows:
                w.playing = False
                w.transport.disconnect()
            self.wait_for(lambda: all(w.transport.process.state() == QProcess.NotRunning for w in windows), "worker shutdown")
            for w in windows:
                w.close()

    def test_invalid_config(self):
        path = Path(self.temp.name) / "invalid.json"
        path.write_text(json.dumps(dict(theme=[], pieces=23, coordinates="yes", port=-1)), encoding="utf-8")
        settings = ThemeManager(path)
        self.assertEqual(settings.data["theme"], "green")
        self.assertIs(settings.data["coordinates"], True)
        self.assertEqual(settings.data["port"], 5555)
        self.assertTrue(settings.set(theme="slate", sound=False))
        self.assertEqual(ThemeManager(path).data["theme"], "slate")


from PySide6.QtCore import QProcess
if __name__ == "__main__":
    unittest.main()
