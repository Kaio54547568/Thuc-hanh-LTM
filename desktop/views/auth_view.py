"""
auth_view.py - Màn hình đăng nhập tối giản, căn giữa có chủ đích cho CheckNet.

Mục đích:
  - Tạo bố cục hai cột thống nhất (bàn cờ minh họa + form đăng nhập) giới hạn chiều rộng tối đa
    và căn giữa hoàn toàn trong cửa sổ, loại bỏ khoảng trắng rời rạc và các badge quảng cáo kỹ thuật.
  - Tự động ẩn cột bàn cờ minh họa trên cửa sổ hẹp (< 820px) để ưu tiên form đăng nhập khi mở nhiều client.
  - Gom các nút tiện ích (Nhạc nền, Tiếng, Sáng/Tối, VI/EN) lên thanh công cụ mảnh góc trên phải.

Người phụ trách: Nguyễn Sĩ Lộc (STT 18 Giao diện PySide6) / Đinh Ngọc Khánh (luồng xác thực).
"""
from PySide6.QtCore import Qt
from PySide6.QtWidgets import (
    QHBoxLayout, QVBoxLayout, QLineEdit, QSpinBox, QFormLayout, QWidget, QFrame,
)
from desktop.widgets.common import AmbientBackdrop, card, divider
from desktop.widgets.board_2d import Board2D
from desktop.widgets.icons import make_logo_label, logo_pixmap, apply_icon

# Thế cờ Khai cuộc Ý (Italian Game) hợp lệ dùng làm minh họa tĩnh sắc nét trên màn hình đăng nhập.
_SHOWCASE_BOARD = (
    "r.bqk.nr"
    "pppp.ppp"
    "..n....."
    "..b.p..."
    "..B.P..."
    ".....N.."
    "PPPP.PPP"
    "RNBQK..R"
)


