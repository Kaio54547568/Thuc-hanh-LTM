"""
elo_chart.py - Biểu đồ biến động điểm Elo và bộ phân loại 5 bậc Rank cho CheckNet.

Mục đích: ánh xạ điểm Elo sang tên và cặp màu tương phản cao cho cả Dark/Light mode,
đồng thời vẽ biểu đồ đường (tối đa 16 ván gần nhất) sắc nét, dễ đọc trên máy chiếu.

Vai trò trong kiến trúc CheckNet:
  - Cung cấp 2 hàm tiện ích `elo_tier_label()` và `elo_tier_color()` cho màn hình Hồ sơ,
    Bảng xếp hạng và thẻ người chơi.
  - Widget `EloChart` nhận dữ liệu lịch sử Elo từ API hồ sơ, tự chuẩn hóa khoảng giá trị
    trục tung và vẽ đồ thị bằng `QPainter` kèm gradient chuyển sắc theo chiều tăng/giảm Elo.

Người phụ trách: Tạ Hoàng Việt (STT 14 Biểu đồ biến động Elo & 5 bậc Rank).
"""
from PySide6.QtCore import Qt, QPointF, QRectF
from PySide6.QtGui import QPainter, QColor, QPen, QLinearGradient, QPainterPath, QFont
from PySide6.QtWidgets import QWidget
from desktop.core.theme_manager import KAIO_PALETTES


def elo_tier_label(elo, lang="vi"):
    """Xác định tên bậc Rank theo 5 ngưỡng điểm Elo chuẩn của hệ thống.

    Args:
        elo: Điểm Elo hiện tại của người chơi.
        lang: Mã ngôn ngữ hiển thị (`"vi"` hoặc `"en"`).

    Returns:
        Chuỗi tên bậc Rank tương ứng (`Đại Kiện Tướng` .. `Đồng` hoặc bản tiếng Anh).
    """
    # Bước 1: So sánh Elo từ ngưỡng cao nhất xuống thấp nhất để phân loại 5 bậc Rank.
    if elo >= 1700:
        return ("Đại Kiện Tướng", "Grandmaster")[lang == "en"]
    if elo >= 1500:
        return ("Bạch Kim", "Platinum")[lang == "en"]
    if elo >= 1300:
        return ("Vàng", "Gold")[lang == "en"]
    if elo >= 1100:
        return ("Bạc", "Silver")[lang == "en"]
    return ("Đồng", "Bronze")[lang == "en"]


def elo_tier_color(elo, appearance="dark"):
    """Trả về cặp màu `(màu_nền, màu_chữ)` tương ứng bậc Rank và chế độ sáng/tối.

    Args:
        elo: Điểm Elo hiện tại của người chơi.
        appearance: Chế độ giao diện (`"dark"` hoặc `"light"`).

    Returns:
        Tuple `(bg_hex, fg_hex)` đảm bảo độ tương phản cao trên cả hai nền.
    """
    # Bước 1: Xác định cờ Dark mode rồi chọn cặp màu (nền, chữ) theo từng ngưỡng Elo.
    dark = appearance == "dark"
    if elo >= 1700:
        return ("#4A2522", "#F2A19B") if dark else ("#FCE6E4", "#A8352E")
    if elo >= 1500:
        return ("#1E3545", "#8AC4E8") if dark else ("#E3F1FA", "#1F628B")
    if elo >= 1300:
        return ("#40341A", "#E8C476") if dark else ("#FBF1DA", "#8A5E14")
    if elo >= 1100:
        return ("#33363B", "#C8CED6") if dark else ("#ECEEF1", "#47525E")
    return ("#3B2D22", "#DBB291") if dark else ("#F4EAE1", "#784928")


