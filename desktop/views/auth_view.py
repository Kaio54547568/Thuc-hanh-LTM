"""Standalone Kaio Material 3 authentication screen."""
from PySide6.QtCore import Qt
from PySide6.QtWidgets import QHBoxLayout, QVBoxLayout, QLineEdit, QSpinBox, QFormLayout, QWidget
from desktop.widgets.common import AmbientBackdrop, card, chip
from desktop.widgets.board_2d import Board2D


class AuthView(AmbientBackdrop):
    def __init__(self, c):
        super().__init__(c.settings)
        layout = QHBoxLayout(self)
        layout.setContentsMargins(48, 36, 48, 36)
        layout.setSpacing(48)

        # Left showcase: editorial typography + clean board preview + semantic protocol chips.
        hero = QVBoxLayout()
        hero.setSpacing(12)
        hero.addWidget(c.lab("CHESS NETWORK LAB · C11 TCP + UDP", "CHESS NETWORK LAB · C11 TCP + UDP", "eyebrow"))
        hero.addWidget(c.lab("Cờ Vua Mạng", "Network Chess", "hero"))
        hero.addWidget(c.lab(
            "Một bàn cờ ấm áp, phản hồi tức thì qua socket C thuần — thách đấu 1–1, luyện tập AI song song và xem trực tiếp qua UDP.",
            "Warm, focused online chess powered by native C sockets — play 1v1, train with threaded AI, and spectate live over UDP.",
            "subtitle",
        ))
        hero.addSpacing(6)

        board_wrap, board_box = card(floating=False, role="boardFrame", padding=14, spacing=0)
        board_wrap.setMaximumSize(520, 520)
        demo = Board2D(c.settings)
        demo.setMinimumSize(360, 360)
        board_box.addWidget(demo, 1)
        hero.addWidget(board_wrap, 1, Qt.AlignCenter)

        chips = QHBoxLayout()
        chips.setSpacing(10)
        chips.addWidget(chip("TCP 4B Framing", "chipPrimary"))
        chips.addWidget(chip("UDP Live :5556", "chipSecondary"))
        chips.addWidget(chip("AI pthread · PBKDF2", "chipTertiary"))
        chips.addStretch()
        hero.addLayout(chips)
        layout.addLayout(hero, 6)

        # Right floating auth card (the single elevated surface on this screen).
        panel, form = card(floating=True, padding=28, spacing=12)
        panel.setMaximumWidth(450)
        panel.setMinimumWidth(380)
        form.addWidget(c.lab("ĐĂNG NHẬP", "SIGN IN", "eyebrow"))
        form.addWidget(c.lab("Chào mừng trở lại", "Welcome back", "title"))
        form.addWidget(c.lab(
            "Đăng nhập tài khoản để tính điểm Elo và lưu lịch sử ván đấu.",
            "Sign in to track your Elo rating and full match history.",
            "subtitle",
        ))
        form.addSpacing(4)

        self.name = QLineEdit()
        self.name.setPlaceholderText("Username")
        self.name.setMaxLength(24)
        self.name.setText("Loc")
        self.password = QLineEdit()
        self.password.setEchoMode(QLineEdit.Password)
        self.password.setMaxLength(128)
        self.password.setPlaceholderText("Password")

        form.addWidget(c.lab("Tên người chơi", "Username"))
        form.addWidget(self.name)
        form.addWidget(c.lab("Mật khẩu", "Password"))
        form.addWidget(self.password)
        form.addSpacing(4)

        # Single filled primary CTA in this region; secondary actions grouped cleanly below.
        self.login = c.btn("Đăng nhập", "Sign in", lambda: c.authenticate(1), primary=True)
        form.addWidget(self.login)

        alt_row = QHBoxLayout()
        alt_row.setSpacing(10)
        self.register = c.btn("Tạo tài khoản", "Create account", lambda: c.authenticate(2), role="tonal")
        self.guest = c.btn("Vào Khách", "Play as guest", lambda: c.authenticate(0))
        alt_row.addWidget(self.register, 1)
        alt_row.addWidget(self.guest, 1)
        form.addLayout(alt_row)

        self.resume = c.btn("Khôi phục phiên gần nhất", "Resume last session", lambda: c.authenticate(3), role="tonal")
        self.resume.setVisible(False)
        form.addWidget(self.resume)

        self.error = c.lab("", "", "errorText")
        self.error.hide()
        form.addWidget(self.error)

        self.advanced_toggle = c.btn("Cấu hình máy chủ", "Server settings")
        self.advanced_toggle.setCheckable(True)
        form.addWidget(self.advanced_toggle)

        self.advanced = QWidget()
        fields = QFormLayout(self.advanced)
        fields.setContentsMargins(4, 6, 4, 6)
        fields.setSpacing(10)
        self.host = QLineEdit(c.settings.data["host"])
        self.port = QSpinBox()
        self.port.setRange(1, 65535)
        self.port.setValue(c.settings.data["port"])
        fields.addRow("IPv4 / Host", self.host)
        fields.addRow("Port TCP", self.port)
        form.addWidget(self.advanced)
        self.advanced.hide()
        self.advanced_toggle.toggled.connect(self.advanced.setVisible)

        audio_row = QHBoxLayout()
        audio_row.setSpacing(10)
        self.music_btn = c.btn("Nhạc nền: Bật", "BGM: On", c.toggle_music)
        self.sound_btn = c.btn("Tiếng: Bật", "SFX: On", c.toggle_sound)
        audio_row.addWidget(self.music_btn, 1)
        audio_row.addWidget(self.sound_btn, 1)
        form.addLayout(audio_row)

        util_row = QHBoxLayout()
        util_row.setSpacing(10)
        util_row.addWidget(c.btn("Sáng / Tối", "Light / Dark", c.toggle_appearance), 1)
        util_row.addWidget(c.btn("VI / EN", "VI / EN", c.toggle_language), 1)
        form.addLayout(util_row)

        layout.addWidget(panel, 4, Qt.AlignVCenter)
        self.password.returnPressed.connect(lambda: c.authenticate(1))

    def busy(self, busy):
        for widget in (self.login, self.register, self.guest, self.resume):
            widget.setEnabled(not busy)
