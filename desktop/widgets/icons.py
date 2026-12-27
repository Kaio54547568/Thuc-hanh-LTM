"""
icons.py - Thư viện biểu tượng vector SVG tối giản và logo quân mã Kaio Chess.

Mục đích: cung cấp bộ icon đơn sắc đồng nhất và logo thương hiệu nguyên bản
(không phụ thuộc emoji hay ảnh bitmap mờ), kèm bộ nhớ đệm theo `(tên, màu, kích thước)`
để tránh phân tích lại SVG khi repaint hoặc chuyển view.
"""
from PySide6.QtCore import QByteArray, QRectF, QSize, Qt
from PySide6.QtGui import QIcon, QPainter, QPixmap
from PySide6.QtSvg import QSvgRenderer
from PySide6.QtWidgets import QLabel


# Logo quân mã Kaio Chess tối giản dạng hình học sắc nét (viewBox 0 0 32 32).
_LOGO_SVG = """<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 32 32">
  <rect x="1.5" y="1.5" width="29" height="29" rx="7" fill="{bg}" stroke="{border}" stroke-width="1.2"/>
  <path d="M9.5 24.5h13v-2.4H9.5v2.4zm1.4-4h10.2c-.3-3.2-1.4-5.4-1.4-7.6 0-2.5 1.1-4.1 1.6-5.2-.9-.5-2.3-.9-3.9-.9-1.2 0-2.4.3-3.4.9l-1.5-1.3-.9 1.4.8 1.5c-1.5 1.1-2.7 2.8-3.3 4.6l2.5 1.2c.6-.8 1.4-1.3 2.5-1.4-.3 1.4-1.3 2.9-2.2 4.3-.4.7-.5 1.6-.4 2.5z" fill="{fg}"/>
  <circle cx="15.2" cy="10.7" r="1.15" fill="{bg}"/>
</svg>"""

