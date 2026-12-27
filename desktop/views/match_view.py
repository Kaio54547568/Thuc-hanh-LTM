"""
match_view.py - Màn hình trận đấu, xem trực tiếp (UDP) và xem lại (Replay) của CheckNet.

Mục đích:
  - Đặt bàn cờ là tâm điểm tuyệt đối: `BoardStage` neo hai thanh thông tin người chơi (avatar,
    tên, quân ăn, đồng hồ) sát ngay phía trên/dưới bàn cờ theo đúng bề rộng thực của bàn cờ,
    và đặt thanh `EvalBar` khít chiều cao bàn cờ bên trái.
  - Đồng hồ dùng font monospace tabular rõ nét: nền trung tính khi chờ, tương phản cao khi tới lượt,
    và chỉ chuyển đỏ cảnh báo khi đang tới lượt và còn dưới 30 giây.
  - Bảng bên phải gọn gàng: biên bản nước đi dạng 2 cột chuẩn cờ vua, chat trận/khán giả,
    và nhóm nút hành động phân cấp rõ theo vai trò (PvP / AI / Spectator / Replay).

Người phụ trách: Nguyễn Sĩ Lộc (STT 18 Giao diện PySide6).
"""
import time
from math import ceil
from PySide6.QtCore import Qt, QTimer
from PySide6.QtGui import QKeySequence, QShortcut
from PySide6.QtWidgets import (
    QWidget, QHBoxLayout, QVBoxLayout, QPlainTextEdit,
    QLineEdit, QSplitter, QSlider, QFrame,
)
from desktop.widgets.common import AmbientBackdrop, card, avatar_circle, label, button, divider
from desktop.widgets.board_2d import Board2D
from desktop.widgets.eval_bar import EvalBar
from desktop.widgets.captured_pieces import CapturedPieces
from desktop.widgets.icons import apply_icon


