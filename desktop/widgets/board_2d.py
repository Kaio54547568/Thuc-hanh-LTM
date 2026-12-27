"""
board_2d.py - Widget bàn cờ 2D dạng vector đáp ứng (SVG) cho giao diện PySide6.

Mục đích: hiển thị trạng thái bàn cờ 64 ô nhận từ C server, vẽ các lớp hiệu ứng
(ô nước đi cuối, ô đang chọn, vua bị chiếu, chấm nước hợp lệ, khung gợi ý, tọa độ),
chạy hoạt ảnh nội suy khi di chuyển quân cờ và phát sự kiện chọn/đi quân về lớp điều phối.
Người dùng không tự phán quyết luật cờ tại client: mọi nước đi hợp lệ và gợi ý (hint)
đều do C server cung cấp.

Luồng xử lý chính:
  1. Nhận dict trạng thái qua `set_state()`, tính ô bị chiếu và kích hoạt animation nếu có nước mới.
  2. Vẽ tuần tự nền ô cờ, lớp highlight, quân cờ tĩnh, nước hợp lệ, gợi ý, tọa độ và quân đang bay.
  3. Chuyển tọa độ chuột sang chỉ số ô 0..63, hỗ trợ chọn quân, menu phong cấp và phát tín hiệu.

Người phụ trách: Nguyễn Sĩ Lộc (STT 18 Widgets GUI PySide6).
"""
from PySide6.QtCore import Qt, QRectF, QSize, QVariantAnimation, QEasingCurve
from PySide6.QtGui import QPainter, QColor, QPen, QRadialGradient, QFont
from PySide6.QtWidgets import QSizePolicy, QMenu
from .board_renderer import BoardRenderer
from .pieces import piece_renderer
from desktop.core.theme_manager import THEMES

# Chuỗi 64 ký tự mô tả thế cờ khởi đầu theo hàng 8 xuống hàng 1 (hoa = Trắng, thường = Đen).
INITIAL = "rnbqkbnrpppppppp" + "." * 32 + "PPPPPPPPRNBQKBNR"


def square(text):
    """Chuyển ký hiệu ô đại số (ví dụ 'e2') sang chỉ số mảng 0..63.

    Chỉ số 0 tương ứng góc trên trái ('a8'), chỉ số 63 tương ứng góc dưới phải ('h1'),
    khớp với cách biểu diễn chuỗi `board` 64 ký tự từ C server.

    Args:
        text: Chuỗi tọa độ ít nhất 2 ký tự gồm cột ('a'..'h') và hàng ('1'..'8').

    Returns:
        Chỉ số ô nguyên trong khoảng 0..63.
    """
    return (8 - int(text[1])) * 8 + ord(text[0]) - 97