class EloChart(QWidget):
    """Widget biểu đồ đường hiển thị lịch sử biến động Elo của người chơi.

    Thuộc tính chính:
        settings: Thể hiện `ThemeManager` cung cấp bảng màu theo `appearance`.
        points: Danh sách tuple `(nhãn_ván, điểm_elo)` dùng để vẽ đồ thị.
    """

    def __init__(self, settings, parent=None):
        """Khởi tạo widget biểu đồ Elo và đăng ký cập nhật khi đổi chủ đề.

        Args:
            settings: Thể hiện `ThemeManager` của ứng dụng.
            parent: Widget cha chứa biểu đồ.
        """
        # Bước 1: Khởi tạo QWidget, danh sách điểm rỗng và giới hạn chiều cao hiển thị.
        super().__init__(parent)
        self.settings = settings
        self.points = []
        self.setMinimumHeight(140)
        self.setMaximumHeight(176)
        # Bước 2: Tự vẽ lại biểu đồ mỗi khi người dùng đổi Dark/Light mode trong `settings`.
        settings.changed.connect(self.update)

    def set_history(self, current_elo, history):
        """Nạp chuỗi lịch sử Elo mới (tối đa 16 ván gần nhất) và yêu cầu vẽ lại biểu đồ.

        Args:
            current_elo: Điểm Elo hiện tại của người chơi (fallback khi chưa có lịch sử).
            history: Danh sách dict lịch sử biến động Elo (mỗi mục có `game_id`, `old_elo`, `new_elo`).
        """
        # Bước 1: Tạo mảng điểm mốc `pts` mới.
        pts = []
        if history:
            # Bước 2: Nếu có lịch sử, lấy `old_elo` trước ván đầu làm mốc "Start" rồi nối 16 ván gần nhất.
            pts.append(("Start", int(history[0].get("old_elo", current_elo))))
            for item in history[-16:]:
                gid = item.get("game_id", 0)
                pts.append((f"#{gid}", int(item.get("new_elo", current_elo))))
        else:
            # Bước 3: Chưa có ván nào thì hiển thị một điểm khởi đầu mặc định (1200 nếu chưa có Elo).
            pts = [("Start", int(current_elo or 1200))]
        # Bước 4: Cập nhật dữ liệu và lên lịch repaint widget.
        self.points = pts
        self.update()

    def paintEvent(self, _):
        """Vẽ khung nền, lưới tham chiếu và đường biến động điểm Elo."""
        # Bước 1: Tạo QPainter khử răng cưa và lấy bảng màu tương ứng chế độ sáng/tối.
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)
        pal = KAIO_PALETTES.get(self.settings.data.get("appearance", "dark"), KAIO_PALETTES["dark"])

        # Bước 2: Vẽ khung chữ nhật bo góc 8px làm nền và viền ngoài cho biểu đồ.
        rect = QRectF(self.rect()).adjusted(0.5, 0.5, -0.5, -0.5)
        bg_path = QPainterPath()
        bg_path.addRoundedRect(rect, 8, 8)
        p.fillPath(bg_path, QColor(pal["input_bg"]))
        p.setPen(QPen(QColor(pal["border"]), 1))
        p.drawPath(bg_path)

        # Bước 3: Bỏ qua phần vẽ đồ thị nếu chưa có dữ liệu điểm nào.
        if not self.points:
            return

        # Bước 4: Tính vùng vẽ lõi (`plot`) sau khi chừa lề cho nhãn trục tung và trục hoành.
        pad_l, pad_r, pad_t, pad_b = 50.0, 20.0, 24.0, 24.0
        plot = QRectF(pad_l, pad_t, max(10.0, rect.width() - pad_l - pad_r), max(10.0, rect.height() - pad_t - pad_b))

        # Bước 5: Xác định biên dưới/trên (`lo`..`hi`) và nới tối thiểu 60 điểm để đường không bị dẹt.
        elos = [v for _, v in self.points]
        lo = min(elos) - 20
        hi = max(elos) + 20
        if hi - lo < 60:
            mid = (hi + lo) / 2.0
            lo, hi = mid - 30, mid + 30

        # Bước 6: Vẽ 3 đường lưới tham chiếu ngang (đáy, giữa, đỉnh) kèm giá trị Elo bên trái.
        grid_pen = QPen(QColor(pal["border_subtle"]), 1, Qt.DashLine)
        label_pen = QPen(QColor(pal["text_muted"]))
        p.setFont(QFont("Segoe UI", 8))
        for step in range(3):
            frac = step / 2.0
            y = plot.bottom() - frac * plot.height()
            val = int(round(lo + frac * (hi - lo)))
            p.setPen(grid_pen)
            p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y))
            p.setPen(label_pen)
            p.drawText(QRectF(4, y - 9, pad_l - 10, 18), Qt.AlignRight | Qt.AlignVCenter, str(val))

        # Bước 7: Quy đổi từng điểm Elo sang tọa độ pixel (căn giữa theo trục X nếu chỉ có 1 điểm).
        coords = []
        n = len(self.points)
        for idx, (_, val) in enumerate(self.points):
            x = plot.left() + (plot.width() * idx / max(1, n - 1)) if n > 1 else plot.center().x()
            y = plot.bottom() - ((val - lo) / (hi - lo)) * plot.height()
            coords.append(QPointF(x, y))

        # Bước 8: Chọn màu nhấn (xanh `primary` nếu Elo không giảm, đỏ `danger` nếu Elo giảm).
        accent = QColor(pal["primary"] if elos[-1] >= elos[0] else pal["danger"])

        # Bước 9: Nếu có từ 2 điểm trở lên, vẽ vùng tô gradient mờ bên dưới và đường nối nét liền.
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
            c_top.setAlpha(48)
            c_bot = QColor(accent)
            c_bot.setAlpha(4)
            grad.setColorAt(0.0, c_top)
            grad.setColorAt(1.0, c_bot)
            p.fillPath(fill_path, grad)

            p.setPen(QPen(accent, 2.2, Qt.SolidLine, Qt.RoundCap, Qt.RoundJoin))
            p.drawPath(line_path)

        # Bước 10: Vẽ các chấm tròn tại từng mốc ván (chấm cuối tô đặc và lớn hơn để làm nổi bật).
        for idx, pt in enumerate(coords):
            is_last = idx == len(coords) - 1
            radius = 4.5 if is_last else 3.0
            p.setBrush(QColor(pal["input_bg"]) if not is_last else accent)
            p.setPen(QPen(accent, 1.8))
            p.drawEllipse(pt, radius, radius)

        # Bước 11: Ghi nhãn mốc đầu và mốc cuối dọc theo đáy vùng vẽ.
        p.setPen(QPen(QColor(pal["text_muted"])))
        p.drawText(QRectF(plot.left(), plot.bottom() + 4, 80, 16), Qt.AlignLeft | Qt.AlignVCenter, self.points[0][0])
        if n > 1:
            p.drawText(QRectF(plot.right() - 80, plot.bottom() + 4, 80, 16), Qt.AlignRight | Qt.AlignVCenter, self.points[-1][0])

        # Bước 12: Tính độ biến thiên Elo tổng cộng và hiển thị ở góc trên bên phải.
        delta = elos[-1] - elos[0]
        delta_txt = f" ({delta:+d})" if len(elos) > 1 else ""
        p.setFont(QFont("Segoe UI", 9, QFont.DemiBold))
        p.setPen(accent)
        p.drawText(QRectF(plot.left(), 4, plot.width(), 16), Qt.AlignRight | Qt.AlignVCenter,
                   f"Elo {elos[-1]}{delta_txt}")
