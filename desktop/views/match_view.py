"""Kaio Material 3 focused match & replay workspace."""
import time
from math import ceil
from PySide6.QtCore import Qt, QTimer
from PySide6.QtWidgets import (
    QWidget, QHBoxLayout, QVBoxLayout, QPlainTextEdit,
    QLineEdit, QSplitter, QSlider,
)
from desktop.widgets.common import AmbientBackdrop, card, avatar_circle, label, button
from desktop.widgets.board_2d import Board2D
from desktop.widgets.eval_bar import EvalBar
from desktop.widgets.captured_pieces import CapturedPieces


class BoardStage(QWidget):
    """Keep the evaluation rail next to the actual square at every window size."""
    def __init__(self, board, evaluation):
        super().__init__()
        self.board, self.evaluation = board, evaluation
        board.setParent(self)
        evaluation.setParent(self)
        self.setMinimumSize(320, 280)

    def resizeEvent(self, _):
        side = min(self.width() - 40, self.height())
        x, y = (self.width() - side - 40) // 2, (self.height() - side) // 2
        self.evaluation.setGeometry(x, y, 30, side)
        self.board.setGeometry(x + 40, y, side, side)


class MatchView(AmbientBackdrop):
    def __init__(self, c):
        super().__init__(c.settings)
        self.c = c
        root = QVBoxLayout(self)
        root.setContentsMargins(24, 18, 24, 20)
        root.setSpacing(14)

        # Clean Kaio top bar with minimal actions.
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
        self.replay_slider.hide()
        self.replay_slider.valueChanged.connect(c.replay_at)
        side.addWidget(self.replay_slider)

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

        self.state = {}
        self.synced = time.monotonic()
        self.update_controls()
        self.timer = QTimer(self)
        self.timer.timeout.connect(self.tick)
        self.timer.start(100)

    def player_strip(self):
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
        self.moves.clear()
        self.chat.clear()
        self.result.hide()
        self.board.hint = ""

    def update_controls(self):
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

        self.pgn_btn.setEnabled(c.room > 0)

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

    def set_state(self, state, interactive):
        self.state = dict(state)
        self.synced = time.monotonic()
        self.board.set_state(state, interactive)
        self.eval.cp = state.get("eval_cp", 0)
        self.eval.update()
        self.update_controls()
        self.update_names()
        self.tick()

    def update_names(self):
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
        for side, clock in [
            ("white", self.top_clock if self.board.flipped else self.bottom_clock),
            ("black", self.bottom_clock if self.board.flipped else self.top_clock),
        ]:
            running = (self.c.playing or self.c.watching) and not self.state.get("paused") and not self.state.get("terminal") and not self.state.get("result")
            active = running and self.state.get("turn") == side
            want_role = "clockActive" if active else "clockIdle"
            if clock.objectName() != want_role:
                clock.setObjectName(want_role)
                clock.style().unpolish(clock)
                clock.style().polish(clock)
            ms = self.state.get(side + "_time_ms", 0)
            if self.state.get("time_control", "untimed") == "untimed":
                clock.setText("∞")
                continue
            if active:
                ms -= (time.monotonic() - self.synced) * 1000
            seconds = max(0, ceil(ms / 1000))
            clock.setText(f"{seconds // 60:02}:{seconds % 60:02}")

    def flip(self):
        self.board.set_orientation(not self.board.flipped)
        self.update_names()

    def send_chat(self):
        text = self.chat_input.text().strip()
        if text and self.chat_input.isEnabled():
            self.c.send("CHAT", room_id=self.c.room,
                        channel="spectator" if self.c.watching else "match", text=text)
            self.chat_input.clear()
