"""
auth_view.py - Màn hình đăng nhập & xác thực PySide6 (phong cách Kaio Material 3)

Mục đích module:
    Hiển thị màn hình chào mừng và biểu mẫu xác thực tách biệt trước khi vào sảnh,
    đồng thời cho phép người dùng cấu hình máy chủ TCP (địa chỉ IPv4/host và cổng).

Luồng xử lý chính:
    1. Dựng bố cục 2 cột: cột trái trình bày bàn cờ xem trước + nhãn giao thức;
       cột phải là thẻ xác thực nổi duy nhất trên màn hình.
    2. Người dùng nhập tên/mật khẩu rồi chọn đăng nhập (1), đăng ký (2),
       vào khách (0) hoặc khôi phục phiên gần nhất (3).
    3. Có thể mở rộng mục cấu hình máy chủ để chỉnh IPv4/port TCP trước khi kết nối.
    4. Controller bật trạng thái `busy(True)` khi đang gửi/chờ phản hồi xác thực
       để khóa các nút thao tác, tránh gửi trùng yêu cầu qua socket.

Người phụ trách:
    Nguyễn Sĩ Lộc (STT 18 Giao diện người dùng PySide6: Đăng nhập, Sảnh, Trận đấu & Replay)
"""
from PySide6.QtCore import Qt
from PySide6.QtWidgets import QHBoxLayout, QVBoxLayout, QLineEdit, QSpinBox, QFormLayout, QWidget
from desktop.widgets.common import AmbientBackdrop, card, chip
from desktop.widgets.board_2d import Board2D


class AuthView(AmbientBackdrop):
    """Màn hình xác thực người dùng kèm xem trước bàn cờ và cấu hình kết nối TCP."""

    def __init__(self, c):
        """Khởi tạo giao diện đăng nhập và gắn các sự kiện điều khiển tới controller.

        Args:
            c: Controller chính của ứng dụng, cung cấp `settings`, các helper dựng
                widget (`lab`, `btn`) và hàm xử lý (`authenticate`, `toggle_*`).
        """
        super().__init__(c.settings)
        layout = QHBoxLayout(self)
        layout.setContentsMargins(48, 36, 48, 36)
        layout.setSpacing(48)

        # Bước 1: Dựng cột trái giới thiệu dự án, bàn cờ mẫu và các chip giao thức.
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

        # Bước 2: Dựng thẻ xác thực nổi duy nhất ở cột phải.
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

        # Bước 3: Gắn các hành động xác thực theo mã chế độ của controller
        # (1: đăng nhập, 2: đăng ký, 0: vào khách, 3: khôi phục phiên gần nhất).
        # Chỉ giữ một nút CTA chính dạng filled để phân cấp thị giác rõ ràng.
        self.login = c.btn("Đăng nhập", "Sign in", lambda: c.authenticate(1), primary=True)
        form.addWidget(self.login)

        alt_row = QHBoxLayout()
        alt_row.setSpacing(10)
        self.register = c.btn("Tạo tài khoản", "Create account", lambda: c.authenticate(2), role="tonal")
        self.guest = c.btn("Vào Khách", "Play as guest", lambda: c.authenticate(0))
        alt_row.addWidget(self.register, 1)
        alt_row.addWidget(self.guest, 1)
        form.addLayout(alt_row)

        # Nút khôi phục phiên chỉ hiện khi controller phát hiện token/phiên cũ hợp lệ.
        self.resume = c.btn("Khôi phục phiên gần nhất", "Resume last session", lambda: c.authenticate(3), role="tonal")
        self.resume.setVisible(False)
        form.addWidget(self.resume)

        self.error = c.lab("", "", "errorText")
        self.error.hide()
        form.addWidget(self.error)

        # Bước 4: Tạo khung cấu hình máy chủ (IPv4/port TCP) ẩn mặc định để màn hình gọn gàng.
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

        # Thanh bật/tắt nhanh Nhạc nền và hiệu ứng âm thanh (SFX) ngay trên màn đăng nhập.
        audio_row = QHBoxLayout()
        audio_row.setSpacing(10)
        self.music_btn = c.btn("Nhạc nền: Bật", "BGM: On", c.toggle_music)
        self.sound_btn = c.btn("Tiếng: Bật", "SFX: On", c.toggle_sound)
        audio_row.addWidget(self.music_btn, 1)
        audio_row.addWidget(self.sound_btn, 1)
        form.addLayout(audio_row)

        # Bước 5: Thanh tiện ích chuyển giao diện Sáng/Tối và ngôn ngữ VI/EN.
        util_row = QHBoxLayout()
        util_row.setSpacing(10)
        util_row.addWidget(c.btn("Sáng / Tối", "Light / Dark", c.toggle_appearance), 1)
        util_row.addWidget(c.btn("VI / EN", "VI / EN", c.toggle_language), 1)
        form.addLayout(util_row)

        layout.addWidget(panel, 4, Qt.AlignVCenter)
        # Cho phép nhấn Enter ở ô mật khẩu để gửi yêu cầu đăng nhập ngay.
        self.password.returnPressed.connect(lambda: c.authenticate(1))

    def busy(self, busy):
        """Khóa hoặc mở khóa toàn bộ nút xác thực theo trạng thái chờ phản hồi mạng.

        Lý do: ngăn người dùng nhấn liên tiếp gây gửi trùng gói đăng nhập/đăng ký
        hoặc mở nhiều kết nối song song khi phiên xác thực trước chưa hoàn tất.

        Args:
            busy: True khi đang kết nối/chờ server phản hồi, False khi sẵn sàng nhận thao tác.
        """
        for widget in (self.login, self.register, self.guest, self.resume):
            widget.setEnabled(not busy)
