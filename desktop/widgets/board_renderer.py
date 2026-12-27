"""
board_renderer.py - Giao diện trừu tượng (hợp đồng) dùng chung cho các bộ vẽ bàn cờ.

Mục đích: tách biệt lớp điều phối màn hình chơi cờ khỏi cách vẽ cụ thể (2D SVG hoặc 3D tương lai),
định nghĩa thống nhất các tín hiệu tương tác và phương thức cập nhật trạng thái bàn cờ.

Luồng xử lý chính:
  - Mọi lớp con phải cài đặt `set_state()` để nhận dữ liệu từ server và `set_orientation()` để xoay bàn cờ.
  - Khi người dùng thao tác, lớp con phát tín hiệu `selection_requested` hoặc `move_requested`.

Người phụ trách: Nguyễn Sĩ Lộc (STT 18 Widgets GUI PySide6).
"""
from PySide6.QtCore import Signal
from PySide6.QtWidgets import QWidget


class BoardRenderer(QWidget):
    """Lớp cơ sở cho mọi widget hiển thị bàn cờ vua trong giao diện desktop."""

    # Tín hiệu phát chuỗi nước đi UCI (ví dụ 'e2e4', 'e7e8q') khi người chơi hoàn tất nước đi.
    move_requested = Signal(str)
    # Tín hiệu phát chỉ số ô (0..63) khi người chơi chọn một quân để hỏi các nước hợp lệ từ server.
    selection_requested = Signal(int)

    def set_state(self, state, interactive=False):
        """Cập nhật dữ liệu bàn cờ và chế độ cho phép tương tác chuột.

        Args:
            state: Dict trạng thái ván cờ nhận từ C server.
            interactive: `True` nếu người chơi được phép chọn và đi quân.

        Raises:
            NotImplementedError: Lớp con bắt buộc phải ghi đè phương thức này.
        """
        raise NotImplementedError

    def set_orientation(self, flipped):
        """Đổi chiều quan sát bàn cờ (phía Trắng hoặc Đen ở bên dưới).

        Args:
            flipped: `True` để xoay bàn cờ theo góc nhìn quân Đen.

        Raises:
            NotImplementedError: Lớp con bắt buộc phải ghi đè phương thức này.
        """
        raise NotImplementedError
