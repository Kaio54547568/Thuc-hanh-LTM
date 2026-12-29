"""main.py - Điểm khởi chạy ứng dụng desktop CheckNet PySide6 (`python -m desktop.main`).

Mục đích module:
    Sở hữu cửa sổ chính `ChessWindow`, điều phối 3 màn hình (Đăng nhập, Sảnh chờ,
    Ván đấu/Xem lại/Xem trực tiếp) và đồng bộ trạng thái UI theo các sự kiện
    từ tiến trình worker C `chess-bridge`.

Luồng xử lý chính:
    1. Chỉ chứa widget và trạng thái trình diễn phía client; server vẫn giữ quyền
       phán quyết nước đi hợp lệ, đồng hồ và Elo.
    2. Nhận sự kiện bất đồng bộ từ `Transport` (`QProcess` JSON line) qua `on_event()`.
    3. Điều phối xem trực tiếp UDP (`WATCH_OK`/`UDP_STATE`), xem lại (`REPLAY_DATA`)
       và dọn dẹp tài nguyên âm thanh + tiến trình con khi đóng cửa sổ (`closeEvent`).

Người phụ trách: Nguyễn Sĩ Lộc (STT 18 Giao diện CheckNet PySide6 & chess-bridge).
"""
import json
import re
import sys
import time
import os
from pathlib import Path
from PySide6.QtGui import QFontDatabase, QFont, QColor, QIcon
from shiboken6 import isValid
from PySide6.QtCore import Qt, QTimer, QProcess, QPropertyAnimation, QEasingCurve
from PySide6.QtWidgets import (QApplication, QMainWindow, QStackedWidget, QMessageBox,
    QListWidgetItem, QTableWidgetItem, QDialog, QVBoxLayout, QHBoxLayout, QGridLayout,
    QFrame, QPlainTextEdit, QFileDialog, QGraphicsOpacityEffect)
from desktop.core.theme_manager import ThemeManager, load_kaio_fonts, build_stylesheet
from desktop.core.audio_manager import AudioManager
from desktop.core.transport import Transport
from desktop.widgets.common import label, button, divider
from desktop.widgets.icons import logo_pixmap, apply_icon
from desktop.widgets.board_2d import INITIAL, square
from desktop.widgets.elo_chart import elo_tier_label, elo_tier_color
from desktop.widgets.settings_dialog import SettingsDialog
from desktop.views.auth_view import AuthView
from desktop.views.lobby_view import LobbyView, ITEM_META_ROLE
from desktop.views.match_view import MatchView


def fen_board(fen):
    """Giải mã phần vị trí quân cờ trong chuỗi FEN thành chuỗi bàn cờ 64 ký tự.

    Tham số:
        fen (str): Chuỗi FEN đầy đủ hoặc chỉ gồm phần đặt quân.

    Trả về:
        str: Chuỗi 64 ký tự (`.` là ô trống) nếu hợp lệ; ngược lại trả về `INITIAL`.
    """
    # Bước 1: Chỉ duyệt trường đầu tiên của chuỗi FEN (mô tả 8 hàng quân từ rank 8 xuống rank 1).
    board = ""
    for char in fen.split(" ")[0]:
        if char.isdigit():
            # Chữ số n biểu diễn n ô trống liên tiếp trên cùng một hàng.
            board += "." * int(char)
        elif char != "/":
            # Ký tự quân cờ (chữ hoa là Trắng, chữ thường là Đen); bỏ qua dấu '/' ngăn cách hàng.
            board += char
    # Bước 2: Chỉ chấp nhận khi giải mã đủ 64 ô; nếu FEN không hợp lệ thì dùng bàn cờ mặc định.
    return board if len(board) == 64 else INITIAL