def coord(index):
    """Chuyển chỉ số ô 0..63 ngược lại thành ký hiệu tọa độ đại số (ví dụ 52 -> 'e2').

    Args:
        index: Chỉ số ô nguyên trong khoảng 0..63.

    Returns:
        Chuỗi 2 ký tự gồm cột ('a'..'h') và hàng ('1'..'8').
    """
    return chr(97 + index % 8) + str(8 - index // 8)


class Board2D(BoardRenderer):
    """Widget bàn cờ 2D dựa trên QPainter và ảnh vector SVG co giãn theo kích thước cửa sổ.

    Kế thừa hợp đồng `BoardRenderer` để có thể hoán đổi với renderer khác (ví dụ 3D)
    mà không làm thay đổi mã nguồn màn hình chơi cờ.
    """

    def __init__(self, settings, parent=None):
        """Khởi tạo bàn cờ 2D, bộ hoạt ảnh nội suy nước đi và liên kết cài đặt giao diện.

        Args:
            settings: Đối tượng quản lý cấu hình (theme, bộ quân, tọa độ, highlight, ngôn ngữ).
            parent: Widget cha trong cây giao diện Qt (tùy chọn).
        """
        super().__init__(parent)
        self.settings = settings
        self.state = {"board": INITIAL, "turn": "white"}
        self.flipped = False
        self.interactive = False
        self.selected = -1
        self.legal = []
        self.check_square = -1
        self.hint = ""
        # Hoạt ảnh trượt quân 160ms dùng đường cong OutCubic (nhanh đầu, chậm dần khi đáp ô).
        self.animation = QVariantAnimation(self)
        self.animation.setDuration(160)
        self.animation.setStartValue(0.0)
        self.animation.setEndValue(1.0)
        self.animation.setEasingCurve(QEasingCurve.OutCubic)
        self.animation.valueChanged.connect(lambda _: self.update())
        self.animation.finished.connect(self.update)
        self.animated_move = ""
        self.setMinimumSize(280, 280)
        self.setSizePolicy(QSizePolicy.Expanding, QSizePolicy.Expanding)
        settings.changed.connect(self.update)
        self.setMouseTracking(True)
        self.setAccessibleName("Chess board")

    def board_rect(self):
        """Tính khung hình vuông lớn nhất nằm chính giữa widget để giữ tỷ lệ 1:1 cho 8×8 ô.

        Returns:
            Đối tượng `QRectF` xác định vị trí và kích thước thực tế của vùng bàn cờ.
        """
        side = min(self.width(), self.height())
        return QRectF((self.width() - side) / 2, (self.height() - side) / 2, side, side)

    def set_orientation(self, flipped):
        """Thiết lập góc nhìn bàn cờ từ phía Trắng hay Đen.

        Args:
            flipped: `True` để xoay 180 độ (phía Đen ở dưới), `False` cho góc nhìn Trắng.
        """
        self.flipped = bool(flipped)
        self.update()

    def sizeHint(self):
        """Trả về kích thước hiển thị khuyến nghị cho layout Qt.

        Returns:
            `QSize(600, 600)` giúp bàn cờ cân đối trên cửa sổ desktop mặc định.
        """
        return QSize(600, 600)

    def set_state(self, state, interactive=False):
        """Cập nhật trạng thái bàn cờ mới từ server và kích hoạt hoạt ảnh nếu tiến thêm nước.

        Args:
            state: Dict trạng thái ván cờ (yêu cầu khóa `board` đủ 64 ký tự).
            interactive: Cho phép người chơi bấm chọn và đi quân trên bàn cờ hay chỉ xem.
        """
        # Bước 1: Bỏ qua bản tin lỗi thiếu dữ liệu 64 ô để tránh lỗi chỉ số khi vẽ.
        if len(state.get("board", "")) != 64:
            return
        self.animation.stop()
        self.animated_move = ""
        last = state.get("last_move", "")
        # Bước 2: Chỉ chạy hoạt ảnh khi cùng phòng và chỉ số ply tăng lên (tránh giật khi đổi phòng/tua lại).
        if (len(last) >= 4 and state.get("room_id") == self.state.get("room_id")
                and state.get("ply", 0) > self.state.get("ply", 0)):
            self.animated_move = last
        self.state = dict(state)
        self.interactive = interactive
        self.selected = -1
        self.legal = []
        # Bước 3: Tìm ô chứa vua bên đang tới lượt để tô hiệu ứng cảnh báo chiếu tướng.
        king = "K" if state.get("turn") == "white" else "k"
        self.check_square = state["board"].find(king) if state.get("check") else -1
        if self.animated_move:
            self.animation.start()
        self.update()

    def paintEvent(self, _):
        """Vẽ toàn bộ bàn cờ 8×8 theo từng lớp đồ họa, tọa độ và quân cờ đang di chuyển.

        Các bước vẽ:
          - Bước 1: Khởi tạo painter khử răng cưa, xác định kích thước ô và bảng màu theme.
          - Bước 2: Duyệt 64 ô theo góc nhìn hiện tại để vẽ nền, nước đi cuối, ô chọn, ô chiếu.
          - Bước 3: Vẽ quân cờ tĩnh (tạm ẩn quân tại ô đích nếu animation đang chạy), nước hợp lệ, gợi ý, tọa độ.
          - Bước 4: Vẽ quân đang trượt bằng nội suy tuyến tính giữa ô nguồn và ô đích.

        Args:
            _: Sự kiện vẽ Qt (không dùng trực tiếp vì luôn vẽ lại toàn khung).
        """
        # Bước 1: Chuẩn bị painter và tính trước danh sách ô cần làm nổi bật.
        p = QPainter(self)
        p.setRenderHints(QPainter.Antialiasing | QPainter.SmoothPixmapTransform)
        box = self.board_rect()
        unit = box.width() / 8
        light, dark = THEMES[self.settings.data["theme"]]
        board = self.state["board"]
        last = self.state.get("last_move", "")
        recent = [square(last[:2]), square(last[2:4])] if len(last) >= 4 else []
        targets = {square(m[2:4]) for m in self.legal if len(m) >= 4 and square(m[:2]) == self.selected}
        # Bước 2: Vẽ từng ô cờ (ánh xạ chỉ số view -> chỉ số dữ liệu sq khi lật bàn cờ).
        for view in range(64):
            sq = 63 - view if self.flipped else view
            row, col = divmod(view, 8)
            r = QRectF(box.x() + col * unit, box.y() + row * unit, unit, unit)
            p.fillRect(r, QColor(light if (row + col) % 2 == 0 else dark))
            if self.settings.data["highlights"] and sq in recent:
                p.fillRect(r, QColor(246, 224, 78, 125))
            if sq == self.selected:
                p.fillRect(r, QColor(245, 211, 68, 165))
                p.setPen(QPen(QColor("#f9df7a"), 3))
                p.drawRect(r.adjusted(2, 2, -2, -2))
            if sq == self.check_square:
                # Dùng gradient tỏa tròn đỏ để vua bị chiếu nổi bật mà không che mất chi tiết quân.
                gradient = QRadialGradient(r.center(), unit * .70)
                gradient.setColorAt(0, QColor("#ff3b30"))
                gradient.setColorAt(.5, QColor(255, 59, 48, 180))
                gradient.setColorAt(1, QColor(255, 59, 48, 0))
                p.fillRect(r, gradient)
                p.setPen(QPen(QColor("#ff3b30"), 3))
                p.drawRect(r.adjusted(2, 2, -2, -2))
            # Bước 3: Vẽ quân tĩnh (ẩn quân tại ô đích trong lúc animation đang bay tới đó để không bị nhân đôi).
            piece = board[sq]
            animating = self.animation.state() == QVariantAnimation.Running
            destination = square(self.animated_move[2:4]) if self.animated_move else -1
            if piece in "PNBRQKpnbrqk" and not (animating and sq == destination):
                piece_renderer(piece, self.settings.data["pieces"]).render(p, r.adjusted(unit * .025, unit * .025, -unit * .025, -unit * .025))
            if self.settings.data["highlights"] and sq in targets:
                # Ô trống vẽ chấm tròn đặc nhỏ; ô có quân địch vẽ vòng tròn rỗng bao quanh.
                p.setPen(QPen(QColor(28, 38, 24, 125), unit * .07))
                p.setBrush(QColor(28, 38, 24, 95) if piece == "." else Qt.NoBrush)
                radius = unit * (.12 if piece == "." else .43)
                p.drawEllipse(r.center(), radius, radius)
            if len(self.hint) >= 4 and coord(sq) in (self.hint[:2], self.hint[2:4]):
                p.setPen(QPen(QColor("#36cbb3"), 3))
                p.setBrush(Qt.NoBrush)
                p.drawRect(r.adjusted(4, 4, -4, -4))
            if self.settings.data["coordinates"]:
                p.setFont(QFont("Segoe UI", max(8, int(unit * .13)), QFont.Bold))
                p.setPen(QColor(dark if (row + col) % 2 == 0 else light))
                if col == 0:
                    p.drawText(r.adjusted(4, 2, -2, -2), Qt.AlignLeft | Qt.AlignTop, coord(sq)[1])
                if row == 7:
                    p.drawText(r.adjusted(2, 2, -4, -2), Qt.AlignRight | Qt.AlignBottom, coord(sq)[0])
        # Bước 4: Nội suy tuyến tính vị trí quân cờ đang di chuyển: pos(t) = a*(1-t) + b*t (t lấy từ OutCubic).
        if self.animation.state() == QVariantAnimation.Running and self.animated_move:
            source, destination = square(self.animated_move[:2]), square(self.animated_move[2:4])
            a, b = (63 - source, 63 - destination) if self.flipped else (source, destination)
            t = float(self.animation.currentValue())
            x = (a % 8) * (1 - t) + (b % 8) * t
            y = (a // 8) * (1 - t) + (b // 8) * t
            r = QRectF(box.x() + x * unit, box.y() + y * unit, unit, unit)
            piece = board[destination]
            if piece in "PNBRQKpnbrqk":
                piece_renderer(piece, self.settings.data["pieces"]).render(p, r)

    def mousePressEvent(self, event):
        """Xử lý cú nhấp chuột để chọn quân cờ, gửi yêu cầu đi quân hoặc mở menu phong cấp.

        Luồng xử lý:
          - Bước 1: Kiểm tra chế độ tương tác và đảm bảo vị trí bấm nằm trong khung bàn cờ.
          - Bước 2: Quy đổi tọa độ pixel sang chỉ số ô thực `sq` (có tính đến lật bàn cờ).
          - Bước 3: Nếu đang chọn sẵn một quân và ô mới nằm trong `self.legal`, phát `move_requested`
            (mở popup chọn Hậu/Xe/Tượng/Mã nếu nước đi có hậu tố phong cấp dài 5 ký tự).
          - Bước 4: Ngược lại, nếu ô mới chứa quân cùng phe đang tới lượt thì chọn ô và phát `selection_requested`.

        Args:
            event: Sự kiện `QMouseEvent` chứa vị trí con trỏ chuột.
        """
        # Bước 1: Chặn tương tác khi đang ở chế độ chỉ xem hoặc bấm ra ngoài vùng bàn cờ.
        r = self.board_rect()
        if not self.interactive or not r.contains(event.position()):
            return
        # Bước 2: Chuyển vị trí pixel -> chỉ số view -> chỉ số ô thật.
        cell = r.width() / 8
        view = int((event.position().y() - r.y()) / cell) * 8 + int((event.position().x() - r.x()) / cell)
        sq = 63 - view if self.flipped else view
        # Bước 3: Thử ghép thành nước đi UCI nếu trước đó đã chọn một quân hợp lệ.
        if self.selected >= 0:
            prefix = coord(self.selected) + coord(sq)
            options = [m for m in self.legal if m.startswith(prefix)]
            if options:
                # Nước phong cấp có độ dài 5 ký tự (ví dụ 'e7e8q'), cần hỏi người chơi quân muốn phong.
                if any(len(m) == 5 for m in options):
                    menu = QMenu(self)
                    for code, vi, en in [("q", "Hậu", "Queen"), ("r", "Xe", "Rook"), ("b", "Tượng", "Bishop"), ("n", "Mã", "Knight")]:
                        action = menu.addAction(self.settings.tr(vi, en))
                        action.setData(prefix + code)
                    chosen = menu.exec(self.mapToGlobal(event.position().toPoint()))
                    if chosen:
                        self.move_requested.emit(chosen.data())
                else:
                    self.move_requested.emit(options[0])
                self.selected = -1
                self.update()
                return
        # Bước 4: Chỉ cho phép chọn quân thuộc phe đang giữ lượt; server sẽ trả về danh sách nước hợp lệ.
        piece = self.state["board"][sq]
        own = piece != "." and piece.isupper() == (self.state.get("turn") == "white")
        self.selected = sq if own else -1
        if own:
            self.selection_requested.emit(sq)
        self.update()
