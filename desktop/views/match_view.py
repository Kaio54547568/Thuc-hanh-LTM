"""
match_view.py - Không gian trận đấu trực tiếp, xem live UDP và phát lại Replay (PySide6)

Mục đích module:
    Hiển thị bàn cờ vuông kèm thanh đánh giá (`EvalBar`), dải thông tin hai kỳ thủ
    (avatar, quân đã ăn, đồng hồ), biên bản nước đi, thanh điều khiển Replay và
    kênh chat trong trận / chat khán giả.

Luồng xử lý chính:
    1. `BoardStage` tự tính kích thước hình vuông lớn nhất còn vừa vùng chứa và
       căn giữa cụm `[EvalBar 30px | khoảng hở 10px | Board2D vuông]` mỗi khi đổi cỡ cửa sổ.
    2. `MatchView` tổ chức thanh tiêu đề tối giản, vùng bàn cờ bên trái (`play`) và
       thanh bên nổi (`sidebar`) gồm biên bản, điều khiển Replay, khung chat và nút hành động.
    3. Bộ điều khiển Replay gồm `replay_slider` (`Qt.NoFocus` để tránh nhảy kép ±2),
       `replay_nav_row` (nút `←`/`→` + bộ đếm) và cặp `QShortcut` phím mũi tên chỉ
       bật khi `replaying=True`.
    4. `update_controls()` bật/tắt nút theo đúng ngữ cảnh: đang đấu PvP, đang đấu AI,
       khán giả UDP, chế độ Replay và hậu trận PvP.
    5. `QTimer` chu kỳ 100ms chạy `tick()` để trừ đồng hồ mượt cục bộ dựa trên
       `time.monotonic()` giữa các lần đồng bộ bản tin `STATE` từ server.

Người phụ trách:
    Nguyễn Sĩ Lộc (STT 18 Giao diện người dùng PySide6: Đăng nhập, Sảnh, Trận đấu & Replay)
"""
import time
from math import ceil
from PySide6.QtCore import Qt, QTimer
from PySide6.QtGui import QKeySequence, QShortcut
from PySide6.QtWidgets import (
    QWidget, QHBoxLayout, QVBoxLayout, QPlainTextEdit,
    QLineEdit, QSplitter, QSlider,
)
from desktop.widgets.common import AmbientBackdrop, card, avatar_circle, label, button
from desktop.widgets.board_2d import Board2D
from desktop.widgets.eval_bar import EvalBar
from desktop.widgets.captured_pieces import CapturedPieces


class BoardStage(QWidget):
    """Vùng chứa giữ thanh đánh giá (`EvalBar`) sát cạnh bàn cờ vuông ở mọi kích thước cửa sổ."""

    def __init__(self, board, evaluation):
        """Gắn bàn cờ và thanh đánh giá làm widget con của khung `BoardStage`.

        Args:
            board: Widget `Board2D` hiển thị bàn cờ 8×8.
            evaluation: Widget `EvalBar` hiển thị điểm đánh giá thế cờ.
        """
        super().__init__()
        self.board, self.evaluation = board, evaluation
        board.setParent(self)
        evaluation.setParent(self)
        self.setMinimumSize(320, 280)

    def resizeEvent(self, _):
        """Tính lại tọa độ và kích thước để bàn cờ luôn vuông cạnh thanh `EvalBar`."""
        # Dành 40px chiều ngang cho thanh EvalBar (30px) + khe hở giữa hai widget (10px).
        side = min(self.width() - 40, self.height())
        x, y = (self.width() - side - 40) // 2, (self.height() - side) // 2
        self.evaluation.setGeometry(x, y, 30, side)
        self.board.setGeometry(x + 40, y, side, side)


