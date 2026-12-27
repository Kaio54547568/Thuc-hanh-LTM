"""Kaio Material 3 focused match & replay workspace."""
import time
from math import ceil
from PySide6.QtCore import Qt, QTimer
from PySide6.QtWidgets import (
    QWidget, QHBoxLayout, QVBoxLayout, QGridLayout, QPlainTextEdit,
    QLineEdit, QMenu, QSplitter, QSlider,
)
from desktop.widgets.common import AmbientBackdrop, card, avatar_circle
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
        self.music_btn = c.btn("Nhạc: Bật", "Music: On", c.toggle_music)
        header.addWidget(self.music_btn)
        header.addWidget(c.btn("Sáng / Tối", "Theme", c.toggle_appearance))
        header.addWidget(c.btn("Cài đặt", "Settings", c.open_settings))
        header.addWidget(c.btn("Thoát trận", "Leave match", c.leave_match, role="danger"))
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

        side.addWidget(c.lab("CHAT TRẬN ĐẤU", "MATCH CHAT", "eyebrow"))
        self.chat = QPlainTextEdit()
        self.chat.setReadOnly(True)
        side.addWidget(self.chat, 4)
        chatrow = QHBoxLayout()
        chatrow.setSpacing(8)
        self.chat_input = QLineEdit()
        self.chat_input.setMaxLength(500)
        self.chat_input.setPlaceholderText("Aa")
        self.chat_input.returnPressed.connect(self.send_chat)
        chatrow.addWidget(self.chat_input, 1)
        chatrow.addWidget(c.btn("Gửi", "Send", self.send_chat, role="tonal"))
        side.addLayout(chatrow)

        grid = QGridLayout()
        grid.setSpacing(8)
        self.resign = c.btn("Đầu hàng", "Resign", c.resign, role="danger")
        self.draw = c.btn("Hòa", "Draw", lambda: c.send("DRAW_OFFER", room_id=c.room))
        grid.addWidget(self.resign, 0, 0)
        grid.addWidget(self.draw, 0, 1)
        grid.addWidget(c.btn("Lật bàn", "Flip board", self.flip), 1, 0)
        grid.addWidget(c.btn("PGN", "PGN", lambda: c.send("EXPORT_PGN", game_id=c.room)), 1, 1)
        side.addLayout(grid)

        self.options = c.btn("Tùy chọn", "Options", role="tonal")
        self.menu = QMenu(self.options)
        for vi, en, cmd in [
            ("Tạm dừng", "Pause", "PAUSE_REQ"),
            ("Tiếp tục", "Resume", "RESUME_GAME"),
            ("Đấu lại", "Rematch", "REMATCH_REQ"),
            ("Gợi ý", "Hint", "HINT"),
        ]:
            action = self.menu.addAction(c.settings.tr(vi, en))
            c.translations.append((action, vi, en))
            action.triggered.connect(lambda checked=False, kind=cmd: c.send(kind, room_id=c.room))
        self.options.setMenu(self.menu)
        side.addWidget(self.options)

        split.addWidget(sidebar)
        split.setSizes([850, 390])
        split.setStretchFactor(0, 7)
        split.setStretchFactor(1, 3)

        self.state = {}
        self.synced = time.monotonic()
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

    def set_state(self, state, interactive):
        self.state = dict(state)
        self.synced = time.monotonic()
        self.board.set_state(state, interactive)
        self.eval.cp = state.get("eval_cp", 0)
        self.eval.update()
        self.resign.setEnabled(self.c.playing and not self.c.watching)
        self.draw.setEnabled(self.c.playing and not self.c.watching)
        self.options.setEnabled(not self.c.watching and not self.c.replaying)
        self.chat_input.setEnabled(not self.c.replaying)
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
            active = self.c.playing and not self.state.get("paused") and self.state.get("turn") == side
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
        if text and not self.c.replaying:
            self.c.send("CHAT", room_id=self.c.room,
                        channel="spectator" if self.c.watching else "match", text=text)
            self.chat_input.clear()
