"""
icons.py - Thư viện biểu tượng vector SVG tối giản và logo quân mã CheckNet.

Vai trò trong CheckNet:
  - Cung cấp bộ icon đơn sắc đồng nhất cho sidebar, thanh công cụ bàn cờ, nút điều khiển
    âm thanh/chủ đề và logo quân mã thương hiệu trên các màn hình PySide6 (không phụ thuộc
    emoji hay ảnh bitmap mờ).
Luồng xử lý chính:
  - Chọn chuỗi SVG gốc (`_ICON_PATHS` hoặc `_LOGO_SVG`) -> thay màu động -> render qua
    `QSvgRenderer` lên `QPixmap` HiDPI 2x -> lưu đệm vào `_ICON_CACHE` / `_LOGO_CACHE` để tái
    sử dụng tức thì khi repaint hoặc chuyển view.
"""
from PySide6.QtCore import QByteArray, QRectF, QSize, Qt
from PySide6.QtGui import QIcon, QPainter, QPixmap
from PySide6.QtSvg import QSvgRenderer
from PySide6.QtWidgets import QLabel


# Mẫu SVG logo quân mã CheckNet tối giản dạng hình học sắc nét (viewBox 0 0 32 32).
# Gồm 3 placeholder định dạng: {bg} (nền bo góc), {border} (viền mảnh), {fg} (hình quân mã).
_LOGO_SVG = """<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 32 32">
  <rect x="1.5" y="1.5" width="29" height="29" rx="7" fill="{bg}" stroke="{border}" stroke-width="1.2"/>
  <path d="M9.5 24.5h13v-2.4H9.5v2.4zm1.4-4h10.2c-.3-3.2-1.4-5.4-1.4-7.6 0-2.5 1.1-4.1 1.6-5.2-.9-.5-2.3-.9-3.9-.9-1.2 0-2.4.3-3.4.9l-1.5-1.3-.9 1.4.8 1.5c-1.5 1.1-2.7 2.8-3.3 4.6l2.5 1.2c.6-.8 1.4-1.3 2.5-1.4-.3 1.4-1.3 2.9-2.2 4.3-.4.7-.5 1.6-.4 2.5z" fill="{fg}"/>
  <circle cx="15.2" cy="10.7" r="1.15" fill="{bg}"/>
</svg>"""

