"""Kaio Material 3 Lobby navigation rail and non-match workspace."""
from PySide6.QtCore import Qt
from PySide6.QtWidgets import (
    QWidget, QHBoxLayout, QVBoxLayout, QListWidget, QLineEdit,
    QStackedWidget, QCheckBox, QPlainTextEdit, QTableWidget, QHeaderView, QAbstractItemView,
)
from desktop.widgets.common import AmbientBackdrop, card, combo, avatar_circle
from desktop.widgets.elo_chart import EloChart

TIME_CONTROLS = (
    ("10+0", 10, 0),
    ("20+0", 20, 0),
    ("30+0", 30, 0),
    ("3+2", 3, 2),
    ("1+0", 1, 0),
    ("untimed", 0, 0),
)

FEN_PRESETS = (
    ("Bàn cờ chuẩn", "Standard start", ""),
    ("Phong cấp tốt (a7-a8)", "Pawn promotion (a7-a8)", "7k/P7/8/8/8/8/7p/7K w - - 0 1"),
    ("Chiếu hết 1 nước (Qxf7#)", "Mate in 1 (Qxf7#)", "r1bqkb1r/pppp1ppp/2n2n2/4p2Q/2B1P3/8/PPPP1PPP/RNB1K1NR w KQkq - 4 4"),
    ("Bắt tốt qua đường (e5xf6)", "En passant (e5xf6)", "rnbqkbnr/ppp1p1pp/8/3pPp2/8/8/PPPP1PPP/RNBQKBNR w KQkq f6 0 3"),
)