# Tập đường nét icon 24x24 stroke=1.8 đồng nhất (không dùng emoji).
_ICON_PATHS = {
    "arena": (
        '<rect x="3" y="3" width="8" height="8" rx="1.5"/>'
        '<rect x="13" y="3" width="8" height="8" rx="1.5" fill="currentColor" fill-opacity="0.18"/>'
        '<rect x="3" y="13" width="8" height="8" rx="1.5" fill="currentColor" fill-opacity="0.18"/>'
        '<rect x="13" y="13" width="8" height="8" rx="1.5"/>'
    ),
    "ai": (
        '<rect x="5" y="6" width="14" height="12" rx="2.5"/>'
        '<path d="M9 11h.01M15 11h.01M9.5 14.8h5M12 3v3M3 10h2M3 14h2M19 10h2M19 14h2"/>'
    ),
    "profile": (
        '<circle cx="12" cy="8.5" r="3.5"/>'
        '<path d="M5 19.5c1.2-3.2 4-4.8 7-4.8s5.8 1.6 7 4.8"/>'
    ),
    "live": (
        '<circle cx="12" cy="12" r="2.2" fill="currentColor"/>'
        '<path d="M7.8 16.2a6 6 0 0 1 0-8.4M16.2 7.8a6 6 0 0 1 0 8.4M4.9 19.1a10 10 0 0 1 0-14.2M19.1 4.9a10 10 0 0 1 0 14.2"/>'
    ),
    "trophy": (
        '<path d="M8 4h8v5a4 4 0 0 1-8 0V4zM8 6H5v2a3 3 0 0 0 3 3M16 6h3v2a3 3 0 0 1-3 3M12 13v4M9 20h6M10 17h4"/>'
    ),
    "leaderboard": (
        '<path d="M4 20h16M6 20v-7h3.5v7M10.25 20V6h3.5v14M14.5 20v-10H18v10"/>'
    ),
    "server": (
        '<rect x="4" y="4" width="16" height="6" rx="1.5"/>'
        '<rect x="4" y="14" width="16" height="6" rx="1.5"/>'
        '<path d="M8 7h.01M8 17h.01M12 7h4M12 17h4"/>'
    ),
    "settings": (
        '<circle cx="12" cy="12" r="3"/>'
        '<path d="M12 3.5v2M12 18.5v2M3.5 12h2M18.5 12h2M6 6l1.4 1.4M16.6 16.6L18 18M18 6l-1.4 1.4M7.4 16.6L6 18"/>'
    ),
    "logout": (
        '<path d="M9 20H5a1.5 1.5 0 0 1-1.5-1.5v-13A1.5 1.5 0 0 1 5 4h4"/>'
        '<path d="M15 16l4-4-4-4M19 12H9"/>'
    ),
    "music_on": (
        '<path d="M9 18V6l10-2v12"/>'
        '<circle cx="6.5" cy="18" r="2.5"/>'
        '<circle cx="16.5" cy="16" r="2.5"/>'
    ),
    "music_off": (
        '<path d="M9 18V9.5M19 13V4l-7.5 1.5M3 3l18 18"/>'
        '<circle cx="6.5" cy="18" r="2.5"/>'
    ),
    "sound_on": (
        '<path d="M5 10v4h3.5L13 18V6L8.5 10H5z"/>'
        '<path d="M16.2 9.2a4 4 0 0 1 0 5.6M18.8 6.8a7.4 7.4 0 0 1 0 10.4"/>'
    ),
    "sound_off": (
        '<path d="M5 10v4h3.5L13 18V6L8.5 10H5z"/>'
        '<path d="M16.5 9.5l4 5M20.5 9.5l-4 5"/>'
    ),
    "sun": (
        '<circle cx="12" cy="12" r="4"/>'
        '<path d="M12 2.5v2M12 19.5v2M2.5 12h2M19.5 12h2M5.3 5.3l1.4 1.4M17.3 17.3l1.4 1.4M18.7 5.3l-1.4 1.4M6.7 17.3l-1.4 1.4"/>'
    ),
    "moon": (
        '<path d="M19.5 14.5A7.5 7.5 0 0 1 9.5 4.5a7.5 7.5 0 1 0 10 10z"/>'
    ),
    "globe": (
        '<circle cx="12" cy="12" r="8.5"/>'
        '<path d="M3.5 12h17M12 3.5a13 13 0 0 1 0 17M12 3.5a13 13 0 0 0 0 17"/>'
    ),
    "eye": (
        '<path d="M2.5 12s3.5-6 9.5-6 9.5 6 9.5 6-3.5 6-9.5 6-9.5-6-9.5-6z"/>'
        '<circle cx="12" cy="12" r="2.6"/>'
    ),
    "eye_off": (
        '<path d="M3 3l18 18M10.6 6.2A9.8 9.8 0 0 1 12 6c6 0 9.5 6 9.5 6a16 16 0 0 1-3.2 3.9M6.7 8.4A15.4 15.4 0 0 0 2.5 12s3.5 6 9.5 6c1.5 0 2.9-.3 4.1-.9"/>'
    ),
    "refresh": (
        '<path d="M20 11a8 8 0 0 0-14.5-4.6L4 8M4 4v4h4M4 13a8 8 0 0 0 14.5 4.6L20 16M20 20v-4h-4"/>'
    ),
    "flip": (
        '<path d="M7 4v16M7 4L4 7M7 4l3 3M17 20V4M17 20l-3-3M17 20l3-3"/>'
    ),
    "download": (
        '<path d="M12 4v11M8 11l4 4 4-4M4.5 19.5h15"/>'
    ),
    "chevron_left": '<path d="M15 6l-6 6 6 6"/>',
    "chevron_right": '<path d="M9 6l6 6-6 6"/>',
    "flag": '<path d="M6 20V4h11l-2.2 4.5L17 13H6"/>',
    "pause": '<path d="M8 5v14M16 5v14"/>',
    "play": '<path d="M7 5l12 7-12 7V5z"/>',
    "bulb": (
        '<path d="M9 18h6M10 21h4M12 3a6 6 0 0 0-3.5 10.9c.7.5 1 1.2 1 2.1h5c0-.9.3-1.6 1-2.1A6 6 0 0 0 12 3z"/>'
    ),
    "handshake": (
        '<path d="M4 12l4-4 4 2 4-2 4 4M7 15l2.5 2.5a2 2 0 0 0 2.8 0L17 13"/>'
    ),
}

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
    key = (name, color, size)
    cached = _ICON_CACHE.get(key)
    if cached is not None:
        return cached
    body = _ICON_PATHS.get(name, "")
    svg = (
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" '
        f'fill="none" stroke="{color}" stroke-width="1.8" '
        f'stroke-linecap="round" stroke-linejoin="round">{body.replace("currentColor", color)}</svg>'
    )
    renderer = QSvgRenderer(QByteArray(svg.encode("utf-8")))
    dpr = 2
    pm = QPixmap(size * dpr, size * dpr)
    pm.fill(Qt.transparent)
    pm.setDevicePixelRatio(dpr)
    painter = QPainter(pm)
    painter.setRenderHint(QPainter.Antialiasing)
    renderer.render(painter, QRectF(0, 0, size, size))
    painter.end()
    icon = QIcon(pm)
    _ICON_CACHE[key] = icon
    return icon


def logo_pixmap(size=32, accent="#81A64B", fg="#FFFFFF", border="#6D913B"):
    """Render logo quân mã Kaio Chess dạng QPixmap sắc nét (có đệm).

    Args:
        size: Kích thước cạnh vuông tính bằng pixel.
        accent: Màu nền khối logo.
        fg: Màu hình quân mã.
        border: Màu viền mảnh của khối logo.

    Returns:
        `QPixmap` HiDPI 2x sẵn sàng gán cho `QLabel` hoặc `QWindow.setWindowIcon()`.
    """
    key = (size, accent, fg, border)
    cached = _LOGO_CACHE.get(key)
    if cached is not None:
        return cached
    svg = _LOGO_SVG.format(bg=accent, fg=fg, border=border)
    renderer = QSvgRenderer(QByteArray(svg.encode("utf-8")))
    dpr = 2
    pm = QPixmap(size * dpr, size * dpr)
    pm.fill(Qt.transparent)
    pm.setDevicePixelRatio(dpr)
    painter = QPainter(pm)
    painter.setRenderHint(QPainter.Antialiasing)
    renderer.render(painter, QRectF(0, 0, size, size))
    painter.end()
    _LOGO_CACHE[key] = pm
    return pm


def make_logo_label(size=30):
    """Tạo `QLabel` cố định kích thước hiển thị logo quân mã Kaio Chess."""
    lbl = QLabel()
    lbl.setFixedSize(size, size)
    lbl.setAlignment(Qt.AlignCenter)
    return lbl


def apply_icon(btn, name, color, size=16):
    """Gắn nhanh biểu tượng vector đã cache vào `QPushButton` hoặc `QToolButton`."""
    btn.setIcon(svg_icon(name, color, size))
    btn.setIconSize(QSize(size, size))