# Tập đường nét icon chuẩn 24x24, độ dày nét stroke=1.8 đồng nhất (không dùng emoji).
# Từ khóa "currentColor" trong một số icon sẽ được thay bằng màu `color` khi render.
_ICON_PATHS = {
    # Biểu tượng lưới 4 ô (chế độ Đấu trường / Arena)
    "arena": (
        '<rect x="3" y="3" width="8" height="8" rx="1.5"/>'
        '<rect x="13" y="3" width="8" height="8" rx="1.5" fill="currentColor" fill-opacity="0.18"/>'
        '<rect x="3" y="13" width="8" height="8" rx="1.5" fill="currentColor" fill-opacity="0.18"/>'
        '<rect x="13" y="13" width="8" height="8" rx="1.5"/>'
    ),
    # Biểu tượng robot (chế độ Đấu với AI)
    "ai": (
        '<rect x="5" y="6" width="14" height="12" rx="2.5"/>'
        '<path d="M9 11h.01M15 11h.01M9.5 14.8h5M12 3v3M3 10h2M3 14h2M19 10h2M19 14h2"/>'
    ),
    # Biểu tượng người dùng (Hồ sơ cá nhân)
    "profile": (
        '<circle cx="12" cy="8.5" r="3.5"/>'
        '<path d="M5 19.5c1.2-3.2 4-4.8 7-4.8s5.8 1.6 7 4.8"/>'
    ),
    # Biểu tượng sóng phát trực tiếp (Xem Live / Khán giả)
    "live": (
        '<circle cx="12" cy="12" r="2.2" fill="currentColor"/>'
        '<path d="M7.8 16.2a6 6 0 0 1 0-8.4M16.2 7.8a6 6 0 0 1 0 8.4M4.9 19.1a10 10 0 0 1 0-14.2M19.1 4.9a10 10 0 0 1 0 14.2"/>'
    ),
    # Biểu tượng cúp (Giải đấu / Thành tích)
    "trophy": (
        '<path d="M8 4h8v5a4 4 0 0 1-8 0V4zM8 6H5v2a3 3 0 0 0 3 3M16 6h3v2a3 3 0 0 1-3 3M12 13v4M9 20h6M10 17h4"/>'
    ),
    # Biểu tượng cột xếp hạng (Bảng xếp hạng Elo)
    "leaderboard": (
        '<path d="M4 20h16M6 20v-7h3.5v7M10.25 20V6h3.5v14M14.5 20v-10H18v10"/>'
    ),
    # Biểu tượng máy chủ (Trạng thái / Kết nối Server)
    "server": (
        '<rect x="4" y="4" width="16" height="6" rx="1.5"/>'
        '<rect x="4" y="14" width="16" height="6" rx="1.5"/>'
        '<path d="M8 7h.01M8 17h.01M12 7h4M12 17h4"/>'
    ),
    # Biểu tượng bánh răng (Hộp thoại Cài đặt)
    "settings": (
        '<circle cx="12" cy="12" r="3"/>'
        '<path d="M12 3.5v2M12 18.5v2M3.5 12h2M18.5 12h2M6 6l1.4 1.4M16.6 16.6L18 18M18 6l-1.4 1.4M7.4 16.6L6 18"/>'
    ),
    # Biểu tượng thoát (Đăng xuất)
    "logout": (
        '<path d="M9 20H5a1.5 1.5 0 0 1-1.5-1.5v-13A1.5 1.5 0 0 1 5 4h4"/>'
        '<path d="M15 16l4-4-4-4M19 12H9"/>'
    ),
    # Biểu tượng nốt nhạc bật (Nhạc nền đang phát)
    "music_on": (
        '<path d="M9 18V6l10-2v12"/>'
        '<circle cx="6.5" cy="18" r="2.5"/>'
        '<circle cx="16.5" cy="16" r="2.5"/>'
    ),
    # Biểu tượng nốt nhạc gạch chéo (Tắt nhạc nền)
    "music_off": (
        '<path d="M9 18V9.5M19 13V4l-7.5 1.5M3 3l18 18"/>'
        '<circle cx="6.5" cy="18" r="2.5"/>'
    ),
    # Biểu tượng loa có sóng âm (Bật hiệu ứng âm thanh SFX)
    "sound_on": (
        '<path d="M5 10v4h3.5L13 18V6L8.5 10H5z"/>'
        '<path d="M16.2 9.2a4 4 0 0 1 0 5.6M18.8 6.8a7.4 7.4 0 0 1 0 10.4"/>'
    ),
    # Biểu tượng loa gạch chéo (Tắt hiệu ứng âm thanh SFX)
    "sound_off": (
        '<path d="M5 10v4h3.5L13 18V6L8.5 10H5z"/>'
        '<path d="M16.5 9.5l4 5M20.5 9.5l-4 5"/>'
    ),
    # Biểu tượng mặt trời (Chế độ sáng - Light mode)
    "sun": (
        '<circle cx="12" cy="12" r="4"/>'
        '<path d="M12 2.5v2M12 19.5v2M2.5 12h2M19.5 12h2M5.3 5.3l1.4 1.4M17.3 17.3l1.4 1.4M18.7 5.3l-1.4 1.4M6.7 17.3l-1.4 1.4"/>'
    ),
    # Biểu tượng mặt trăng (Chế độ tối - Dark mode)
    "moon": (
        '<path d="M19.5 14.5A7.5 7.5 0 0 1 9.5 4.5a7.5 7.5 0 1 0 10 10z"/>'
    ),
    # Biểu tượng địa cầu (Chuyển đổi ngôn ngữ)
    "globe": (
        '<circle cx="12" cy="12" r="8.5"/>'
        '<path d="M3.5 12h17M12 3.5a13 13 0 0 1 0 17M12 3.5a13 13 0 0 0 0 17"/>'
    ),
    # Biểu tượng con mắt mở (Hiện mật khẩu / Đang theo dõi)
    "eye": (
        '<path d="M2.5 12s3.5-6 9.5-6 9.5 6 9.5 6-3.5 6-9.5 6-9.5-6-9.5-6z"/>'
        '<circle cx="12" cy="12" r="2.6"/>'
    ),
    # Biểu tượng con mắt gạch chéo (Ẩn mật khẩu)
    "eye_off": (
        '<path d="M3 3l18 18M10.6 6.2A9.8 9.8 0 0 1 12 6c6 0 9.5 6 9.5 6a16 16 0 0 1-3.2 3.9M6.7 8.4A15.4 15.4 0 0 0 2.5 12s3.5 6 9.5 6c1.5 0 2.9-.3 4.1-.9"/>'
    ),
    # Biểu tượng làm mới (Tải lại danh sách / dữ liệu)
    "refresh": (
        '<path d="M20 11a8 8 0 0 0-14.5-4.6L4 8M4 4v4h4M4 13a8 8 0 0 0 14.5 4.6L20 16M20 20v-4h-4"/>'
    ),
    # Biểu tượng hai mũi tên đảo chiều (Xoay bàn cờ)
    "flip": (
        '<path d="M7 4v16M7 4L4 7M7 4l3 3M17 20V4M17 20l-3-3M17 20l3-3"/>'
    ),
    # Biểu tượng tải xuống (Xuất PGN / biên bản ván cờ)
    "download": (
        '<path d="M12 4v11M8 11l4 4 4-4M4.5 19.5h15"/>'
    ),
    # Mũi tên trái (Lùi nước đi trong lịch sử/replay)
    "chevron_left": '<path d="M15 6l-6 6 6 6"/>',
    # Mũi tên phải (Tiến nước đi trong lịch sử/replay)
    "chevron_right": '<path d="M9 6l6 6-6 6"/>',
    # Biểu tượng lá cờ (Xin thua / Đầu hàng)
    "flag": '<path d="M6 20V4h11l-2.2 4.5L17 13H6"/>',
    # Biểu tượng tạm dừng (Tạm dừng ván / replay)
    "pause": '<path d="M8 5v14M16 5v14"/>',
    # Biểu tượng phát (Tiếp tục ván / phát replay)
    "play": '<path d="M7 5l12 7-12 7V5z"/>',
    # Biểu tượng bóng đèn (Gợi ý nước đi từ AI)
    "bulb": (
        '<path d="M9 18h6M10 21h4M12 3a6 6 0 0 0-3.5 10.9c.7.5 1 1.2 1 2.1h5c0-.9.3-1.6 1-2.1A6 6 0 0 0 12 3z"/>'
    ),
    # Biểu tượng bắt tay (Cầu hòa)
    "handshake": (
        '<path d="M4 12l4-4 4 2 4-2 4 4M7 15l2.5 2.5a2 2 0 0 0 2.8 0L17 13"/>'
    ),
}

