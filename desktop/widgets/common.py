"""
common.py - Tập hợp widget cơ sở gọn nhẹ và đồng nhất cho CheckNet Desktop.

Mục đích: cung cấp nền phẳng sạch (không gradient pastel), panel bề mặt chuẩn,
đường kẻ phân tách, nhãn PlainText an toàn, nút bấm, avatar chữ cái và combobox
để toàn bộ màn hình tuân theo một design system thống nhất.

Người phụ trách: Nguyễn Sĩ Lộc (STT 18 Widgets GUI PySide6).
"""
from PySide6.QtCore import Qt
from PySide6.QtGui import QPainter, QColor
from PySide6.QtWidgets import (
    QWidget, QLabel, QPushButton, QFrame, QVBoxLayout, QComboBox,
)
from desktop.core.theme_manager import KAIO_PALETTES


class AmbientBackdrop(QWidget):
    """Widget nền trang phẳng đồng nhất theo bảng màu Dark/Light của CheckNet."""

    def __init__(self, settings):
        """Khởi tạo nền phẳng đồng bộ theo chế độ sáng/tối từ cấu hình."""
        super().__init__()
        self._settings = settings
        self.setObjectName("page")
        self.setAttribute(Qt.WA_StyledBackground, True)
        settings.changed.connect(self.update)

    def paintEvent(self, _):
        """Tô màu nền đồng nhất theo bảng màu giao diện đang chọn."""
        p = QPainter(self)
        pal = KAIO_PALETTES.get(self._settings.data.get("appearance", "dark"), KAIO_PALETTES["dark"])
        p.fillRect(self.rect(), QColor(pal["bg"]))


def apply_float_shadow(widget, blur=16, offset_y=4, alpha=18):
    """Giữ hàm tương thích API nhưng không gắn drop-shadow nặng (phân tách bằng bề mặt và viền 1px)."""
    _ = (widget, blur, offset_y, alpha)


def divider():
    """Tạo đường kẻ phân tách ngang mảnh 1px."""
    line = QFrame()
    line.setObjectName("divider")
    line.setFrameShape(QFrame.HLine)
    return line


def label(text, role=None):
    """Tạo nhãn văn bản an toàn PlainText để ngăn chèn HTML ngoài ý muốn."""
    w = QLabel(text)
    w.setWordWrap(True)
    if role:
        w.setObjectName(role)
    w.setTextFormat(Qt.PlainText)
    return w


def button(text, callback=None, primary=False, role=None):
    """Tạo nút bấm chuẩn với con trỏ hình bàn tay và gán nhanh hàm xử lý click."""
    w = QPushButton(text)
    w.setCursor(Qt.PointingHandCursor)
    if role:
        w.setObjectName(role)
    elif primary:
        w.setObjectName("primary")
    if callback:
        w.clicked.connect(callback)
    return w


def card(floating=False, role=None, padding=18, spacing=12):
    """Tạo khung panel bề mặt phẳng đi kèm QVBoxLayout có padding và spacing chuẩn."""
    w = QFrame()
    w.setObjectName(role or ("floatCard" if floating else "card"))
    layout = QVBoxLayout(w)
    layout.setContentsMargins(padding, padding, padding, padding)
    layout.setSpacing(spacing)
    return w, layout


def avatar_circle(text="?", size=34):
    """Tạo ô avatar chữ cái đầu bo góc gọn (6px) đồng bộ hệ thống thiết kế."""
    w = QLabel(text[:1].upper() if text else "?")
    w.setObjectName("avatar")
    w.setFixedSize(size, size)
    w.setAlignment(Qt.AlignCenter)
    return w


def chip(text, role="badge"):
    """Tạo nhãn ngắn khóa định dạng văn bản thuần."""
    w = QLabel(text)
    w.setObjectName(role)
    w.setTextFormat(Qt.PlainText)
    return w


def combo(items):
    """Tạo hộp chọn `QComboBox` từ danh sách các cặp `(nhãn_hiển_thị, giá_trị_dữ_liệu)`."""
    w = QComboBox()
    for text, value in items:
        w.addItem(text, value)
    return w
