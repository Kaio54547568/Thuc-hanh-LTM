"""
common.py - Tập hợp widget cơ sở và hàm tạo nhanh thành phần UI theo phong cách Kaio M3.

Mục đích: tái sử dụng nền loang màu nhẹ (ambient backdrop), thẻ phẳng/nổi có đổ bóng,
nhãn văn bản an toàn PlainText, nút bấm, ảnh đại diện chữ cái, chip trạng thái và combobox
nhằm giữ đồng nhất thiết kế giữa mọi trang màn hình desktop.

Luồng xử lý chính:
  - `AmbientBackdrop` vẽ nền theo bảng màu `KAIO_PALETTES` hiện hành bằng 2 radial gradient.
  - Các hàm factory gán sẵn `objectName` (role) để stylesheet QSS định dạng tập trung.

Người phụ trách: Nguyễn Sĩ Lộc (STT 18 Widgets GUI PySide6).
"""
from PySide6.QtCore import Qt, QPointF
from PySide6.QtGui import QPainter, QColor, QRadialGradient
from PySide6.QtWidgets import (
    QWidget, QLabel, QPushButton, QFrame, QVBoxLayout, QComboBox,
    QGraphicsDropShadowEffect,
)
from desktop.core.theme_manager import KAIO_PALETTES


class AmbientBackdrop(QWidget):
    """Widget nền trang vẽ hiệu ứng ánh sáng tỏa tròn ấm áp (không dùng bộ lọc blur nặng)."""

    def __init__(self, settings):
        """Khởi tạo nền trang và tự động vẽ lại khi người dùng đổi chế độ sáng/tối.

        Args:
            settings: Đối tượng quản lý cấu hình giao diện chứa khóa `appearance`.
        """
        super().__init__()
        self._settings = settings
        self.setObjectName("page")
        # Bật WA_StyledBackground để QWidget tôn trọng các thuộc tính nền từ QSS nếu có.
        self.setAttribute(Qt.WA_StyledBackground, True)
        settings.changed.connect(self.update)

    def paintEvent(self, _):
        """Vẽ màu nền chính cùng hai lớp gradient tròn đối xứng tạo chiều sâu thị giác.

        Args:
            _: Sự kiện vẽ Qt (không sử dụng trực tiếp).
        """
        # Bước 1: Tô nền phẳng theo bảng màu light/dark hiện tại.
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)
        pal = KAIO_PALETTES.get(self._settings.data.get("appearance", "light"), KAIO_PALETTES["light"])
        p.fillRect(self.rect(), QColor(pal["bg"]))

        # Bước 2: Phủ hai vầng sáng tỏa tròn ở góc trên trái và dưới phải (tự tắt dần về alpha 0).
        w, h = float(self.width()), float(self.height())
        r1 = max(w, h) * 0.58
        g1 = QRadialGradient(QPointF(w * 0.12, h * 0.14), r1)
        g1.setColorAt(0.0, QColor(*pal["ambient_a"]))
        g1.setColorAt(1.0, QColor(0, 0, 0, 0))
        p.fillRect(self.rect(), g1)

        r2 = max(w, h) * 0.52
        g2 = QRadialGradient(QPointF(w * 0.88, h * 0.82), r2)
        g2.setColorAt(0.0, QColor(*pal["ambient_b"]))
        g2.setColorAt(1.0, QColor(0, 0, 0, 0))
        p.fillRect(self.rect(), g2)


def apply_float_shadow(widget, blur=30, offset_y=10, alpha=26):
    """Gắn hiệu ứng đổ bóng mềm cho thẻ nổi (floating card) bằng QGraphicsDropShadowEffect.

    Args:
        widget: Widget Qt cần tạo bóng.
        blur: Bán kính làm mờ bóng.
        offset_y: Độ lệch bóng theo trục dọc xuống dưới.
        alpha: Độ đậm trong suốt của bóng (0..255).
    """
    shadow = QGraphicsDropShadowEffect(widget)
    shadow.setBlurRadius(blur)
    shadow.setOffset(0, offset_y)
    shadow.setColor(QColor(15, 23, 42, alpha))
    widget.setGraphicsEffect(shadow)