class BoardStage(QWidget):
    """Bố trí thanh người chơi trên/dưới, EvalBar và bàn cờ vuông khít nhau ở mọi kích thước cửa sổ."""

    def __init__(self, top_strip, board, evaluation, bottom_strip):
        """Khởi tạo sân khấu bàn cờ gồm thanh thông tin trên/dưới, EvalBar và bàn cờ."""
        super().__init__()
        self.top_strip = top_strip
        self.board = board
        self.evaluation = evaluation
        self.bottom_strip = bottom_strip
        for w in (top_strip, board, evaluation, bottom_strip):
            w.setParent(self)
        self.setMinimumSize(300, 340)

    def resizeEvent(self, _):
        """Tính toán lại tọa độ và giữ bàn cờ luôn vuông khít ở giữa khung hiển thị."""
        w, h = self.width(), self.height()
        eval_w = self.evaluation.width()
        eval_gap = 8
        strip_h = 44
        strip_gap = 8

        avail_w = max(200, w - eval_w - eval_gap)
        avail_h = max(200, h - 2 * (strip_h + strip_gap))
        side = min(avail_w, avail_h)

        total_w = eval_w + eval_gap + side
        total_h = side + 2 * (strip_h + strip_gap)
        x0 = max(0, (w - total_w) // 2)
        y0 = max(0, (h - total_h) // 2)

        board_x = x0 + eval_w + eval_gap
        board_y = y0 + strip_h + strip_gap

        self.top_strip.setGeometry(board_x, y0, side, strip_h)
        self.evaluation.setGeometry(x0, board_y, eval_w, side)
        self.board.setGeometry(board_x, board_y, side, side)
        self.bottom_strip.setGeometry(board_x, board_y + side + strip_gap, side, strip_h)


class MatchView(AmbientBackdrop):
    """Màn hình thi đấu, xem trực tiếp UDP và xem lại ván cờ (Replay)."""

    def __init__(self, c):
        """Khởi tạo màn hình ván đấu gồm header, sân khấu bàn cờ, biên bản, chat và replay."""
        super().__init__(c.settings)
        self.c = c

        root = QVBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(0)

        # Bước 1: Header trên gọn gàng (48px), nút phụ dạng ghost có icon vector.
        top_bar = QFrame()
        top_bar.setObjectName("topHeader")
        header = QHBoxLayout(top_bar)
        header.setContentsMargins(16, 8, 16, 8)
        header.setSpacing(8)
        self.title = c.lab("Trận đấu", "Match", "section")
        self.title.setWordWrap(False)
        header.addWidget(self.title)
        self.mode_tag = c.lab("", "", "udpBadge")
        self.mode_tag.setWordWrap(False)
        self.mode_tag.hide()
        header.addWidget(self.mode_tag)
        header.addStretch(1)
        self.connection = c.lab("", "", "rttGood")
        self.connection.setWordWrap(False)
        header.addWidget(self.connection)
        self.music_btn = c.btn("Nhạc: Bật", "BGM: On", c.toggle_music, role="ghost")
        header.addWidget(self.music_btn)
        self.sound_btn = c.btn("Tiếng: Bật", "SFX: On", c.toggle_sound, role="ghost")
        header.addWidget(self.sound_btn)
        self.theme_btn = c.btn("Sáng / Tối", "Theme", c.toggle_appearance, role="ghost")
        header.addWidget(self.theme_btn)
        self.settings_btn = c.btn("Cài đặt", "Settings", c.open_settings, role="ghost")
        header.addWidget(self.settings_btn)
        self.leave_btn = button(c.settings.tr("Thoát trận", "Leave match"), c.leave_match, role="danger")
        header.addWidget(self.leave_btn)
        root.addWidget(top_bar)

        # Bước 2: Khu vực chính (Bàn cờ ở giữa trái + Bảng điều khiển gọn bên phải).
        body = QWidget()
        body_layout = QVBoxLayout(body)
        body_layout.setContentsMargins(16, 12, 16, 12)
        body_layout.setSpacing(0)

        self.split = QSplitter(Qt.Horizontal)
        body_layout.addWidget(self.split, 1)
        root.addWidget(body, 1)

        # Cột bàn cờ: 2 thanh người chơi neo trực tiếp trên/dưới bàn cờ vuông.
        self.top_avatar, self.top_name, self.top_clock, self.top_captured, top_strip = self.player_strip()
        self.bottom_avatar, self.bottom_name, self.bottom_clock, self.bottom_captured, bottom_strip = self.player_strip()
        self.board = Board2D(c.settings)
        self.board.move_requested.connect(c.move)
        self.board.selection_requested.connect(lambda _: c.send("LEGAL_MOVES", room_id=c.room))
        self.eval = EvalBar()
        self.stage = BoardStage(top_strip, self.board, self.eval, bottom_strip)
        self.split.addWidget(self.stage)

        # Bước 3: Bảng thông tin bên phải gọn gàng, tối giản vùng trống.
        sidebar, side = card(floating=False, padding=14, spacing=10)
        sidebar.setMinimumWidth(250)
        sidebar.setMaximumWidth(420)

        self.result = c.lab("", "", "resultBanner")
        self.result.hide()
        side.addWidget(self.result)

        side.addWidget(c.lab("Biên bản nước đi", "Move list", "fieldLabel"))
        self.moves = QPlainTextEdit()
        self.moves.setObjectName("moveLog")
        self.moves.setReadOnly(True)
        side.addWidget(self.moves, 5)

        self.replay_slider = QSlider(Qt.Horizontal)
        # Đặt Qt.NoFocus để khi kéo thanh trượt rồi bấm mũi tên không xảy ra nhảy kép ±2.
        self.replay_slider.setFocusPolicy(Qt.NoFocus)
        self.replay_slider.hide()
        self.replay_slider.valueChanged.connect(c.replay_at)
        side.addWidget(self.replay_slider)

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

        self.replay_prev_shortcut = QShortcut(QKeySequence(Qt.Key_Left), self)
        self.replay_prev_shortcut.setContext(Qt.WindowShortcut)
        self.replay_prev_shortcut.setEnabled(False)
        self.replay_prev_shortcut.activated.connect(lambda: c.replay_step(-1))
        self.replay_next_shortcut = QShortcut(QKeySequence(Qt.Key_Right), self)
        self.replay_next_shortcut.setContext(Qt.WindowShortcut)
        self.replay_next_shortcut.setEnabled(False)
        self.replay_next_shortcut.activated.connect(lambda: c.replay_step(1))

        # Bước 4: Khung chat trận đấu / khán giả.
        self.chat_section = QWidget()
        chat_layout = QVBoxLayout(self.chat_section)
        chat_layout.setContentsMargins(0, 0, 0, 0)
        chat_layout.setSpacing(6)
        self.chat_header = label(c.settings.tr("Chat trận đấu", "Match chat"), "fieldLabel")
        chat_layout.addWidget(self.chat_header)
        self.chat = QPlainTextEdit()
        self.chat.setObjectName("chatLog")
        self.chat.setReadOnly(True)
        chat_layout.addWidget(self.chat, 1)
        self.chat_input_row = QWidget()
        chatrow = QHBoxLayout(self.chat_input_row)
        chatrow.setContentsMargins(0, 0, 0, 0)
        chatrow.setSpacing(6)
        self.chat_input = QLineEdit()
        self.chat_input.setMaxLength(500)
        self.chat_input.returnPressed.connect(self.send_chat)
        chatrow.addWidget(self.chat_input, 1)
        self.chat_send = c.btn("Gửi", "Send", self.send_chat, role="tonal")
        chatrow.addWidget(self.chat_send)
        chat_layout.addWidget(self.chat_input_row)
        side.addWidget(self.chat_section, 4)

        side.addWidget(divider())

        # Bước 5: Nhóm nút hành động theo ngữ cảnh.
        self.primary_actions_row = QWidget()
        primary_row = QHBoxLayout(self.primary_actions_row)
        primary_row.setContentsMargins(0, 0, 0, 0)
        primary_row.setSpacing(8)
        self.draw = c.btn("Hòa", "Draw", lambda: c.send("DRAW_OFFER", room_id=c.room))
        self.hint_btn = c.btn("Gợi ý", "Hint", lambda: c.send("HINT", room_id=c.room), role="tonal")
        self.rematch_btn = c.btn("Đấu lại", "Rematch", lambda: c.send("REMATCH_REQ", room_id=c.room), primary=True)
        self.resign = c.btn("Đầu hàng", "Resign", c.resign, role="danger")
        for btn in (self.draw, self.hint_btn, self.rematch_btn, self.resign):
            primary_row.addWidget(btn, 1)
        side.addWidget(self.primary_actions_row)

        self.pause_row = QWidget()
        pause_layout = QHBoxLayout(self.pause_row)
        pause_layout.setContentsMargins(0, 0, 0, 0)
        pause_layout.setSpacing(8)
        self.pause_btn = c.btn("Tạm dừng", "Pause", lambda: c.send("PAUSE_REQ", room_id=c.room))
        self.resume_btn = c.btn("Tiếp tục", "Resume", lambda: c.send("RESUME_GAME", room_id=c.room), primary=True)
        pause_layout.addWidget(self.pause_btn, 1)
        pause_layout.addWidget(self.resume_btn, 1)
        side.addWidget(self.pause_row)

        self.utility_row = QWidget()
        utility_layout = QHBoxLayout(self.utility_row)
        utility_layout.setContentsMargins(0, 0, 0, 0)
        utility_layout.setSpacing(8)
        self.flip_btn = c.btn("Lật bàn", "Flip board", self.flip, role="ghost")
        self.pgn_btn = c.btn("PGN", "PGN", lambda: c.send("EXPORT_PGN", game_id=c.room), role="ghost")
        utility_layout.addWidget(self.flip_btn, 1)
        utility_layout.addWidget(self.pgn_btn, 1)
        side.addWidget(self.utility_row)

        self.split.addWidget(sidebar)
        self.split.setSizes([860, 340])
        self.split.setStretchFactor(0, 7)
        self.split.setStretchFactor(1, 3)

        # Bước 6: Trạng thái đồng bộ đồng hồ và bộ định thời 100ms.
        self.state = {}
        self.synced = time.monotonic()
        self.sync_theme_visuals()
        self.update_controls()
        c.settings.changed.connect(self.sync_theme_visuals)
        self.timer = QTimer(self)
        self.timer.timeout.connect(self.tick)
        self.timer.start(100)

    def sync_theme_visuals(self):
        """Đồng bộ biểu tượng vector và placeholder trên màn hình trận đấu."""
        pal = self.c.settings.palette()
        is_dark = self.c.settings.data.get("appearance", "dark") == "dark"
        col = pal["text_secondary"]
        apply_icon(self.theme_btn, "sun" if is_dark else "moon", col, 15)
        apply_icon(self.settings_btn, "settings", col, 15)
        apply_icon(self.flip_btn, "flip", col, 15)
        apply_icon(self.pgn_btn, "download", col, 15)
        apply_icon(self.draw, "handshake", col, 15)
        apply_icon(self.hint_btn, "bulb", pal["primary_soft_fg"], 15)
        apply_icon(self.resign, "flag", pal["danger_fg"], 15)
        apply_icon(self.pause_btn, "pause", col, 14)
        apply_icon(self.resume_btn, "play", pal["on_primary"], 14)
        self.chat_input.setPlaceholderText(self.c.settings.tr("Nhập tin nhắn…", "Type a message…"))
        self.chat.setPlaceholderText(self.c.settings.tr("Chưa có tin nhắn.", "No messages yet."))
        self.moves.setPlaceholderText(self.c.settings.tr("Chưa có nước đi.", "No moves yet."))

    def player_strip(self):
        """Tạo widget dải thông tin kỳ thủ gồm avatar, tên, quân đã ăn và đồng hồ căn phải."""
        wrap = QWidget()
        row = QHBoxLayout(wrap)
        row.setContentsMargins(0, 2, 0, 2)
        row.setSpacing(10)
        avatar = avatar_circle("?", 34)
        name = self.c.lab("", "", "playerName")
        name.setWordWrap(False)
        clock = self.c.lab("—", "—", "clockIdle")
        clock.setFixedWidth(108)
        clock.setAlignment(Qt.AlignCenter)
        names = QVBoxLayout()
        names.setContentsMargins(0, 0, 0, 0)
        names.setSpacing(0)
        names.addWidget(name)
        captured = CapturedPieces(self.c.settings)
        names.addWidget(captured)
        row.addWidget(avatar)
        row.addLayout(names, 1)
        row.addWidget(clock)
        return avatar, name, clock, captured, wrap

    def reset(self):
        """Xóa trắng biên bản nước đi, khung chat, nhãn kết quả và gợi ý cũ trên bàn cờ."""
        self.moves.clear()
        self.chat.clear()
        self.result.hide()
        self.board.hint = ""

    def set_move_pairs(self, ply_map):
        """Hiển thị danh sách nước đi theo định dạng 2 cột chuẩn cờ vua (`1. e4       e5`)."""
        lines = []
        if ply_map:
            max_ply = max(ply_map)
            for move_no in range(1, (max_ply + 1) // 2 + 1):
                w_mv = ply_map.get(move_no * 2 - 1, "")
                b_mv = ply_map.get(move_no * 2, "")
                if b_mv:
                    lines.append(f"{move_no:>2}. {w_mv:<8} {b_mv}")
                elif w_mv:
                    lines.append(f"{move_no:>2}. {w_mv}")
        sb = self.moves.verticalScrollBar()
        at_bottom = sb.value() >= sb.maximum() - 4
        self.moves.setPlainText("\n".join(lines))
        if at_bottom:
            sb.setValue(sb.maximum())

    def update_controls(self):
        """Đồng bộ hiển thị và khả năng bấm của mọi nút/chat/shortcut theo chế độ hiện tại."""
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

        # Huy hiệu phân biệt rõ vai trò Khán giả hoặc Xem lại trên header.
        if watching:
            self.mode_tag.setText(c.settings.tr("Khán giả · Trực tiếp", "Spectator · Live"))
            self.mode_tag.show()
        elif replaying:
            self.mode_tag.setText(c.settings.tr("Xem lại ván đấu", "Replay"))
            self.mode_tag.show()
        else:
            self.mode_tag.hide()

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

        self.replay_slider.setVisible(replaying)
        self.replay_nav_row.setVisible(replaying)
        self.replay_prev_shortcut.setEnabled(replaying)
        self.replay_next_shortcut.setEnabled(replaying)
        self.replay_prev_btn.setToolTip(c.settings.tr("Nước trước (Phím ←)", "Previous move (←)"))
        self.replay_next_btn.setToolTip(c.settings.tr("Nước sau (Phím →)", "Next move (→)"))

        self.pgn_btn.setEnabled(c.room > 0)

        live_spec_chat = watching and not s.get("result")
        show_chat_section = watching or (not replaying and not is_ai)
        show_chat_input = live_spec_chat or (playing and not is_ai)
        if watching:
            self.chat_header.setText(c.settings.tr("Chat khán giả", "Spectator chat"))
        else:
            self.chat_header.setText(c.settings.tr("Chat trận đấu", "Match chat"))
        self.chat_section.setVisible(show_chat_section)
        self.chat_input_row.setVisible(show_chat_input)
        self.chat_input.setEnabled(show_chat_input)
        self.chat_send.setEnabled(show_chat_input)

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
        """Cập nhật nhãn vị trí nước đi và trạng thái bật/tắt của hai nút mũi tên phát lại."""
        self.replay_step_label.setText(f"{index} / {total}")
        self.replay_prev_btn.setEnabled(index > 0)
        self.replay_next_btn.setEnabled(index < total)
        self.replay_prev_btn.setToolTip(self.c.settings.tr("Nước trước (Phím ←)", "Previous move (←)"))
        self.replay_next_btn.setToolTip(self.c.settings.tr("Nước sau (Phím →)", "Next move (→)"))

    def set_state(self, state, interactive):
        """Đồng bộ trạng thái ván cờ mới từ máy chủ lên bàn cờ, EvalBar, nút điều khiển và đồng hồ."""
        self.state = dict(state)
        self.synced = time.monotonic()
        self.board.set_state(state, interactive)
        self.eval.cp = state.get("eval_cp", 0)
        self.eval.update()
        self.update_controls()
        self.update_names()
        self.tick()

    def update_names(self):
        """Cập nhật tên, ảnh đại diện chữ cái, chỉ báo lượt đi và quân đã ăn theo hướng lật bàn."""
        s = self.state
        w_lbl = self.c.settings.tr("Trắng", "White")
        b_lbl = self.c.settings.tr("Đen", "Black")
        white = s.get("white", w_lbl)
        black = s.get("black", b_lbl)
        top_user = white if self.board.flipped else black
        bot_user = black if self.board.flipped else white
        top_side = "white" if self.board.flipped else "black"
        bot_side = "black" if self.board.flipped else "white"
        turn = s.get("turn", "")
        running = (self.c.playing or self.c.watching) and not s.get("paused") and not s.get("terminal") and not s.get("result")

        self.title.setText(f"{white}  vs  {black}")
        self.top_avatar.setText(top_user[:1].upper() if top_user else "?")
        self.bottom_avatar.setText(bot_user[:1].upper() if bot_user else "?")
        self.top_name.setText(f"{top_user} · {w_lbl if self.board.flipped else b_lbl}")
        self.bottom_name.setText(f"{bot_user} · {b_lbl if self.board.flipped else w_lbl}")

        for lbl, side in ((self.top_name, top_side), (self.bottom_name, bot_side)):
            want = "playerNameActive" if (running and turn == side) else "playerName"
            if lbl.objectName() != want:
                lbl.setObjectName(want)
                lbl.style().unpolish(lbl)
                lbl.style().polish(lbl)

        self.eval.flipped = self.board.flipped
        self.eval.update()
        self.top_captured.pieces = self.c.captured["white" if self.board.flipped else "black"]
        self.bottom_captured.pieces = self.c.captured["black" if self.board.flipped else "white"]
        self.top_captured.update()
        self.bottom_captured.update()

    def tick(self):
        """Cập nhật đồng hồ mỗi 100ms; chỉ dùng màu đỏ khi đang tới lượt và còn dưới 30 giây."""
        for side, clock in [
            ("white", self.top_clock if self.board.flipped else self.bottom_clock),
            ("black", self.bottom_clock if self.board.flipped else self.top_clock),
        ]:
            running = (self.c.playing or self.c.watching) and not self.state.get("paused") and not self.state.get("terminal") and not self.state.get("result")
            active = running and self.state.get("turn") == side
            ms = self.state.get(side + "_time_ms", 0)
            untimed = self.state.get("time_control", "untimed") == "untimed"
            if not untimed and active:
                ms -= (time.monotonic() - self.synced) * 1000
            seconds = 0 if untimed else max(0, ceil(ms / 1000))
            if active and (not untimed) and seconds <= 30:
                want_role = "clockLow"
            elif active:
                want_role = "clockActive"
            else:
                want_role = "clockIdle"
            if clock.objectName() != want_role:
                clock.setObjectName(want_role)
                clock.style().unpolish(clock)
                clock.style().polish(clock)
            clock.setText("∞" if untimed else f"{seconds // 60:02}:{seconds % 60:02}")

    def flip(self):
        """Đảo chiều nhìn bàn cờ giữa góc nhìn Trắng và Đen."""
        self.board.set_orientation(not self.board.flipped)
        self.update_names()

    def send_chat(self):
        """Gửi nội dung trò chuyện tới kênh trận đấu hoặc kênh khán giả tùy vai trò hiện tại."""
        text = self.chat_input.text().strip()
        if text and self.chat_input.isEnabled():
            self.c.send("CHAT", room_id=self.c.room,
                        channel="spectator" if self.c.watching else "match", text=text)
            self.chat_input.clear()

    def resizeEvent(self, event):
        """Ẩn bớt nhãn phụ trên header khi cửa sổ rất hẹp (< 780px) để không cắt nút thoát."""
        super().resizeEvent(event)
        # Ẩn bớt nhãn phụ trên header khi cửa sổ hẹp để không cắt nút thoát hoặc gãy dòng.
        compact = self.width() < 860
        self.theme_btn.setVisible(not compact)
        self.settings_btn.setVisible(not compact)
