"""
lobby_view.py - Sảnh chờ điều hướng 5 tab PySide6 (phong cách Kaio Material 3)

Mục đích module:
    Cung cấp thanh điều hướng bên trái (navigation rail) và không gian làm việc
    cho mọi chức năng ngoài trận đấu trực tiếp của ứng dụng Chess Network Lab.

Luồng xử lý chính:
    1. Thanh điều hướng quản lý danh tính người chơi, độ trễ RTT TCP và nút
       chuyển đổi giữa 5 trang trong `QStackedWidget`:
       - Tab 0 — Sàn đấu (Arena): xem người chơi online, thách đấu 1–1, chọn
         Custom FEN, ghép trận theo Elo và xử lý hàng đợi lời mời.
       - Tab 1 — Đấu AI (Play AI): chọn độ khó, màu quân, thời gian và dùng lại
         thế cờ FEN đã chọn ở Sàn đấu để khởi chạy AI luồng nền `pthread`.
       - Tab 2 — Hồ sơ & Xem lại (Profile & Replay): tải thống kê Elo, vẽ biểu đồ
         `EloChart`, duyệt lịch sử và nhấp đúp ván để mở chế độ Replay.
       - Tab 3 — Xem Live & Giải đấu (Live & Tournaments): nhấp đúp phòng đang
         đấu để theo dõi qua kênh UDP (:5556) và tạo/tham gia/khởi chạy giải
         đấu Knockout.
       - Tab 4 — Bảng xếp hạng (Leaderboard): tải xếp hạng Elo động, xem nhanh
         hồ sơ hoặc chuyển sang tab Sàn đấu để thách đấu kỳ thủ đã chọn.
    2. Khi đổi tab qua `navigate()`, giao diện tự động gửi các bản tin làm mới
       dữ liệu tương ứng tới máy chủ qua TCP.
    3. Lắng nghe tín hiệu `c.settings.changed` để dịch lại nhãn thời gian, thế cờ
       mẫu và tiêu đề bảng xếp hạng khi người dùng đổi ngôn ngữ VI/EN.

Người phụ trách:
    Nguyễn Sĩ Lộc (STT 18 Giao diện người dùng PySide6: Đăng nhập, Sảnh, Trận đấu & Replay)
"""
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
    """Màn hình sảnh chính chứa thanh điều hướng trái và 5 trang chức năng."""

    def __init__(self, c):
        """Khởi tạo thanh điều hướng và xây dựng toàn bộ 5 tab của sảnh chờ.

        Args:
            c: Controller chính của ứng dụng, cung cấp `settings`, `username`,
                helper dựng widget và hàm gửi bản tin mạng `send`.
        """
        super().__init__(c.settings)
        self.c = c
        root = QHBoxLayout(self)
        root.setContentsMargins(24, 24, 24, 24)
        root.setSpacing(24)

        # Bước 1: Dựng thanh điều hướng dạng kính mờ (navigation rail) bên trái.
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

        # Bước 2: Tạo QStackedWidget và danh sách nút chuyển giữa 5 tab chức năng.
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

        # Bước 3: Thêm nhóm tiện ích nhanh (nhạc nền, thống kê server, giao diện, đăng xuất).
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

        # Bước 4: Khởi tạo nội dung từng tab theo đúng thứ tự chỉ số của nav_buttons.
        self.build_arena()
        self.build_ai()
        self.build_profile()
        self.build_live()
        self.build_leaderboard()
        self._set_active_nav(0)
        c.settings.changed.connect(self.retranslate_time_controls)

    def _set_active_nav(self, active_index):
        """Đánh dấu nút điều hướng đang chọn để Qt QSS áp dụng kiểu active.

        Lý do: Qt không tự đánh giá lại dynamic property trong QSS khi chỉ gọi
        `setProperty`, nên cần `unpolish` rồi `polish` lại từng nút.

        Args:
            active_index: Chỉ số tab hiện tại (0..4).
        """
        for i, btn in enumerate(self.nav_buttons):
            btn.setProperty("active", i == active_index)
            btn.style().unpolish(btn)
            btn.style().polish(btn)

    def time_control_label(self, control):
        """Chuyển mã kiểm soát thời gian giao thức (vd '3+2') sang nhãn song ngữ.

        Args:
            control: Chuỗi mã thời gian trong `TIME_CONTROLS` hoặc mã tùy chỉnh.

        Returns:
            Chuỗi nhãn đã bản địa hóa theo ngôn ngữ hiện tại.
        """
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
        """Tạo hộp chọn (`QComboBox`) chứa danh sách mức thời gian chuẩn.

        Returns:
            QComboBox với nhãn hiển thị đã dịch và `userData` là mã giao thức.
        """
        return combo([(self.time_control_label(value), value) for value, _, _ in TIME_CONTROLS])

    def retranslate_time_controls(self):
        """Cập nhật lại nhãn các hộp chọn thời gian và thế cờ mẫu khi đổi ngôn ngữ."""
        for selector in (self.tc, self.ai_tc, self.t_tc):
            for index, (value, _, _) in enumerate(TIME_CONTROLS):
                selector.setItemText(index, self.time_control_label(value))
        for index, (vi, en, _) in enumerate(FEN_PRESETS):
            self.fen_preset.setItemText(index, self.c.settings.tr(vi, en))

    def page(self, eyebrow_vi, eyebrow_en, vi, en, sub_vi, sub_en):
        """Tạo khung trang chuẩn có eyebrow, tiêu đề, mô tả phụ và thêm vào stack.

        Args:
            eyebrow_vi: Nhãn phân mục tiếng Việt phía trên tiêu đề.
            eyebrow_en: Nhãn phân mục tiếng Anh phía trên tiêu đề.
            vi: Tiêu đề trang tiếng Việt.
            en: Tiêu đề trang tiếng Anh.
            sub_vi: Mô tả phụ tiếng Việt.
            sub_en: Mô tả phụ tiếng Anh.

        Returns:
            QVBoxLayout của trang mới để hàm `build_*` gắn nội dung tiếp theo.
        """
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
        """Xây dựng tab Đấu trường: danh sách online, thách đấu 1–1, Custom FEN, ghép Elo và lời mời."""
        c = self.c
        layout = self.page(
            "TRỰC TUYẾN · TCP :5555", "ONLINE · TCP :5555",
            "Sàn đấu", "Arena",
            "Chọn đối thủ đang sẵn sàng, ghép trận theo Elo hoặc xử lý hàng đợi lời mời.",
            "Pick an online player, queue rated matchmaking, or choose from incoming invites.",
        )
        columns = QHBoxLayout()
        columns.setSpacing(20)

        # Bước 1: Cột trái hiển thị danh sách kỳ thủ online; nhấn chọn sẽ điền tên vào ô thách đấu.
        left, ll = card(floating=False, padding=22, spacing=12)
        ll.addWidget(c.lab("NGƯỜI CHƠI TRỰC TUYẾN", "ONLINE PLAYERS", "eyebrow"))
        self.players = QListWidget()
        self.players.itemClicked.connect(lambda item: self.target.setText(item.data(Qt.UserRole)))
        ll.addWidget(self.players, 1)
        ll.addWidget(c.btn("Làm mới danh sách", "Refresh players", lambda: c.send("LIST")))
        columns.addWidget(left, 6)

        # Bước 2: Cột phải chứa biểu mẫu thách đấu 1–1, chọn thời gian và thế cờ mẫu/Custom FEN.
        right, rr = card(floating=True, padding=22, spacing=10)
        rr.addWidget(c.lab("THÁCH ĐẤU 1–1", "1V1 CHALLENGE", "eyebrow"))
        rr.addWidget(c.lab("Tạo thách đấu", "Challenge a friend", "section"))
        self.target = QLineEdit()
        self.target.setPlaceholderText("Username")
        self.tc = self.time_control_combo()
        self.fen_preset = combo([(c.settings.tr(vi, en), fen) for vi, en, fen in FEN_PRESETS])
        self.fen = QLineEdit()
        self.fen.setPlaceholderText("FEN (optional)")
        # Khi đổi thế cờ mẫu, đồng bộ trực tiếp chuỗi FEN vào ô nhập để người dùng chỉnh thêm nếu cần.
        self.fen_preset.currentIndexChanged.connect(lambda: self.fen.setText(self.fen_preset.currentData() or ""))

        rr.addWidget(self.target)
        rr.addWidget(c.lab("Thời gian mỗi bên", "Time per player"))
        rr.addWidget(self.tc)
        rr.addWidget(c.lab("Thế cờ mẫu / Custom FEN", "FEN preset / Custom"))
        rr.addWidget(self.fen_preset)
        rr.addWidget(self.fen)

        self.challenge_button = c.btn("Thách đấu", "Challenge", self.challenge, primary=True)
        rr.addWidget(self.challenge_button)

        # Bước 3: Hàng ghép trận tự động theo Elo (MATCHMAKE_JOIN / MATCHMAKE_CANCEL).
        mm_row = QHBoxLayout()
        mm_row.setSpacing(8)
        mm_row.addWidget(c.btn("Tìm trận theo Elo", "Find rated match",
                               lambda: c.send("MATCHMAKE_JOIN", time_control=self.tc.currentData()), role="tonal"), 1)
        mm_row.addWidget(c.btn("Hủy tìm", "Cancel", lambda: c.send("MATCHMAKE_CANCEL")))
        rr.addLayout(mm_row)

        # Bước 4: Hàng đợi lời mời thách đấu đến từ người chơi khác.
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
        """Xây dựng tab Đấu AI & Custom FEN dùng chung ô `self.fen` từ tab Sàn đấu."""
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
        """Xây dựng tab Hồ sơ, biểu đồ Elo và Lịch sử ván đấu (nhấp đúp để Replay)."""
        c = self.c
        layout = self.page(
            "THỐNG KÊ ELO & PHÁT LẠI", "ELO STATS & REPLAY",
            "Hồ sơ & Xem lại", "Profile & Replay",
            "Theo dõi biến động Elo và nhấp đúp một ván để phát lại từng nước đi.",
            "Track your Elo progression and double-click any match to replay move by move.",
        )
        panel, box = card(floating=False, padding=22, spacing=12)
        # Bước 1: Thanh tra cứu hồ sơ theo tên người dùng và lối tắt sang Bảng xếp hạng.
        row = QHBoxLayout()
        row.setSpacing(10)
        self.profile_name = QLineEdit()
        self.profile_name.setPlaceholderText("Username")
        row.addWidget(self.profile_name, 1)
        row.addWidget(c.btn("Xem hồ sơ", "Load profile", self.load_profile, primary=True))
        row.addWidget(c.btn("Bảng xếp hạng", "Leaderboard", lambda: self.navigate(4), role="tonal"))
        box.addLayout(row)

        # Bước 2: Thẻ tóm tắt, biểu đồ biến động Elo và danh sách lịch sử trận đấu.
        self.profile = c.lab("", "", "badge")
        box.addWidget(self.profile)
        self.elo_chart = EloChart(c.settings)
        box.addWidget(self.elo_chart)
        self.elo_trail = c.lab("", "", "subtitle")
        box.addWidget(self.elo_trail)
        self.history = QListWidget()
        # Nhấp đúp một mục lịch sử gửi lệnh REPLAY kèm game_id lưu trong Qt.UserRole.
        self.history.itemDoubleClicked.connect(lambda item: c.send("REPLAY", game_id=item.data(Qt.UserRole)))
        box.addWidget(self.history, 1)
        box.addWidget(c.lab("Nhấp đúp một ván để xem lại.", "Double-click a game to replay.", "subtitle"))
        layout.addWidget(panel, 1)

    def build_live(self):
        """Xây dựng tab Xem Live qua UDP (:5556) và quản lý Giải đấu Knockout."""
        c = self.c
        layout = self.page(
            "KÊNH UDP :5556 & GIẢI ĐẤU", "UDP :5556 & KNOCKOUT",
            "Xem Live & Giải đấu", "Live & Tournaments",
            "Nhấp đúp phòng đang đấu để theo dõi qua UDP (≤ 1400B, kiểm tra seq) hoặc tạo giải Knockout.",
            "Double-click a live room to spectate over UDP (<=1400B, ordered seq) or run a Knockout cup.",
        )
        cols = QHBoxLayout()
        cols.setSpacing(20)

        # Bước 1: Cột trái liệt kê các phòng đang đấu; nhấp đúp gửi WATCH_JOIN để nhận luồng UDP.
        left, ll = card(floating=False, padding=22, spacing=12)
        ll.addWidget(c.lab("PHÒNG ĐANG ĐẤU (UDP LIVE)", "LIVE ROOMS (UDP)", "eyebrow"))
        ll.addWidget(c.btn("Làm mới phòng", "Refresh rooms", lambda: c.send("LIST_ROOMS"), role="tonal"))
        self.rooms = QListWidget()
        self.rooms.itemDoubleClicked.connect(lambda item: c.send("WATCH_JOIN", room_id=item.data(Qt.UserRole)))
        ll.addWidget(self.rooms, 1)
        cols.addWidget(left, 5)

        # Bước 2: Cột phải quản lý giải đấu Knockout (danh sách, tham gia/rời/bắt đầu).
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

        # Bước 3: Biểu mẫu tạo giải mới (hỗ trợ 4/8 người chơi và tùy chọn lấp chỗ trống bằng AI).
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

        # Khung văn bản chỉ đọc hiển thị sơ đồ nhánh đấu (bracket) trả về từ server.
        self.bracket = QPlainTextEdit()
        self.bracket.setReadOnly(True)
        self.bracket.setMaximumHeight(130)
        rr.addWidget(self.bracket)
        cols.addWidget(right, 6)

        layout.addLayout(cols, 1)

    def build_leaderboard(self):
        """Xây dựng tab Bảng xếp hạng Elo với thao tác xem hồ sơ và thách đấu nhanh."""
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

        # Khóa chỉnh sửa trực tiếp và chọn nguyên dòng để thao tác xem hồ sơ/thách đấu ổn định.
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
        """Cập nhật tiêu đề 6 cột của bảng xếp hạng theo ngôn ngữ VI/EN hiện hành."""
        headers = (
            ["Hạng", "Kỳ thủ", "Huy hiệu", "Elo", "Thắng / Thua / Hòa", "Tỷ lệ thắng"]
            if self.c.settings.data["language"] == "vi"
            else ["Rank", "Player", "Tier", "Elo", "W / L / D", "Win Rate"]
        )
        self.leaderboard_table.setHorizontalHeaderLabels(headers)

    def selected_lb_username(self):
        """Lấy tên kỳ thủ tại dòng đang được chọn trên bảng xếp hạng.

        Returns:
            Tên đăng nhập đã cắt khoảng trắng, hoặc chuỗi rỗng nếu chưa chọn dòng.
        """
        row = self.leaderboard_table.currentRow()
        if row < 0:
            return ""
        item = self.leaderboard_table.item(row, 1)
        return item.text().strip() if item else ""

    def inspect_lb_player(self):
        """Mở tab Hồ sơ và tự động tải dữ liệu cho kỳ thủ đang chọn trên bảng xếp hạng."""
        name = self.selected_lb_username()
        if name:
            self.profile_name.setText(name)
            self.navigate(2)

    def challenge_lb_player(self):
        """Điền tên kỳ thủ đang chọn vào biểu mẫu thách đấu và chuyển về tab Sàn đấu."""
        name = self.selected_lb_username()
        if name:
            self.target.setText(name)
            self.navigate(0)

    def navigate(self, index):
        """Chuyển sang tab chỉ định, cập nhật trạng thái rail và làm mới dữ liệu từ server.

        Args:
            index: Chỉ số trang trong `QStackedWidget` (0..4).
        """
        # Bước 1: Đổi trang hiển thị và cập nhật kiểu active trên thanh điều hướng.
        self.pages.setCurrentIndex(index)
        self._set_active_nav(index)
        # Bước 2: Chủ động đồng bộ dữ liệu mạng khi mở các tab có trạng thái động.
        if index == 2:
            self.load_profile()
        if index == 3:
            self.c.send("LIST_ROOMS")
            self.c.send("TOURNAMENT_LIST")
        if index == 4:
            self.c.send("LEADERBOARD", limit=50)

    def load_profile(self):
        """Gửi cặp lệnh `PROFILE` và `HISTORY` cho tên nhập vào (mặc định là bản thân)."""
        name = self.profile_name.text().strip() or self.c.username
        self.c.send("PROFILE", username=name)
        self.c.send("HISTORY", username=name, page=1, limit=50)

    def challenge(self):
        """Gửi bản tin `CHALLENGE` với đối thủ, mức thời gian và chuỗi FEN hiện tại."""
        self.c.send("CHALLENGE", target=self.target.text().strip(),
                    time_control=self.tc.currentData(), fen=self.fen.text().strip())

    def start_ai(self):
        """Gửi bản tin `AI_START` kèm độ khó, màu quân, thời gian và FEN từ tab Sàn đấu."""
        self.c.send("AI_START", difficulty=self.difficulty.currentData(), color=self.color.currentData(),
                    time_control=self.ai_tc.currentData(), fen=self.fen.text().strip())

    def respond_invite(self, kind):
        """Phản hồi lời mời đang chọn trong hàng đợi (`ACCEPT` hoặc `DECLINE`).

        Args:
            kind: Tên lệnh giao thức cần gửi.
        """
        item = self.invites.currentItem()
        if item:
            self.c.send(kind, invite_id=item.data(Qt.UserRole))

    def tournament_action(self, kind):
        """Gửi hành động giải đấu (`TOURNAMENT_JOIN`/`LEAVE`/`START`) cho giải đang chọn.

        Args:
            kind: Tên lệnh giao thức cần gửi.
        """
        item = self.tournaments.currentItem()
        if item:
            self.c.send(kind, tournament_id=item.data(Qt.UserRole))