class LobbyView(AmbientBackdrop):
    def __init__(self, c):
        super().__init__(c.settings)
        self.c = c
        root = QHBoxLayout(self)
        root.setContentsMargins(24, 24, 24, 24)
        root.setSpacing(24)

        # Kaio Glass Navigation Rail (the single subtle floating chrome on Lobby).
        nav, rail = card(floating=False, role="navRail", padding=20, spacing=10)
        nav.setFixedWidth(256)
        rail.addWidget(c.lab("CHESS NETWORK LAB", "CHESS NETWORK LAB", "eyebrow"))
        rail.addWidget(c.lab("Cờ Vua Mạng", "Network Chess", "title"))

        me_row = QHBoxLayout()
        me_row.setSpacing(10)
        self.avatar = avatar_circle("?", 38)
        me_row.addWidget(self.avatar)
        self.identity = c.lab("", "", "badge")
        me_row.addWidget(self.identity, 1)
        rail.addLayout(me_row)

        self.ping = c.lab("RTT TCP · — ms", "RTT TCP · — ms", "rttGood")
        rail.addWidget(self.ping)
        rail.addSpacing(8)

        self.pages = QStackedWidget()
        self.nav_buttons = []
        for index, (vi, en) in enumerate([
            ("Sàn đấu", "Arena"),
            ("Đấu AI", "Play AI"),
            ("Hồ sơ && Xem lại", "Profile && Replay"),
            ("Xem Live && Giải đấu", "Live && Tournaments"),
            ("Bảng xếp hạng", "Leaderboard"),
        ]):
            btn = c.btn(vi, en, lambda checked=False, i=index: self.navigate(i), role="navItem")
            self.nav_buttons.append(btn)
            rail.addWidget(btn)

        rail.addStretch()
        audio_row = QHBoxLayout()
        audio_row.setSpacing(8)
        self.music_btn = c.btn("Nhạc: Bật", "BGM: On", c.toggle_music)
        self.sound_btn = c.btn("Tiếng: Bật", "SFX: On", c.toggle_sound)
        audio_row.addWidget(self.music_btn, 1)
        audio_row.addWidget(self.sound_btn, 1)
        rail.addLayout(audio_row)
        rail.addWidget(c.btn("Thống kê server", "Server stats", lambda: c.send("SERVER_STATS")))
        quick_row = QHBoxLayout()
        quick_row.setSpacing(8)
        quick_row.addWidget(c.btn("Sáng / Tối", "Theme", c.toggle_appearance), 1)
        quick_row.addWidget(c.btn("Cài đặt", "Settings", c.open_settings), 1)
        rail.addLayout(quick_row)
        rail.addWidget(c.btn("Ngắt kết nối", "Sign out", c.disconnect, role="danger"))

        root.addWidget(nav)
        root.addWidget(self.pages, 1)

        self.build_arena()
        self.build_ai()
        self.build_profile()
        self.build_live()
        self.build_leaderboard()
        self._set_active_nav(0)
        c.settings.changed.connect(self.retranslate_time_controls)

    def _set_active_nav(self, active_index):
        for i, btn in enumerate(self.nav_buttons):
            btn.setProperty("active", i == active_index)
            btn.style().unpolish(btn)
            btn.style().polish(btn)

    def time_control_label(self, control):
        for value, minutes, inc in TIME_CONTROLS:
            if value == control:
                if minutes == 0:
                    return self.c.settings.tr("Không giới hạn", "Untimed")
                if inc > 0:
                    return self.c.settings.tr(f"{minutes} phút +{inc}s", f"{minutes} min +{inc}s")
                return self.c.settings.tr(f"{minutes} phút", f"{minutes} min")
        if control == "untimed":
            return self.c.settings.tr("Không giới hạn", "Untimed")
        return control

    def time_control_combo(self):
        return combo([(self.time_control_label(value), value) for value, _, _ in TIME_CONTROLS])

    def retranslate_time_controls(self):
        for selector in (self.tc, self.ai_tc, self.t_tc):
            for index, (value, _, _) in enumerate(TIME_CONTROLS):
                selector.setItemText(index, self.time_control_label(value))
        for index, (vi, en, _) in enumerate(FEN_PRESETS):
            self.fen_preset.setItemText(index, self.c.settings.tr(vi, en))

    def page(self, eyebrow_vi, eyebrow_en, vi, en, sub_vi, sub_en):
        panel = QWidget()
        layout = QVBoxLayout(panel)
        layout.setContentsMargins(0, 4, 0, 0)
        layout.setSpacing(14)
        layout.addWidget(self.c.lab(eyebrow_vi, eyebrow_en, "eyebrow"))
        layout.addWidget(self.c.lab(vi, en, "title"))
        layout.addWidget(self.c.lab(sub_vi, sub_en, "subtitle"))
        self.pages.addWidget(panel)
        return layout

    def build_arena(self):
        c = self.c
        layout = self.page(
            "TRỰC TUYẾN · TCP :5555", "ONLINE · TCP :5555",
            "Sàn đấu", "Arena",
            "Chọn đối thủ đang sẵn sàng, ghép trận theo Elo hoặc xử lý hàng đợi lời mời.",
            "Pick an online player, queue rated matchmaking, or choose from incoming invites.",
        )
        columns = QHBoxLayout()
        columns.setSpacing(20)

        left, ll = card(floating=False, padding=22, spacing=12)
        ll.addWidget(c.lab("NGƯỜI CHƠI TRỰC TUYẾN", "ONLINE PLAYERS", "eyebrow"))
        self.players = QListWidget()
        self.players.itemClicked.connect(lambda item: self.target.setText(item.data(Qt.UserRole)))
        ll.addWidget(self.players, 1)
        ll.addWidget(c.btn("Làm mới danh sách", "Refresh players", lambda: c.send("LIST")))
        columns.addWidget(left, 6)

        right, rr = card(floating=True, padding=22, spacing=10)
        rr.addWidget(c.lab("THÁCH ĐẤU 1–1", "1V1 CHALLENGE", "eyebrow"))
        rr.addWidget(c.lab("Tạo thách đấu", "Challenge a friend", "section"))
        self.target = QLineEdit()
        self.target.setPlaceholderText("Username")
        self.tc = self.time_control_combo()
        self.fen_preset = combo([(c.settings.tr(vi, en), fen) for vi, en, fen in FEN_PRESETS])
        self.fen = QLineEdit()
        self.fen.setPlaceholderText("FEN (optional)")
        self.fen_preset.currentIndexChanged.connect(lambda: self.fen.setText(self.fen_preset.currentData() or ""))

        rr.addWidget(self.target)
        rr.addWidget(c.lab("Thời gian mỗi bên", "Time per player"))
        rr.addWidget(self.tc)
        rr.addWidget(c.lab("Thế cờ mẫu / Custom FEN", "FEN preset / Custom"))
        rr.addWidget(self.fen_preset)
        rr.addWidget(self.fen)

        self.challenge_button = c.btn("Thách đấu", "Challenge", self.challenge, primary=True)
        rr.addWidget(self.challenge_button)

        mm_row = QHBoxLayout()
        mm_row.setSpacing(8)
        mm_row.addWidget(c.btn("Tìm trận theo Elo", "Find rated match",
                               lambda: c.send("MATCHMAKE_JOIN", time_control=self.tc.currentData()), role="tonal"), 1)
        mm_row.addWidget(c.btn("Hủy tìm", "Cancel", lambda: c.send("MATCHMAKE_CANCEL")))
        rr.addLayout(mm_row)

        rr.addSpacing(4)
        rr.addWidget(c.lab("HÀNG ĐỢI LỜI MỜI", "INCOMING CHALLENGES", "eyebrow"))
        self.invites = QListWidget()
        rr.addWidget(self.invites, 1)
        actions = QHBoxLayout()
        actions.setSpacing(8)
        actions.addWidget(c.btn("Chấp nhận", "Accept", lambda: self.respond_invite("ACCEPT"), role="tonal"), 1)
        actions.addWidget(c.btn("Từ chối", "Decline", lambda: self.respond_invite("DECLINE")), 1)
        rr.addLayout(actions)

        columns.addWidget(right, 5)
        layout.addLayout(columns, 1)

    def build_ai(self):
        c = self.c
        layout = self.page(
            "LUỒNG NỀN PTHREAD · ALPHA-BETA", "PTHREAD WORKER · ALPHA-BETA",
            "Luyện tập cùng AI", "Play the computer",
            "AI tính toán trên luồng nền riêng nên không làm chậm các ván PvP khác.",
            "AI searches on a background pthread worker without blocking active PvP matches.",
        )
        panel, form = card(floating=True, padding=26, spacing=12)
        panel.setMaximumWidth(640)
        self.difficulty = combo([("Easy · Depth 1", "easy"), ("Medium · Depth 2", "medium"), ("Hard · Depth 3", "hard")])
        self.difficulty.setCurrentIndex(1)
        self.color = combo([("Trắng (White)", "white"), ("Đen (Black)", "black"), ("Ngẫu nhiên (Random)", "random")])
        form.addWidget(c.lab("Độ khó", "Difficulty"))
        form.addWidget(self.difficulty)
        form.addWidget(c.lab("Màu quân", "Your pieces"))
        form.addWidget(self.color)
        form.addWidget(c.lab("Thời gian mỗi bên", "Time per player"))
        self.ai_tc = self.time_control_combo()
        form.addWidget(self.ai_tc)
        form.addWidget(c.lab("Thế cờ FEN dùng lựa chọn tại Sàn đấu.", "The FEN position follows your Arena selection.", "subtitle"))
        form.addSpacing(4)
        self.ai_start_button = c.btn("Bắt đầu ván mới", "Start a game", self.start_ai, primary=True)
        form.addWidget(self.ai_start_button)
        layout.addWidget(panel)
        layout.addStretch()

    def build_profile(self):
        c = self.c
        layout = self.page(
            "THỐNG KÊ ELO & PHÁT LẠI", "ELO STATS & REPLAY",
            "Hồ sơ & Xem lại", "Profile & Replay",
            "Theo dõi biến động Elo và nhấp đúp một ván để phát lại từng nước đi.",
            "Track your Elo progression and double-click any match to replay move by move.",
        )
        panel, box = card(floating=False, padding=22, spacing=12)
        row = QHBoxLayout()
        row.setSpacing(10)
        self.profile_name = QLineEdit()
        self.profile_name.setPlaceholderText("Username")
        row.addWidget(self.profile_name, 1)
        row.addWidget(c.btn("Xem hồ sơ", "Load profile", self.load_profile, primary=True))
        row.addWidget(c.btn("Bảng xếp hạng", "Leaderboard", lambda: self.navigate(4), role="tonal"))
        box.addLayout(row)

        self.profile = c.lab("", "", "badge")
        box.addWidget(self.profile)
        self.elo_chart = EloChart(c.settings)
        box.addWidget(self.elo_chart)
        self.elo_trail = c.lab("", "", "subtitle")
        box.addWidget(self.elo_trail)
        self.history = QListWidget()
        self.history.itemDoubleClicked.connect(lambda item: c.send("REPLAY", game_id=item.data(Qt.UserRole)))
        box.addWidget(self.history, 1)
        box.addWidget(c.lab("Nhấp đúp một ván để xem lại.", "Double-click a game to replay.", "subtitle"))
        layout.addWidget(panel, 1)

    def build_live(self):
        c = self.c
        layout = self.page(
            "KÊNH UDP :5556 & GIẢI ĐẤU", "UDP :5556 & KNOCKOUT",
            "Xem Live & Giải đấu", "Live & Tournaments",
            "Nhấp đúp phòng đang đấu để theo dõi qua UDP (≤ 1400B, kiểm tra seq) hoặc tạo giải Knockout.",
            "Double-click a live room to spectate over UDP (<=1400B, ordered seq) or run a Knockout cup.",
        )
        cols = QHBoxLayout()
        cols.setSpacing(20)

        left, ll = card(floating=False, padding=22, spacing=12)
        ll.addWidget(c.lab("PHÒNG ĐANG ĐẤU (UDP LIVE)", "LIVE ROOMS (UDP)", "eyebrow"))
        ll.addWidget(c.btn("Làm mới phòng", "Refresh rooms", lambda: c.send("LIST_ROOMS"), role="tonal"))
        self.rooms = QListWidget()
        self.rooms.itemDoubleClicked.connect(lambda item: c.send("WATCH_JOIN", room_id=item.data(Qt.UserRole)))
        ll.addWidget(self.rooms, 1)
        cols.addWidget(left, 5)

        right, rr = card(floating=False, padding=22, spacing=10)
        rr.addWidget(c.lab("GIẢI ĐẤU KNOCKOUT", "KNOCKOUT TOURNAMENTS", "eyebrow"))
        rr.addWidget(c.btn("Danh sách giải đấu", "Refresh tournaments", lambda: c.send("TOURNAMENT_LIST")))
        self.tournaments = QListWidget()
        rr.addWidget(self.tournaments, 1)
        row = QHBoxLayout()
        row.setSpacing(8)
        for vi, en, command in [("Tham gia", "Join", "TOURNAMENT_JOIN"),
                                ("Rời giải", "Leave", "TOURNAMENT_LEAVE"),
                                ("Bắt đầu giải", "Start", "TOURNAMENT_START")]:
            row.addWidget(c.btn(vi, en, lambda checked=False, cmd=command: self.tournament_action(cmd)), 1)
        rr.addLayout(row)

        create_row = QHBoxLayout()
        create_row.setSpacing(8)
        self.t_name = QLineEdit("Friendly Cup")
        self.t_size = combo([("4 players", 4), ("8 players", 8)])
        self.t_tc = self.time_control_combo()
        self.fill_ai = QCheckBox("Fill AI")
        create_row.addWidget(self.t_name, 2)
        create_row.addWidget(self.t_size, 1)
        create_row.addWidget(self.t_tc, 1)
        create_row.addWidget(self.fill_ai)
        create_row.addWidget(c.btn(
            "Tạo giải", "Create",
            lambda: c.send("TOURNAMENT_CREATE", name=self.t_name.text(),
                           max_players=self.t_size.currentData(),
                           time_control=self.t_tc.currentData(),
                           fill_ai=self.fill_ai.isChecked()),
            primary=True,
        ))
        rr.addLayout(create_row)

        self.bracket = QPlainTextEdit()
        self.bracket.setReadOnly(True)
        self.bracket.setMaximumHeight(130)
        rr.addWidget(self.bracket)
        cols.addWidget(right, 6)

        layout.addLayout(cols, 1)

    def build_leaderboard(self):
        c = self.c
        layout = self.page(
            "XẾP HẠNG ELO · K-FACTOR ĐỘNG", "ELO RANKINGS · DYNAMIC K-FACTOR",
            "Bảng xếp hạng", "Leaderboard",
            "Xếp hạng kỳ thủ theo Elo thực tế (K=32 <1600, K=24 <2000, K=16 ≥2000). Chọn một kỳ thủ để xem hồ sơ hoặc thách đấu.",
            "Live player rankings by Elo rating. Select any player to inspect profile or send a quick challenge.",
        )
        panel, box = card(floating=True, padding=22, spacing=12)
        top_row = QHBoxLayout()
        top_row.setSpacing(10)
        top_row.addWidget(c.btn("Làm mới bảng xếp hạng", "Refresh rankings",
                                lambda: c.send("LEADERBOARD", limit=50), primary=True))
        top_row.addWidget(c.btn("Xem hồ sơ đã chọn", "Inspect profile", self.inspect_lb_player, role="tonal"))
        top_row.addWidget(c.btn("Thách đấu ngay", "Quick challenge", self.challenge_lb_player))
        top_row.addStretch()
        box.addLayout(top_row)

        self.leaderboard_table = QTableWidget(0, 6)
        self.leaderboard_table.setAlternatingRowColors(True)
        self.leaderboard_table.setSelectionBehavior(QAbstractItemView.SelectRows)
        self.leaderboard_table.setSelectionMode(QAbstractItemView.SingleSelection)
        self.leaderboard_table.setEditTriggers(QAbstractItemView.NoEditTriggers)
        self.leaderboard_table.verticalHeader().setVisible(False)
        self.leaderboard_table.horizontalHeader().setStretchLastSection(True)
        self.leaderboard_table.horizontalHeader().setSectionResizeMode(1, QHeaderView.Stretch)
        self.leaderboard_table.setShowGrid(False)
        self.leaderboard_table.itemDoubleClicked.connect(lambda _: self.inspect_lb_player())
        box.addWidget(self.leaderboard_table, 1)
        layout.addWidget(panel, 1)
        self.update_leaderboard_headers()
        c.settings.changed.connect(self.update_leaderboard_headers)

    def update_leaderboard_headers(self):
        headers = (
            ["Hạng", "Kỳ thủ", "Huy hiệu", "Elo", "Thắng / Thua / Hòa", "Tỷ lệ thắng"]
            if self.c.settings.data["language"] == "vi"
            else ["Rank", "Player", "Tier", "Elo", "W / L / D", "Win Rate"]
        )
        self.leaderboard_table.setHorizontalHeaderLabels(headers)

    def selected_lb_username(self):
        row = self.leaderboard_table.currentRow()
        if row < 0:
            return ""
        item = self.leaderboard_table.item(row, 1)
        return item.text().strip() if item else ""

    def inspect_lb_player(self):
        name = self.selected_lb_username()
        if name:
            self.profile_name.setText(name)
            self.navigate(2)

    def challenge_lb_player(self):
        name = self.selected_lb_username()
        if name:
            self.target.setText(name)
            self.navigate(0)

    def navigate(self, index):
        self.pages.setCurrentIndex(index)
        self._set_active_nav(index)
        if index == 2:
            self.load_profile()
        if index == 3:
            self.c.send("LIST_ROOMS")
            self.c.send("TOURNAMENT_LIST")
        if index == 4:
            self.c.send("LEADERBOARD", limit=50)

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
