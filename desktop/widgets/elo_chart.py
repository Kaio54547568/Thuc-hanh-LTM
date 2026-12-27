"""
elo_chart.py - Biểu đồ biến động điểm Elo và bộ phân loại 5 bậc Rank phong cách Kaio.

Mục đích: ánh xạ điểm Elo sang tên và cặp màu của 5 bậc hạng (Đồng, Bạc, Vàng, Bạch Kim,
Đại Kiện Tướng) hỗ trợ cả chế độ sáng/tối, đồng thời vẽ biểu đồ đường (sparkline) tối đa
16 ván gần nhất kèm vùng tô chuyển sắc thể hiện xu hướng tăng/giảm.

Luồng xử lý chính:
  1. `set_history()` dựng chuỗi mốc điểm bắt đầu từ `old_elo` đầu tiên và tối đa 16 ván mới nhất.
  2. `paintEvent()` vẽ nền bo góc, lưới ngang 3 mức, quy đổi tọa độ, vẽ đường Elo + gradient,
     các điểm mốc, nhãn đầu/cuối trục X và chỉ số Elo kèm độ lệch `(±delta)`.

Người phụ trách: Tạ Hoàng Việt (STT 14 Biểu đồ biến động Elo & 5 bậc Rank).
"""
from PySide6.QtCore import Qt, QPointF, QRectF
from PySide6.QtGui import QPainter, QColor, QPen, QLinearGradient, QPainterPath, QFont
from PySide6.QtWidgets import QWidget
from desktop.core.theme_manager import KAIO_PALETTES


def elo_tier_label(elo, lang="vi"):
    """Xác định tên bậc Rank theo 5 ngưỡng điểm Elo chuẩn của hệ thống.

    Các ngưỡng: <1100 Đồng, >=1100 Bạc, >=1300 Vàng, >=1500 Bạch Kim, >=1700 Đại Kiện Tướng.

    Args:
        elo: Điểm Elo hiện tại của người chơi.
        lang: Mã ngôn ngữ hiển thị (`"vi"` hoặc `"en"`).

    Returns:
        Chuỗi tên bậc hạng đúng ngôn ngữ yêu cầu.
    """
    if elo >= 1700:
        return ("Đại Kiện Tướng", "Grandmaster")[lang == "en"]
    if elo >= 1500:
        return ("Bạch Kim", "Platinum")[lang == "en"]
    if elo >= 1300:
        return ("Vàng", "Gold")[lang == "en"]
    if elo >= 1100:
        return ("Bạc", "Silver")[lang == "en"]
    return ("Đồng", "Bronze")[lang == "en"]


def elo_tier_color(elo, appearance="light"):
    """Trả về cặp màu `(màu_nền, màu_chữ)` tương ứng bậc Rank và chế độ sáng/tối.

    Args:
        elo: Điểm Elo hiện tại để chọn bậc hạng.
        appearance: Chế độ giao diện (`"light"` hoặc `"dark"`).

    Returns:
        Tuple hai chuỗi màu hex `(bg_color, fg_color)` đảm bảo độ tương phản đọc rõ.
    """
    dark = appearance == "dark"
    if elo >= 1700:
        return ("#ffdad5", "#d9382e") if not dark else ("#5e1a16", "#ffb4a9")
    if elo >= 1500:
        return ("#c9e6ff", "#0f79ad") if not dark else ("#004b6f", "#8bceff")
    if elo >= 1300:
        return ("#fff0cc", "#8c5c00") if not dark else ("#3c2c10", "#f7d07a")
    if elo >= 1100:
        return ("#e9eef5", "#364c63") if not dark else ("#26303b", "#c3d4e6")
    return ("#f3e3d3", "#7a4424") if not dark else ("#3b2517", "#e8b490")


