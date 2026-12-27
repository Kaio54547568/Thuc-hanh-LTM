"""
eval_bar.py - Thanh đánh giá ưu thế thế cờ (Evaluation Bar) theo điểm centipawn từ AI.

Mục đích: chuyển đổi điểm đánh giá `eval_cp` của công cụ AI phía server (tính bằng 1/100 quân tốt)
sang tỷ lệ chiều cao hai phần Trắng/Đen trực quan bằng hàm sigmoid, đồng thời hiển thị nhãn
điểm số hoặc ký hiệu chiếu bí (`+M`/`−M`).

Luồng xử lý chính:
  1. Cắt vùng vẽ theo khung chữ nhật bo góc bán kính 10px.
  2. Giới hạn `cp` trong `[-3000, 3000]` và ánh xạ qua sigmoid `1 / (1 + exp(-cp / 350))`
     để có tỷ lệ chiều cao mượt cho bên Trắng (phần nền còn lại là bên Đen).
  3. Vẽ nhãn điểm ở chính giữa với màu chữ đảo tương phản theo phe đang chiếm ưu thế và vẽ viền.

Người phụ trách: Tạ Hoàng Việt (STT 17c dữ liệu đánh giá ưu thế AI) / Nguyễn Sĩ Lộc (hiển thị widget UI).
"""
import math
from PySide6.QtGui import QPainter, QColor, QFont, QPainterPath
from PySide6.QtCore import Qt, QRectF
from PySide6.QtWidgets import QWidget


class EvalBar(QWidget):
    """Widget cột dọc rộng 30px hiển thị ưu thế tương đối giữa Trắng và Đen."""

    def __init__(self):
        """Khởi tạo thanh đánh giá với điểm cân bằng `cp = 0` và hướng nhìn mặc định."""
        super().__init__()
        self.cp = 0
        self.flipped = False
        self.setFixedWidth(30)

    def paintEvent(self, _):
        """Vẽ thanh ưu thế Trắng/Đen theo hàm sigmoid và nhãn điểm/chiếu bí.

        Công thức chuyển đổi:
          `fraction = 1 / (1 + exp(-clamp(cp, -3000, 3000) / 350))`
          - Khi `cp = 0`: `fraction = 0.5` (hai nửa bằng nhau).
          - Chia hệ số 350 giúp ưu thế +3.5 tốt tương ứng khoảng ~73% chiều cao và
            kẹp `±3000` ngăn hàm `exp()` tràn số khi gặp điểm chiếu bí rất lớn.

        Args:
            _: Sự kiện vẽ Qt (không sử dụng trực tiếp).
        """
        # Bước 1: Tạo vùng cắt (clip path) bo góc để phần tô Trắng/Đen không tràn khỏi viền.
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)
        clip = QPainterPath()
        clip.addRoundedRect(QRectF(self.rect()).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10)
        p.setClipPath(clip)
        p.fillRect(self.rect(), QColor("#2e2a21"))
        # Bước 2: Quy đổi centipawn sang tỷ lệ chiều cao bằng hàm sigmoid có chặn tràn số.
        fraction = 1 / (1 + math.exp(-max(-3000, min(3000, self.cp)) / 350))
        h = int(self.height() * fraction)
        # Khi bàn cờ bị lật (góc nhìn Đen), phần Trắng neo từ đỉnh xuống; bình thường neo từ đáy lên.
        p.fillRect(0, 0 if self.flipped else self.height() - h, self.width(), h, QColor("#fff8f1"))
        # Bước 3: Chọn màu chữ tương phản với vùng chiếm hơn một nửa chiều cao và định dạng số liệu.
        p.setPen(QColor("#1f1b13") if (fraction > 0.5) else QColor("#fff8f1"))
        p.setFont(QFont("Be Vietnam Pro", 8, QFont.Bold))
        # Ngưỡng |cp| >= 29000 là quy ước điểm chiếu bí (forced mate) trả về từ AI server.
        text = ("+M" if self.cp > 0 else "−M") if abs(self.cp) >= 29000 else f"{max(-99, min(99, self.cp / 100)):+.1f}"
        p.drawText(self.rect(), Qt.AlignCenter, text)
        # Bước 4: Gỡ clip để nét viền ngoài bo góc hiển thị sắc nét không bị cắt mất nửa pixel.
        p.setClipping(False)
        p.setPen(QColor(129, 118, 99, 120))
        p.drawPath(clip)
