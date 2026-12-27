"""
captured_pieces.py - Dải hiển thị các quân cờ đã bị ăn dạng vector SVG gọn nhẹ.

Mục đích: vẽ danh sách quân bị bắt theo cùng bộ quân SVG mà người dùng đang chọn
trên bàn cờ chính, đảm bảo đồng bộ thẩm mỹ khi đổi theme hoặc bộ quân.

Luồng xử lý chính:
  1. Lưu danh sách ký tự quân cờ bị bắt trong thuộc tính `pieces`.
  2. Lắng nghe tín hiệu `settings.changed` để tự vẽ lại khi đổi phong cách quân cờ.
  3. Vẽ xếp chồng nhẹ từng quân cách nhau 17px nhằm tiết kiệm chiều ngang thanh thông tin.

Người phụ trách: Nguyễn Sĩ Lộc (STT 18 Widgets GUI PySide6).
"""
from PySide6.QtGui import QPainter
from PySide6.QtCore import QRectF
from PySide6.QtWidgets import QWidget
from .pieces import piece_renderer


class CapturedPieces(QWidget):
    """Widget vẽ dải quân cờ bị ăn theo chiều ngang với chiều cao cố định 26px."""

    def __init__(self, settings):
        """Khởi tạo widget quân bị ăn và đăng ký lắng nghe thay đổi bộ quân SVG.

        Args:
            settings: Đối tượng cấu hình giao diện chứa khóa `pieces`.
        """
        super().__init__()
        self.pieces = []
        self.settings = settings
        self.setFixedHeight(20)
        settings.changed.connect(self.update)

    def paintEvent(self, _):
        """Vẽ lần lượt từng quân cờ SVG trong `self.pieces` xếp lệch nhau 14px."""
        p = QPainter(self)
        p.setRenderHints(QPainter.Antialiasing | QPainter.SmoothPixmapTransform)
        for i, piece in enumerate(self.pieces):
            piece_renderer(piece, self.settings.data["pieces"]).render(p, QRectF(i * 14, 0, 20, 20))
