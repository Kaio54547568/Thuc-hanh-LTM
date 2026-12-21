"""Lobby navigation and all non-match controls, separated from focused play."""
from PySide6.QtCore import Qt
from PySide6.QtWidgets import (QWidget, QHBoxLayout, QVBoxLayout, QListWidget, QLineEdit,
    QStackedWidget, QFormLayout, QSpinBox, QCheckBox, QPlainTextEdit, QScrollArea)
from desktop.widgets.common import card, combo


TIME_CONTROLS = (("10+0", 10), ("20+0", 20), ("30+0", 30))


class LobbyView(QWidget):
    def __init__(self, c):
        super().__init__()
        self.c = c
        self.setObjectName("page")
        root = QHBoxLayout(self)
        root.setContentsMargins(24, 24, 24, 24)
        root.setSpacing(24)
        nav, rail = card()
        nav.setFixedWidth(230)
        rail.addWidget(c.lab("CỜ VUA\nMẠNG", "NETWORK\nCHESS", "title"))
        self.identity = c.lab("", "", "badge")
        rail.addWidget(self.identity)
        self.ping = c.lab("RTT TCP · — ms", "RTT TCP · — ms", "subtitle")
        rail.addWidget(self.ping)
        self.pages = QStackedWidget()
        for index, (vi, en) in enumerate([("Sàn đấu", "Arena"), ("Đấu AI", "Play AI"),
            ("Hồ sơ & Xem lại", "Profile & Replay"), ("Xem Live & Giải đấu", "Live & Tournaments")]):
            rail.addWidget(c.btn(vi, en, lambda checked=False, i=index: self.navigate(i)))
        rail.addStretch()
        rail.addWidget(c.btn("Cài đặt", "Settings", c.open_settings))
        rail.addWidget(c.btn("Đổi ngôn ngữ · VI/EN", "Language · VI/EN", c.toggle_language))
        rail.addWidget(c.btn("Ngắt kết nối", "Sign out", c.disconnect))
        root.addWidget(nav)
        root.addWidget(self.pages, 1)
        self.build_arena()
        self.build_ai()
        self.build_profile()
        self.build_live()
        c.settings.changed.connect(self.retranslate_time_controls)

    def time_control_label(self, control):
        for value, minutes in TIME_CONTROLS:
            if value == control:
                return self.c.settings.tr(f"{minutes} phút", f"{minutes} min")
        if control == "untimed":
            return self.c.settings.tr("Không giới hạn", "Untimed")
        return control

    def time_control_combo(self):
        return combo([(self.time_control_label(value), value) for value, _ in TIME_CONTROLS])

    def retranslate_time_controls(self):
        for selector in (self.tc, self.ai_tc, self.t_tc):
            for index, (value, _) in enumerate(TIME_CONTROLS):
                selector.setItemText(index, self.time_control_label(value))

    def page(self, vi, en, sub_vi, sub_en):
        panel = QWidget()
        layout = QVBoxLayout(panel)
        layout.setContentsMargins(0, 4, 0, 0)
        layout.setSpacing(18)
        layout.addWidget(self.c.lab(vi, en, "title"))
        layout.addWidget(self.c.lab(sub_vi, sub_en, "subtitle"))
        self.pages.addWidget(panel)
        return layout

    def build_arena(self):
        c = self.c
        layout = self.page("Sàn đấu", "Arena", "Chọn đối thủ. Bắt đầu một ván cờ hay.", "Find a player. Make a great game.")
        columns = QHBoxLayout()
        left, ll = card()
        ll.addWidget(c.lab("NGƯỜI CHƠI TRỰC TUYẾN", "ONLINE PLAYERS"))
        self.players = QListWidget()
        self.players.itemClicked.connect(lambda item: self.target.setText(item.data(Qt.UserRole)))
        ll.addWidget(self.players, 1)
        ll.addWidget(c.btn("Làm mới", "Refresh", lambda: c.send("LIST")))
        columns.addWidget(left, 6)
        right, rr = card()
        rr.addWidget(c.lab("Tạo thách đấu", "Challenge a friend", "title"))
        self.target = QLineEdit()
        self.target.setPlaceholderText("Username")
        self.tc = self.time_control_combo()
        self.fen = QLineEdit()
        self.fen.setPlaceholderText("FEN (optional)")
        rr.addWidget(self.target)
        rr.addWidget(c.lab("Thời gian mỗi bên", "Time per player"))
        rr.addWidget(self.tc)
        rr.addWidget(self.fen)
        self.challenge_button = c.btn("Thách đấu", "Challenge", self.challenge, True)
        rr.addWidget(self.challenge_button)
        rr.addWidget(c.btn("Tìm trận theo Elo", "Find rated match", lambda: c.send("MATCHMAKE_JOIN", time_control=self.tc.currentData())))
        rr.addWidget(c.btn("Hủy tìm trận", "Cancel matchmaking", lambda: c.send("MATCHMAKE_CANCEL")))
        rr.addWidget(c.lab("Lời mời đang chờ", "Incoming challenges"))
        self.invites = QListWidget()
        rr.addWidget(self.invites, 1)
        actions = QHBoxLayout()
        actions.addWidget(c.btn("Chấp nhận", "Accept", lambda: self.respond_invite("ACCEPT"), True))
        actions.addWidget(c.btn("Từ chối", "Decline", lambda: self.respond_invite("DECLINE")))
        rr.addLayout(actions)
        columns.addWidget(right, 5)
        layout.addLayout(columns, 1)

    def build_ai(self):
        c = self.c
        layout = self.page("Luyện tập cùng AI", "Play the computer", "Thử chiến thuật mới, theo nhịp của bạn.", "Explore new ideas, at your own pace.")
        panel, form = card()
        panel.setMaximumWidth(650)
        self.difficulty = combo([("Easy", "easy"), ("Medium", "medium"), ("Hard", "hard")])
        self.difficulty.setCurrentIndex(1)
        self.color = combo([("White", "white"), ("Black", "black"), ("Random", "random")])
        form.addWidget(c.lab("Độ khó", "Difficulty"))
        form.addWidget(self.difficulty)
        form.addWidget(c.lab("Màu quân", "Your pieces"))
        form.addWidget(self.color)
        form.addWidget(c.lab("Thời gian mỗi bên", "Time per player"))
        self.ai_tc = self.time_control_combo()
        form.addWidget(self.ai_tc)
        form.addWidget(c.lab("Thế cờ FEN dùng lựa chọn tại Sàn đấu.", "The FEN position follows your Arena selection.", "subtitle"))
        self.ai_start_button = c.btn("Bắt đầu ván mới", "Start a game", self.start_ai, True)
        form.addWidget(self.ai_start_button)
        layout.addWidget(panel)
        layout.addStretch()

    def build_profile(self):
        c = self.c
        layout = self.page("Hồ sơ & Xem lại", "Profile & Replay", "Nhìn lại từng nước đi, tiến bộ mỗi ngày.", "Every game is a lesson.")
        row = QHBoxLayout()
        self.profile_name = QLineEdit()
        self.profile_name.setPlaceholderText("Username")
        row.addWidget(self.profile_name)
        row.addWidget(c.btn("Xem hồ sơ", "Load profile", self.load_profile, True))
        row.addWidget(c.btn("Bảng xếp hạng", "Leaderboard", lambda: c.send("LEADERBOARD", limit=20)))
        layout.addLayout(row)
        self.profile = c.lab("", "", "badge")
        layout.addWidget(self.profile)
        self.history = QListWidget()
        self.history.itemDoubleClicked.connect(lambda item: c.send("REPLAY", game_id=item.data(Qt.UserRole)))
        layout.addWidget(self.history, 1)
        layout.addWidget(c.lab("Nhấp đúp một ván để xem lại.", "Double-click a game to replay.", "subtitle"))

    def build_live(self):
        c = self.c
        layout = self.page("Xem Live & Giải đấu", "Live & Tournaments", "Theo dõi bàn cờ trực tiếp qua UDP.", "Follow live boards over UDP.")
        row = QHBoxLayout()
        row.addWidget(c.btn("Làm mới phòng", "Refresh rooms", lambda: c.send("LIST_ROOMS")))
        row.addWidget(c.btn("Danh sách giải đấu", "Refresh tournaments", lambda: c.send("TOURNAMENT_LIST")))
        layout.addLayout(row)
        self.rooms = QListWidget()
        self.rooms.itemDoubleClicked.connect(lambda item: c.send("WATCH_JOIN", room_id=item.data(Qt.UserRole)))
        layout.addWidget(self.rooms, 1)
        self.tournaments = QListWidget()
        layout.addWidget(self.tournaments, 1)
        row = QHBoxLayout()
        for vi, en, command in [("Tham gia", "Join", "TOURNAMENT_JOIN"), ("Rời giải", "Leave", "TOURNAMENT_LEAVE"), ("Bắt đầu giải", "Start", "TOURNAMENT_START")]:
            row.addWidget(c.btn(vi, en, lambda checked=False, cmd=command: self.tournament_action(cmd)))
        layout.addLayout(row)
        row = QHBoxLayout()
        self.t_name = QLineEdit("Friendly Cup")
        self.t_size = combo([("4 players", 4), ("8 players", 8)])
        self.t_tc = self.time_control_combo()
        self.fill_ai = QCheckBox("Fill AI")
        row.addWidget(self.t_name)
        row.addWidget(self.t_size)
        row.addWidget(c.lab("Giờ mỗi bên", "Time per player"))
        row.addWidget(self.t_tc)
        row.addWidget(self.fill_ai)
        row.addWidget(c.btn("Tạo giải", "Create", lambda: c.send("TOURNAMENT_CREATE", name=self.t_name.text(), max_players=self.t_size.currentData(), time_control=self.t_tc.currentData(), fill_ai=self.fill_ai.isChecked())))
        layout.addLayout(row)
        self.bracket = QPlainTextEdit()
        self.bracket.setReadOnly(True)
        self.bracket.setMaximumHeight(130)
        layout.addWidget(self.bracket)

    def navigate(self, index):
        self.pages.setCurrentIndex(index)
        if index == 2:
            self.load_profile()
        if index == 3:
            self.c.send("LIST_ROOMS")
            self.c.send("TOURNAMENT_LIST")

    def load_profile(self):
        name = self.profile_name.text().strip() or self.c.username
        self.c.send("PROFILE", username=name)
        self.c.send("HISTORY", username=name, page=1, limit=50)

    def challenge(self):
        self.c.send("CHALLENGE", target=self.target.text().strip(),
                    time_control=self.tc.currentData(), fen=self.fen.text().strip())

    def start_ai(self):
        self.c.send("AI_START", difficulty=self.difficulty.currentData(), color=self.color.currentData(),
                    time_control=self.ai_tc.currentData(), fen=self.fen.text().strip())

    def respond_invite(self, kind):
        item = self.invites.currentItem()
        if item:
            self.c.send(kind, invite_id=item.data(Qt.UserRole))

    def tournament_action(self, kind):
        item = self.tournaments.currentItem()
        if item:
            self.c.send(kind, tournament_id=item.data(Qt.UserRole))
