"""
board_3d.py - Điểm mở rộng dự phòng cho bộ vẽ bàn cờ 3D cục bộ trong tương lai.

Mục đích: khai báo lớp giữ chỗ `Board3D` tuân theo giao diện `BoardRenderer` để phần còn lại
của ứng dụng có thể kiểm tra cờ khả dụng (`available`) mà không phụ thuộc WebEngine hay tài nguyên mạng.

Luồng xử lý chính:
  - Cung cấp hai thuộc tính trạng thái `available` và `reason` để hộp thoại cài đặt vô hiệu hóa
    tùy chọn 3D và hướng dẫn người dùng sử dụng bộ vẽ 2D SVG.

Người phụ trách: Nguyễn Sĩ Lộc (STT 18 Widgets GUI PySide6).
"""
from .board_renderer import BoardRenderer


class Board3D(BoardRenderer):
    """Lớp giữ chỗ cho renderer 3D cục bộ chưa được cài đặt."""

    available = False
    reason = "3D renderer is not installed. Use the SVG renderer."