class MatchView(AmbientBackdrop):
    """Màn hình thi đấu, xem live qua UDP và phát lại ván cờ (Replay)."""

    def __init__(self, c):
        """Khởi tạo bố cục trận đấu, điều khiển Replay, chat và bộ đếm đồng hồ 100ms.

        Args:
            c: Controller chính quản lý trạng thái phòng, cờ chế độ và kết nối mạng.
        """
        super().__init__(c.settings)
        self.c = c
        root = QVBoxLayout(self)
        root.setContentsMargins(24, 18, 24, 20)
        root.setSpacing(14)

        # Bước 1: Thanh tiêu đề tối giản gồm tên cặp đấu, trạng thái mạng và nút thoát theo ngữ cảnh.
        header = QHBoxLayout()
        header.setSpacing(10)
        self.title = c.lab("Trận đấu", "Match", "title")
        header.addWidget(self.title)
        header.addStretch()
        self.connection = c.lab("", "", "rttGood")
        header.addWidget(self.connection)
        self.music_btn = c.btn("Nhạc: Bật", "BGM: On", c.toggle_music)
        header.addWidget(self.music_btn)
        self.sound_btn = c.btn("Tiếng: Bật", "SFX: On", c.toggle_sound)
        header.addWidget(self.sound_btn)
        header.addWidget(c.btn("Sáng / Tối", "Theme", c.toggle_appearance))
        header.addWidget(c.btn("Cài đặt", "Settings", c.open_settings))
        self.leave_btn = button(c.settings.tr("Thoát trận", "Leave match"), c.leave_match, role="danger")
        header.addWidget(self.leave_btn)
        root.addLayout(header)

        split = QSplitter(Qt.Horizontal)
        root.addWidget(split, 1)

        # Bước 2: Khu vực bàn cờ gồm dải thông tin kỳ thủ trên, BoardStage và dải thông tin dưới.
        play = QWidget()
        column = QVBoxLayout(play)
        column.setContentsMargins(0, 0, 14, 0)
        column.setSpacing(10)
        self.top_avatar, self.top_name, self.top_clock, self.top_captured, top = self.player_strip()
        column.addLayout(top)
        self.board = Board2D(c.settings)
        self.board.move_requested.connect(c.move)
        self.board.selection_requested.connect(lambda _: c.send("LEGAL_MOVES", room_id=c.room))
        self.eval = EvalBar()
        self.stage = BoardStage(self.board, self.eval)
        column.addWidget(self.stage, 1)
        self.bottom_avatar, self.bottom_name, self.bottom_clock, self.bottom_captured, bottom = self.player_strip()
        column.addLayout(bottom)
        split.addWidget(play)

        # Bước 3: Thanh bên nổi hiển thị kết quả, biên bản nước đi và cụm điều khiển Replay.
        sidebar, side = card(floating=True, padding=22, spacing=12)
        sidebar.setMinimumWidth(300)
        self.result = c.lab("", "", "badge")
        self.result.hide()
        side.addWidget(self.result)

        side.addWidget(c.lab("BIÊN BẢN NƯỚC ĐI", "MOVE LIST", "eyebrow"))
        self.moves = QPlainTextEdit()
        self.moves.setReadOnly(True)
        side.addWidget(self.moves, 5)
        self.replay_slider = QSlider(Qt.Horizontal)
        # Đặt Qt.NoFocus để khi kéo thanh trượt rồi bấm phím mũi tên không xảy ra
        # nhảy kép ±2 (QSlider tự xử lý 1 bước cộng thêm QShortcut xử lý 1 bước).
        self.replay_slider.setFocusPolicy(Qt.NoFocus)
        self.replay_slider.hide()
        self.replay_slider.valueChanged.connect(c.replay_at)
        side.addWidget(self.replay_slider)

        # Hàng nút điều hướng Replay (← / bộ đếm nước hiện tại / →).
        self.replay_nav_row = QWidget()
        replay_nav = QHBoxLayout(self.replay_nav_row)
        replay_nav.setContentsMargins(0, 0, 0, 0)
        replay_nav.setSpacing(8)
        self.replay_prev_btn = button("←", lambda: c.replay_step(-1), role="tonal")
        self.replay_prev_btn.setToolTip(c.settings.tr("Nước trước (Phím ←)", "Previous move (←)"))
        self.replay_step_label = label("0 / 0", "subtitle")
        self.replay_step_label.setMinimumWidth(56)
        self.replay_step_label.setAlignment(Qt.AlignCenter)
        self.replay_next_btn = button("→", lambda: c.replay_step(1), role="tonal")
        self.replay_next_btn.setToolTip(c.settings.tr("Nước sau (Phím →)", "Next move (→)"))
        replay_nav.addWidget(self.replay_prev_btn, 1)
        replay_nav.addWidget(self.replay_step_label)
        replay_nav.addWidget(self.replay_next_btn, 1)
        self.replay_nav_row.hide()
        side.addWidget(self.replay_nav_row)

        # Phím tắt mũi tên trái/phải phạm vi cửa sổ, mặc định tắt và chỉ bật khi replaying=True
        # để không cướp phím mũi tên khi người dùng đang gõ chat hoặc thi đấu bình thường.
        self.replay_prev_shortcut = QShortcut(QKeySequence(Qt.Key_Left), self)
        self.replay_prev_shortcut.setContext(Qt.WindowShortcut)
        self.replay_prev_shortcut.setEnabled(False)
        self.replay_prev_shortcut.activated.connect(lambda: c.replay_step(-1))
        self.replay_next_shortcut = QShortcut(QKeySequence(Qt.Key_Right), self)
        self.replay_next_shortcut.setContext(Qt.WindowShortcut)
        self.replay_next_shortcut.setEnabled(False)
        self.replay_next_shortcut.activated.connect(lambda: c.replay_step(1))

        # Bước 4: Khung chat (chuyển tiêu đề giữa Chat trận đấu và Chat khán giả tùy vai trò).
        self.chat_section = QWidget()
        chat_layout = QVBoxLayout(self.chat_section)
        chat_layout.setContentsMargins(0, 0, 0, 0)
        chat_layout.setSpacing(8)
        self.chat_header = label(c.settings.tr("CHAT TRẬN ĐẤU", "MATCH CHAT"), "eyebrow")
        chat_layout.addWidget(self.chat_header)
        self.chat = QPlainTextEdit()
        self.chat.setReadOnly(True)
        chat_layout.addWidget(self.chat, 1)
        self.chat_input_row = QWidget()
        chatrow = QHBoxLayout(self.chat_input_row)
        chatrow.setContentsMargins(0, 0, 0, 0)
        chatrow.setSpacing(8)
        self.chat_input = QLineEdit()
        self.chat_input.setMaxLength(500)
        self.chat_input.setPlaceholderText("Aa")
        self.chat_input.returnPressed.connect(self.send_chat)
        chatrow.addWidget(self.chat_input, 1)
        self.chat_send = c.btn("Gửi", "Send", self.send_chat, role="tonal")
        chatrow.addWidget(self.chat_send)
        chat_layout.addWidget(self.chat_input_row)
        side.addWidget(self.chat_section, 4)

        # Bước 5: Nhóm nút hành động theo ngữ cảnh (chính, tạm dừng/tiếp tục, tiện ích lật bàn/PGN).
        self.primary_actions_row = QWidget()
        primary_row = QHBoxLayout(self.primary_actions_row)
        primary_row.setContentsMargins(0, 0, 0, 0)
        primary_row.setSpacing(8)
        self.resign = c.btn("Đầu hàng", "Resign", c.resign, role="danger")
        self.draw = c.btn("Hòa", "Draw", lambda: c.send("DRAW_OFFER", room_id=c.room))
        self.hint_btn = c.btn("Gợi ý", "Hint", lambda: c.send("HINT", room_id=c.room), role="tonal")
        self.rematch_btn = c.btn("Đấu lại", "Rematch", lambda: c.send("REMATCH_REQ", room_id=c.room), primary=True)
        for btn in (self.resign, self.draw, self.hint_btn, self.rematch_btn):
            primary_row.addWidget(btn, 1)
        side.addWidget(self.primary_actions_row)

        self.pause_row = QWidget()
        pause_layout = QHBoxLayout(self.pause_row)
        pause_layout.setContentsMargins(0, 0, 0, 0)
        pause_layout.setSpacing(8)
        self.pause_btn = c.btn("Tạm dừng", "Pause", lambda: c.send("PAUSE_REQ", room_id=c.room), role="tonal")
        self.resume_btn = c.btn("Tiếp tục", "Resume", lambda: c.send("RESUME_GAME", room_id=c.room), primary=True)
        pause_layout.addWidget(self.pause_btn, 1)
        pause_layout.addWidget(self.resume_btn, 1)
        side.addWidget(self.pause_row)

        self.utility_row = QWidget()
        utility_layout = QHBoxLayout(self.utility_row)
        utility_layout.setContentsMargins(0, 0, 0, 0)
        utility_layout.setSpacing(8)
        self.flip_btn = c.btn("Lật bàn", "Flip board", self.flip)
        self.pgn_btn = c.btn("PGN", "PGN", lambda: c.send("EXPORT_PGN", game_id=c.room))
        utility_layout.addWidget(self.flip_btn, 1)
        utility_layout.addWidget(self.pgn_btn, 1)
        side.addWidget(self.utility_row)

        split.addWidget(sidebar)
        split.setSizes([850, 390])
        split.setStretchFactor(0, 7)
        split.setStretchFactor(1, 3)

        # Bước 6: Khởi tạo trạng thái đồng bộ đồng hồ bằng QTimer 100ms.
        self.state = {}
        self.synced = time.monotonic()
        self.update_controls()
        self.timer = QTimer(self)
        self.timer.timeout.connect(self.tick)
        self.timer.start(100)

    def player_strip(self):
        """Tạo một dải thông tin kỳ thủ gồm avatar, tên, quân đã ăn và đồng hồ.

        Returns:
            Tuple `(avatar, name, clock, captured, row)` để gắn vào trên hoặc dưới bàn cờ.
        """
        row = QHBoxLayout()
        row.setSpacing(12)
        avatar = avatar_circle("?", 38)
        name = self.c.lab("", "", "section")
        clock = self.c.lab("—", "—", "clockIdle")
        clock.setMinimumWidth(116)
        clock.setAlignment(Qt.AlignCenter)
        names = QVBoxLayout()
        names.setSpacing(2)
        names.addWidget(name)
        captured = CapturedPieces(self.c.settings)
        names.addWidget(captured)
        row.addWidget(avatar)
        row.addLayout(names, 1)
        row.addWidget(clock)
        return avatar, name, clock, captured, row

    def reset(self):
        """Xóa trắng biên bản nước đi, khung chat, nhãn kết quả và gợi ý cũ trên bàn cờ."""
        self.moves.clear()
        self.chat.clear()
        self.result.hide()
        self.board.hint = ""

    def update_controls(self):
        """Đồng bộ hiển thị và khả năng bấm của mọi nút/chat/shortcut theo chế độ hiện tại.

        Các chế độ được tách bạch:
            - Đang đấu PvP: hiện Đầu hàng, Hòa (khi không tạm dừng), Tạm dừng/Tiếp tục, chat trận.
            - Đang đấu AI: hiện Đầu hàng, Gợi ý (chỉ khi tới lượt và chưa tạm dừng), ẩn Hòa và chat.
            - Khán giả UDP: ẩn nút thao tác ván đấu, hiện chat khán giả khi trận chưa kết thúc.
            - Replay: hiện `replay_slider`, `replay_nav_row` và bật `QShortcut` phím mũi tên.
            - Hậu trận PvP: hiện nút Đấu lại và đổi nút thoát thành "Về sảnh".
        """
        # Bước 1: Xác định tổ hợp cờ chế độ từ controller và trạng thái phòng mới nhất.
        c = self.c
        s = self.state
        watching = bool(c.watching)
        replaying = bool(c.replaying)
        playing = bool(c.playing) and not watching and not replaying
        mode = s.get("mode", "pvp")
        is_ai = mode == "vs_ai"
        paused = bool(s.get("paused", False))
        my_side = "white" if s.get("white") == c.username else "black"
        is_my_turn = s.get("turn") == my_side
        post_game_pvp = (
            not playing and not watching and not replaying
            and not is_ai and c.room > 0 and bool(s)
        )

        # Bước 2: Cập nhật nhóm nút hành động chính và nút Tạm dừng/Tiếp tục.
        show_resign = playing
        show_draw = playing and not is_ai
        show_hint = playing and is_ai
        show_rematch = post_game_pvp

        self.resign.setVisible(show_resign)
        self.resign.setEnabled(show_resign)
        self.draw.setVisible(show_draw)
        self.draw.setEnabled(show_draw and not paused)
        self.hint_btn.setVisible(show_hint)
        self.hint_btn.setEnabled(show_hint and is_my_turn and not paused)
        self.rematch_btn.setVisible(show_rematch)
        self.rematch_btn.setEnabled(show_rematch)
        self.primary_actions_row.setVisible(
            show_resign or show_draw or show_hint or show_rematch
        )

        self.pause_btn.setVisible(playing and not paused)
        self.pause_btn.setEnabled(playing and not paused)
        self.resume_btn.setVisible(playing and paused)
        self.resume_btn.setEnabled(playing and paused)
        self.pause_row.setVisible(playing)

        # Bước 3: Bật thanh trượt, nút điều hướng và phím tắt mũi tên chỉ khi replaying=True.
        self.replay_slider.setVisible(replaying)
        self.replay_nav_row.setVisible(replaying)
        self.replay_prev_shortcut.setEnabled(replaying)
        self.replay_next_shortcut.setEnabled(replaying)
        self.replay_prev_btn.setToolTip(c.settings.tr("Nước trước (Phím ←)", "Previous move (←)"))
        self.replay_next_btn.setToolTip(c.settings.tr("Nước sau (Phím →)", "Next move (→)"))

        self.pgn_btn.setEnabled(c.room > 0)

        # Bước 4: Điều chỉnh quyền xem/gửi chat theo vai trò người chơi hay khán giả UDP.
        live_spec_chat = watching and not s.get("result")
        show_chat_section = watching or (not replaying and not is_ai)
        show_chat_input = live_spec_chat or (playing and not is_ai)
        if watching:
            self.chat_header.setText(c.settings.tr("CHAT KHÁN GIẢ", "SPECTATOR CHAT"))
        else:
            self.chat_header.setText(c.settings.tr("CHAT TRẬN ĐẤU", "MATCH CHAT"))
        self.chat_section.setVisible(show_chat_section)
        self.chat_input_row.setVisible(show_chat_input)
        self.chat_input.setEnabled(show_chat_input)
        self.chat_send.setEnabled(show_chat_input)

        # Bước 5: Cập nhật nhãn và kiểu màu nút thoát phù hợp từng chế độ, rồi polish lại QSS.
        if watching:
            leave_txt = c.settings.tr("Rời xem", "Leave watch")
            leave_role = "tonal"
        elif replaying:
            leave_txt = c.settings.tr("Quay lại", "Back")
            leave_role = "tonal"
        elif playing:
            leave_txt = c.settings.tr("Thoát trận", "Leave match")
            leave_role = "danger"
        else:
            leave_txt = c.settings.tr("Về sảnh", "Back to lobby")
            leave_role = "tonal"
        self.leave_btn.setText(leave_txt)
        if self.leave_btn.objectName() != leave_role:
            self.leave_btn.setObjectName(leave_role)
            self.leave_btn.style().unpolish(self.leave_btn)
            self.leave_btn.style().polish(self.leave_btn)

    def update_replay_controls(self, index, total):
        """Cập nhật bộ đếm bước và trạng thái khóa biên cho hai nút `←`/`→` của Replay.

        Args:
            index: Chỉ số nước hiện tại đang xem (0 là thế cờ ban đầu).
            total: Tổng số nước đi có thể tua trong biên bản.
        """
        self.replay_step_label.setText(f"{index} / {total}")
        self.replay_prev_btn.setEnabled(index > 0)
        self.replay_next_btn.setEnabled(index < total)
        self.replay_prev_btn.setToolTip(self.c.settings.tr("Nước trước (Phím ←)", "Previous move (←)"))
        self.replay_next_btn.setToolTip(self.c.settings.tr("Nước sau (Phím →)", "Next move (→)"))

    def set_state(self, state, interactive):
        """Nhận bản chụp trạng thái mới từ server và làm mới toàn bộ màn hình trận đấu.

        Args:
            state: Từ điển dữ liệu bản tin `STATE` hoặc bản tin Replay/UDP.
            interactive: True nếu người dùng hiện tại được phép tương tác kéo/chọn quân.
        """
        # Lưu mốc monotonic để `tick()` trừ thời gian chính xác giữa hai gói cập nhật.
        self.state = dict(state)
        self.synced = time.monotonic()
        self.board.set_state(state, interactive)
        self.eval.cp = state.get("eval_cp", 0)
        self.eval.update()
        self.update_controls()
        self.update_names()
        self.tick()

    def update_names(self):
        """Cập nhật tiêu đề, avatar, tên kỳ thủ, chiều `EvalBar` và quân đã ăn theo hướng bàn cờ."""
        s = self.state
        white = s.get("white", "White")
        black = s.get("black", "Black")
        top_user = white if self.board.flipped else black
        bot_user = black if self.board.flipped else white
        self.title.setText(f"{white}  ·  {black}")
        self.top_avatar.setText(top_user[:1].upper() if top_user else "?")
        self.bottom_avatar.setText(bot_user[:1].upper() if bot_user else "?")
        self.top_name.setText(top_user + "  ·  " + ("White" if self.board.flipped else "Black"))
        self.bottom_name.setText(bot_user + "  ·  " + ("Black" if self.board.flipped else "White"))
        self.eval.flipped = self.board.flipped
        self.eval.update()
        self.top_captured.pieces = self.c.captured["white" if self.board.flipped else "black"]
        self.bottom_captured.pieces = self.c.captured["black" if self.board.flipped else "white"]
        self.top_captured.update()
        self.bottom_captured.update()

    def tick(self):
        """Cập nhật đồng hồ và kiểu sáng/tối lượt đi mỗi 100ms dựa trên thời gian đơn điệu."""
        for side, clock in [
            ("white", self.top_clock if self.board.flipped else self.bottom_clock),
            ("black", self.bottom_clock if self.board.flipped else self.top_clock),
        ]:
            running = (self.c.playing or self.c.watching) and not self.state.get("paused") and not self.state.get("terminal") and not self.state.get("result")
            active = running and self.state.get("turn") == side
            want_role = "clockActive" if active else "clockIdle"
            # Chỉ unpolish/polish khi objectName thực sự đổi để tránh giật hiệu năng mỗi 100ms.
            if clock.objectName() != want_role:
                clock.setObjectName(want_role)
                clock.style().unpolish(clock)
                clock.style().polish(clock)
            ms = self.state.get(side + "_time_ms", 0)
            if self.state.get("time_control", "untimed") == "untimed":
                clock.setText("∞")
                continue
            # Nội suy thời gian còn lại bằng `time.monotonic()` để không bị lệch khi đổi giờ hệ thống.
            if active:
                ms -= (time.monotonic() - self.synced) * 1000
            seconds = max(0, ceil(ms / 1000))
            clock.setText(f"{seconds // 60:02}:{seconds % 60:02}")

    def flip(self):
        """Đảo chiều bàn cờ cục bộ và hoán đổi lại nhãn thông tin, đồng hồ, quân đã ăn."""
        self.board.set_orientation(not self.board.flipped)
        self.update_names()

    def send_chat(self):
        """Gửi tin nhắn vào đúng kênh (`spectator` khi xem UDP, `match` khi đang đấu)."""
        text = self.chat_input.text().strip()
        if text and self.chat_input.isEnabled():
            self.c.send("CHAT", room_id=self.c.room,
                        channel="spectator" if self.c.watching else "match", text=text)
            self.chat_input.clear()