class AuthView(AmbientBackdrop):
    """Màn hình đăng nhập / đăng ký / vào khách với bố cục responsive hai cột."""

    def __init__(self, c):
        """Khởi tạo bố cục hai cột gồm bàn cờ minh họa và biểu mẫu đăng nhập/đăng ký."""
        super().__init__(c.settings)
        self.c = c
        self._pw_visible = False

        outer = QVBoxLayout(self)
        outer.setContentsMargins(24, 14, 24, 20)
        outer.setSpacing(0)

        # Thanh tiện ích mảnh phía trên: giữ form đăng nhập sạch, không nhồi nút phụ vào thẻ form.
        topbar = QHBoxLayout()
        topbar.setSpacing(6)
        topbar.addStretch()
        self.music_btn = c.btn("Nhạc nền: Bật", "BGM: On", c.toggle_music, role="ghost")
        self.sound_btn = c.btn("Tiếng: Bật", "SFX: On", c.toggle_sound, role="ghost")
        self.theme_btn = c.btn("Sáng / Tối", "Theme", c.toggle_appearance, role="ghost")
        self.lang_btn = c.btn("VI / EN", "VI / EN", c.toggle_language, role="ghost")
        for btn in (self.music_btn, self.sound_btn, self.theme_btn, self.lang_btn):
            topbar.addWidget(btn)
        outer.addLayout(topbar)

        outer.addStretch(1)

        # Cụm nội dung trung tâm giới hạn chiều rộng tối đa để bàn cờ và form luôn liên kết chặt chẽ.
        center_row = QHBoxLayout()
        center_row.addStretch(1)

        self.content_wrap = QWidget()
        self.content_wrap.setMaximumWidth(920)
        self.content_layout = QHBoxLayout(self.content_wrap)
        self.content_layout.setContentsMargins(0, 0, 0, 0)
        self.content_layout.setSpacing(56)

        # Cột trái: Thương hiệu CheckNet + bàn cờ minh họa hợp lệ.
        self.showcase_wrap = QWidget()
        hero = QVBoxLayout(self.showcase_wrap)
        hero.setContentsMargins(0, 0, 0, 0)
        hero.setSpacing(16)

        brand_row = QHBoxLayout()
        brand_row.setSpacing(12)
        self.logo_icon = make_logo_label(36)
        brand_row.addWidget(self.logo_icon)
        brand_title = c.lab("CheckNet", "CheckNet", "hero")
        brand_title.setWordWrap(False)
        brand_row.addWidget(brand_title)
        brand_row.addStretch()
        hero.addLayout(brand_row)

        board_wrap, board_box = card(floating=False, role="boardFrame", padding=10, spacing=0)
        board_wrap.setFixedSize(412, 412)
        self.demo_board = Board2D(c.settings)
        self.demo_board.setMinimumSize(280, 280)
        self.demo_board.set_state(
            {"board": _SHOWCASE_BOARD, "turn": "black", "last_move": "f1c4", "ply": 5, "room_id": -1},
            interactive=False,
        )
        board_box.addWidget(self.demo_board, 1)
        hero.addWidget(board_wrap, 0, Qt.AlignLeft)
        hero.addStretch(1)

        self.content_layout.addWidget(self.showcase_wrap, 0, Qt.AlignVCenter)

        # Cột phải: Thẻ đăng nhập chính gọn gàng, phân cấp rõ primary / secondary / link.
        panel, form = card(floating=True, padding=28, spacing=12)
        panel.setMinimumWidth(340)
        panel.setMaximumWidth(408)

        # Thương hiệu thu gọn chỉ hiện khi ẩn bàn cờ minh họa trên cửa sổ nhỏ.
        self.compact_brand = QWidget()
        cb_row = QHBoxLayout(self.compact_brand)
        cb_row.setContentsMargins(0, 0, 0, 4)
        cb_row.setSpacing(10)
        self.compact_logo = make_logo_label(28)
        cb_row.addWidget(self.compact_logo)
        cb_row.addWidget(c.lab("CheckNet", "CheckNet", "brandTitle"))
        cb_row.addStretch()
        self.compact_brand.hide()
        form.addWidget(self.compact_brand)

        form.addWidget(c.lab("Đăng nhập", "Sign in", "title"))
        form.addWidget(c.lab(
            "Đăng nhập để lưu lịch sử và điểm Elo.",
            "Sign in to save match history and Elo rating.",
            "subtitle",
        ))
        form.addSpacing(4)

        self.name = QLineEdit()
        self.name.setMaxLength(24)
        self.name.setText("Loc")
        self.name.setMinimumHeight(38)

        self.password = QLineEdit()
        self.password.setEchoMode(QLineEdit.Password)
        self.password.setMaxLength(128)
        self.password.setMinimumHeight(38)

        # Nút hiện/ẩn mật khẩu gắn gọn cạnh trường mật khẩu.
        pw_row = QHBoxLayout()
        pw_row.setSpacing(6)
        pw_row.addWidget(self.password, 1)
        self.pw_toggle_btn = c.btn("", "", self.toggle_password_visibility, role="ghost")
        self.pw_toggle_btn.setFixedSize(38, 38)
        self.pw_toggle_btn.setFocusPolicy(Qt.NoFocus)
        pw_row.addWidget(self.pw_toggle_btn)

        form.addWidget(c.lab("Tên người chơi", "Username", "fieldLabel"))
        form.addWidget(self.name)
        form.addWidget(c.lab("Mật khẩu", "Password", "fieldLabel"))
        form.addLayout(pw_row)

        # Vùng giữ chỗ thông báo lỗi cố định chiều cao tối thiểu để giao diện không nhảy layout.
        self.error_wrap = QWidget()
        self.error_wrap.setMinimumHeight(36)
        err_layout = QVBoxLayout(self.error_wrap)
        err_layout.setContentsMargins(0, 2, 0, 2)
        err_layout.setSpacing(0)
        self.error = c.lab("", "", "errorText")
        self.error.hide()
        err_layout.addWidget(self.error)
        form.addWidget(self.error_wrap)

        # Primary CTA xanh ô-liu (không dùng màu đỏ), theo sau là nút Khách trung tính.
        self.login = c.btn("Đăng nhập", "Sign in", lambda: c.authenticate(1), primary=True)
        self.login.setMinimumHeight(40)
        form.addWidget(self.login)

        self.guest = c.btn("Chơi với tư cách khách", "Play as guest", lambda: c.authenticate(0))
        self.guest.setMinimumHeight(38)
        form.addWidget(self.guest)

        self.resume = c.btn("Khôi phục phiên gần nhất", "Resume last session", lambda: c.authenticate(3), role="tonal")
        self.resume.setMinimumHeight(36)
        self.resume.setVisible(False)
        form.addWidget(self.resume)

        form.addSpacing(2)
        form.addWidget(divider())

        # Liên kết phụ: Tạo tài khoản & Cấu hình máy chủ (mở rộng khi cần).
        footer_row = QHBoxLayout()
        footer_row.setSpacing(8)
        self.register = c.btn("Tạo tài khoản", "Create account", lambda: c.authenticate(2), role="linkBtn")
        self.advanced_toggle = c.btn("Cấu hình máy chủ", "Server settings", role="linkBtn")
        self.advanced_toggle.setCheckable(True)
        footer_row.addWidget(self.register)
        footer_row.addStretch()
        footer_row.addWidget(self.advanced_toggle)
        form.addLayout(footer_row)

        self.advanced = QFrame()
        self.advanced.setObjectName("subPanel")
        fields = QFormLayout(self.advanced)
        fields.setContentsMargins(12, 10, 12, 10)
        fields.setSpacing(8)
        self.host = QLineEdit(c.settings.data["host"])
        self.port = QSpinBox()
        self.port.setRange(1, 65535)
        self.port.setValue(c.settings.data["port"])
        self.host_lbl = c.lab("Máy chủ (IP/Host)", "Server (IP/Host)", "fieldLabel")
        self.port_lbl = c.lab("Cổng TCP", "TCP Port", "fieldLabel")
        fields.addRow(self.host_lbl, self.host)
        fields.addRow(self.port_lbl, self.port)
        form.addWidget(self.advanced)
        self.advanced.hide()
        self.advanced_toggle.toggled.connect(self.advanced.setVisible)

        self.content_layout.addWidget(panel, 0, Qt.AlignVCenter)
        center_row.addWidget(self.content_wrap)
        center_row.addStretch(1)
        outer.addLayout(center_row)
        outer.addStretch(2)

        # Thứ tự Tab và phím Enter tự nhiên cho bàn phím.
        QWidget.setTabOrder(self.name, self.password)
        QWidget.setTabOrder(self.password, self.login)
        QWidget.setTabOrder(self.login, self.guest)
        QWidget.setTabOrder(self.guest, self.register)
        self.name.returnPressed.connect(self.password.setFocus)
        self.password.returnPressed.connect(lambda: c.authenticate(1))

        self.sync_theme_visuals()
        c.settings.changed.connect(self.sync_theme_visuals)

    def toggle_password_visibility(self):
        """Bật/tắt hiển thị ký tự mật khẩu và cập nhật biểu tượng con mắt."""
        self._pw_visible = not self._pw_visible
        self.password.setEchoMode(QLineEdit.Normal if self._pw_visible else QLineEdit.Password)
        self.sync_theme_visuals()

    def sync_theme_visuals(self):
        """Đồng bộ logo, icon vector và placeholder song ngữ theo theme và ngôn ngữ hiện hành."""
        pal = self.c.settings.palette()
        is_dark = self.c.settings.data.get("appearance", "dark") == "dark"
        self.logo_icon.setPixmap(logo_pixmap(36, pal["primary"], pal["on_primary"], pal["primary_pressed"]))
        self.compact_logo.setPixmap(logo_pixmap(28, pal["primary"], pal["on_primary"], pal["primary_pressed"]))

        icon_col = pal["text_secondary"]
        apply_icon(self.pw_toggle_btn, "eye_off" if self._pw_visible else "eye", icon_col, 16)
        self.pw_toggle_btn.setToolTip(self.c.settings.tr(
            "Ẩn mật khẩu" if self._pw_visible else "Hiện mật khẩu",
            "Hide password" if self._pw_visible else "Show password",
        ))
        apply_icon(self.theme_btn, "sun" if is_dark else "moon", icon_col, 15)
        apply_icon(self.lang_btn, "globe", icon_col, 15)

        self.name.setPlaceholderText(self.c.settings.tr("Nhập tên người chơi", "Enter username"))
        self.password.setPlaceholderText(self.c.settings.tr("Nhập mật khẩu", "Enter password"))

    def resizeEvent(self, event):
        """Thu gọn cột bàn cờ minh họa trên cửa sổ nhỏ (< 840px) để ưu tiên form đăng nhập."""
        super().resizeEvent(event)
        w = self.width()
        show_showcase = w >= 840
        self.showcase_wrap.setVisible(show_showcase)
        self.compact_brand.setVisible(not show_showcase)
        self.content_layout.setSpacing(56 if w >= 1080 else 32)

    def busy(self, busy):
        """Khóa các nút xác thực khi đang kết nối server để tránh gửi trùng yêu cầu."""
        for widget in (self.login, self.register, self.guest, self.resume):
            widget.setEnabled(not busy)
        if busy:
            self.login.setText(self.c.settings.tr("Đang kết nối…", "Connecting…"))
        else:
            self.login.setText(self.c.settings.tr("Đăng nhập", "Sign in"))