class ChessWindow(QMainWindow):
    """Cửa sổ chính điều phối toàn bộ giao diện, trạng thái phiên và sự kiện mạng.

    Quản lý vòng đời kết nối qua `Transport`, phát âm thanh qua `AudioManager`,
    chuyển đổi giữa các màn hình `AuthView`, `LobbyView`, `MatchView` và hỗ trợ
    chơi trực tuyến TCP, xem trực tiếp UDP lẫn xem lại ván đấu (replay).
    """

    def __init__(self, config_path=None):
        """Khởi tạo cửa sổ chính, nạp font, thiết lập transport, audio và timer nền.

        Tham số:
            config_path: Đường dẫn tệp cấu hình JSON tùy chỉnh (chủ yếu dùng khi test).
        """
        super().__init__()
        # Bước 1: Nạp font đi kèm, đặt tiêu đề/kích thước cửa sổ và khởi tạo cài đặt, âm thanh.
        load_kaio_fonts()
        self.setWindowTitle("CheckNet")
        self.resize(1280, 820)
        self.setMinimumSize(640, 560)
        # Quản lý cấu hình giao diện/ngôn ngữ/âm thanh và bộ phát nhạc nền + SFX.
        self.settings = ThemeManager(config_path)
        self.audio = AudioManager(self.settings, self)
        # Ghi nhớ chế độ sáng/tối lần cuối để tránh nạp lại QSS không cần thiết.
        self._last_appearance = ""
        # Giữ tham chiếu tới animation chuyển màn hình hiện tại để không bị GC thu hồi giữa chừng.
        self._fade_anim = None
        # Danh sách bộ (widget, văn bản_vi, văn bản_en) dùng cho dịch nóng khi đổi ngôn ngữ.
        self.translations = []
        # Thông tin danh tính người dùng hiện tại sau khi đăng nhập thành công.
        self.username = ""
        self.elo = 1200
        # Session token chỉ giữ trong RAM, không ghi xuống ổ đĩa.
        self.token = ""
        # Các cờ trạng thái phiên: đã kết nối, đang đấu, đang xem trực tiếp UDP, đang xem lại replay.
        self.connected = self.playing = self.watching = self.replaying = False
        # Mã phòng hiện tại (-1 nếu đang ở sảnh) và ảnh chụp trạng thái ván đấu gần nhất.
        self.room = -1
        self.state = {}
        self.initial_board = INITIAL
        # Danh sách quân bị ăn theo từng phe và bảng lưu ký hiệu nước đi theo chỉ số nửa nước (ply).
        self.captured = {"white": [], "black": []}
        self.move_pairs = {}
        # Danh sách các snapshot bàn cờ phục vụ chế độ tua xem lại (replay).
        self.replay = []
        # Chỉ số độ trễ TCP RTT (ms), mốc thời gian gửi PING, số thứ tự gói UDP và số khán giả.
        self.rtt = 0
        self.ping_sent = 0
        self.udp_seq = 0
        self.udp_viewers = 0
        # Lưu request_id của bản tin LEGAL_MOVES gần nhất để bỏ qua lỗi muộn khi ván vừa kết thúc.
        self.legal_request = ""
        # Ghi nhớ phòng/phe khi người chơi chủ động thoát trận để vẫn cập nhật Elo từ GAME_OVER gửi về sau.
        self.pending_exit_room = -1
        self.pending_exit_side = ""
        # Mã phòng đang chờ đồng bộ ngầm danh sách nước đi (khi vào giữa ván đấu).
        self.pending_sync_moves_room = -1
        # Cờ đánh dấu xác thực thất bại hoặc đang chờ tiến trình bridge đóng hẳn trước khi tắt cửa sổ.
        self.auth_failed = False
        self.pending_close = False
        # Bước 2: Khởi tạo kênh IPC bất đồng bộ tới binary C chess-bridge.
        self.transport = Transport(self)
        self.transport.event.connect(self.on_event)
        self.transport.failed.connect(self.notice)
        self.transport.closed.connect(self.disconnected)
        # Bước 3: Dựng ngăn xếp 3 màn hình chính (đăng nhập, sảnh, ván đấu).
        self.stack = QStackedWidget()
        self.setCentralWidget(self.stack)
        self.auth = AuthView(self)
        self.lobby = LobbyView(self)
        self.match = MatchView(self)
        for view in (self.auth, self.lobby, self.match):
            self.stack.addWidget(view)
        # Kết nối tín hiệu đổi cấu hình để tự động dịch lại toàn bộ giao diện.
        self.settings.changed.connect(self.retranslate)
        # Bước 4: Thiết lập timer đo độ trễ RTT (5s) và làm mới danh sách phòng/giải (10s).
        self.ping_timer = QTimer(self)
        self.ping_timer.timeout.connect(self.ping)
        self.ping_timer.start(5000)
        self.apply_appearance()
        self.update_audio_labels()
        self.statusBar().showMessage(self.settings.tr("Sẵn sàng", "Ready"))
        self.lobby_timer = QTimer(self)
        self.lobby_timer.timeout.connect(self.refresh_live)
        self.lobby_timer.start(10000)

    def apply_appearance(self):
        """Áp dụng lại stylesheet sáng/tối khi chế độ hiển thị thực sự thay đổi."""
        mode = self.settings.data.get("appearance", "dark")
        # Chỉ biên dịch lại QSS và icon cửa sổ khi mode thực sự khác lần áp dụng trước.
        if mode != self._last_appearance:
            self._last_appearance = mode
            self.setStyleSheet(build_stylesheet(mode))
            pal = self.settings.palette()
            self.setWindowIcon(QIcon(logo_pixmap(32, pal["primary"], pal["on_primary"], pal["primary_pressed"])))

    def toggle_appearance(self):
        """Đảo qua lại giữa chế độ giao diện sáng (light) và tối (dark)."""
        cur = self.settings.data.get("appearance", "dark")
        # Lưu cài đặt mới; tín hiệu ThemeManager.changed sẽ tự kích hoạt cập nhật UI.
        self.settings.set(appearance="dark" if cur == "light" else "light")

    def toggle_music(self):
        """Bật hoặc tắt nhạc nền và lưu ngay vào cài đặt."""
        cur = bool(self.settings.data.get("music", True))
        self.settings.set(music=not cur)

    def toggle_sound(self):
        """Đảo trạng thái bật/tắt hiệu ứng âm thanh (SFX) trong cấu hình."""
        cur = bool(self.settings.data.get("sound", True))
        self.settings.set(sound=not cur)

    def update_audio_labels(self):
        """Cập nhật đồng bộ nhãn và tooltip các nút Nhạc nền/SFX trên cả 3 màn hình."""
        # Bước 1: Đọc trạng thái bật/tắt hiện tại và dựng nhãn song ngữ + tooltip tương ứng.
        music_on = bool(self.settings.data.get("music", True))
        sound_on = bool(self.settings.data.get("sound", True))
        auth_music = self.settings.tr(
            "Nhạc nền: Bật" if music_on else "Nhạc nền: Tắt",
            "BGM: On" if music_on else "BGM: Off",
        )
        short_music = self.settings.tr(
            "Nhạc: Bật" if music_on else "Nhạc: Tắt",
            "BGM: On" if music_on else "BGM: Off",
        )
        sound_text = self.settings.tr(
            "Tiếng: Bật" if sound_on else "Tiếng: Tắt",
            "SFX: On" if sound_on else "SFX: Off",
        )
        music_tip = self.settings.tr("Bật / tắt nhạc nền", "Toggle background music")
        sound_tip = self.settings.tr("Bật / tắt hiệu ứng âm thanh (SFX)", "Toggle sound effects (SFX)")

        # Bước 2: Chọn tên icon và màu nhấn (primary khi bật, text_muted khi tắt) theo bảng màu.
        pal = self.settings.palette()
        m_icon = "music_on" if music_on else "music_off"
        s_icon = "sound_on" if sound_on else "sound_off"
        m_col = pal["primary"] if music_on else pal["text_muted"]
        s_col = pal["primary"] if sound_on else pal["text_muted"]

        # Bước 3: Áp dụng chữ, tooltip và icon đồng bộ lên các nút ở AuthView, LobbyView và MatchView.
        self.auth.music_btn.setText(auth_music)
        self.lobby.music_btn.setText(short_music)
        self.match.music_btn.setText(short_music)
        for btn in (self.auth.music_btn, self.lobby.music_btn, self.match.music_btn):
            btn.setToolTip(music_tip)
            apply_icon(btn, m_icon, m_col, 14)

        for btn in (self.auth.sound_btn, self.lobby.sound_btn, self.match.sound_btn):
            btn.setText(sound_text)
            btn.setToolTip(sound_tip)
            apply_icon(btn, s_icon, s_col, 14)

    # Giữ bí danh tên cũ để tương thích với các vị trí gọi update_music_labels trước đây.
    update_music_labels = update_audio_labels

    def switch_view(self, widget):
        """Chuyển sang màn hình con khác trong `QStackedWidget` kèm hiệu ứng mờ dần.

        Bỏ qua hiệu ứng opacity khi chạy dưới `QT_QPA_PLATFORM=offscreen` để tránh
        tốn thời gian hoặc lỗi render trong kiểm thử tự động.

        Tham số:
            widget (QWidget): Màn hình đích (`self.auth`, `self.lobby` hoặc `self.match`).
        """
        # Bước 1: Bỏ qua nếu màn hình đích đang hiển thị sẵn; chuyển stack ngay lập tức.
        if self.stack.currentWidget() is widget:
            return
        self.stack.setCurrentWidget(widget)
        # Không chạy hiệu ứng mờ dần trên môi trường kiểm thử offscreen để tránh trễ render.
        if os.environ.get("QT_QPA_PLATFORM") == "offscreen":
            return
        # Bước 2: Gắn tạm hiệu ứng opacity fade-in 170ms rồi gỡ bỏ khi hoàn tất.
        effect = QGraphicsOpacityEffect(widget)
        widget.setGraphicsEffect(effect)
        anim = QPropertyAnimation(effect, b"opacity", self)
        anim.setDuration(170)
        anim.setStartValue(0.35)
        anim.setEndValue(1.0)
        anim.setEasingCurve(QEasingCurve.OutCubic)
        # Gỡ graphicsEffect sau khi xong animation để không làm chậm việc vẽ bàn cờ về sau.
        anim.finished.connect(lambda: widget.setGraphicsEffect(None) if isValid(widget) else None)
        self._fade_anim = anim
        anim.start()

    def lab(self, vi, en, role=None):
        """Tạo `QLabel` song ngữ và đăng ký vào danh sách tự động dịch lại khi đổi ngôn ngữ.

        Tham số:
            vi (str): Văn bản tiếng Việt.
            en (str): Văn bản tiếng Anh.
            role (str | None): Tên `objectName` QSS tùy chọn.

        Trả về:
            QLabel: Widget nhãn vừa tạo.
        """
        w = label(self.settings.tr(vi, en), role)
        # Chỉ đăng ký dịch tự động khi nhãn có nội dung chữ cố định (bỏ qua nhãn rỗng động).
        if vi:
            self.translations.append((w, vi, en))
        return w

    def btn(self, vi, en, callback=None, primary=False, role=None):
        """Tạo `QPushButton` song ngữ và đăng ký tự động cập nhật khi đổi ngôn ngữ.

        Tham số:
            vi (str): Nhãn nút tiếng Việt.
            en (str): Nhãn nút tiếng Anh.
            callback: Hàm xử lý sự kiện clicked (mặc định None).
            primary (bool): Đánh dấu nút chính nổi bật (mặc định False).
            role (str | None): Tên `objectName` QSS tùy chọn.

        Trả về:
            QPushButton: Widget nút vừa tạo.
        """
        w = button(self.settings.tr(vi, en), callback, primary, role)
        # Lưu cặp chuỗi song ngữ để retranslate() cập nhật ngay khi người dùng chuyển ngôn ngữ.
        self.translations.append((w, vi, en))
        return w

    def retranslate(self):
        """Đồng bộ lại toàn bộ giao diện (màu sắc, nhãn song ngữ, RTT, tên người chơi)."""
        # Bước 1: Áp dụng lại giao diện sáng/tối nếu người dùng vừa đổi theme.
        self.apply_appearance()
        # Bước 2: Lọc bỏ các widget đã bị Qt hủy trước khi gọi setText để tránh lỗi đối tượng C++ hết hiệu lực.
        self.translations = [(w, vi, en) for w, vi, en in self.translations if isValid(w)]
        for widget, vi, en in self.translations:
            widget.setText(self.settings.tr(vi, en))
        # Bước 3: Làm mới nhãn âm thanh, thẻ định danh/RTT và tên hai kỳ thủ nếu đang trong ván.
        self.update_music_labels()
        self.update_identity()
        self.match.update_controls()
        if self.state:
            self.match.update_names()

    def toggle_language(self):
        """Chuyển đổi ngôn ngữ hiển thị giữa tiếng Việt (`vi`) và tiếng Anh (`en`)."""
        self.settings.set(language="en" if self.settings.data["language"] == "vi" else "vi")

    def open_settings(self):
        """Mở hộp thoại cấu hình giao diện, bàn cờ và âm thanh ở chế độ modal."""
        dialog = SettingsDialog(self.settings, self)
        dialog.exec()

    def authenticate(self, mode):
        """Kiểm tra dữ liệu nhập và khởi chạy kết nối xác thực tới server qua `Transport`.

        Tham số:
            mode (int): Chế độ xác thực (1: đăng nhập, 2: đăng ký, 3: khôi phục phiên/guest).
        """
        # Bước 1: Kiểm tra tính hợp lệ của tên đăng nhập và mật khẩu phía client trước khi gọi bridge.
        name = self.auth.name.text().strip()
        if mode != 3 and not re.fullmatch(r"[A-Za-z0-9_]{1,24}", name):
            self.notice(self.settings.tr("Tên cần 1–24 chữ ASCII, số hoặc dấu _.", "Use 1–24 ASCII letters, digits or underscores."))
            return
        if mode in (1, 2) and not self.auth.password.text():
            self.notice(self.settings.tr("Vui lòng nhập mật khẩu.", "Enter your password."))
            return
        # Bước 2: Lưu địa chỉ server và khởi chạy worker C chess-bridge kèm thông tin đăng nhập.
        self.username = name
        self.auth_failed = False
        host, port = self.auth.host.text().strip(), self.auth.port.value()
        self.settings.set(host=host, port=port)
        self.auth.error.setText(self.settings.tr("Đang kết nối…", "Connecting…"))
        self.auth.busy(True)
        # Nếu khởi chạy tiến trình bridge thất bại (vd sai đường dẫn binary), mở khóa lại form.
        if not self.transport.connect_to(dict(host=host, port=port, name=name,
                password=self.auth.password.text(), auth_mode=mode, session_token=self.token)):
            self.auth.busy(False)
        # Bước 3: Xóa mật khẩu khỏi ô nhập ngay sau khi chuyển sang bridge để giảm thời gian tồn tại trong UI.
        self.auth.password.clear()

    def send(self, kind, **fields):
        """Gửi bản tin giao thức tới server nếu đang kết nối.

        Tham số:
            kind (str): Loại bản tin giao thức (vd "MOVE", "LIST", "LEGAL_MOVES").
            **fields: Các trường JSON kèm theo bản tin.

        Trả về:
            str | None: Mã `request_id` do `Transport.send()` sinh ra, hoặc None nếu chưa kết nối.
        """
        if self.connected:
            request = self.transport.send(kind, **fields)
            if kind == "LEGAL_MOVES":
                # Lưu lại request_id để bỏ qua lỗi NOT_IN_GAME muộn khi ván vừa kết thúc.
                self.legal_request = request
            return request
        else:
            # Báo nhắc người dùng khi thao tác gửi lệnh lúc chưa thiết lập xong kết nối TCP.
            self.notice(self.settings.tr("Chưa kết nối server.", "Connect to the server first."))

    def notice(self, text):
        """Hiển thị thông báo trạng thái ngắn trên thanh trạng thái và (khi chưa đăng nhập) trên form đăng nhập.

        Tham số:
            text (str): Nội dung thông báo cần hiển thị cho người dùng.
        """
        self.statusBar().showMessage(text)
        # Khi còn ở màn hình đăng nhập, hiển thị thêm lỗi ngay dưới form để người dùng dễ thấy.
        if not self.connected:
            self.auth.error.setText(text)
            self.auth.error.setVisible(bool(text))

    def _rtt_role(self):
        """Chọn tên QSS (`rttGood`/`rttMid`/`rttBad`) phản ánh chất lượng độ trễ TCP.

        Trả về:
            str: Tên `objectName` QSS ứng với ngưỡng RTT hiện tại.
        """
        if not self.connected:
            return "rttBad"
        # Dưới 60ms: mạng tốt (xanh); 61-180ms: trung bình (vàng); trên 180ms: trễ cao (đỏ).
        if self.rtt <= 60:
            return "rttGood"
        if self.rtt <= 180:
            return "rttMid"
        return "rttBad"

    def update_identity(self):
        """Cập nhật avatar, hạng Elo, nhãn RTT TCP và huy hiệu UDP Live trên các màn hình."""
        # Bước 1: Cập nhật chữ cái đại diện, thông tin Elo/hạng và trạng thái nút âm thanh ở sảnh.
        self.lobby.avatar.setText(self.username[:1].upper() if self.username else "?")
        tier = elo_tier_label(self.elo, self.settings.data.get("language", "vi"))
        self.lobby.identity.setText(f"{self.username} · {self.elo} · {tier}")
        self.update_music_labels()
        # Bước 2: Cập nhật nhãn độ trễ TCP ở sảnh và ép Qt tính lại QSS theo `objectName` mới.
        rtt_role = self._rtt_role()
        ping = f"RTT TCP · {self.rtt} ms" if self.connected else "Offline"
        self.lobby.ping.setObjectName(rtt_role)
        self.lobby.ping.setText("• " + ping)
        # Gọi unpolish/polish để Qt tính toán lại stylesheet sau khi đổi objectName động.
        self.lobby.ping.style().unpolish(self.lobby.ping)
        self.lobby.ping.style().polish(self.lobby.ping)
        # Bước 3: Trên màn hình ván đấu, hiển thị huy hiệu UDP Live khi đang xem hoặc RTT TCP khi đang đấu.
        if self.watching:
            seq_txt = f"seq #{self.udp_seq} · " if self.udp_seq > 0 else ""
            view_txt = f"{self.udp_viewers} " + self.settings.tr("khán giả", "viewers") + " · "
            self.match.connection.setObjectName("udpBadge")
            self.match.connection.setText(f"UDP · {seq_txt}{view_txt}{self.rtt} ms")
        else:
            self.match.connection.setObjectName(rtt_role)
            self.match.connection.setText("• " + ping)
        self.match.connection.style().unpolish(self.match.connection)
        self.match.connection.style().polish(self.match.connection)

    def ping(self):
        """Gửi gói `PING` định kỳ bằng đồng hồ monotonic để đo RTT TCP chính xác."""
        if self.connected:
            # Dùng time.monotonic() để kết quả đo độ trễ không bị ảnh hưởng khi đổi giờ hệ thống.
            self.ping_sent = int(time.monotonic() * 1000)
            self.send("PING", ts=self.ping_sent, last_rtt_ms=self.rtt)

    def refresh_live(self):
        """Tự động làm mới danh sách phòng đang đấu và giải đấu khi đang mở tab tương ứng."""
        # Chỉ gửi truy vấn định kỳ khi người dùng đang mở đúng tab Live/Giải đấu (index 3) để tiết kiệm băng thông.
        if self.connected and self.stack.currentWidget() is self.lobby and self.lobby.pages.currentIndex() == 3:
            self.send("LIST_ROOMS")
            self.send("TOURNAMENT_LIST")

    def disconnect(self):
        """Ngắt kết nối hiện tại (có hỏi xác nhận nếu người dùng đang trong ván đấu)."""
        # Bước 1: Hỏi xác nhận nếu đang thi đấu để tránh người chơi bấm nhầm dẫn tới xử thua.
        if self.playing:
            if QMessageBox.question(self, "Disconnect", self.settings.tr("Ngắt kết nối sẽ rời ván đang chơi. Tiếp tục?", "Disconnect from your active game?")) != QMessageBox.Yes:
                return
        # Bước 2: Xóa session token khỏi RAM và yêu cầu Transport đóng kết nối worker C.
        self.token = ""
        self.auth.error.clear()
        self.auth.error.hide()
        self.transport.disconnect()

    def disconnected(self):
        """Đặt lại toàn bộ trạng thái phiên về chưa kết nối và quay về màn hình đăng nhập."""
        # Bước 1: Xóa sạch cờ phiên, khóa bàn cờ và đặt lại dữ liệu ván đấu đang giữ.
        self.connected = self.playing = self.watching = self.replaying = False
        self.match.board.interactive = False
        self.room = -1
        self.state = {}
        # Bước 2: Mở khóa form đăng nhập, hiện nút tiếp tục phiên nếu còn token và chuyển về AuthView.
        self.auth.busy(False)
        self.auth.resume.setVisible(bool(self.token))
        self.switch_view(self.auth)
        self.update_identity()
        # Bước 3: Dọn danh sách người chơi/lời mời ở sảnh và hoàn tất đóng cửa sổ nếu đang chờ thoát.
        self.lobby.players.clear()
        self.lobby.invites.clear()
        self.lobby.set_matchmaking(False)
        self.lobby.update_arena_empty_states()
        # Nếu đang chờ bridge thoát để đóng cửa sổ thì hoàn tất lệnh close() tại đây.
        if self.pending_close:
            self.close()

    def on_event(self, event):
        """Bộ định tuyến trung tâm xử lý mọi sự kiện JSON gửi lên từ worker C.

        Tham số:
            event (dict): Bản tin JSON chứa khóa `type` cùng dữ liệu tương ứng.
        """
        kind = event.get("type", "")
        # Bước 1: Nhóm sự kiện phiên kết nối, xác thực và đo độ trễ RTT.
        if kind in ("WELCOME", "AUTH_OK"):
            # Xác thực thành công: lưu thông tin phiên, chuyển sang sảnh và tải danh sách người chơi.
            self.connected = True
            self.username = event.get("username", self.username)
            self.elo = event.get("elo", 1200)
            self.token = event.get("session_token", "")
            self.auth.busy(False)
            self.auth.error.clear()
            self.auth.error.hide()
            self.lobby.profile_name.setText(self.username)
            self.switch_view(self.lobby)
            self.update_identity()
            self.ping()
            self.send("LIST")
        elif kind == "ERROR":
            # STATE kết thúc ván có thể về trước GAME_OVER: chỉ bỏ qua phản hồi xin nước hợp lệ bị cũ.
            if (not self.playing and event.get("code") == "NOT_IN_GAME"
                    and event.get("request_id") == self.legal_request):
                return
            self.notice(f"{event.get('code', '')}: {event.get('detail', '')}")
            # Nếu lỗi xảy ra trong lúc chưa vào được phiên, ngắt bridge để tránh treo ở màn hình chờ.
            if not self.connected:
                self.auth_failed = True
                self.transport.disconnect()
        elif kind == "DISCONNECTED":
            # Chỉ hiển thị thông báo ngắt kết nối nếu không phải hệ quả của lỗi xác thực vừa báo trước đó.
            if not self.auth_failed:
                self.notice(self.settings.tr("Đã ngắt kết nối: ", "Disconnected: ") + event.get("detail", ""))
            self.transport.disconnect()
        elif kind == "PONG":
            # Tính RTT thực tế bằng hiệu thời gian monotonic hiện tại trừ dấu thời gian trong gói PING.
            stamp = event.get("ts", self.ping_sent)
            self.rtt = max(0, int(time.monotonic() * 1000) - int(stamp))
            self.update_identity()
        # Bước 2: Nhóm sự kiện sảnh chờ và lời mời thách đấu.
        elif kind == "LOBBY":
            # Giữ lại tên đối thủ đang chọn trước khi nạp lại danh sách người chơi trực tuyến.
            selected = self.lobby.target.text()
            self.lobby.players.clear()
            for player in event.get("players", []):
                name = player.get("name", "")
                elo = int(player.get("elo", 1200))
                status = str(player.get("status", "ready"))
                lat = int(player.get("latency_ms", 0))
                item = QListWidgetItem(f"{name} · {elo} Elo · {status} · {lat} ms")
                # Lưu tên thuần vào UserRole và metadata chi tiết vào ITEM_META_ROLE cho bộ lọc/hiển thị.
                item.setData(Qt.UserRole, name)
                item.setData(ITEM_META_ROLE, {
                    "name": name,
                    "elo": elo,
                    "status": status,
                    "latency_ms": lat,
                    "is_self": name == self.username,
                })
                self.lobby.players.addItem(item)
                if name == selected and name != self.username:
                    item.setSelected(True)
            self.lobby.update_arena_empty_states()
        elif kind == "INVITE":
            # Định dạng thời gian thi đấu và vị trí hàng đợi cho lời mời thách đấu mới đến.
            control = self.lobby.time_control_label(event.get("time_control", "untimed"))
            per_player = self.settings.tr("mỗi bên", "per player")
            if event.get("time_control") not in (None, "", "untimed"):
                control = f"{control} {per_player}"
            pos = event.get("queue_pos", self.lobby.invites.count() + 1)
            prev_sel = self.lobby.invites.currentItem().data(Qt.UserRole) if self.lobby.invites.currentItem() else None
            item = QListWidgetItem(f"#{pos} · {event.get('from')} · {event.get('from_elo', 1200)} Elo · {control}")
            item.setData(Qt.UserRole, event["invite_id"])
            item.setData(ITEM_META_ROLE, {
                "pos": pos,
                "from": event.get("from", ""),
                "from_elo": int(event.get("from_elo", 1200)),
                "control_label": control,
            })
            self.lobby.invites.addItem(item)
            # Tự động chọn lời mời đầu tiên nếu người dùng chưa chọn mục nào trước đó.
            if prev_sel is None:
                self.lobby.invites.setCurrentItem(item)
            self.lobby.update_arena_empty_states()
            self.audio.play_sfx("invite")
        elif kind == "INVITE_CLOSED":
            # Duyệt ngược danh sách để xóa an toàn mọi lời mời đã hết hạn hoặc bị hủy.
            for row in range(self.lobby.invites.count() - 1, -1, -1):
                if self.lobby.invites.item(row).data(Qt.UserRole) == event.get("invite_id"):
                    self.lobby.invites.takeItem(row)
            if self.lobby.invites.count() > 0 and self.lobby.invites.currentItem() is None:
                self.lobby.invites.setCurrentRow(0)
            self.lobby.update_arena_empty_states()
        # Bước 3: Nhóm sự kiện trạng thái ván đấu, nước đi, gợi ý, đề nghị và trò chuyện.
        elif kind == "STATE":
            self.accept_state(event)
        elif kind == "LEGAL_MOVES_LIST":
            # Chỉ nạp danh sách nước hợp lệ nếu khớp đúng phòng đang mở để tránh lẫn phòng cũ.
            if event.get("room_id") == self.room:
                self.match.board.legal = event.get("moves", [])
                self.match.board.update()
        elif kind == "HINT_RESULT":
            # Tô sáng nước gợi ý tốt nhất lên bàn cờ và hiện chuỗi UCI trên thanh trạng thái.
            self.match.board.hint = event.get("best_uci", "")
            self.match.board.update()
            self.notice(self.settings.tr("Gợi ý: ", "Hint: ") + event.get("best_uci", ""))
        elif kind == "GAME_OVER":
            gid = event.get("room_id")
            # Trường hợp người chơi đã thoát trận trước (leave_match): chỉ cập nhật lại Elo cuối cùng rồi thoát.
            if gid == self.pending_exit_room and self.pending_exit_side:
                after = event.get(self.pending_exit_side + "_elo_after", self.elo)
                self.elo = after
                self.pending_exit_room = -1
                self.pending_exit_side = ""
                self.update_identity()
                return
            if gid != self.room:
                return
            # Khóa bàn cờ, đánh dấu ván đấu kết thúc và tính chênh lệch Elo (nếu không phải khán giả).
            is_spec = bool(event.get("spectator")) or self.watching
            self.playing = False
            self.state["terminal"] = True
            self.state["result"] = event.get("result", "")
            self.match.board.interactive = False
            self.match.board.selected = -1
            self.match.board.legal = []
            self.match.board.update()
            self.match.update_controls()
            elo_txt = ""
            if not is_spec:
                side = "white" if self.state.get("white") == self.username else "black"
                before = event.get(side + "_elo_before", self.elo)
                after = event.get(side + "_elo_after", self.elo)
                self.elo = after
                elo_txt = f" · Elo {before} → {after} ({after - before:+d})" if after != before else ""
            # Hiển thị biểu ngữ kết quả + lý do kết thúc, dừng đồng hồ và phát âm thanh kết thúc ván.
            self.match.result.setText(f"{event.get('result')} · {event.get('reason')}{elo_txt}")
            self.match.result.show()
            self.match.tick()
            self.audio.play_sfx("gameover")
            self.update_identity()
        elif kind in ("DRAW_OFFERED", "PAUSE_OFFERED", "REMATCH_OFFERED"):
            self.offer(event)
        elif kind == "CHAT_MSG":
            if event.get("room_id") == self.room:
                self.match.chat.appendPlainText(f"{event.get('from')}: {event.get('text')}")
        elif kind == "PGN_DATA":
            self.show_pgn(event.get("pgn", ""))
        # Bước 4: Nhóm sự kiện hồ sơ cá nhân, thống kê server, lịch sử, bảng xếp hạng và replay.
        elif kind == "PROFILE_DATA":
            # Tính tỷ lệ thắng, vẽ biểu đồ Elo và tóm tắt tối đa 6 biến động Elo gần nhất.
            elo = int(event.get("elo", 1200))
            tier = elo_tier_label(elo, self.settings.data.get("language", "vi"))
            w, l, d = int(event.get("wins", 0)), int(event.get("losses", 0)), int(event.get("draws", 0))
            tot = w + l + d
            wr = int(event.get("win_rate", (w * 100 // tot) if tot else 0))
            self.lobby.profile.setText(
                f"{event.get('username')} · {elo} Elo ({tier}) · W {w} / L {l} / D {d} · {wr}%"
            )
            hist = event.get("elo_history", [])
            self.lobby.elo_chart.set_history(elo, hist)
            if hist:
                parts = [f"#{h.get('game_id', 0)}: {h.get('old_elo')}→{h.get('new_elo')} ({h.get('delta', 0):+d})" for h in hist[-6:]]
                prefix = self.settings.tr("Biến động Elo gần nhất: ", "Recent Elo history: ")
                self.lobby.elo_trail.setText(prefix + "  ·  ".join(parts))
            else:
                self.lobby.elo_trail.setText(self.settings.tr("Chưa có biến động Elo.", "No Elo history yet."))
        elif kind == "STATS_DATA":
            self.show_stats_dialog(event)
        elif kind == "HISTORY_DATA":
            # Nạp danh sách các ván đấu đã kết thúc để người dùng chọn xem lại hoặc xuất PGN.
            self.lobby.history.clear()
            for game in event.get("games", []):
                item = QListWidgetItem(f"#{game.get('game_id', game.get('id'))}   {game.get('white')} — {game.get('black')}   {game.get('result')}   {game.get('time_control', '')}")
                item.setData(Qt.UserRole, game.get("game_id", game.get("id")))
                self.lobby.history.addItem(item)
        elif kind == "LEADERBOARD_DATA":
            # Dựng lại bảng xếp hạng 6 cột: Hạng, Tên, Bậc Elo (có màu nền riêng), Elo, W/L/D và Win%.
            players = event.get("players", [])
            tbl = self.lobby.leaderboard_table
            tbl.setRowCount(len(players))
            lang = self.settings.data.get("language", "vi")
            appearance = self.settings.data.get("appearance", "dark")
            medals = {1: "#1", 2: "#2", 3: "#3"}
            for row_idx, p in enumerate(players):
                rank = int(p.get("rank", row_idx + 1))
                elo = int(p.get("elo", 1200))
                w, l, d = int(p.get("wins", 0)), int(p.get("losses", 0)), int(p.get("draws", 0))
                tot = w + l + d
                wr = int(p.get("win_rate", (w * 100 // tot) if tot else 0))
                tier_txt = elo_tier_label(elo, lang)
                bg_hex, fg_hex = elo_tier_color(elo, appearance)
                cells = [
                    medals.get(rank, str(rank)),
                    str(p.get("username", "")),
                    tier_txt,
                    str(elo),
                    f"{w} / {l} / {d}",
                    f"{wr}%",
                ]
                for col_idx, val in enumerate(cells):
                    item = QTableWidgetItem(val)
                    if col_idx in (0, 2, 3, 4, 5):
                        item.setTextAlignment(Qt.AlignCenter)
                    if col_idx == 2:
                        item.setBackground(QColor(bg_hex))
                        item.setForeground(QColor(fg_hex))
                    if col_idx == 3:
                        f = item.font()
                        f.setBold(True)
                        item.setFont(f)
                    tbl.setItem(row_idx, col_idx, item)
        elif kind == "REPLAY_DATA":
            # Nếu đang chơi/xem giữa ván và vừa yêu cầu đồng bộ lịch sử nước đi ngầm thì chỉ nạp move_pairs rồi thoát.
            if (event.get("game_id") == self.pending_sync_moves_room
                    and (self.playing or self.watching)
                    and event.get("game_id") == self.room):
                self.pending_sync_moves_room = -1
                self.move_pairs = {}
                for m in event.get("moves", []):
                    ply = int(m.get("ply", 0))
                    if ply > 0:
                        self.move_pairs[ply] = m.get("san") or m.get("uci") or ""
                self.match.set_move_pairs(self.move_pairs)
                return
            # Ngược lại, mở chế độ tua xem lại ván đấu hoàn chỉnh.
            self.start_replay(event)
        # Bước 5: Nhóm sự kiện xem trực tiếp phòng đấu qua UDP và quản lý giải đấu.
        elif kind == "ROOMS_LIST":
            # Nạp danh sách các phòng đang thi đấu kèm số lượng khán giả hiện tại.
            self.lobby.rooms.clear()
            v_lbl = self.settings.tr("khán giả", "viewers")
            for room in event.get("rooms", []):
                item = QListWidgetItem(f"#{room.get('room_id')}  ·  {room.get('white')} vs {room.get('black')}  ·  {room.get('spectators_count', 0)} {v_lbl}")
                item.setData(Qt.UserRole, room.get("room_id"))
                self.lobby.rooms.addItem(item)
        elif kind == "WATCH_OK":
            # Vào chế độ khán giả xem trực tiếp qua UDP và áp dụng ảnh chụp ban đầu từ server.
            self.watching = True
            self.replaying = False
            self.playing = False
            self.udp_seq = 0
            self.udp_viewers = event.get("state", {}).get("spectators_count", 1)
            self.room = event["room_id"]
            self.match.reset()
            self.accept_state(dict(event.get("state", {}), room_id=self.room), spectator=True)
            self.update_identity()
        elif kind == "UDP_STATE" and self.watching:
            # Bản tin UDP chỉ chứa phần cập nhật nhanh nên cần gộp lên trên trạng thái đầy đủ gần nhất.
            self.udp_seq = event.get("seq", self.udp_seq)
            self.udp_viewers = event.get("spectators_count", self.udp_viewers)
            merged = dict(self.state)
            merged.update(event)
            self.accept_state(merged, spectator=True)
            self.update_identity()
            if event.get("result"):
                self.match.result.setText(f"{event.get('result')} · {event.get('reason')}")
                self.match.result.show()
        elif kind == "TOURNAMENT_LIST_DATA":
            self.lobby.tournaments.clear()
            for tournament in event.get("tournaments", []):
                item = QListWidgetItem(f"#{tournament.get('tournament_id')} · {tournament.get('name')} · {tournament.get('status')}")
                item.setData(Qt.UserRole, tournament.get("tournament_id"))
                self.lobby.tournaments.addItem(item)
        elif kind == "TOURNAMENT_STATE":
            # Định dạng sơ đồ cặp đấu theo từng vòng (Round) và người vô địch nếu giải đã xong.
            lines = [f"{event.get('name', 'Tournament')} · {event.get('status', '')} · Round {event.get('round', '')}"]
            for game in event.get("matches", []):
                w_txt = f" → {game['winner']}" if game.get("winner") else ""
                lines.append(
                    f"R{game.get('round', '')} · {game.get('white', '—')}  vs  {game.get('black', '—')}   "
                    f"[{game.get('status', '')}]{w_txt}"
                )
            if event.get("winner"):
                lines.append("Winner: " + event["winner"])
            self.lobby.bracket.setPlainText("\n".join(lines))
        elif kind == "MATCHMAKE_STATUS":
            # Bật/tắt trạng thái đang tìm trận tự động ở màn hình sảnh.
            st = str(event.get("status", "")).lower()
            self.lobby.set_matchmaking(st in ("queued", "waiting", "searching"))
            self.notice(self.settings.tr("Ghép trận: ", "Matchmaking: ") + st)
        elif kind in ("CHALLENGE_SENT", "REMATCH_CLOSED", "PAUSE_DECLINED", "DRAW_DECLINED"):
            self.notice(self.settings.tr("Máy chủ: ", "Server: ") + kind + " " + str(event.get("status", event.get("reason", ""))))

    def accept_state(self, event, spectator=False):
        """Áp dụng ảnh chụp trạng thái ván đấu mới từ server (TCP `STATE` hoặc `UDP_STATE`).

        Tham số:
            event (dict): Dữ liệu trạng thái phòng gồm `room_id`, `board` 64 ký tự,
                `turn`, `last_move`, `ply`, đồng hồ...
            spectator (bool): True nếu đang xem trực tiếp để khóa quyền thao tác bàn cờ.
        """
        # Bỏ qua bản tin thiếu chuỗi bàn cờ 64 ô hợp lệ.
        if len(event.get("board", "")) != 64:
            return
        # Bước 1: Phát hiện ván mới để reset UI, quân bị ăn và hướng xoay bàn cờ.
        new_game = self.room != event.get("room_id") or not self.state
        if new_game:
            self.lobby.set_matchmaking(False)
            self.match.reset()
            self.captured = {"white": [], "black": []}
            self.move_pairs = {}
            self.initial_board = event["board"]
            # Xoay bàn cờ xuống phía dưới theo màu quân của người chơi (Đen quay xuống nếu cầm quân Đen).
            self.match.board.set_orientation(event.get("black") == self.username)
        prior = self.state.get("ply", -1) if not new_game else -1
        last = event.get("last_move", "")
        captured_now = False
        # Bước 2: So sánh nước đi mới với bàn cờ cũ để ghi nhận quân bị ăn (gồm cả bắt tốt qua đường).
        if not new_game and len(last) >= 4 and event.get("ply", 0) > prior:
            source, destination = square(last[:2]), square(last[2:4])
            old = self.state.get("board", INITIAL)
            mover, victim = old[source], old[destination]
            if mover.upper() == "P" and source % 8 != destination % 8 and victim == ".":
                # Bắt tốt qua đường (en passant): ô đích đang trống nhưng tốt đi chéo cột.
                victim = "p" if mover.isupper() else "P"
            if victim in "PNBRQKpnbrqk":
                self.captured["white" if mover.isupper() else "black"].append(victim)
                captured_now = True
        # Bước 3: Cập nhật trạng thái nội bộ và vẽ lại bàn cờ với quyền đi quân phù hợp.
        self.room = event["room_id"]
        self.state = dict(event)
        if not spectator:
            self.playing = True
            self.watching = self.replaying = False
        # Chỉ cho phép người chơi kéo/nhấn chọn quân khi đúng lượt, ván chưa tạm dừng và chưa kết thúc.
        ours = event.get("turn") == ("white" if event.get("white") == self.username else "black")
        interactive = self.playing and ours and not event.get("paused") and not event.get("game_over") and not spectator
        self.match.set_state(event, interactive)
        if event.get("last_move") and event.get("ply", 0) > prior:
            # Ghi bổ sung nước mới vào danh sách biên bản và phát SFX theo mức ưu tiên: chiếu > ăn quân > đi thường.
            ply = int(event.get("ply", 0))
            mv_txt = event.get("last_san") or event.get("last_move")
            if ply > 0:
                self.move_pairs[ply] = mv_txt
                self.match.set_move_pairs(self.move_pairs)
            if event.get("check"):
                self.audio.play_sfx("check")
            elif captured_now:
                self.audio.play_sfx("capture")
            else:
                self.audio.play_sfx("move")
        # Nếu mới vào giữa một ván đang diễn ra (khán giả vào xem hoặc reconnect), tải ngầm lịch sử nước đã đi.
        if new_game and event.get("ply", 0) > 1:
            self.pending_sync_moves_room = self.room
            self.send("REPLAY", game_id=self.room)
        # Ẩn các điều khiển tua replay khi đang chơi hoặc xem trực tiếp.
        self.match.replay_slider.hide()
        self.match.replay_nav_row.hide()
        self.switch_view(self.match)
        # Bước 4: Hẹn xin danh sách nước hợp lệ ở vòng lặp sự kiện kế tiếp để không chặn thao tác vẽ bàn cờ.
        if interactive:
            room, ply = self.room, event.get("ply", 0)
            QTimer.singleShot(0, lambda: self.request_legal(room, ply))

    def request_legal(self, room, ply):
        """Gửi yêu cầu `LEGAL_MOVES` nếu ván đấu vẫn đang ở đúng phòng và nước đi mong đợi.

        Tham số:
            room (int): Mã phòng cần hỏi nước hợp lệ.
            ply (int): Số nửa nước hiện tại dùng để loại bỏ callback đã lỗi thời.
        """
        # Kiểm tra lại phòng, ply và quyền điều khiển để tránh gửi yêu cầu thừa khi ván vừa đổi trạng thái.
        if (self.playing and not self.watching and self.room == room
                and self.state.get("ply", 0) == ply and self.match.board.interactive):
            self.send("LEGAL_MOVES", room_id=room)

    def move(self, uci):
        """Gửi nước đi người dùng chọn theo chuẩn UCI lên server để xác thực.

        Tham số:
            uci (str): Chuỗi nước đi UCI (vd "e2e4", "e7e8q").
        """
        if self.playing and not self.watching and not self.replaying:
            self.send("MOVE", room_id=self.room, uci=uci)

    def resign(self):
        """Hỏi xác nhận và gửi lệnh đầu hàng (`RESIGN`) cho ván đấu hiện tại."""
        if self.playing and QMessageBox.question(
            self,
            self.settings.tr("Đầu hàng", "Resign"),
            self.settings.tr("Bạn muốn đầu hàng ván này?", "Resign this game?"),
        ) == QMessageBox.Yes:
            self.send("RESIGN", room_id=self.room)

    def leave_match(self):
        """Rời khỏi màn hình ván đấu (gửi `WATCH_LEAVE` khi xem hoặc `RESIGN` khi đang chơi)."""
        # Bước 1: Thông báo rời phòng tới server tùy theo vai trò khán giả hay kỳ thủ đang đấu.
        if self.watching:
            self.send("WATCH_LEAVE", room_id=self.room)
        elif self.playing:
            if QMessageBox.question(
                self,
                self.settings.tr("Thoát trận", "Leave match"),
                self.settings.tr("Thoát trận sẽ tính đầu hàng. Tiếp tục?", "Leaving counts as resignation. Continue?"),
            ) != QMessageBox.Yes:
                return
            # Lưu phòng/phe đang rời để khi nhận GAME_OVER sau đó vẫn cập nhật được Elo mới.
            self.pending_exit_room = self.room
            self.pending_exit_side = "white" if self.state.get("white") == self.username else "black"
            self.send("RESIGN", room_id=self.room)
        # Bước 2: Đặt lại trạng thái cục bộ, chuyển về sảnh và làm mới danh sách người chơi.
        self.playing = self.watching = self.replaying = False
        self.match.board.interactive = False
        self.state = {}
        self.room = -1
        self.match.update_controls()
        self.switch_view(self.lobby)
        self.send("LIST")

    def offer(self, event):
        """Hiển thị hộp thoại xác nhận cho các lời đề nghị hòa, tạm dừng hoặc đấu lại.

        Tham số:
            event (dict): Sự kiện đề nghị (`DRAW_OFFERED`, `PAUSE_OFFERED` hoặc `REMATCH_OFFERED`).
        """
        # Bước 1: Tạo câu hỏi xác nhận song ngữ theo loại đề nghị từ đối thủ.
        kind = event["type"]
        sender = event.get("from", "")
        labels = {
            "DRAW_OFFERED": self.settings.tr(f"{sender} đề nghị hòa ván đấu. Đồng ý?", f"{sender} offered a draw. Accept?"),
            "PAUSE_OFFERED": self.settings.tr(f"{sender} đề nghị tạm dừng ván đấu. Đồng ý?", f"{sender} requested a pause. Accept?"),
            "REMATCH_OFFERED": self.settings.tr(f"{sender} mời đấu lại. Đồng ý?", f"{sender} wants a rematch. Accept?"),
        }
        yes = QMessageBox.question(
            self,
            self.settings.tr("Đề nghị trong trận", "Match offer"),
            labels.get(kind, f"{sender}: {kind}"),
        ) == QMessageBox.Yes
        # Bước 2: Gửi phản hồi đúng tên bản tin giao thức tương ứng với từng loại đề nghị.
        if kind == "DRAW_OFFERED":
            self.send("DRAW_ACCEPT" if yes else "DRAW_DECLINE", room_id=event["room_id"])
        else:
            self.send("PAUSE_RES" if kind == "PAUSE_OFFERED" else "REMATCH_RES", room_id=event["room_id"], accept=yes)

    def show_stats_dialog(self, event):
        """Hiển thị hộp thoại thống kê tải máy chủ có cấu trúc rõ ràng để theo dõi & demo mạng.

        Tham số:
            event (dict): Gói `STATS_DATA` từ server chứa số kết nối, phòng, khán giả và RTT.
        """
        # Bước 1: Tạo hộp thoại modal và tiêu đề thông số cổng TCP/UDP hiện tại.
        dialog = QDialog(self)
        dialog.setWindowTitle(self.settings.tr("Thống kê máy chủ · CheckNet", "Server Statistics · CheckNet"))
        dialog.setMinimumWidth(440)
        root = QVBoxLayout(dialog)
        root.setContentsMargins(22, 20, 22, 18)
        root.setSpacing(14)

        root.addWidget(label(self.settings.tr("Trạng thái máy chủ thời gian thực", "Live server metrics"), "section"))
        root.addWidget(label(
            f"Chess Network Lab · C11 TCP :{self.settings.data.get('port', 5555)} / UDP :{int(self.settings.data.get('port', 5555)) + 1}",
            "caption",
        ))

        # Bước 2: Dựng khung lưới 2 cột hiển thị từng chỉ số hiệu năng thời gian thực của server.
        grid_card = QFrame()
        grid_card.setObjectName("subPanel")
        grid = QGridLayout(grid_card)
        grid.setContentsMargins(16, 14, 16, 14)
        grid.setHorizontalSpacing(20)
        grid.setVerticalSpacing(10)

        max_c = event.get("max_clients", 128)
        max_r = event.get("max_rooms", 64)
        rows = [
            (self.settings.tr("Kết nối TCP hiện tại", "Active TCP connections"), f"{event.get('connections', 0)} / {max_c}"),
            (self.settings.tr("Phòng đang thi đấu", "Active rooms"), f"{event.get('active_rooms', 0)} / {max_r}"),
            (self.settings.tr("Khán giả UDP", "UDP spectators"), str(event.get("spectators", 0))),
            (self.settings.tr("Độ trễ TCP RTT trung bình", "Average TCP RTT"), f"{event.get('avg_rtt_ms', 0)} ms"),
            (self.settings.tr("Thời gian hoạt động", "Server uptime"), f"{event.get('uptime_sec', 0)} s"),
            (self.settings.tr("Máy chủ đang kết nối", "Connected endpoint"), f"{self.settings.data.get('host', '127.0.0.1')}:{self.settings.data.get('port', 5555)}"),
        ]
        # Nạp từng cặp (nhãn chỉ số, giá trị căn phải) vào lưới hiển thị.
        for idx, (k, v) in enumerate(rows):
            kl = label(k, "fieldLabel")
            vl = label(v, "section")
            vl.setAlignment(Qt.AlignRight | Qt.AlignVCenter)
            grid.addWidget(kl, idx, 0)
            grid.addWidget(vl, idx, 1)
        root.addWidget(grid_card)

        # Bước 3: Thêm nút Đóng và chạy hộp thoại ở chế độ modal.
        btn_row = QHBoxLayout()
        btn_row.addStretch()
        btn_row.addWidget(button(self.settings.tr("Đóng", "Close"), dialog.accept, primary=True))
        root.addLayout(btn_row)
        dialog.exec()

    def show_text(self, title, text):
        """Hiển thị hộp thoại văn bản chỉ đọc gọn gàng.

        Tham số:
            title (str): Tiêu đề cửa sổ hộp thoại.
            text (str): Nội dung văn bản thuần hiển thị bên trong vùng cuộn.
        """
        # Bước 1: Tạo hộp thoại và vùng QPlainTextEdit chỉ đọc dùng style `moveLog`.
        dialog = QDialog(self)
        dialog.setWindowTitle(title)
        dialog.resize(520, 400)
        box = QVBoxLayout(dialog)
        box.setContentsMargins(20, 18, 20, 18)
        box.setSpacing(12)
        editor = QPlainTextEdit(text)
        editor.setObjectName("moveLog")
        editor.setReadOnly(True)
        box.addWidget(editor)
        # Bước 2: Gắn nút Đóng ở hàng dưới và mở hộp thoại.
        row = QHBoxLayout()
        row.addStretch()
        row.addWidget(button(self.settings.tr("Đóng", "Close"), dialog.accept, primary=True))
        box.addLayout(row)
        dialog.exec()

    def show_pgn(self, pgn):
        """Hiển thị biên bản PGN của ván đấu và cung cấp nút lưu xuống tệp `.pgn`.

        Tham số:
            pgn (str): Chuỗi biên bản chuẩn PGN nhận từ server.
        """
        # Bước 1: Dựng hộp thoại xem biên bản PGN chỉ đọc.
        dialog = QDialog(self)
        dialog.setWindowTitle(self.settings.tr("Biên bản PGN", "PGN Export"))
        dialog.resize(560, 440)
        box = QVBoxLayout(dialog)
        box.setContentsMargins(20, 18, 20, 18)
        box.setSpacing(12)
        editor = QPlainTextEdit(pgn)
        editor.setObjectName("moveLog")
        editor.setReadOnly(True)
        box.addWidget(editor)
        def save():
            """Mở hộp thoại chọn đường dẫn và lưu biên bản PGN ra tệp văn bản UTF-8."""
            path, _ = QFileDialog.getSaveFileName(dialog, "Save PGN", f"game-{self.room}.pgn", "PGN (*.pgn)")
            if path:
                try:
                    # Ghi tệp PGN bằng mã hóa UTF-8; báo cảnh báo nếu gặp lỗi phân quyền/IO.
                    from pathlib import Path
                    Path(path).write_text(pgn, encoding="utf-8")
                except OSError as exc:
                    QMessageBox.warning(dialog, "Save", str(exc))
        # Bước 2: Gắn hai nút Lưu PGN / Đóng rồi hiển thị hộp thoại.
        row = QHBoxLayout()
        row.addStretch()
        row.addWidget(button(self.settings.tr("Lưu PGN", "Save PGN"), save, primary=True))
        row.addWidget(button(self.settings.tr("Đóng", "Close"), dialog.accept))
        box.addLayout(row)
        dialog.exec()

    def start_replay(self, event):
        """Khởi tạo danh sách snapshot từng nước đi và chuyển giao diện sang chế độ xem lại.

        Tham số:
            event (dict): Gói `REPLAY_DATA` chứa `game_id`, `initial_fen` và danh sách `moves`.
        """
        # Bước 1: Chuyển cờ sang chế độ replay, làm sạch màn hình trận và dựng snapshot xuất phát (ply 0).
        self.playing = self.watching = False
        self.replaying = True
        self.room = event.get("game_id", -1)
        self.match.reset()
        self.move_pairs = {}
        self.initial_board = fen_board(event.get("initial_fen", ""))
        base = dict(white=event.get("white"), black=event.get("black"), room_id=self.room,
                    board=self.initial_board, turn="black" if " b " in event.get("initial_fen", "") else "white", time_control="untimed")
        self.replay = [base]
        # Bước 2: Duyệt từng nước đi để tạo danh sách snapshot bàn cờ và bảng ký hiệu nước đi cho khung biên bản.
        for move in event.get("moves", []):
            s = dict(base, board=fen_board(move.get("fen_after", move.get("fen", ""))))
            fen = move.get("fen_after", move.get("fen", ""))
            s["turn"] = "black" if " b " in fen else "white"
            s["last_move"] = move.get("uci", "")
            s["eval_cp"] = move.get("eval_cp", 0)
            s["check"] = move.get("san", "").endswith(("+", "#"))
            self.replay.append(s)
            ply = int(move.get("ply", len(self.replay) - 1))
            if ply > 0:
                self.move_pairs[ply] = move.get("san", move.get("uci", ""))
        self.match.set_move_pairs(self.move_pairs)
        # Bước 3: Chặn tín hiệu khi thiết lập dải thanh trượt để tránh kích hoạt `replay_at` sớm.
        self.match.replay_slider.blockSignals(True)
        self.match.replay_slider.setRange(0, len(self.replay) - 1)
        self.match.replay_slider.setValue(0)
        self.match.replay_slider.blockSignals(False)
        self.match.replay_slider.show()
        self.match.replay_nav_row.show()
        self.replay_at(0)
        self.stack.setCurrentWidget(self.match)
        self.match.update_controls()

    def replay_step(self, delta):
        """Tiến hoặc lùi tương đối một số bước trong phiên xem lại hiện tại.

        Tham số:
            delta (int): Độ dịch số nửa nước (vd -1 để lùi, +1 để tiến).
        """
        if not self.replaying or not self.replay:
            return
        # Giới hạn chỉ số đích trong [0, tổng số snapshot - 1].
        cur = self.match.replay_slider.value()
        nxt = max(0, min(len(self.replay) - 1, cur + delta))
        if nxt != cur:
            # Gọi setValue khi không chặn tín hiệu để luồng slider kích hoạt đồng bộ qua `replay_at`.
            self.match.replay_slider.setValue(nxt)

    def replay_at(self, index):
        """Hiển thị bàn cờ và danh sách quân bị ăn tại đúng vị trí `index` của phiên replay.

        Tham số:
            index (int): Chỉ số snapshot trong `self.replay` (0 là vị trí xuất phát).
        """
        if self.replaying and self.replay:
            # Bước 1: Chuẩn hóa chỉ số trong biên hợp lệ và đồng bộ thanh trượt mà không gây lặp tín hiệu.
            index = max(0, min(len(self.replay) - 1, int(index)))
            # Chặn tín hiệu tạm thời khi đồng bộ vị trí thanh trượt để tránh vòng lặp tín hiệu đệ quy.
            if self.match.replay_slider.value() != index:
                self.match.replay_slider.blockSignals(True)
                self.match.replay_slider.setValue(index)
                self.match.replay_slider.blockSignals(False)
            # Bước 2: Tính lại quân bị ăn từ đầu tới `index` để đảm bảo đúng cả khi người dùng tua ngược.
            self.captured = {"white": [], "black": []}
            for before, after in zip(self.replay[:index], self.replay[1:index + 1]):
                uci = after.get("last_move", "")
                if len(uci) >= 4:
                    src, dst = square(uci[:2]), square(uci[2:4])
                    mover, victim = before["board"][src], before["board"][dst]
                    if mover.upper() == "P" and src % 8 != dst % 8 and victim == ".":
                        # Bắt tốt qua đường: ô đích trống nhưng tốt đi chéo cột nên quân bị ăn là tốt đối phương.
                        victim = "p" if mover.isupper() else "P"
                    if victim in "PNBRQKpnbrqk":
                        self.captured["white" if mover.isupper() else "black"].append(victim)
            # Bước 3: Cập nhật trạng thái và khóa thao tác bàn cờ vì đang ở chế độ xem lại.
            self.state = self.replay[index]
            self.match.set_state(self.state, False)
            self.match.update_replay_controls(index, len(self.replay) - 1)

    def closeEvent(self, event):
        """Dừng âm thanh và đóng tiến trình `chess-bridge` êm dịu trước khi đóng cửa sổ.

        Tham số:
            event (QCloseEvent): Sự kiện đóng cửa sổ của Qt.
        """
        if self.transport.process.state() != QProcess.NotRunning:
            # Bước 1: Xác nhận với người dùng nếu đang có ván đấu hoạt động.
            if self.playing and not self.pending_close:
                if QMessageBox.question(self, "Close", "Disconnect from the active game?") != QMessageBox.Yes:
                    event.ignore()
                    return
            # Bước 2: Tạm hoãn đóng cửa sổ, dừng audio và chờ tín hiệu `closed` từ worker C.
            event.ignore()
            self.pending_close = True
            self.audio.stop_all()
            self.transport.disconnect()
        else:
            # Nếu tiến trình bridge đã dừng sẵn thì tắt toàn bộ âm thanh và cho phép đóng cửa sổ ngay.
            self.audio.stop_all()
            event.accept()


def main():
    """Khởi tạo `QApplication`, hiển thị cửa sổ `ChessWindow` và chạy vòng lặp sự kiện Qt.

    Trả về:
        int: Mã thoát của ứng dụng Qt (`app.exec()`).
    """
    # Bước 1: Tạo ứng dụng Qt và khai báo định danh ứng dụng cho QStandardPaths/hệ điều hành.
    app = QApplication(sys.argv)
    app.setOrganizationName("ChessNetworkLab")
    app.setApplicationName("ChessDesktop")
    # Bước 2: Khởi tạo, hiển thị cửa sổ chính và chạy vòng lặp sự kiện đến khi thoát.
    window = ChessWindow()
    window.show()
    return app.exec()


if __name__ == "__main__":
    # Điểm vào khi chạy trực tiếp `python -m desktop.main`, truyền mã thoát về hệ điều hành.
    sys.exit(main())
