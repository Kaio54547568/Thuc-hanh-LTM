"""
lobby_view.py - Sảnh đấu chính của CheckNet với sidebar gọn, bảng kỳ thủ và hàng đợi lời mời.

Mục đích:
  - Sidebar phẳng sát cạnh trái (220px, tự thu gọn 184px trên cửa sổ hẹp) với icon vector SVG,
    thông tin người chơi gọn nhẹ và thanh điều khiển âm thanh/tiện ích hợp lý.
  - Sảnh đấu hiển thị danh sách kỳ thủ theo từng cột rõ ràng (Avatar + Tên, Elo, Trạng thái, Ping)
    nhờ `PlayerRowDelegate` trên `QListWidget` (giữ nguyên 100% API `players.count()` và `Qt.UserRole`).
  - Hàng đợi lời mời có cấu trúc rõ thứ tự `#pos`, đối thủ, Elo, thời gian và trạng thái rỗng tinh gọn.
  - Đầy đủ 5 tab nghiệp vụ: Sảnh đấu, Đấu với máy, Hồ sơ & Xem lại, Xem trực tiếp & Giải đấu, Bảng xếp hạng.

Người phụ trách: Nguyễn Sĩ Lộc (STT 18 Giao diện PySide6) / Đinh Ngọc Khánh (Sảnh & Lời mời).
"""
from PySide6.QtCore import Qt, QRect, QRectF, QSize, QTimer
from PySide6.QtGui import QPainter, QColor, QFont, QPen
from PySide6.QtWidgets import (
    QWidget, QHBoxLayout, QVBoxLayout, QListWidget, QLineEdit, QLabel,
    QStackedWidget, QCheckBox, QPlainTextEdit, QTableWidget, QHeaderView,
    QAbstractItemView, QStyledItemDelegate, QStyle,
)
from desktop.widgets.common import AmbientBackdrop, card, combo, avatar_circle, divider
from desktop.widgets.elo_chart import EloChart
from desktop.widgets.icons import make_logo_label, logo_pixmap, apply_icon

# Các mức kiểm soát thời gian chuẩn hỗ trợ bởi backend server C.
TIME_CONTROLS = (
    ("10+0", 10, 0),
    ("20+0", 20, 0),
    ("30+0", 30, 0),
    ("3+2", 3, 2),
    ("1+0", 1, 0),
    ("untimed", 0, 0),
)

# Danh sách thế cờ mẫu hỗ trợ kiểm thử nhanh và tùy chỉnh FEN.
FEN_PRESETS = (
    ("Bàn cờ chuẩn", "Standard start", ""),
    ("Thế cờ tùy chỉnh (FEN)", "Custom FEN", "__custom__"),
    ("Phong cấp tốt (a7-a8)", "Pawn promotion (a7-a8)", "7k/P7/8/8/8/8/7p/7K w - - 0 1"),
    ("Chiếu hết 1 nước (Qxf7#)", "Mate in 1 (Qxf7#)", "r1bqkb1r/pppp1ppp/2n2n2/4p2Q/2B1P3/8/PPPP1PPP/RNB1K1NR w KQkq - 4 4"),
    ("Bắt tốt qua đường (e5xf6)", "En passant (e5xf6)", "rnbqkbnr/ppp1p1pp/8/3pPp2/8/8/PPPP1PPP/RNBQKBNR w KQkq f6 0 3"),
)

# Role phụ lưu dict dữ liệu có cấu trúc trên QListWidgetItem mà không đụng Qt.UserRole.
ITEM_META_ROLE = Qt.UserRole + 1