# Bộ nhớ đệm toàn cục cho icon và logo nhằm tránh phân tích lại XML SVG khi repaint.
# Key của _ICON_CACHE: (name, color, size) -> QIcon.
# Key của _LOGO_CACHE: (size, accent, fg, border) -> QPixmap.
_ICON_CACHE = {}
_LOGO_CACHE = {}


def svg_icon(name, color="#B5B2AC", size=16):
    """Tạo và lưu đệm `QIcon` từ tập biểu tượng vector nội bộ.

    Args:
        name: Tên khóa biểu tượng trong `_ICON_PATHS`.
        color: Mã màu nét vẽ dạng hex (vd `#F5F5F4`).
        size: Kích thước cạnh vuông tính bằng pixel.

    Returns:
        Đối tượng `QIcon` đã render sắc nét (hỗ trợ HiDPI 2x).
    """
    # Bước 1: Kiểm tra bộ nhớ đệm theo bộ 3 (tên, màu, kích thước); trả về ngay nếu đã có.
    key = (name, color, size)
    cached = _ICON_CACHE.get(key)
    if cached is not None:
        return cached

    # Bước 2: Lấy thân SVG theo tên icon và bọc trong thẻ <svg> 24x24 với màu nét truyền vào.
    body = _ICON_PATHS.get(name, "")
    svg = (
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" '
        f'fill="none" stroke="{color}" stroke-width="1.8" '
        f'stroke-linecap="round" stroke-linejoin="round">{body.replace("currentColor", color)}</svg>'
    )

    # Bước 3: Khởi tạo QSvgRenderer và QPixmap có hệ số nhân HiDPI (dpr = 2) nền trong suốt.
    renderer = QSvgRenderer(QByteArray(svg.encode("utf-8")))
    dpr = 2
    pm = QPixmap(size * dpr, size * dpr)
    pm.fill(Qt.transparent)
    pm.setDevicePixelRatio(dpr)

    # Bước 4: Vẽ vector SVG khử răng cưa vào QPixmap, đóng painter rồi lưu cache và trả về QIcon.
    painter = QPainter(pm)
    painter.setRenderHint(QPainter.Antialiasing)
    renderer.render(painter, QRectF(0, 0, size, size))
    painter.end()
    icon = QIcon(pm)
    _ICON_CACHE[key] = icon
    return icon


