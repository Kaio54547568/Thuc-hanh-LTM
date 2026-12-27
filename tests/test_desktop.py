"""
test_desktop.py - Kiểm thử tích hợp giao diện desktop PySide6 + worker C + server C

Mục đích: Xác minh khả năng tương tác thực tế giữa ứng dụng Qt (PySide6), tiến
          trình mạng C (worker) và chess-server trên cơ sở dữ liệu tạm cô lập.
Cách chạy từ thư mục gốc:
  python -m unittest discover -s tests -p test_desktop.py -v
  (Trên Windows sử dụng WSL/Ubuntu2 để chạy binary C, còn Qt render offscreen.)
Luồng xử lý chính:
  - Bước 1: Khởi chạy chess-server tạm ở cổng ngẫu nhiên và mở 3 cửa sổ Qt.
  - Bước 2: Kiểm tra đăng ký, đăng xuất, đăng nhập và tạo phòng qua lời mời.
  - Bước 3: Xác minh hiển thị nút/khung chat theo vai trò (PvP, Spectator, Replay, AI).
  - Bước 4: Đánh nước cờ bằng thao tác chuột, kiểm tra chiếu bí, UDP, PGN, Replay
            (slider + phím mũi tên Trái/Phải), AI, Custom FEN và phong cấp dưới.
  - Bước 5: Kiểm tra phục hồi sau lỗi xác thực và xử lý file cấu hình theme bị lỗi.
Người phụ trách: Nguyễn Sĩ Lộc (Kiểm thử giao diện PySide6 & smoke test GTK 4).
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
    """Bộ kiểm thử end-to-end luồng giao diện Qt kết nối máy chủ C thực tế."""

    @classmethod
    def setUpClass(cls):
        """Khởi tạo QApplication, cấp cổng trống và bật chess-server tạm cho cả lớp test."""
        cls.app = QApplication.instance() or QApplication([])
        cls.temp = tempfile.TemporaryDirectory(prefix="chess-desktop-")
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            cls.port = probe.getsockname()[1]
        # Trên Windows, gọi binary C qua WSL; trên Linux/macOS chạy trực tiếp.
        distro = os.environ.get("CHESS_WSL_DISTRO", "").strip()
        cls.prefix = (["wsl", "-d", distro, "--"] if distro else ["wsl", "--"]) if os.name == "nt" else []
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
        """Dừng tiến trình chess-server tạm và dọn dẹp thư mục/file log kiểm thử."""
        if os.name == "nt":
            subprocess.run(cls.prefix + ["pkill", "-f", f"^./build/chess-server 127.0.0.1 {cls.port} "], check=False)
        else:
            cls.server.terminate()
        cls.server.wait(timeout=10)
        cls.log.close()
        cls.temp.cleanup()

    def wait_for(self, predicate, message="condition", seconds=15):
        """Bơm vòng lặp sự kiện Qt cho tới khi điều kiện predicate trả về True.

        Tham số:
            predicate (Callable): Hàm kiểm tra điều kiện không tham số.
            message (str): Mô tả ngắn hiển thị khi quá thời gian chờ.
            seconds (float): Thời gian chờ tối đa trước khi fail test.
        """
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            self.app.processEvents()
            if predicate():
                return
            QTest.qWait(20)
        self.fail("Timed out: " + message)

    def click_move(self, window, uci):
        """Thực hiện nước đi bằng hai cú click chuột thật lên bàn cờ 2D (có xử lý lật bàn).

        Tham số:
            window (ChessWindow): Cửa sổ Qt đang ở lượt đi.
            uci (str): Chuỗi nước đi UCI (vd 'e2e4', 'a7a8n').
        """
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

    def assert_starting_clocks(self, window, minutes):
        """Kiểm tra đồng hồ khởi điểm của hai bên khớp với time_control yêu cầu.

        Tham số:
            window (ChessWindow): Cửa sổ cần đối chiếu trạng thái đồng hồ.
            minutes (int): Số phút ban đầu mỗi bên.
        """
        self.assertEqual(window.state["time_control"], f"{minutes}+0")
        self.assertEqual(window.state["black_time_ms"], minutes * 60_000)
        self.assertGreater(window.state["white_time_ms"], minutes * 60_000 - 1_000)
        self.assertLessEqual(window.state["white_time_ms"], minutes * 60_000)

    def test_full_flow(self):
        """Kiểm thử toàn trình giao diện PvP, Spectator UDP, Replay, AI, Custom FEN và lỗi xác thực."""
        windows = []
        exceptions = []
        previous_hook = sys.excepthook
        sys.excepthook = lambda *args: exceptions.append(args)
        try:
            # Bước 1: Mở 3 cửa sổ Qt cho người cầm Trắng, Đen và Khán giả.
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
            # Kiểm tra các nút bật/tắt nhạc nền và hiệu ứng âm thanh đồng bộ trên cả 3 màn Auth, Lobby, Match.
            self.assertFalse(a.settings.data["sound"])
            self.assertEqual(a.auth.sound_btn.text(), "Tiếng: Tắt")
            self.assertEqual(a.lobby.sound_btn.text(), "Tiếng: Tắt")
            self.assertEqual(a.match.sound_btn.text(), "Tiếng: Tắt")
            a.auth.sound_btn.click()
            self.assertTrue(a.settings.data["sound"])
            self.assertEqual(a.match.sound_btn.text(), "Tiếng: Bật")
            a.match.sound_btn.click()
            self.assertFalse(a.settings.data["sound"])
            self.assertEqual(a.lobby.sound_btn.text(), "Tiếng: Tắt")
            self.assertTrue(a.settings.data["music"])
            a.auth.music_btn.click()
            self.assertFalse(a.settings.data["music"])
            self.assertEqual(a.auth.music_btn.text(), "Nhạc nền: Tắt")
            self.assertEqual(a.lobby.music_btn.text(), "Nhạc: Tắt")
            self.assertEqual(a.match.music_btn.text(), "Nhạc: Tắt")
            a.lobby.music_btn.click()
            self.assertTrue(a.settings.data["music"])
            self.assertEqual(a.match.music_btn.text(), "Nhạc: Bật")
            # Bước 2: Đăng ký tài khoản, đăng xuất và đăng nhập lại đều đi qua worker C thực tế.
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
            # Bước 3: Thách đấu 20+0 và kiểm tra hiển thị điều khiển khi vào ván PvP.
            a.lobby.target.setText("QtBlack")
            a.lobby.tc.setCurrentIndex(a.lobby.tc.findData("20+0"))
            a.lobby.challenge_button.click()
            self.wait_for(lambda: b.lobby.invites.count() == 1, "invite")
            self.assertIn("20 phút mỗi bên", b.lobby.invites.item(0).text())
            b.lobby.invites.setCurrentRow(0)
            b.lobby.respond_invite("ACCEPT")
            self.wait_for(lambda: a.playing and b.playing, "match")
            self.assertIs(a.stack.currentWidget(), a.match)
            self.assertFalse(a.auth.isVisible())
            self.assertFalse(a.lobby.isVisible())
            self.assert_starting_clocks(a, 20)
            self.assert_starting_clocks(b, 20)
            self.assertEqual(a.match.top_clock.text(), "20:00")
            self.assertEqual(b.match.bottom_clock.text(), "20:00")
            self.assertEqual(a.match.board.width() >= 500, True)
            # Khi đang đấu PvP: hiện xin thua/cầu hòa/tạm dừng/chat; ẩn gợi ý/tái đấu/tiếp tục.
            self.assertTrue(a.match.resign.isVisible())
            self.assertTrue(a.match.draw.isVisible())
            self.assertTrue(a.match.pause_btn.isVisible())
            self.assertTrue(a.match.chat_section.isVisible())
            self.assertTrue(a.match.chat_input_row.isVisible())
            self.assertFalse(a.match.hint_btn.isVisible())
            self.assertFalse(a.match.rematch_btn.isVisible())
            self.assertFalse(a.match.resume_btn.isVisible())
            viewer.send("WATCH_JOIN", room_id=a.room)
            self.wait_for(lambda: viewer.watching, "UDP subscription")
            # Khán giả (Spectator): ẩn toàn bộ nút điều khiển của đấu thủ, giữ nút lật bàn/PGN/chat khán giả.
            self.assertFalse(viewer.match.resign.isVisible())
            self.assertFalse(viewer.match.draw.isVisible())
            self.assertFalse(viewer.match.hint_btn.isVisible())
            self.assertFalse(viewer.match.rematch_btn.isVisible())
            self.assertFalse(viewer.match.pause_btn.isVisible())
            self.assertFalse(viewer.match.resume_btn.isVisible())
            self.assertFalse(viewer.match.primary_actions_row.isVisible())
            self.assertFalse(viewer.match.pause_row.isVisible())
            self.assertTrue(viewer.match.flip_btn.isVisible())
            self.assertTrue(viewer.match.pgn_btn.isVisible())
            self.assertTrue(viewer.match.chat_section.isVisible())
            self.assertTrue(viewer.match.chat_input_row.isVisible())
            # Đổi cài đặt giao diện tuyệt đối không được khởi động lại kết nối hoặc tiến trình worker C.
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
            # Bước 4: Đánh ván chiếu hết nhanh (Fool's mate) qua click chuột và xác nhận khán giả nhận gói UDP_STATE.
            for w, uci, ply in [(a, "f2f3", 1), (b, "e7e5", 2), (a, "g2g4", 3), (b, "d8h4", 4)]:
                self.click_move(w, uci)
                self.wait_for(lambda: a.state.get("ply", 0) >= ply, uci)
            self.wait_for(lambda: not a.playing and not b.playing, "checkmate")
            QTest.qWait(200)
            self.assertEqual(a.match.board.check_square, square("e1"))
            self.assertFalse(a.match.board.interactive)
            # Sau ván PvP: chỉ hiện nút tái đấu, ẩn các hành động trong trận và ô nhập chat.
            self.assertFalse(a.match.resign.isVisible())
            self.assertFalse(a.match.draw.isVisible())
            self.assertFalse(a.match.hint_btn.isVisible())
            self.assertFalse(a.match.pause_btn.isVisible())
            self.assertFalse(a.match.chat_input_row.isVisible())
            self.assertTrue(a.match.rematch_btn.isVisible())
            self.assertTrue(a.match.rematch_btn.isEnabled())
            self.wait_for(lambda: any(e.get("type") == "UDP_STATE" for e in events[2]), "UDP delivery")
            a.grab().save(str(ROOT / "build" / "desktop-checkmate.png"))
            pgns = []
            a.show_pgn = pgns.append
            a.send("EXPORT_PGN", game_id=a.room)
            self.wait_for(lambda: bool(pgns), "PGN export")
            self.assertIn("0-1", pgns[0])
            a.send("REPLAY", game_id=a.room)
            self.wait_for(lambda: a.replaying and len(a.replay) == 5, "replay")
            # Bước 5: Chế độ xem lại (Replay) — chỉ hiện thanh trượt slider, nút điều hướng, lật bàn và PGN.
            self.assertFalse(a.match.resign.isVisible())
            self.assertFalse(a.match.draw.isVisible())
            self.assertFalse(a.match.hint_btn.isVisible())
            self.assertFalse(a.match.rematch_btn.isVisible())
            self.assertFalse(a.match.pause_btn.isVisible())
            self.assertFalse(a.match.chat_section.isVisible())
            self.assertTrue(a.match.replay_slider.isVisible())
            self.assertTrue(a.match.replay_nav_row.isVisible())
            self.assertTrue(a.match.replay_prev_btn.isVisible())
            self.assertTrue(a.match.replay_next_btn.isVisible())
            self.assertTrue(a.match.flip_btn.isVisible())
            self.assertTrue(a.match.pgn_btn.isVisible())
            self.assertFalse(a.match.replay_prev_btn.isEnabled())
            self.assertTrue(a.match.replay_next_btn.isEnabled())
            self.assertEqual(a.match.replay_step_label.text(), "0 / 4")
            a.match.replay_next_btn.click()
            self.assertEqual(a.match.replay_slider.value(), 1)
            self.assertTrue(a.match.replay_prev_btn.isEnabled())
            a.match.replay_prev_btn.click()
            self.assertEqual(a.match.replay_slider.value(), 0)
            # Kiểm tra phím tắt mũi tên Trái/Phải hoạt động đồng nhất bất kể widget nào đang giữ focus.
            a.activateWindow()
            self.app.processEvents()
            QTest.keyClick(a.windowHandle(), Qt.Key_Right)
            self.app.processEvents()
            self.assertEqual(a.match.replay_slider.value(), 1)
            a.match.replay_slider.setFocus()
            QTest.keyClick(a.match.replay_slider, Qt.Key_Right)
            self.app.processEvents()
            self.assertEqual(a.match.replay_slider.value(), 2)
            a.match.replay_next_btn.setFocus()
            QTest.keyClick(a.match.replay_next_btn, Qt.Key_Right)
            self.app.processEvents()
            self.assertEqual(a.match.replay_slider.value(), 3)
            a.match.moves.setFocus()
            QTest.keyClick(a.match.moves, Qt.Key_Right)
            self.app.processEvents()
            self.assertEqual(a.match.replay_slider.value(), 4)
            self.assertFalse(a.match.replay_next_btn.isEnabled())
            self.assertEqual(a.match.board.state["board"][square("h4")], "q")
            QTest.keyClick(a.windowHandle(), Qt.Key_Left)
            self.app.processEvents()
            self.assertEqual(a.match.replay_slider.value(), 3)
            self.assertTrue(a.match.replay_next_btn.isEnabled())
            a.replay_at(4)
            self.assertEqual(a.match.replay_slider.value(), 4)
            self.assertEqual(a.match.board.state["board"][square("h4")], "q")
            a.settings.set(language="en")
            self.assertEqual(a.match.draw.text(), "Draw")
            a.leave_match()
            self.assertFalse(a.match.replay_nav_row.isVisible())
            self.assertFalse(a.match.replay_prev_shortcut.isEnabled())
            self.assertFalse(a.match.replay_next_shortcut.isEnabled())
            # Bước 6: Kiểm thử chế độ đấu với AI (30+0) và Custom FEN có popup phong cấp dưới (underpromotion).
            a.lobby.navigate(1)
            a.lobby.difficulty.setCurrentIndex(a.lobby.difficulty.findData("easy"))
            a.lobby.ai_tc.setCurrentIndex(a.lobby.ai_tc.findData("30+0"))
            self.assertEqual(a.lobby.ai_tc.currentText(), "30 min")
            a.lobby.ai_start_button.click()
            self.wait_for(lambda: a.playing and a.state.get("mode") == "vs_ai", "AI start")
            # Khi đang đấu AI: hiện xin thua/gợi ý/tạm dừng; ẩn cầu hòa/tái đấu/chat.
            self.assertTrue(a.match.resign.isVisible())
            self.assertTrue(a.match.hint_btn.isVisible())
            self.assertTrue(a.match.hint_btn.isEnabled())
            self.assertTrue(a.match.pause_btn.isVisible())
            self.assertFalse(a.match.draw.isVisible())
            self.assertFalse(a.match.rematch_btn.isVisible())
            self.assertFalse(a.match.chat_section.isVisible())
            self.assert_starting_clocks(a, 30)
            self.click_move(a, "e2e4")
            self.wait_for(lambda: a.state.get("ply", 0) >= 2, "AI response")
            a.send("RESIGN", room_id=a.room)
            self.wait_for(lambda: not a.playing, "AI resignation")
            # Sau ván AI: ẩn các nút thao tác, hàng điều khiển và khung chat.
            self.assertFalse(a.match.resign.isVisible())
            self.assertFalse(a.match.hint_btn.isVisible())
            self.assertFalse(a.match.rematch_btn.isVisible())
            self.assertFalse(a.match.primary_actions_row.isVisible())
            self.assertFalse(a.match.pause_row.isVisible())
            self.assertFalse(a.match.chat_section.isVisible())
            a.leave_match()
            a.lobby.fen.setText("7k/P7/8/8/8/8/7p/7K w - - 0 1")
            a.lobby.ai_tc.setCurrentIndex(a.lobby.ai_tc.findData("10+0"))
            a.lobby.ai_start_button.click()
            self.wait_for(lambda: a.playing and a.match.board.state["board"][square("a7")] == "P", "custom FEN")
            self.assert_starting_clocks(a, 10)
            def choose_promotion():
                """Chọn quân Mã (mục thứ 4 trong menu popup phong cấp) khi tốt lên hàng 8."""
                popup = QApplication.activePopupWidget()
                if popup:
                    popup.setActiveAction(popup.actions()[3])
                    QTest.keyClick(popup, Qt.Key_Return)
            QTimer.singleShot(200, choose_promotion)
            self.click_move(a, "a7a8n")
            self.wait_for(lambda: a.state["board"][square("a8")] == "N", "underpromotion popup")
            a.send("RESIGN", room_id=a.room)
            self.wait_for(lambda: not a.playing, "finish promotion game")
            # Bước 7: Lỗi xác thực phải quay về màn hình đăng nhập và cho phép thử lại thay vì treo nút.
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
        """Kiểm tra ThemeManager tự khôi phục giá trị mặc định an toàn khi file JSON sai kiểu dữ liệu."""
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