class PlayerRowDelegate(QStyledItemDelegate):
    """Delegate vẽ từng hàng kỳ thủ theo bố cục 4 cột rõ ràng: Kỳ thủ | Elo | Trạng thái | Ping."""

    def __init__(self, settings, parent=None):
        """Khởi tạo delegate vẽ dòng người chơi với cấu hình chủ đề và ngôn ngữ."""
        super().__init__(parent)
        self.settings = settings

    def sizeHint(self, option, index):
        """Trả về kích thước gợi ý (chiều cao 46px) cho mỗi dòng người chơi."""
        return QSize(option.rect.width(), 46)

    def paint(self, painter, option, index):
        """Vẽ ảnh đại diện chữ cái, tên, điểm Elo, chấm trạng thái và độ trễ ping."""
        meta = index.data(ITEM_META_ROLE)
        if not isinstance(meta, dict):
            super().paint(painter, option, index)
            return

        painter.save()
        painter.setRenderHint(QPainter.Antialiasing)
        pal = self.settings.palette()
        r = option.rect.adjusted(3, 2, -3, -2)

        selected = bool(option.state & QStyle.State_Selected)
        hovered = bool(option.state & QStyle.State_MouseOver)
        if selected:
            painter.setPen(QPen(QColor(pal["primary"]), 1))
            painter.setBrush(QColor(pal["surface_active"]))
            painter.drawRoundedRect(QRectF(r), 6, 6)
        elif hovered:
            painter.setPen(Qt.NoPen)
            painter.setBrush(QColor(pal["surface_hover"]))
            painter.drawRoundedRect(QRectF(r), 6, 6)

        name = str(meta.get("name", ""))
        elo = int(meta.get("elo", 1200))
        raw_status = str(meta.get("status", "ready")).lower()
        latency = int(meta.get("latency_ms", 0))
        is_self = bool(meta.get("is_self", False))

        # Cột 1: Avatar chữ cái + Tên người chơi (+ nhãn Bạn nếu là chính mình).
        av_rect = QRectF(r.left() + 8, r.center().y() - 13, 26, 26)
        painter.setPen(QPen(QColor(pal["border"]), 1))
        painter.setBrush(QColor(pal["avatar_bg"]))
        painter.drawRoundedRect(av_rect, 5, 5)

        av_font = QFont("Segoe UI", 9, QFont.Bold)
        painter.setFont(av_font)
        painter.setPen(QColor(pal["avatar_fg"]))
        painter.drawText(av_rect, Qt.AlignCenter, name[:1].upper() if name else "?")

        # Phân bổ tọa độ 4 cột đáp ứng theo chiều rộng thực tế của danh sách.
        right_edge = r.right() - 10
        ping_w = 58
        status_w = 104
        elo_w = 62
        ping_x = right_edge - ping_w
        status_x = ping_x - status_w - 6
        elo_x = status_x - elo_w - 6
        name_x = int(av_rect.right()) + 10
        name_w = max(60, elo_x - name_x - 8)

        name_font = QFont("Segoe UI", 10, QFont.DemiBold if not is_self else QFont.Bold)
        painter.setFont(name_font)
        painter.setPen(QColor(pal["text_primary"]))
        display_name = name
        if is_self:
            you_tag = self.settings.tr(" (Bạn)", " (You)")
            display_name = name + you_tag
        elided = painter.fontMetrics().elidedText(display_name, Qt.ElideRight, name_w)
        painter.drawText(QRect(name_x, r.top(), name_w, r.height()), Qt.AlignLeft | Qt.AlignVCenter, elided)

        # Cột 2: Elo dạng số đậm.
        elo_font = QFont("Segoe UI", 10, QFont.DemiBold)
        painter.setFont(elo_font)
        painter.setPen(QColor(pal["text_primary"]))
        painter.drawText(QRect(elo_x, r.top(), elo_w, r.height()), Qt.AlignRight | Qt.AlignVCenter, str(elo))

        # Cột 3: Chấm màu + trạng thái bản địa hóa.
        if is_self:
            dot_col = pal["primary"]
            st_text = self.settings.tr("Bạn", "You")
        elif raw_status == "ready":
            dot_col = pal["success"]
            st_text = self.settings.tr("Sẵn sàng", "Ready")
        elif raw_status in ("playing", "in_game", "busy"):
            dot_col = pal["warning"]
            st_text = self.settings.tr("Đang chơi", "Playing")
        elif raw_status in ("waiting", "queued", "matching"):
            dot_col = pal["info"]
            st_text = self.settings.tr("Đang chờ", "Waiting")
        else:
            dot_col = pal["text_muted"]
            st_text = raw_status or "—"

        dot_y = r.center().y() - 3.5
        painter.setPen(Qt.NoPen)
        painter.setBrush(QColor(dot_col))
        painter.drawEllipse(QRectF(status_x + 8, dot_y, 7, 7))

        st_font = QFont("Segoe UI", 9)
        painter.setFont(st_font)
        painter.setPen(QColor(pal["text_secondary"]))
        painter.drawText(QRect(status_x + 21, r.top(), status_w - 21, r.height()), Qt.AlignLeft | Qt.AlignVCenter, st_text)

        # Cột 4: Ping (ms) căn phải.
        ping_font = QFont("Cascadia Mono", 9)
        painter.setFont(ping_font)
        ping_col = pal["text_muted"] if latency <= 80 else (pal["warning"] if latency <= 180 else pal["danger"])
        painter.setPen(QColor(ping_col))
        painter.drawText(QRect(ping_x, r.top(), ping_w, r.height()), Qt.AlignRight | Qt.AlignVCenter, f"{latency} ms")

        painter.restore()


class InviteRowDelegate(QStyledItemDelegate):
    """Delegate vẽ từng lời mời thách đấu có thứ tự hàng đợi, tên, Elo và mức thời gian."""

    def __init__(self, settings, parent=None):
        """Khởi tạo delegate vẽ dòng lời mời thách đấu theo cấu hình hiện tại."""
        super().__init__(parent)
        self.settings = settings

    def sizeHint(self, option, index):
        """Trả về kích thước gợi ý (chiều cao 50px) cho mỗi lời mời thách đấu."""
        return QSize(option.rect.width(), 50)

    def paint(self, painter, option, index):
        """Vẽ huy hiệu thứ tự hàng đợi, tên người gửi, điểm Elo và chế độ đồng hồ."""
        meta = index.data(ITEM_META_ROLE)
        if not isinstance(meta, dict):
            super().paint(painter, option, index)
            return

        painter.save()
        painter.setRenderHint(QPainter.Antialiasing)
        pal = self.settings.palette()
        r = option.rect.adjusted(3, 2, -3, -2)

        selected = bool(option.state & QStyle.State_Selected)
        hovered = bool(option.state & QStyle.State_MouseOver)
        if selected:
            painter.setPen(QPen(QColor(pal["primary"]), 1))
            painter.setBrush(QColor(pal["surface_active"]))
            painter.drawRoundedRect(QRectF(r), 6, 6)
        elif hovered:
            painter.setPen(Qt.NoPen)
            painter.setBrush(QColor(pal["surface_hover"]))
            painter.drawRoundedRect(QRectF(r), 6, 6)

        pos = meta.get("pos", 1)
        sender = str(meta.get("from", ""))
        elo = int(meta.get("from_elo", 1200))
        tc_label = str(meta.get("control_label", ""))

        # Huy hiệu thứ tự hàng đợi (#1, #2...) nổi bật gọn gàng.
        badge_rect = QRectF(r.left() + 8, r.center().y() - 12, 28, 24)
        painter.setPen(Qt.NoPen)
        painter.setBrush(QColor(pal["primary"]))
        painter.drawRoundedRect(badge_rect, 5, 5)
        painter.setFont(QFont("Segoe UI", 9, QFont.Bold))
        painter.setPen(QColor(pal["on_primary"]))
        painter.drawText(badge_rect, Qt.AlignCenter, f"#{pos}")

        text_x = int(badge_rect.right()) + 10
        text_w = max(60, r.right() - text_x - 8)
        top_h = r.height() // 2
        painter.setFont(QFont("Segoe UI", 10, QFont.DemiBold))
        painter.setPen(QColor(pal["text_primary"]))
        title = painter.fontMetrics().elidedText(f"{sender}  ·  {elo} Elo", Qt.ElideRight, text_w)
        painter.drawText(QRect(text_x, r.top() + 3, text_w, top_h), Qt.AlignLeft | Qt.AlignVCenter, title)

        painter.setFont(QFont("Segoe UI", 9))
        painter.setPen(QColor(pal["text_secondary"]))
        sub = painter.fontMetrics().elidedText(tc_label, Qt.ElideRight, text_w)
        painter.drawText(QRect(text_x, r.top() + top_h - 1, text_w, top_h), Qt.AlignLeft | Qt.AlignVCenter, sub)

        painter.restore()


