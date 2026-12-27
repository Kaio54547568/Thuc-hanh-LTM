"""
eval_bar.py - Thanh đánh giá ưu thế thế cờ (Evaluation Bar) theo điểm centipawn từ AI.

Mục đích:
  - Quy đổi `eval_cp` (1/100 tốt) sang tỷ lệ chiều cao Trắng/Đen bằng hàm sigmoid.
  - Neo nhãn điểm ở đầu trên hoặc đầu dưới (trong đúng vùng màu có đủ không gian) để chữ
    không bao giờ bị cắt ngang hay trùng lên ranh giới giữa hai vùng Trắng/Đen.

Người phụ trách: Tạ Hoàng Việt (STT 17c dữ liệu đánh giá ưu thế AI) / Nguyễn Sĩ Lộc (widget UI).
"""
import math
from PySide6.QtGui import QPainter, QColor, QFont, QFontMetrics, QPainterPath
from PySide6.QtCore import Qt, QRectF
from PySide6.QtWidgets import QWidget


class EvalBar(QWidget):
    """Widget cột dọc rộng 36px hiển thị ưu thế Trắng/Đen sắc nét, không clip text."""

    def __init__(self):
        """Khởi tạo thanh đánh giá thế trận với điểm mặc định 0 (cân bằng)."""
        super().__init__()
        self.cp = 0
        self.flipped = False
        self.setFixedWidth(36)

    def _format_score(self):
        """Định dạng điểm centipawn hoặc chiếu bí thành chuỗi ngắn để hiển thị trên thanh."""
        if abs(self.cp) >= 29000:
            return "M" if self.cp > 0 else "-M"
        val = max(-99.9, min(99.9, self.cp / 100.0))
        if abs(val) < 0.05:
            return "0.0"
        if abs(val) >= 10.0:
            return f"{val:+.0f}"
        return f"{val:+.1f}"

    def paintEvent(self, _):
        """Vẽ cột tỷ lệ ưu thế Trắng/Đen theo hàm sigmoid và neo nhãn điểm tránh bị cắt chữ."""
        w, total_h = self.width(), self.height()
        if w <= 2 or total_h <= 2:
            return

        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)

        rect = QRectF(0.5, 0.5, w - 1.0, total_h - 1.0)
        clip = QPainterPath()
        clip.addRoundedRect(rect, 5, 5)
        p.setClipPath(clip)

        dark_col = QColor("#3A3834")
        light_col = QColor("#ECEAE4")
        p.fillRect(self.rect(), dark_col)

        # Sigmoid kẹp ±3000cp để đường chuyển mượt và không tràn số khi chiếu bí.
        fraction = 1.0 / (1.0 + math.exp(-max(-3000, min(3000, self.cp)) / 350.0))
        white_h = int(round(total_h * fraction))
        if self.flipped:
            p.fillRect(0, 0, w, white_h, light_col)
        else:
            p.fillRect(0, total_h - white_h, w, white_h, light_col)

        # Neo chữ ở phía phe đang chiếm ưu thế (hoặc bên dưới khi cân bằng 0.0) để luôn nằm gọn 1 màu nền.
        white_ahead = self.cp >= 0
        place_top = (white_ahead and self.flipped) or ((not white_ahead) and (not self.flipped))
        # Nếu vùng đặt chữ quá hẹp (< 24px), đảo sang đầu đối diện để chắc chắn không bị cắt.
        region_h = white_h if white_ahead else (total_h - white_h)
        if region_h < 24:
            place_top = not place_top
            text_on_light = (place_top and self.flipped) or ((not place_top) and (not self.flipped))
        else:
            text_on_light = white_ahead

        text = self._format_score()
        font = QFont("Segoe UI", 8, QFont.Bold)
        fm = QFontMetrics(font)
        if fm.horizontalAdvance(text) > w - 4:
            font.setPointSize(7)
        p.setFont(font)
        p.setPen(QColor("#1F1E1B") if text_on_light else QColor("#F2F1ED"))

        label_rect = QRectF(1, 5, w - 2, 18) if place_top else QRectF(1, total_h - 23, w - 2, 18)
        p.drawText(label_rect, Qt.AlignCenter, text)

        p.setClipping(False)
        p.setPen(QColor(115, 112, 105, 130))
        p.drawPath(clip)