class EloChart(QWidget):
    """Widget biểu đồ đường hiển thị lịch sử biến động Elo của người chơi."""

    def __init__(self, settings, parent=None):
        """Khởi tạo biểu đồ Elo với chiều cao cố định gọn gàng và lắng nghe đổi theme.

        Args:
            settings: Đối tượng cấu hình giao diện chứa khóa `appearance`.
            parent: Widget cha trong cây giao diện Qt (tùy chọn).
        """
        super().__init__(parent)
        self.settings = settings
        self.points = []  # Danh sách các cặp (nhãn mốc, điểm Elo)
        self.setMinimumHeight(148)
        self.setMaximumHeight(180)
        settings.changed.connect(self.update)

    def set_history(self, current_elo, history):
        """Nạp chuỗi lịch sử Elo mới (tối đa 16 ván gần nhất) và yêu cầu vẽ lại biểu đồ.

        Args:
            current_elo: Điểm Elo hiện tại dùng làm giá trị dự phòng khi chưa có lịch sử.
            history: Danh sách dict lịch sử ván đấu gồm các khóa `game_id`, `old_elo`, `new_elo`.
        """
        pts = []
        if history:
            pts.append(("Start", int(history[0].get("old_elo", current_elo))))
            # Chỉ lấy tối đa 16 ván gần nhất để trục hoành và các chấm mốc không bị dày đặc.
            for item in history[-16:]:
                gid = item.get("game_id", 0)
                pts.append((f"#{gid}", int(item.get("new_elo", current_elo))))
        else:
            pts = [("Start", int(current_elo or 1200))]
        self.points = pts
        self.update()

    def paintEvent(self, _):
        """Vẽ khung biểu đồ bo góc, lưới ngang, đường cong Elo có vùng gradient và chú thích.

        Các bước vẽ:
          - Bước 1: Vẽ khung nền bo tròn 16px theo bảng màu theme hiện tại.
          - Bước 2: Tính biên trục tung `lo..hi` (đệm ±20 điểm, biên độ tối thiểu 60 để đồ thị không bị dẹt).
          - Bước 3: Vẽ 3 đường lưới ngang nét đứt và nhãn giá trị trục Y.
          - Bước 4: Ánh xạ từng điểm dữ liệu sang tọa độ pixel; chọn màu `secondary` nếu tăng/giữ điểm, `primary` nếu giảm.
          - Bước 5: Vẽ vùng gradient bán trong suốt dưới đường Elo và nét đường chính.
          - Bước 6: Vẽ các chấm mốc, nhãn điểm đầu/cuối trục X và tổng kết `Elo (±delta)` ở góc phải trên.

        Args:
            _: Sự kiện vẽ Qt (không sử dụng trực tiếp).
        """
        # Bước 1: Khởi tạo painter và vẽ khung nền bo góc của biểu đồ.
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)
        pal = KAIO_PALETTES.get(self.settings.data.get("appearance", "light"), KAIO_PALETTES["light"])

        rect = QRectF(self.rect()).adjusted(1, 1, -1, -1)
        bg_path = QPainterPath()
        bg_path.addRoundedRect(rect, 16, 16)
        p.fillPath(bg_path, QColor(pal["surface_lowest"]))
        p.setPen(QPen(QColor(pal["outline_variant"]), 1))
        p.drawPath(bg_path)

        if not self.points:
            return

        # Bước 2: Xác định vùng vẽ bên trong lề và mở rộng biên Y tối thiểu 60 điểm.
        pad_l, pad_r, pad_t, pad_b = 54.0, 22.0, 22.0, 26.0
        plot = QRectF(pad_l, pad_t, max(10.0, rect.width() - pad_l - pad_r), max(10.0, rect.height() - pad_t - pad_b))

        elos = [v for _, v in self.points]
        lo = min(elos) - 20
        hi = max(elos) + 20
        if hi - lo < 60:
            mid = (hi + lo) / 2.0
            lo, hi = mid - 30, mid + 30

        # Bước 3: Vẽ 3 đường lưới ngang nét đứt cùng nhãn giá trị trục Y.
        grid_pen = QPen(QColor(pal["outline_variant"]), 1, Qt.DashLine)
        label_pen = QPen(QColor(pal["on_surface_variant"]))
        p.setFont(QFont("Be Vietnam Pro", 8))
        for step in range(3):
            frac = step / 2.0
            y = plot.bottom() - frac * plot.height()
            val = int(round(lo + frac * (hi - lo)))
            p.setPen(grid_pen)
            p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y))
            p.setPen(label_pen)
            p.drawText(QRectF(6, y - 9, pad_l - 12, 18), Qt.AlignRight | Qt.AlignVCenter, str(val))

        # Bước 4: Quy đổi các mốc (nhãn, Elo) sang tọa độ pixel trên vùng vẽ.
        coords = []
        n = len(self.points)
        for idx, (_, val) in enumerate(self.points):
            x = plot.left() + (plot.width() * idx / max(1, n - 1)) if n > 1 else plot.center().x()
            y = plot.bottom() - ((val - lo) / (hi - lo)) * plot.height()
            coords.append(QPointF(x, y))

        # Đổi màu nhấn theo xu hướng: xanh/secondary khi không giảm, primary khi giảm so với mốc đầu.
        accent = QColor(pal["secondary"] if elos[-1] >= elos[0] else pal["primary"])

        # Bước 5: Vẽ vùng phủ gradient từ trên xuống dưới đường Elo và tô nét đường chính.
        if len(coords) >= 2:
            line_path = QPainterPath(coords[0])
            for pt in coords[1:]:
                line_path.lineTo(pt)

            fill_path = QPainterPath(line_path)
            fill_path.lineTo(coords[-1].x(), plot.bottom())
            fill_path.lineTo(coords[0].x(), plot.bottom())
            fill_path.closeSubpath()

            grad = QLinearGradient(0, plot.top(), 0, plot.bottom())
            c_top = QColor(accent)
            c_top.setAlpha(68)
            c_bot = QColor(accent)
            c_bot.setAlpha(6)
            grad.setColorAt(0.0, c_top)
            grad.setColorAt(1.0, c_bot)
            p.fillPath(fill_path, grad)

            p.setPen(QPen(accent, 2.6, Qt.SolidLine, Qt.RoundCap, Qt.RoundJoin))
            p.drawPath(line_path)

        # Bước 6: Vẽ chấm mốc (điểm cuối tô đặc lớn hơn) và nhãn đầu/cuối trục X.
        for idx, pt in enumerate(coords):
            is_last = idx == len(coords) - 1
            radius = 5.0 if is_last else 3.4
            p.setBrush(QColor(pal["surface_lowest"]) if not is_last else accent)
            p.setPen(QPen(accent, 2.0))
            p.drawEllipse(pt, radius, radius)

        p.setPen(QPen(QColor(pal["on_surface_variant"])))
        p.drawText(QRectF(plot.left(), plot.bottom() + 4, 80, 18), Qt.AlignLeft | Qt.AlignVCenter, self.points[0][0])
        if n > 1:
            p.drawText(QRectF(plot.right() - 80, plot.bottom() + 4, 80, 18), Qt.AlignRight | Qt.AlignVCenter, self.points[-1][0])

        # Hiển thị điểm Elo mới nhất kèm độ chênh lệch so với mốc đầu ở góc trên bên phải.
        delta = elos[-1] - elos[0]
        delta_txt = f" ({delta:+d})" if len(elos) > 1 else ""
        p.setFont(QFont("Be Vietnam Pro", 9, QFont.Bold))
        p.setPen(accent)
        p.drawText(QRectF(plot.left(), 4, plot.width(), 16), Qt.AlignRight | Qt.AlignVCenter,
                   f"Elo {elos[-1]}{delta_txt}")