class LobbyView(AmbientBackdrop):
    """Không gian sảnh chờ và các phân hệ phụ với sidebar gọn và bố cục responsive."""

    def __init__(self, c):
        """Khởi tạo sảnh chờ, thanh điều hướng trái, các trang chức năng và bộ đếm ghép trận."""
        super().__init__(c.settings)
        self.c = c
        self._matching = False
        self._match_seconds = 0
        self._match_timer = QTimer(self)
        self._match_timer.timeout.connect(self._tick_matchmake)

        root = QHBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(0)

        # Bước 1: Sidebar sát cạnh trái theo kiểu ứng dụng desktop thương mại.
        self.nav, rail = card(floating=False, role="navRail", padding=14, spacing=6)
        self.nav.setFixedWidth(220)

        brand_row = QHBoxLayout()
        brand_row.setContentsMargins(4, 2, 4, 8)
        brand_row.setSpacing(10)
        self.brand_logo = make_logo_label(28)
        brand_row.addWidget(self.brand_logo)
        brand_row.addWidget(c.lab("CheckNet", "CheckNet", "brandTitle"))
        brand_row.addStretch()
        rail.addLayout(brand_row)

        # Khối thông tin người chơi gọn nhẹ (Avatar + Tên/Elo + RTT).
        me_card, me_box = card(floating=False, role="subPanel", padding=10, spacing=6)
        me_row = QHBoxLayout()
        me_row.setSpacing(10)
        self.avatar = avatar_circle("?", 34)
        me_row.addWidget(self.avatar)
        self.identity = c.lab("", "", "fieldLabel")
        me_row.addWidget(self.identity, 1)
        me_box.addLayout(me_row)
        self.ping = c.lab("• Offline", "• Offline", "rttGood")
        me_box.addWidget(self.ping)
        rail.addWidget(me_card)
        rail.addSpacing(8)

        # Bước 2: 5 mục điều hướng chính có biểu tượng vector đồng bộ.
        self.pages = QStackedWidget()
        self.nav_buttons = []
        self._nav_icon_names = ["arena", "ai", "profile", "live", "leaderboard"]
        for index, (vi, en) in enumerate([
            ("Sảnh đấu", "Arena"),
            ("Đấu với máy", "Play AI"),
            ("Hồ sơ && Xem lại", "Profile && Replay"),
            ("Xem trực tiếp && Giải", "Live && Cups"),
            ("Bảng xếp hạng", "Leaderboard"),
        ]):
            btn = c.btn(vi, en, lambda checked=False, i=index: self.navigate(i), role="navItem")
            self.nav_buttons.append(btn)
            rail.addWidget(btn)

        rail.addStretch(1)
        rail.addWidget(divider())
        rail.addSpacing(4)

        # Cặp nút bật/tắt âm thanh gọn trong sidebar.
        audio_row = QHBoxLayout()
        audio_row.setSpacing(6)
        self.music_btn = c.btn("Nhạc: Bật", "BGM: On", c.toggle_music, role="ghost")
        self.sound_btn = c.btn("Tiếng: Bật", "SFX: On", c.toggle_sound, role="ghost")
        audio_row.addWidget(self.music_btn, 1)
        audio_row.addWidget(self.sound_btn, 1)
        rail.addLayout(audio_row)

        # Nhóm hành động phụ trợ (Thống kê máy chủ, Cài đặt, Đổi màu, Ngắt kết nối).
        self.stats_btn = c.btn("Thống kê máy chủ", "Server stats", lambda: c.send("SERVER_STATS"), role="sideAction")
        self.settings_btn = c.btn("Cài đặt", "Settings", c.open_settings, role="sideAction")
        self.theme_btn = c.btn("Sáng / Tối", "Light / Dark", c.toggle_appearance, role="sideAction")
        self.signout_btn = c.btn("Ngắt kết nối", "Sign out", c.disconnect, role="ghostDanger")
        for btn in (self.stats_btn, self.settings_btn, self.theme_btn, self.signout_btn):
            rail.addWidget(btn)

        root.addWidget(self.nav)

        # Khung nội dung chính bên phải sidebar.
        main_wrap = QWidget()
        self.main_layout = QVBoxLayout(main_wrap)
        self.main_layout.setContentsMargins(24, 18, 24, 18)
        self.main_layout.setSpacing(0)
        self.main_layout.addWidget(self.pages, 1)
        root.addWidget(main_wrap, 1)

        # Bước 3: Khởi tạo 5 trang con theo đúng thứ tự nav_buttons.
        self.build_arena()
        self.build_ai()
        self.build_profile()
        self.build_live()
        self.build_leaderboard()
        self._set_active_nav(0)
        self.sync_theme_visuals()
        c.settings.changed.connect(self.retranslate_time_controls)
        c.settings.changed.connect(self.sync_theme_visuals)

    def sync_theme_visuals(self):
        """Đồng bộ logo, icon điều hướng và placeholder song ngữ theo theme/ngôn ngữ hiện tại."""
        pal = self.c.settings.palette()
        is_dark = self.c.settings.data.get("appearance", "dark") == "dark"
        self.brand_logo.setPixmap(logo_pixmap(28, pal["primary"], pal["on_primary"], pal["primary_pressed"]))

        active_idx = self.pages.currentIndex()
        for i, (btn, icon_name) in enumerate(zip(self.nav_buttons, self._nav_icon_names)):
            col = pal["primary"] if i == active_idx else pal["text_secondary"]
            apply_icon(btn, icon_name, col, 16)

        apply_icon(self.stats_btn, "server", pal["text_secondary"], 15)
        apply_icon(self.settings_btn, "settings", pal["text_secondary"], 15)
        apply_icon(self.theme_btn, "sun" if is_dark else "moon", pal["text_secondary"], 15)
        apply_icon(self.signout_btn, "logout", pal["danger_fg"], 15)
        apply_icon(self.refresh_players_btn, "refresh", pal["text_secondary"], 15)

        self.target.setPlaceholderText(self.c.settings.tr("Chọn đối thủ hoặc nhập tên", "Select player or enter name"))
        self.fen.setPlaceholderText(self.c.settings.tr("FEN tùy chỉnh (không bắt buộc)", "Custom FEN (optional)"))
        self.profile_name.setPlaceholderText(self.c.settings.tr("Tên người chơi", "Username"))
        self.players.viewport().update()
        self.invites.viewport().update()
        self.update_arena_empty_states()

    def _set_active_nav(self, active_index):
        """Làm nổi bật mục điều hướng đang chọn và đổi màu biểu tượng SVG tương ứng."""
        for i, btn in enumerate(self.nav_buttons):
            btn.setProperty("active", i == active_index)
            btn.style().unpolish(btn)
            btn.style().polish(btn)
        pal = self.c.settings.palette()
        for i, (btn, icon_name) in enumerate(zip(self.nav_buttons, self._nav_icon_names)):
            apply_icon(btn, icon_name, pal["primary"] if i == active_index else pal["text_secondary"], 16)

    def time_control_label(self, control):
        """Chuyển mã kiểm soát thời gian giao thức (vd '3+2') sang nhãn song ngữ."""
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
        """Tạo hộp chọn chế độ thời gian theo ngôn ngữ đang hiển thị."""
        return combo([(self.time_control_label(value), value) for value, _, _ in TIME_CONTROLS])

    def retranslate_time_controls(self):
        """Cập nhật lại toàn bộ nhãn combobox động khi người dùng đổi ngôn ngữ VI/EN."""
        for selector in (self.tc, self.ai_tc, self.t_tc):
            for index, (value, _, _) in enumerate(TIME_CONTROLS):
                selector.setItemText(index, self.time_control_label(value))
        for index, (vi, en, _) in enumerate(FEN_PRESETS):
            self.fen_preset.setItemText(index, self.c.settings.tr(vi, en))
        for index, (vi, en) in enumerate([
            ("Dễ · Độ sâu 1", "Easy · Depth 1"),
            ("Trung bình · Độ sâu 2", "Medium · Depth 2"),
            ("Khó · Độ sâu 3", "Hard · Depth 3"),
        ]):
            self.difficulty.setItemText(index, self.c.settings.tr(vi, en))
        for index, (vi, en) in enumerate([
            ("Trắng", "White"),
            ("Đen", "Black"),
            ("Ngẫu nhiên", "Random"),
        ]):
            self.color.setItemText(index, self.c.settings.tr(vi, en))
        for index, (vi, en) in enumerate([("4 người chơi", "4 players"), ("8 người chơi", "8 players")]):
            self.t_size.setItemText(index, self.c.settings.tr(vi, en))
        self.fill_ai.setText(self.c.settings.tr("Tự động thêm AI", "Fill with AI"))

    def page(self, vi, en, sub_vi="", sub_en=""):
        """Tạo khung trang gọn gàng có tiêu đề, mô tả ngắn (không eyebrow IN HOA kỹ thuật)."""
        panel = QWidget()
        layout = QVBoxLayout(panel)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(14)
        header = QVBoxLayout()
        header.setSpacing(3)
        header.addWidget(self.c.lab(vi, en, "title"))
        if sub_vi or sub_en:
            header.addWidget(self.c.lab(sub_vi, sub_en, "subtitle"))
        layout.addLayout(header)
        self.pages.addWidget(panel)
        return layout

    def build_arena(self):
        """Xây dựng tab Sảnh đấu: bảng kỳ thủ trực tuyến, tạo thách đấu 1–1 và hàng đợi lời mời."""
        c = self.c
        layout = self.page("Sảnh đấu", "Arena")
        self.arena_cols = QHBoxLayout()
        self.arena_cols.setSpacing(16)

        # Cột trái: Danh sách người chơi trực tuyến theo 4 cột rõ ràng.
        left, ll = card(floating=False, padding=16, spacing=10)

        pl_head = QHBoxLayout()
        pl_head.setSpacing(8)
        pl_head.addWidget(c.lab("Người chơi trực tuyến", "Online players", "section"))
        self.online_count = c.lab("", "", "caption")
        pl_head.addWidget(self.online_count)
        pl_head.addStretch()
        self.refresh_players_btn = c.btn("Làm mới", "Refresh", lambda: c.send("LIST"), role="ghost")
        pl_head.addWidget(self.refresh_players_btn)
        ll.addLayout(pl_head)

        # Dòng tiêu đề cột khớp với PlayerRowDelegate.
        col_head = QWidget()
        ch = QHBoxLayout(col_head)
        ch.setContentsMargins(14, 2, 18, 2)
        ch.setSpacing(6)
        ch.addWidget(c.lab("Người chơi", "Player", "tableHeader"), 1)
        h_elo = c.lab("Elo", "Elo", "tableHeader")
        h_elo.setFixedWidth(62)
        h_elo.setAlignment(Qt.AlignRight | Qt.AlignVCenter)
        h_st = c.lab("Trạng thái", "Status", "tableHeader")
        h_st.setFixedWidth(104)
        h_st.setContentsMargins(8, 0, 0, 0)
        h_ping = c.lab("Ping", "Ping", "tableHeader")
        h_ping.setFixedWidth(58)
        h_ping.setAlignment(Qt.AlignRight | Qt.AlignVCenter)
        ch.addWidget(h_elo)
        ch.addWidget(h_st)
        ch.addWidget(h_ping)
        ll.addWidget(col_head)

        self.players = QListWidget()
        self.players.setMouseTracking(True)
        self.players.setItemDelegate(PlayerRowDelegate(c.settings, self.players))
        self.players.itemClicked.connect(self._on_player_clicked)
        self.players.itemDoubleClicked.connect(self._on_player_double_clicked)
        ll.addWidget(self.players, 1)

        # Dải trạng thái nhẹ khi chưa có đối thủ nào khác sẵn sàng.
        self.no_opponents_bar = QWidget()
        nob = QHBoxLayout(self.no_opponents_bar)
        nob.setContentsMargins(4, 2, 4, 0)
        nob.setSpacing(8)
        nob.addWidget(c.lab("Chưa có đối thủ sẵn sàng.", "No opponents available yet.", "caption"))
        nob.addStretch()
        nob.addWidget(c.btn("Đấu với máy", "Play AI", lambda: self.navigate(1), role="linkBtn"))
        nob.addWidget(c.btn("Tìm trận", "Find match", self.join_matchmake, role="linkBtn"))
        ll.addWidget(self.no_opponents_bar)

        self.arena_cols.addWidget(left, 6)

        # Cột phải: Tạo thách đấu + Hàng đợi lời mời tách làm hai panel gọn, tránh cảm giác trống.
        right_col = QWidget()
        right_col.setMinimumWidth(290)
        right_col.setMaximumWidth(410)
        rc = QVBoxLayout(right_col)
        rc.setContentsMargins(0, 0, 0, 0)
        rc.setSpacing(14)

        # Panel 1: Tạo thách đấu 1–1 & Ghép trận theo Elo.
        chal_card, rr = card(floating=False, padding=16, spacing=10)
        rr.addWidget(c.lab("Tạo thách đấu", "Challenge", "section"))

        self.target = QLineEdit()
        self.tc = self.time_control_combo()
        self.fen_preset = combo([(c.settings.tr(vi, en), fen) for vi, en, fen in FEN_PRESETS])
        self.fen = QLineEdit()
        self.fen.hide()
        self.fen_preset.currentIndexChanged.connect(self._on_fen_preset_changed)

        rr.addWidget(c.lab("Đối thủ", "Opponent", "fieldLabel"))
        rr.addWidget(self.target)
        rr.addWidget(c.lab("Thời gian mỗi bên", "Time control", "fieldLabel"))
        rr.addWidget(self.tc)
        rr.addWidget(c.lab("Thế cờ", "Position", "fieldLabel"))
        rr.addWidget(self.fen_preset)
        rr.addWidget(self.fen)

        self.challenge_button = c.btn("Thách đấu", "Challenge", self.challenge, primary=True)
        self.challenge_button.setMinimumHeight(38)
        rr.addWidget(self.challenge_button)

        mm_row = QHBoxLayout()
        mm_row.setSpacing(8)
        self.matchmake_btn = c.btn("Tìm trận theo Elo", "Find rated match", self.join_matchmake, role="tonal")
        self.cancel_mm_btn = c.btn("Hủy tìm", "Cancel", self.cancel_matchmake)
        self.cancel_mm_btn.setEnabled(False)
        mm_row.addWidget(self.matchmake_btn, 1)
        mm_row.addWidget(self.cancel_mm_btn)
        rr.addLayout(mm_row)

        self.mm_status = c.lab("", "", "statusInline")
        self.mm_status.hide()
        rr.addWidget(self.mm_status)
        rc.addWidget(chal_card)

        # Panel 2: Hàng đợi lời mời thách đấu (ưu tiên hiển thị rõ thứ tự khi bảo vệ).
        inv_card, ir = card(floating=False, padding=16, spacing=10)
        inv_head = QHBoxLayout()
        inv_head.setSpacing(8)
        inv_head.addWidget(c.lab("Hàng đợi lời mời", "Incoming challenges", "section"))
        self.invite_count = c.lab("", "", "caption")
        inv_head.addWidget(self.invite_count)
        inv_head.addStretch()
        ir.addLayout(inv_head)

        self.invites_empty = c.lab("Chưa có lời mời thách đấu.", "No incoming challenges.", "caption")
        self.invites_empty.setAlignment(Qt.AlignCenter)
        self.invites_empty.setMinimumHeight(64)
        ir.addWidget(self.invites_empty, 1)

        self.invites = QListWidget()
        self.invites.setMouseTracking(True)
        self.invites.setMinimumHeight(96)
        self.invites.setItemDelegate(InviteRowDelegate(c.settings, self.invites))
        self.invites.itemSelectionChanged.connect(self.update_arena_empty_states)
        ir.addWidget(self.invites, 1)

        actions = QHBoxLayout()
        actions.setSpacing(8)
        self.accept_invite_btn = c.btn("Chấp nhận", "Accept", lambda: self.respond_invite("ACCEPT"), role="tonal")
        self.decline_invite_btn = c.btn("Từ chối", "Decline", lambda: self.respond_invite("DECLINE"))
        actions.addWidget(self.accept_invite_btn, 1)
        actions.addWidget(self.decline_invite_btn, 1)
        ir.addLayout(actions)
        rc.addWidget(inv_card, 1)

        self.arena_cols.addWidget(right_col, 5)
        layout.addLayout(self.arena_cols, 1)
        self.update_arena_empty_states()

    def _on_fen_preset_changed(self):
        """Hiện hoặc ẩn ô nhập chuỗi FEN tùy theo thế cờ mẫu người dùng lựa chọn."""
        val = self.fen_preset.currentData()
        if val == "__custom__":
            self.fen.show()
            self.fen.setFocus()
        elif val:
            self.fen.setText(val)
            self.fen.show()
        else:
            self.fen.clear()
            self.fen.hide()

    def _on_player_clicked(self, item):
        """Điền tên kỳ thủ được chọn vào ô đối thủ (bỏ qua chính mình)."""
        meta = item.data(ITEM_META_ROLE)
        if isinstance(meta, dict) and meta.get("is_self"):
            return
        self.target.setText(item.data(Qt.UserRole) or "")

    def _on_player_double_clicked(self, item):
        """Chọn nhanh đối thủ và chuyển tiêu điểm tới ô tên khi nháy đúp."""
        meta = item.data(ITEM_META_ROLE)
        if isinstance(meta, dict) and meta.get("is_self"):
            return
        name = item.data(Qt.UserRole) or ""
        if name:
            self.target.setText(name)
            self.target.setFocus()

    def set_matchmaking(self, active):
        """Cập nhật giao diện trạng thái đang tìm trận theo Elo và bộ đếm thời gian chờ."""
        self._matching = bool(active)
        self.cancel_mm_btn.setEnabled(self._matching)
        if self._matching:
            self._match_seconds = 0
            self._update_mm_text()
            self.mm_status.show()
            self._match_timer.start(1000)
        else:
            self._match_timer.stop()
            self.mm_status.hide()

    def _tick_matchmake(self):
        """Tăng bộ đếm thời gian chờ ghép trận mỗi giây và cập nhật nhãn trạng thái."""
        self._match_seconds += 1
        self._update_mm_text()

    def _update_mm_text(self):
        """Cập nhật chuỗi hiển thị thời gian đã chờ ghép trận theo Elo."""
        m, s = divmod(self._match_seconds, 60)
        self.mm_status.setText(self.c.settings.tr(
            f"Đang tìm đối thủ theo Elo… {m:02}:{s:02}",
            f"Searching for rated opponent… {m:02}:{s:02}",
        ))

    def join_matchmake(self):
        """Gửi yêu cầu tham gia hàng đợi ghép trận tự động theo Elo tới máy chủ."""
        self.c.send("MATCHMAKE_JOIN", time_control=self.tc.currentData())

    def cancel_matchmake(self):
        """Gửi lệnh hủy tìm trận và tắt trạng thái đếm giờ trên giao diện."""
        self.c.send("MATCHMAKE_CANCEL")
        self.set_matchmaking(False)

    def update_arena_empty_states(self):
        """Đồng bộ trạng thái rỗng/đếm số lượng cho danh sách kỳ thủ và hàng đợi lời mời."""
        total_players = self.players.count()
        others = 0
        for row in range(total_players):
            meta = self.players.item(row).data(ITEM_META_ROLE)
            if not (isinstance(meta, dict) and meta.get("is_self")):
                others += 1
        self.online_count.setText(self.c.settings.tr(f"({total_players})", f"({total_players})"))
        self.no_opponents_bar.setVisible(others == 0)

        inv_count = self.invites.count()
        self.invite_count.setText(f"({inv_count})" if inv_count > 0 else "")
        self.invites_empty.setVisible(inv_count == 0)
        self.invites.setVisible(inv_count > 0)
        has_inv = inv_count > 0
        self.accept_invite_btn.setEnabled(has_inv)
        self.decline_invite_btn.setEnabled(has_inv)

    def build_ai(self):
        """Xây dựng tab Đấu với máy gọn gàng, ngôn ngữ thống nhất."""
        c = self.c
        layout = self.page(
            "Đấu với máy", "Play AI",
            "Luyện tập theo độ khó và mức thời gian tùy chọn.",
            "Practice against the engine with configurable difficulty and time control.",
        )
        panel, form = card(floating=False, padding=22, spacing=12)
        panel.setMaximumWidth(520)
        self.difficulty = combo([
            (c.settings.tr("Dễ · Độ sâu 1", "Easy · Depth 1"), "easy"),
            (c.settings.tr("Trung bình · Độ sâu 2", "Medium · Depth 2"), "medium"),
            (c.settings.tr("Khó · Độ sâu 3", "Hard · Depth 3"), "hard"),
        ])
        self.difficulty.setCurrentIndex(1)
        self.color = combo([
            (c.settings.tr("Trắng", "White"), "white"),
            (c.settings.tr("Đen", "Black"), "black"),
            (c.settings.tr("Ngẫu nhiên", "Random"), "random"),
        ])
        form.addWidget(c.lab("Độ khó", "Difficulty", "fieldLabel"))
        form.addWidget(self.difficulty)
        form.addWidget(c.lab("Màu quân", "Your pieces", "fieldLabel"))
        form.addWidget(self.color)
        form.addWidget(c.lab("Thời gian mỗi bên", "Time control", "fieldLabel"))
        self.ai_tc = self.time_control_combo()
        form.addWidget(self.ai_tc)
        form.addWidget(c.lab(
            "Nếu cần bắt đầu từ thế cờ riêng, chọn FEN tại Sảnh đấu.",
            "Custom starting positions follow the FEN selected in Arena.",
            "caption",
        ))
        form.addSpacing(4)
        self.ai_start_button = c.btn("Bắt đầu ván mới", "Start game", self.start_ai, primary=True)
        self.ai_start_button.setMinimumHeight(40)
        form.addWidget(self.ai_start_button)
        layout.addWidget(panel)
        layout.addStretch()

    def build_profile(self):
        """Xây dựng tab Hồ sơ, biểu đồ Elo và Lịch sử ván đấu (nhấp đúp để xem lại)."""
        c = self.c
        layout = self.page(
            "Hồ sơ & Lịch sử", "Profile & Replay",
            "Theo dõi tiến trình Elo và nhấp đúp một ván đấu để xem lại.",
            "Track your Elo progression and double-click any match to replay.",
        )
        panel, box = card(floating=False, padding=18, spacing=12)
        row = QHBoxLayout()
        row.setSpacing(8)
        self.profile_name = QLineEdit()
        row.addWidget(self.profile_name, 1)
        row.addWidget(c.btn("Xem hồ sơ", "Load profile", self.load_profile, primary=True))
        row.addWidget(c.btn("Bảng xếp hạng", "Leaderboard", lambda: self.navigate(4)))
        box.addLayout(row)

        self.profile = c.lab("", "", "badge")
        box.addWidget(self.profile)
        self.elo_chart = EloChart(c.settings)
        box.addWidget(self.elo_chart)
        self.elo_trail = c.lab("", "", "caption")
        box.addWidget(self.elo_trail)
        self.history = QListWidget()
        self.history.itemDoubleClicked.connect(lambda item: c.send("REPLAY", game_id=item.data(Qt.UserRole)))
        box.addWidget(self.history, 1)
        box.addWidget(c.lab("Nhấp đúp một ván để mở chế độ xem lại.", "Double-click a match to open replay.", "caption"))
        layout.addWidget(panel, 1)

    def build_live(self):
        """Xây dựng tab Xem trực tiếp (UDP) và Giải đấu Knockout."""
        c = self.c
        layout = self.page(
            "Xem trực tiếp & Giải đấu", "Live & Tournaments",
            "Nhấp đúp phòng đang đấu để xem trực tiếp hoặc tổ chức giải đấu loại trực tiếp.",
            "Double-click an active match to spectate live or run a Knockout tournament.",
        )
        cols = QHBoxLayout()
        cols.setSpacing(16)

        # Cột trái: Danh sách phòng đang đấu trực tiếp.
        left, ll = card(floating=False, padding=16, spacing=10)
        lh = QHBoxLayout()
        lh.addWidget(c.lab("Phòng đang đấu", "Live matches", "section"))
        lh.addStretch()
        lh.addWidget(c.btn("Làm mới", "Refresh", lambda: c.send("LIST_ROOMS"), role="ghost"))
        ll.addLayout(lh)
        self.rooms = QListWidget()
        self.rooms.itemDoubleClicked.connect(lambda item: c.send("WATCH_JOIN", room_id=item.data(Qt.UserRole)))
        ll.addWidget(self.rooms, 1)
        ll.addWidget(c.lab("Nhấp đúp một phòng để vào xem trực tiếp.", "Double-click a room to spectate.", "caption"))
        cols.addWidget(left, 5)

        # Cột phải: Quản lý giải đấu Knockout (xếp 2 hàng gọn gàng để không bị cắt trên cửa sổ hẹp).
        right, rr = card(floating=False, padding=16, spacing=10)
        rh = QHBoxLayout()
        rh.addWidget(c.lab("Giải đấu loại trực tiếp", "Knockout tournaments", "section"))
        rh.addStretch()
        rh.addWidget(c.btn("Làm mới", "Refresh", lambda: c.send("TOURNAMENT_LIST"), role="ghost"))
        rr.addLayout(rh)

        self.tournaments = QListWidget()
        rr.addWidget(self.tournaments, 1)

        row = QHBoxLayout()
        row.setSpacing(8)
        for vi, en, command, role in [
            ("Tham gia", "Join", "TOURNAMENT_JOIN", "tonal"),
            ("Rời giải", "Leave", "TOURNAMENT_LEAVE", None),
            ("Bắt đầu", "Start", "TOURNAMENT_START", "primary"),
        ]:
            row.addWidget(c.btn(vi, en, lambda checked=False, cmd=command: self.tournament_action(cmd), role=role), 1)
        rr.addLayout(row)

        rr.addWidget(divider())

        create_r1 = QHBoxLayout()
        create_r1.setSpacing(8)
        self.t_name = QLineEdit("CheckNet Cup")
        self.t_size = combo([
            (c.settings.tr("4 người chơi", "4 players"), 4),
            (c.settings.tr("8 người chơi", "8 players"), 8),
        ])
        self.t_tc = self.time_control_combo()
        create_r1.addWidget(self.t_name, 2)
        create_r1.addWidget(self.t_size, 1)
        create_r1.addWidget(self.t_tc, 1)
        rr.addLayout(create_r1)

        create_r2 = QHBoxLayout()
        create_r2.setSpacing(8)
        self.fill_ai = QCheckBox(c.settings.tr("Tự động thêm AI", "Fill with AI"))
        create_r2.addWidget(self.fill_ai)
        create_r2.addStretch()
        create_r2.addWidget(c.btn(
            "Tạo giải mới", "Create cup",
            lambda: c.send("TOURNAMENT_CREATE", name=self.t_name.text(),
                           max_players=self.t_size.currentData(),
                           time_control=self.t_tc.currentData(),
                           fill_ai=self.fill_ai.isChecked()),
            primary=True,
        ))
        rr.addLayout(create_r2)

        self.bracket = QPlainTextEdit()
        self.bracket.setObjectName("moveLog")
        self.bracket.setReadOnly(True)
        self.bracket.setMaximumHeight(120)
        rr.addWidget(self.bracket)
        cols.addWidget(right, 6)

        layout.addLayout(cols, 1)

    def build_leaderboard(self):
        """Xây dựng tab Bảng xếp hạng Elo rõ thứ hạng và thao tác nhanh."""
        c = self.c
        layout = self.page(
            "Bảng xếp hạng", "Leaderboard",
            "Xếp hạng kỳ thủ theo điểm Elo. Chọn một dòng để xem hồ sơ hoặc thách đấu.",
            "Player rankings by Elo rating. Select a row to inspect profile or challenge.",
        )
        panel, box = card(floating=False, padding=16, spacing=12)
        top_row = QHBoxLayout()
        top_row.setSpacing(8)
        top_row.addWidget(c.btn("Làm mới", "Refresh", lambda: c.send("LEADERBOARD", limit=50), primary=True))
        top_row.addWidget(c.btn("Xem hồ sơ", "Inspect profile", self.inspect_lb_player))
        top_row.addWidget(c.btn("Thách đấu", "Challenge", self.challenge_lb_player, role="tonal"))
        top_row.addStretch()
        box.addLayout(top_row)

        self.leaderboard_table = QTableWidget(0, 6)
        self.leaderboard_table.setAlternatingRowColors(True)
        self.leaderboard_table.setSelectionBehavior(QAbstractItemView.SelectRows)
        self.leaderboard_table.setSelectionMode(QAbstractItemView.SingleSelection)
        self.leaderboard_table.setEditTriggers(QAbstractItemView.NoEditTriggers)
        self.leaderboard_table.verticalHeader().setVisible(False)
        hdr = self.leaderboard_table.horizontalHeader()
        hdr.setStretchLastSection(False)
        hdr.setSectionResizeMode(0, QHeaderView.Fixed)
        hdr.setSectionResizeMode(1, QHeaderView.Stretch)
        hdr.setSectionResizeMode(2, QHeaderView.Fixed)
        hdr.setSectionResizeMode(3, QHeaderView.Fixed)
        hdr.setSectionResizeMode(4, QHeaderView.Fixed)
        hdr.setSectionResizeMode(5, QHeaderView.Fixed)
        self.leaderboard_table.setColumnWidth(0, 68)
        self.leaderboard_table.setColumnWidth(2, 132)
        self.leaderboard_table.setColumnWidth(3, 84)
        self.leaderboard_table.setColumnWidth(4, 146)
        self.leaderboard_table.setColumnWidth(5, 102)
        self.leaderboard_table.setShowGrid(False)
        self.leaderboard_table.itemDoubleClicked.connect(lambda _: self.inspect_lb_player())
        box.addWidget(self.leaderboard_table, 1)
        layout.addWidget(panel, 1)
        self.update_leaderboard_headers()
        c.settings.changed.connect(self.update_leaderboard_headers)

    def update_leaderboard_headers(self):
        """Cập nhật tiêu đề cột bảng xếp hạng theo ngôn ngữ Việt hoặc Anh."""
        headers = (
            ["Hạng", "Kỳ thủ", "Bậc hạng", "Elo", "Thắng / Thua / Hòa", "Tỷ lệ thắng"]
            if self.c.settings.data["language"] == "vi"
            else ["Rank", "Player", "Tier", "Elo", "W / L / D", "Win rate"]
        )
        self.leaderboard_table.setHorizontalHeaderLabels(headers)

    def selected_lb_username(self):
        """Lấy tên đăng nhập của kỳ thủ đang được chọn trong bảng xếp hạng."""
        row = self.leaderboard_table.currentRow()
        if row < 0:
            return ""
        item = self.leaderboard_table.item(row, 1)
        return item.text().strip() if item else ""

    def inspect_lb_player(self):
        """Mở trang hồ sơ và lịch sử đấu của kỳ thủ được chọn trên bảng xếp hạng."""
        name = self.selected_lb_username()
        if name:
            self.profile_name.setText(name)
            self.navigate(2)

    def challenge_lb_player(self):
        """Điền tên kỳ thủ từ bảng xếp hạng và chuyển về trang sảnh thách đấu."""
        name = self.selected_lb_username()
        if name:
            self.target.setText(name)
            self.navigate(0)

    def navigate(self, index):
        """Chuyển trang nội dung tương ứng mục thanh bên và chủ động nạp dữ liệu mới nhất."""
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
        """Gửi yêu cầu tải thông tin hồ sơ và lịch sử ván cờ của người chơi."""
        name = self.profile_name.text().strip() or self.c.username
        self.c.send("PROFILE", username=name)
        self.c.send("HISTORY", username=name, page=1, limit=50)

    def challenge(self):
        """Gửi lời thách đấu trực tiếp kèm mức thời gian và chuỗi FEN (nếu có)."""
        self.c.send("CHALLENGE", target=self.target.text().strip(),
                    time_control=self.tc.currentData(), fen=self.fen.text().strip())

    def start_ai(self):
        """Gửi yêu cầu khởi tạo ván đấu với AI theo độ khó, màu quân và thế cờ."""
        self.c.send("AI_START", difficulty=self.difficulty.currentData(), color=self.color.currentData(),
                    time_control=self.ai_tc.currentData(), fen=self.fen.text().strip())

    def respond_invite(self, command):
        """Gửi lệnh chấp nhận hoặc từ chối lời thách đấu đang được chọn."""
        item = self.invites.currentItem()
        if item:
            self.c.send(command, invite_id=item.data(Qt.UserRole))

    def tournament_action(self, command):
        """Gửi thao tác tham gia, rời hoặc bắt đầu giải đấu đang chọn."""
        item = self.tournaments.currentItem()
        if item:
            self.c.send(command, tournament_id=item.data(Qt.UserRole))

    def resizeEvent(self, event):
        """Thu gọn nhẹ sidebar và lề nội dung trên cửa sổ nhỏ để mở song song nhiều client."""
        super().resizeEvent(event)
        w = self.width()
        self.nav.setFixedWidth(216 if w >= 960 else 182)
        pad = 22 if w >= 1000 else 14
        self.main_layout.setContentsMargins(pad, 14, pad, 14)