def label(text, role=None):
    """Tạo nhãn văn bản tự động xuống dòng và khóa chế độ PlainText để tránh lỗi chèn HTML.

    Args:
        text: Nội dung hiển thị thuần văn bản.
        role: Tên `objectName` dùng để áp style QSS (tùy chọn).

    Returns:
        Đối tượng `QLabel` đã cấu hình.
    """
    w = QLabel(text)
    w.setWordWrap(True)
    if role:
        w.setObjectName(role)
    w.setTextFormat(Qt.PlainText)
    return w


def button(text, callback=None, primary=False, role=None):
    """Tạo nút bấm chuẩn với con trỏ hình bàn tay và gán nhanh hàm xử lý click.

    Args:
        text: Nhãn hiển thị trên nút.
        callback: Hàm gọi lại khi người dùng bấm nút (tùy chọn).
        primary: Đặt `objectName="primary"` nếu `True` và không truyền `role`.
        role: Tên `objectName` tùy chỉnh để QSS áp kiểu riêng (ưu tiên hơn `primary`).

    Returns:
        Đối tượng `QPushButton` đã cấu hình.
    """
    w = QPushButton(text)
    w.setCursor(Qt.PointingHandCursor)
    if role:
        w.setObjectName(role)
    elif primary:
        w.setObjectName("primary")
    if callback:
        w.clicked.connect(callback)
    return w


def card(floating=False, role=None, padding=24, spacing=14):
    """Tạo khung thẻ (QFrame) đi kèm QVBoxLayout có lề và khoảng cách chuẩn.

    Args:
        floating: `True` để dùng kiểu `floatCard` kèm hiệu ứng đổ bóng.
        role: Tên `objectName` ghi đè mặc định (`floatCard`/`card`).
        padding: Khoảng đệm trong cả 4 cạnh (pixel).
        spacing: Khoảng cách giữa các phần tử con trong layout dọc (pixel).

    Returns:
        Tuple `(widget_khung, layout_dọc)` để bên gọi thêm nội dung trực tiếp.
    """
    w = QFrame()
    w.setObjectName(role or ("floatCard" if floating else "card"))
    if floating:
        apply_float_shadow(w)
    layout = QVBoxLayout(w)
    layout.setContentsMargins(padding, padding, padding, padding)
    layout.setSpacing(spacing)
    return w, layout


def avatar_circle(text="?", size=38):
    """Tạo vòng tròn ảnh đại diện hiển thị chữ cái đầu viết hoa của tên người chơi.

    Args:
        text: Tên hoặc chuỗi nguồn lấy ký tự đầu (rỗng sẽ dùng '?').
        size: Đường kính hình tròn (pixel).

    Returns:
        Đối tượng `QLabel` hình vuông cố định đã căn giữa.
    """
    w = QLabel(text[:1].upper() if text else "?")
    w.setObjectName("avatar")
    w.setFixedSize(size, size)
    w.setAlignment(Qt.AlignCenter)
    return w


def chip(text, role="chipSecondary"):
    """Tạo nhãn huy hiệu ngắn (chip/pill) khóa định dạng văn bản thuần.

    Args:
        text: Nội dung hiển thị trong chip.
        role: Tên `objectName` xác định màu sắc chip trong QSS.

    Returns:
        Đối tượng `QLabel` đã cấu hình.
    """
    w = QLabel(text)
    w.setObjectName(role)
    w.setTextFormat(Qt.PlainText)
    return w


def combo(items):
    """Tạo hộp chọn `QComboBox` từ danh sách các cặp `(nhãn_hiển_thị, giá_trị_dữ_liệu)`.

    Args:
        items: Chuỗi lặp gồm các tuple `(text, value)`.

    Returns:
        Đối tượng `QComboBox` đã nạp đủ lựa chọn.
    """
    w = QComboBox()
    for text, value in items:
        w.addItem(text, value)
    return w