def logo_pixmap(size=32, accent="#81A64B", fg="#FFFFFF", border="#6D913B"):
    """Render logo quân mã CheckNet dạng QPixmap sắc nét (có đệm).

    Args:
        size: Kích thước cạnh vuông tính bằng pixel.
        accent: Màu nền khối logo.
        fg: Màu hình quân mã.
        border: Màu viền mảnh của khối logo.

    Returns:
        `QPixmap` HiDPI 2x sẵn sàng gán cho `QLabel` hoặc `QWindow.setWindowIcon()`.
    """
    # Bước 1: Kiểm tra bộ nhớ đệm logo theo (kích thước, màu nền, màu quân mã, màu viền).
    key = (size, accent, fg, border)
    cached = _LOGO_CACHE.get(key)
    if cached is not None:
        return cached

    # Bước 2: Điền màu vào mẫu `_LOGO_SVG` và nạp vào `QSvgRenderer`.
    svg = _LOGO_SVG.format(bg=accent, fg=fg, border=border)
    renderer = QSvgRenderer(QByteArray(svg.encode("utf-8")))

    # Bước 3: Tạo `QPixmap` độ phân giải 2x để hiển thị sắc nét trên màn hình HiDPI.
    dpr = 2
    pm = QPixmap(size * dpr, size * dpr)
    pm.fill(Qt.transparent)
    pm.setDevicePixelRatio(dpr)

    # Bước 4: Render SVG lên `QPixmap`, kết thúc painter, ghi vào cache và trả về kết quả.
    painter = QPainter(pm)
    painter.setRenderHint(QPainter.Antialiasing)
    renderer.render(painter, QRectF(0, 0, size, size))
    painter.end()
    _LOGO_CACHE[key] = pm
    return pm


def make_logo_label(size=30):
    """Tạo `QLabel` cố định kích thước hiển thị logo quân mã CheckNet.

    Args:
        size: Kích thước cạnh vuông của khung logo (pixel).

    Returns:
        `QLabel` có kích thước cố định `size x size` và căn giữa nội dung.
    """
    # Bước 1: Khởi tạo QLabel, khóa kích thước vuông và căn giữa để gắn pixmap logo.
    lbl = QLabel()
    lbl.setFixedSize(size, size)
    lbl.setAlignment(Qt.AlignCenter)
    return lbl


def apply_icon(btn, name, color, size=16):
    """Gắn nhanh biểu tượng vector đã cache vào `QPushButton` hoặc `QToolButton`.

    Args:
        btn: Widget nút Qt cần gắn biểu tượng.
        name: Tên khóa biểu tượng trong `_ICON_PATHS`.
        color: Mã màu hex của nét vẽ.
        size: Kích thước cạnh icon tính bằng pixel.
    """
    # Bước 1: Render/lấy icon từ cache và đặt cả QIcon lẫn QSize cho nút.
    btn.setIcon(svg_icon(name, color, size))
    btn.setIconSize(QSize(size, size))
