"""
desktop/core/theme_manager.py - Hệ thống thiết kế CheckNet (Dark/Light tokens, typography, QSS và lưu cấu hình).

Vai trò trong kiến trúc CheckNet:
  - Là nguồn chân lý duy nhất (single source of truth) về màu sắc, kiểu chữ, bộ QSS và
    cấu hình cục bộ cho toàn bộ tầng giao diện desktop PySide6.
  - Cung cấp bảng màu `KAIO_PALETTES` (Dark/Light), hàm sinh stylesheet `build_stylesheet()`,
    bộ nạp font tiếng Việt `load_kaio_fonts()` và lớp `ThemeManager` để đọc/xác thực/lưu
    cấu hình người dùng và phát tín hiệu `changed` đồng bộ lại toàn bộ widget đang chạy.

Luồng xử lý chính:
  1. Khởi tạo ứng dụng gọi `load_kaio_fonts()` một lần duy nhất để nạp font cục bộ và chọn
     font hệ thống hỗ trợ tiếng Việt đầy đủ.
  2. `ThemeManager.__init__()` đọc tệp `config.json`, trộn với `DEFAULTS` và gọi `validate()`
     để bảo đảm mọi trường đều hợp lệ trước khi hiển thị UI.
  3. Khi người dùng đổi thiết lập (chế độ sáng/tối, bộ bàn cờ, âm lượng, ngôn ngữ, host/port),
     `ThemeManager.set()` chuẩn hóa giá trị, ghi nguyên tử bằng `QSaveFile` rồi phát tín hiệu
     `changed` để cửa sổ chính áp dụng `build_stylesheet()` và cập nhật các thành phần liên quan.

Mục đích:
  - Quy định tập trung toàn bộ bảng màu Dark Mode & Light Mode tối giản theo bản sắc cờ vua
    (nền lì ấm, nhấn xanh ô-liu, phân tách tầng bằng bề mặt và viền mảnh 1px).
  - Nạp font hỗ trợ tiếng Việt đầy đủ (ưu tiên Segoe UI Variable / Segoe UI / Be Vietnam Pro).
  - Quản lý cấu hình người dùng bằng ghi nguyên tử `QSaveFile` (tuyệt đối không lưu mật khẩu/token).
"""
import json
import os
from pathlib import Path
from PySide6.QtCore import QObject, Signal, QStandardPaths, QSaveFile, QIODevice
from PySide6.QtGui import QFontDatabase, QFont
from PySide6.QtWidgets import QApplication

# Bảng phối màu ô bàn cờ: khóa là tên theme, giá trị là cặp (màu ô sáng, màu ô tối) dạng hex
THEMES = {
    "green": ("#EEEED2", "#769656"),  # Xanh ô-liu cổ điển
    "wood": ("#F0D9B5", "#B58863"),   # Gỗ ấm truyền thống
    "kaio": ("#EAE4D7", "#9C7B5C"),   # Nâu be tối giản CheckNet
    "slate": ("#94A3B8", "#475569"),  # Xám đá trung tính
}

# Cấu hình mặc định của ứng dụng desktop (dùng làm fallback khi thiếu file hoặc giá trị lỗi)
DEFAULTS = dict(
    appearance="dark",     # Chế độ giao diện tổng thể: "dark" hoặc "light"
    theme="green",         # Bộ màu bàn cờ mặc định trong THEMES
    pieces="classic",      # Bộ hình quân cờ: "classic" hoặc "neo"
    renderer="2d",         # Bộ dựng bàn cờ (hiện hỗ trợ "2d")
    coordinates=True,      # Bật/tắt hiển thị tọa độ a-h, 1-8 quanh bàn cờ
    sound=True,            # Bật/tắt hiệu ứng âm thanh nước đi/chiếu/kết thúc
    music=True,            # Bật/tắt nhạc nền
    music_volume=30,       # Âm lượng nhạc nền (0..100)
    sfx_volume=80,         # Âm lượng hiệu ứng âm thanh (0..100)
    highlights=True,       # Bật/tắt tô sáng nước đi hợp lệ và nước vừa đi
    language="vi",         # Ngôn ngữ giao diện: "vi" hoặc "en"
    host="127.0.0.1",      # Địa chỉ máy chủ mặc định khi kết nối
    port=5555,             # Cổng TCP máy chủ mặc định (1..65535)
)

# Cờ trạng thái toàn cục đảm bảo font chỉ được nạp một lần trong vòng đời tiến trình
_FONTS_LOADED = False


def load_kaio_fonts():
    """Nạp font hệ thống và bộ font dự phòng hỗ trợ tiếng Việt đầy đủ một lần duy nhất.

    Tham số:
        Không có.

    Trả về:
        None
    """
    global _FONTS_LOADED
    # Bước 1: Thoát sớm nếu font đã được nạp ở lần gọi trước
    if _FONTS_LOADED:
        return
    # Bước 2: Nạp toàn bộ tệp .ttf đóng gói sẵn trong thư mục desktop/assets/fonts
    fonts_dir = Path(__file__).resolve().parents[1] / "assets" / "fonts"
    if fonts_dir.is_dir():
        for ttf in sorted(fonts_dir.glob("*.ttf")):
            QFontDatabase.addApplicationFont(str(ttf))
    # Bước 3: Nếu QApplication đã khởi tạo, chọn font ưu tiên có sẵn để đặt làm font mặc định
    app = QApplication.instance()
    if app is not None:
        families = set(QFontDatabase.families())
        # Duyệt danh sách font ưu tiên hỗ trợ tốt dấu tiếng Việt
        for preferred in ("Segoe UI Variable", "Segoe UI", "Inter", "Be Vietnam Pro"):
            if preferred in families:
                app.setFont(QFont(preferred, 10))
                break
        else:
            # Nhánh dự phòng trên Windows: nạp trực tiếp segoeui.ttf từ thư mục Fonts hệ thống
            if os.name == "nt":
                QFontDatabase.addApplicationFont(
                    str(Path(os.environ.get("WINDIR", "C:/Windows")) / "Fonts" / "segoeui.ttf")
                )
                app.setFont(QFont("Segoe UI", 10))
    # Bước 4: Đánh dấu đã nạp xong để các lần gọi sau bỏ qua
    _FONTS_LOADED = True


# Bảng token màu thiết kế cho hai chế độ Dark Mode và Light Mode của CheckNet
KAIO_PALETTES = {
    # Bảng màu chế độ tối (mặc định): nền ấm lì, bề mặt phân tầng và màu nhấn xanh ô-liu
    "dark": {
        # Nhóm màu nền, thanh điều hướng và bề mặt thẻ/ô nhập
        "bg": "#242320",
        "sidebar": "#1D1C1A",
        "surface": "#302E2B",
        "surface_hover": "#3B3935",
        "surface_active": "#45423D",
        "input_bg": "#262522",
        "border": "#45423D",
        "border_subtle": "#363430",
        # Nhóm màu nhấn chính (primary) và biến thể nền dịu (primary_soft)
        "primary": "#81A64B",
        "primary_hover": "#95B85C",
        "primary_pressed": "#6D913B",
        "on_primary": "#FFFFFF",
        "primary_soft": "rgba(129, 166, 75, 0.16)",
        "primary_soft_hover": "rgba(129, 166, 75, 0.24)",
        "primary_soft_border": "rgba(129, 166, 75, 0.45)",
        "primary_soft_fg": "#C5E09B",
        # Nhóm màu chữ phân cấp đậm/vừa/nhạt
        "text_primary": "#F5F5F4",
        "text_secondary": "#B5B2AC",
        "text_muted": "#96938D",
        # Nhóm màu ngữ nghĩa: thành công, nguy hiểm/lỗi, cảnh báo và thông tin
        "success": "#81B765",
        "danger": "#D65A52",
        "danger_hover": "#E26C64",
        "danger_soft": "rgba(214, 90, 82, 0.16)",
        "danger_border": "rgba(214, 90, 82, 0.45)",
        "danger_fg": "#F29C96",
        "warning": "#D6A34A",
        "warning_soft": "rgba(214, 163, 74, 0.16)",
        "info": "#6AAED6",
        "info_soft": "rgba(106, 174, 214, 0.16)",
        "info_border": "rgba(106, 174, 214, 0.42)",
        # Nhóm màu đồng hồ thi đấu theo trạng thái: chờ, đang chạy, sắp hết giờ
        "clock_idle_bg": "#2A2825",
        "clock_idle_fg": "#9E9B95",
        "clock_active_bg": "#F5F5F4",
        "clock_active_fg": "#1D1C1A",
        "clock_low_bg": "#B83E37",
        "clock_low_fg": "#FFFFFF",
        # Nhóm màu avatar, thanh cuộn và hàng xen kẽ trong bảng
        "avatar_bg": "#3F3D38",
        "avatar_fg": "#F5F5F4",
        "scroll_handle": "#524F49",
        "scroll_hover": "#6B6760",
        "row_alt": "#2B2926",
        # Khóa tương thích ngược cho các widget dùng chung (EloChart, v.v.)
        "surface_lowest": "#262522",
        "outline_variant": "#45423D",
        "on_surface": "#F5F5F4",
        "on_surface_variant": "#B5B2AC",
        "secondary": "#81A64B",
    },
    # Bảng màu chế độ sáng: nền giấy ấm dịu mắt kết hợp xanh ô-liu đậm tạo độ tương phản
    "light": {
        # Nhóm màu nền, thanh điều hướng và bề mặt thẻ/ô nhập
        "bg": "#F2F1ED",
        "sidebar": "#E8E7E2",
        "surface": "#FFFFFF",
        "surface_hover": "#F5F4F0",
        "surface_active": "#EAE8E2",
        "input_bg": "#FAFAF8",
        "border": "#DAD8D2",
        "border_subtle": "#EAE8E2",
        # Nhóm màu nhấn chính (primary) và biến thể nền dịu (primary_soft)
        "primary": "#587D37",
        "primary_hover": "#496B2E",
        "primary_pressed": "#3C5925",
        "on_primary": "#FFFFFF",
        "primary_soft": "rgba(88, 125, 55, 0.12)",
        "primary_soft_hover": "rgba(88, 125, 55, 0.19)",
        "primary_soft_border": "rgba(88, 125, 55, 0.36)",
        "primary_soft_fg": "#3E5B24",
        # Nhóm màu chữ phân cấp đậm/vừa/nhạt
        "text_primary": "#292824",
        "text_secondary": "#615F59",
        "text_muted": "#86837C",
        # Nhóm màu ngữ nghĩa: thành công, nguy hiểm/lỗi, cảnh báo và thông tin
        "success": "#4B8236",
        "danger": "#C4473F",
        "danger_hover": "#B03B34",
        "danger_soft": "rgba(196, 71, 63, 0.10)",
        "danger_border": "rgba(196, 71, 63, 0.35)",
        "danger_fg": "#A8352E",
        "warning": "#B58024",
        "warning_soft": "rgba(181, 128, 36, 0.12)",
        "info": "#2C739E",
        "info_soft": "rgba(44, 115, 158, 0.11)",
        "info_border": "rgba(44, 115, 158, 0.34)",
        # Nhóm màu đồng hồ thi đấu theo trạng thái: chờ, đang chạy, sắp hết giờ
        "clock_idle_bg": "#E6E4DD",
        "clock_idle_fg": "#615F59",
        "clock_active_bg": "#292824",
        "clock_active_fg": "#FFFFFF",
        "clock_low_bg": "#C4473F",
        "clock_low_fg": "#FFFFFF",
        # Nhóm màu avatar, thanh cuộn và hàng xen kẽ trong bảng
        "avatar_bg": "#D9D6CE",
        "avatar_fg": "#292824",
        "scroll_handle": "#C4C1B8",
        "scroll_hover": "#A7A399",
        "row_alt": "#F8F7F4",
        # Khóa tương thích ngược
        "surface_lowest": "#FFFFFF",
        "outline_variant": "#DAD8D2",
        "on_surface": "#292824",
        "on_surface_variant": "#615F59",
        "secondary": "#587D37",
    },
}


def build_stylesheet(appearance="dark"):
    """Sinh chuỗi QSS thống nhất theo bảng màu Dark/Light tối giản của CheckNet.

    Tham số:
        appearance (str): `"dark"` hoặc `"light"`. Giá trị lạ fallback về `"dark"`.

    Trả về:
        str: Toàn bộ stylesheet QSS dùng cho `QMainWindow.setStyleSheet()`.
    """
    # Bước 1: Tra cứu bảng màu theo `appearance`, fallback về `"dark"` nếu không khớp
    p = KAIO_PALETTES.get(appearance, KAIO_PALETTES["dark"])
    # Bước 2: Nội suy các token màu từ `p` vào mẫu QSS chuẩn cho toàn bộ widget Qt
    return f"""
QMainWindow, QDialog, QMessageBox {{
    background: {p['bg']};
    color: {p['text_primary']};
}}
QWidget {{
    color: {p['text_primary']};
    font-family: 'Segoe UI Variable', 'Segoe UI', 'Be Vietnam Pro', sans-serif;
    font-size: 14px;
}}
QWidget#page {{
    background: {p['bg']};
}}
QFrame#card, QFrame#floatCard {{
    background: {p['surface']};
    border: 1px solid {p['border']};
    border-radius: 10px;
}}
QFrame#subPanel {{
    background: {p['input_bg']};
    border: 1px solid {p['border_subtle']};
    border-radius: 8px;
}}
QFrame#navRail {{
    background: {p['sidebar']};
    border: 0;
    border-right: 1px solid {p['border']};
    border-radius: 0px;
}}
QFrame#boardFrame {{
    background: {p['surface']};
    border: 1px solid {p['border']};
    border-radius: 8px;
}}
QFrame#topHeader {{
    background: {p['sidebar']};
    border: 0;
    border-bottom: 1px solid {p['border']};
    border-radius: 0px;
}}
QFrame#divider {{
    background: {p['border_subtle']};
    max-height: 1px;
    min-height: 1px;
    border: 0;
}}
QLabel#hero {{
    font-size: 28px;
    font-weight: 700;
    color: {p['text_primary']};
    letter-spacing: -0.4px;
}}
QLabel#brandTitle {{
    font-size: 17px;
    font-weight: 700;
    color: {p['text_primary']};
    letter-spacing: -0.2px;
}}
QLabel#title {{
    font-size: 22px;
    font-weight: 700;
    color: {p['text_primary']};
    letter-spacing: -0.3px;
}}
QLabel#section {{
    font-size: 15px;
    font-weight: 600;
    color: {p['text_primary']};
}}
QLabel#eyebrow {{
    font-size: 12px;
    font-weight: 600;
    color: {p['text_muted']};
    letter-spacing: 0.3px;
}}
QLabel#subtitle {{
    color: {p['text_secondary']};
    font-size: 13px;
}}
QLabel#caption {{
    color: {p['text_muted']};
    font-size: 12px;
}}
QLabel#fieldLabel {{
    color: {p['text_secondary']};
    font-size: 13px;
    font-weight: 500;
}}
QLabel#errorText {{
    color: {p['danger_fg']};
    background: {p['danger_soft']};
    border: 1px solid {p['danger_border']};
    border-radius: 6px;
    padding: 7px 10px;
    font-size: 13px;
    font-weight: 500;
}}
QLabel#statusInline {{
    color: {p['primary_soft_fg']};
    background: {p['primary_soft']};
    border: 1px solid {p['primary_soft_border']};
    border-radius: 6px;
    padding: 6px 10px;
    font-size: 13px;
    font-weight: 500;
}}
QLabel#badge {{
    background: {p['input_bg']};
    color: {p['text_primary']};
    border: 1px solid {p['border']};
    padding: 6px 12px;
    border-radius: 6px;
    font-size: 13px;
    font-weight: 600;
}}
QLabel#resultBanner {{
    background: {p['primary_soft']};
    color: {p['text_primary']};
    border: 1px solid {p['primary_soft_border']};
    padding: 8px 12px;
    border-radius: 6px;
    font-size: 13px;
    font-weight: 600;
}}
QLabel#rttGood {{
    color: {p['success']};
    background: transparent;
    padding: 2px 4px;
    font-size: 12px;
    font-weight: 600;
}}
QLabel#rttMid {{
    color: {p['warning']};
    background: transparent;
    padding: 2px 4px;
    font-size: 12px;
    font-weight: 600;
}}
QLabel#rttBad {{
    color: {p['danger']};
    background: transparent;
    padding: 2px 4px;
    font-size: 12px;
    font-weight: 600;
}}
QLabel#udpBadge {{
    background: {p['info_soft']};
    color: {p['info']};
    border: 1px solid {p['info_border']};
    padding: 4px 10px;
    border-radius: 6px;
    font-size: 12px;
    font-weight: 600;
}}
QLabel#playerName {{
    font-size: 14px;
    font-weight: 600;
    color: {p['text_primary']};
}}
QLabel#playerNameActive {{
    font-size: 14px;
    font-weight: 700;
    color: {p['text_primary']};
}}
QLabel#clockActive {{
    background: {p['clock_active_bg']};
    color: {p['clock_active_fg']};
    border: 1.5px solid {p['primary']};
    padding: 5px 14px;
    border-radius: 6px;
    font-family: 'Cascadia Mono', 'Consolas', 'JetBrains Mono', monospace;
    font-size: 20px;
    font-weight: 700;
}}
QLabel#clockIdle {{
    background: {p['clock_idle_bg']};
    color: {p['clock_idle_fg']};
    border: 1px solid {p['border']};
    padding: 5px 14px;
    border-radius: 6px;
    font-family: 'Cascadia Mono', 'Consolas', 'JetBrains Mono', monospace;
    font-size: 20px;
    font-weight: 700;
}}
QLabel#clockLow {{
    background: {p['clock_low_bg']};
    color: {p['clock_low_fg']};
    border: 1px solid {p['danger']};
    padding: 5px 14px;
    border-radius: 6px;
    font-family: 'Cascadia Mono', 'Consolas', 'JetBrains Mono', monospace;
    font-size: 20px;
    font-weight: 700;
}}
QLabel#avatar {{
    background: {p['avatar_bg']};
    color: {p['avatar_fg']};
    border: 1px solid {p['border']};
    border-radius: 6px;
    font-size: 14px;
    font-weight: 700;
}}
QLabel#tableHeader {{
    color: {p['text_muted']};
    font-size: 12px;
    font-weight: 600;
}}
QPushButton, QToolButton {{
    background: {p['surface']};
    color: {p['text_primary']};
    border: 1px solid {p['border']};
    border-radius: 6px;
    padding: 7px 14px;
    min-height: 22px;
    font-size: 13px;
    font-weight: 600;
}}
QPushButton:hover, QToolButton:hover {{
    background: {p['surface_hover']};
    border-color: {p['text_muted']};
}}
QPushButton:pressed, QToolButton:pressed {{
    background: {p['surface_active']};
}}
QPushButton:focus, QToolButton:focus {{
    border-color: {p['primary']};
}}
QPushButton:disabled, QToolButton:disabled {{
    color: {p['text_muted']};
    background: {p['input_bg']};
    border-color: {p['border_subtle']};
}}
QPushButton#primary {{
    background: {p['primary']};
    color: {p['on_primary']};
    border: 1px solid {p['primary']};
    font-weight: 600;
    padding: 8px 16px;
}}
QPushButton#primary:hover {{
    background: {p['primary_hover']};
    border-color: {p['primary_hover']};
}}
QPushButton#primary:pressed {{
    background: {p['primary_pressed']};
    border-color: {p['primary_pressed']};
}}
QPushButton#primary:disabled {{
    background: {p['border']};
    border-color: {p['border']};
    color: {p['text_muted']};
}}
QPushButton#tonal {{
    background: {p['primary_soft']};
    color: {p['primary_soft_fg']};
    border: 1px solid {p['primary_soft_border']};
}}
QPushButton#tonal:hover {{
    background: {p['primary_soft_hover']};
    border-color: {p['primary']};
}}
QPushButton#tonal:disabled {{
    background: {p['input_bg']};
    color: {p['text_muted']};
    border-color: {p['border_subtle']};
}}
QPushButton#danger {{
    background: {p['danger_soft']};
    color: {p['danger_fg']};
    border: 1px solid {p['danger_border']};
}}
QPushButton#danger:hover {{
    background: {p['danger']};
    color: #FFFFFF;
    border-color: {p['danger']};
}}
QPushButton#ghost, QToolButton#ghost {{
    background: transparent;
    color: {p['text_secondary']};
    border: 1px solid transparent;
    border-radius: 6px;
    padding: 5px 10px;
    min-height: 20px;
    font-size: 13px;
    font-weight: 500;
}}
QPushButton#ghost:hover, QToolButton#ghost:hover {{
    background: {p['surface_hover']};
    color: {p['text_primary']};
    border-color: {p['border_subtle']};
}}
QPushButton#ghost:pressed, QToolButton#ghost:pressed {{
    background: {p['surface_active']};
}}
QPushButton#ghostDanger {{
    background: transparent;
    color: {p['danger_fg']};
    border: 1px solid transparent;
    border-radius: 6px;
    padding: 6px 10px;
    text-align: left;
    font-size: 13px;
    font-weight: 500;
}}
QPushButton#ghostDanger:hover {{
    background: {p['danger_soft']};
    border-color: {p['danger_border']};
}}
QPushButton#linkBtn {{
    background: transparent;
    color: {p['text_secondary']};
    border: 0;
    padding: 4px 6px;
    min-height: 18px;
    font-size: 13px;
    font-weight: 500;
}}
QPushButton#linkBtn:hover {{
    color: {p['text_primary']};
    text-decoration: underline;
}}
QPushButton#iconBtn {{
    background: transparent;
    border: 0;
    border-radius: 5px;
    padding: 4px;
    min-height: 18px;
}}
QPushButton#iconBtn:hover {{
    background: {p['surface_hover']};
}}
QPushButton#navItem {{
    background: transparent;
    color: {p['text_secondary']};
    border: 0;
    border-left: 3px solid transparent;
    border-radius: 6px;
    padding: 8px 12px;
    text-align: left;
    font-size: 13.5px;
    font-weight: 500;
}}
QPushButton#navItem:hover {{
    background: {p['surface']};
    color: {p['text_primary']};
}}
QPushButton#navItem[active="true"] {{
    background: {p['primary_soft']};
    color: {p['text_primary']};
    border-left: 3px solid {p['primary']};
    font-weight: 600;
}}
QPushButton#sideAction {{
    background: transparent;
    color: {p['text_secondary']};
    border: 1px solid transparent;
    border-radius: 6px;
    padding: 6px 10px;
    text-align: left;
    font-size: 13px;
    font-weight: 500;
}}
QPushButton#sideAction:hover {{
    background: {p['surface']};
    color: {p['text_primary']};
}}
QLineEdit, QSpinBox, QComboBox {{
    background: {p['input_bg']};
    color: {p['text_primary']};
    border: 1px solid {p['border']};
    border-radius: 6px;
    padding: 7px 11px;
    selection-background-color: {p['primary']};
    selection-color: #FFFFFF;
    min-height: 22px;
    font-size: 13.5px;
}}
QLineEdit:focus, QSpinBox:focus, QComboBox:focus {{
    border: 1.5px solid {p['primary']};
}}
QLineEdit:disabled, QSpinBox:disabled, QComboBox:disabled {{
    color: {p['text_muted']};
    border-color: {p['border_subtle']};
}}
QComboBox::drop-down {{
    border: 0;
    width: 24px;
}}
QComboBox QAbstractItemView {{
    background: {p['surface']};
    color: {p['text_primary']};
    border: 1px solid {p['border']};
    border-radius: 6px;
    padding: 4px;
    selection-background-color: {p['primary_soft']};
    selection-color: {p['text_primary']};
    outline: 0;
}}
QListWidget, QTextBrowser, QPlainTextEdit, QTableWidget {{
    background: {p['input_bg']};
    color: {p['text_primary']};
    border: 1px solid {p['border']};
    border-radius: 8px;
    padding: 4px;
    selection-background-color: {p['primary_soft']};
    selection-color: {p['text_primary']};
    outline: 0;
}}
QPlainTextEdit#moveLog {{
    font-family: 'Cascadia Mono', 'Consolas', 'JetBrains Mono', monospace;
    font-size: 13px;
    padding: 6px 8px;
}}
QPlainTextEdit#chatLog {{
    font-size: 13px;
    padding: 6px 8px;
}}
QListWidget::item {{
    padding: 8px 10px;
    border-radius: 5px;
    border: 0;
}}
QListWidget::item:hover {{
    background: {p['surface_hover']};
}}
QListWidget::item:selected {{
    background: {p['primary_soft']};
    color: {p['text_primary']};
}}
QTableWidget {{
    gridline-color: {p['border_subtle']};
    alternate-background-color: {p['row_alt']};
}}
QTableWidget::item {{
    padding: 7px 10px;
}}
QTableWidget::item:selected {{
    background: {p['primary_soft']};
    color: {p['text_primary']};
}}
QHeaderView {{
    background: {p['surface']};
    border: 0;
}}
QTableCornerButton::section {{
    background: {p['surface']};
    border: 0;
}}
QHeaderView::section {{
    background: {p['surface']};
    color: {p['text_secondary']};
    border: 0;
    border-bottom: 1px solid {p['border']};
    padding: 8px 10px;
    font-size: 12px;
    font-weight: 600;
}}
QTabWidget::pane {{
    border: 0;
    background: transparent;
}}
QTabBar::tab {{
    background: transparent;
    color: {p['text_secondary']};
    border: 0;
    border-bottom: 2px solid transparent;
    padding: 8px 16px;
    font-size: 13.5px;
    font-weight: 600;
}}
QTabBar::tab:hover {{
    color: {p['text_primary']};
}}
QTabBar::tab:selected {{
    color: {p['text_primary']};
    border-bottom: 2px solid {p['primary']};
}}
QMenu {{
    background: {p['surface']};
    color: {p['text_primary']};
    border: 1px solid {p['border']};
    border-radius: 8px;
    padding: 4px;
}}
QMenu::item {{
    padding: 7px 18px;
    border-radius: 5px;
}}
QMenu::item:selected {{
    background: {p['primary_soft']};
    color: {p['text_primary']};
}}
QCheckBox {{
    spacing: 8px;
    padding: 4px 2px;
    color: {p['text_primary']};
}}
QCheckBox::indicator {{
    width: 16px;
    height: 16px;
    border-radius: 4px;
    border: 1px solid {p['border']};
    background: {p['input_bg']};
}}
QCheckBox::indicator:checked {{
    background: {p['primary']};
    border-color: {p['primary']};
}}
QSlider::groove:horizontal {{
    height: 5px;
    background: {p['border']};
    border-radius: 2px;
}}
QSlider::sub-page:horizontal {{
    background: {p['primary']};
    border-radius: 2px;
}}
QSlider::handle:horizontal {{
    width: 14px;
    height: 14px;
    margin: -5px 0;
    background: {p['text_primary']};
    border: 2px solid {p['primary']};
    border-radius: 7px;
}}
QSplitter::handle {{
    background: transparent;
    width: 8px;
}}
QStatusBar {{
    background: {p['sidebar']};
    color: {p['text_secondary']};
    border-top: 1px solid {p['border']};
    padding: 3px 12px;
    font-size: 12px;
}}
QScrollBar:vertical {{
    background: transparent;
    width: 8px;
    margin: 4px 1px;
}}
QScrollBar::handle:vertical {{
    background: {p['scroll_handle']};
    border-radius: 4px;
    min-height: 28px;
}}
QScrollBar::handle:vertical:hover {{
    background: {p['scroll_hover']};
}}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical,
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {{
    height: 0px;
    background: transparent;
}}
QScrollBar:horizontal {{
    height: 0px;
}}
QToolTip {{
    background: {p['sidebar']};
    color: {p['text_primary']};
    border: 1px solid {p['border']};
    padding: 6px 10px;
    border-radius: 6px;
    font-size: 12px;
}}
"""


# Stylesheet QSS mặc định (chế độ tối) được tạo sẵn ở thời điểm import module
STYLE = build_stylesheet("dark")


class ThemeManager(QObject):
    """Quản lý cấu hình giao diện, âm thanh, ngôn ngữ và kết nối server với lưu trữ JSON an toàn.

    Phát tín hiệu `changed` mỗi khi cấu hình được cập nhật qua `set()` để toàn bộ
    cửa sổ, widget và AudioManager đồng bộ lại ngay lập tức.
    """
    # Tín hiệu Qt phát ra sau mỗi lần `set()` để báo các thành phần UI/âm thanh cập nhật lại
    changed = Signal()

    def __init__(self, path=None):
        """Khởi tạo ThemeManager và nạp cấu hình hiện có từ ổ đĩa (nếu có).

        Tham số:
            path: Đường dẫn tùy chỉnh tới tệp config JSON. Nếu để None sẽ ưu tiên
                biến môi trường `CHESS_CONFIG`, sau đó đến `AppConfigLocation/config.json`.

        Trả về:
            None
        """
        super().__init__()
        # Bước 1: Xác định đường dẫn tệp cấu hình (tham số truyền vào -> CHESS_CONFIG -> AppConfigLocation)
        base = Path(QStandardPaths.writableLocation(QStandardPaths.AppConfigLocation))
        self.path = Path(path or os.environ.get("CHESS_CONFIG", base / "config.json"))
        # Bước 2: Khởi tạo bản sao cấu hình mặc định và xóa thông báo lỗi trước đó
        self.data = DEFAULTS.copy()
        self.last_error = ""
        # Bước 3: Đọc và trộn các khóa hợp lệ từ tệp JSON trên ổ đĩa nếu tệp tồn tại
        try:
            raw = json.loads(self.path.read_text(encoding="utf-8"))
            if isinstance(raw, dict):
                self.data.update({k: v for k, v in raw.items() if k in DEFAULTS})
        except FileNotFoundError:
            # Lần đầu chạy chưa có tệp cấu hình thì giữ nguyên DEFAULTS
            pass
        except (OSError, ValueError) as exc:
            # Lưu lại lý do lỗi I/O hoặc JSON hỏng nhưng vẫn cho ứng dụng chạy tiếp với mặc định
            self.last_error = str(exc)
        # Bước 4: Chuẩn hóa kiểu dữ liệu và miền giá trị của toàn bộ cấu hình
        self.validate()

    def validate(self):
        """Kiểm tra kiểu dữ liệu và miền giá trị hợp lệ cho toàn bộ khóa cấu hình.

        Tham số:
            Không có.

        Trả về:
            None
        """
        # Bước 1: Kiểm tra các trường chuỗi nằm trong tập lựa chọn cho phép
        for key, options in {
            "appearance": ("light", "dark"),
            "theme": THEMES,
            "pieces": ("classic", "neo"),
            "renderer": ("2d",),
            "language": ("vi", "en"),
        }.items():
            if not isinstance(self.data[key], str) or self.data[key] not in options:
                self.data[key] = DEFAULTS[key]
        # Bước 2: Kiểm tra chính xác kiểu bool (dùng `type(...) is not bool` để loại trừ int như 0/1)
        for k in ("coordinates", "sound", "music", "highlights"):
            if type(self.data[k]) is not bool:
                self.data[k] = DEFAULTS[k]
        # Bước 3: Kiểm tra âm lượng là số nguyên thực thụ trong đoạn [0, 100]
        for k in ("music_volume", "sfx_volume"):
            if type(self.data[k]) is not int or not 0 <= self.data[k] <= 100:
                self.data[k] = DEFAULTS[k]
        # Bước 4: Kiểm tra địa chỉ host là chuỗi hợp lệ
        if not isinstance(self.data["host"], str):
            self.data["host"] = DEFAULTS["host"]
        # Bước 5: Kiểm tra cổng TCP là số nguyên trong dải [1, 65535], sai thì đưa về 5555
        if type(self.data["port"]) is not int or not 1 <= self.data["port"] <= 65535:
            self.data["port"] = 5555

    def palette(self):
        """Trả về từ điển mã màu hiện hành theo chế độ sáng/tối.

        Tham số:
            Không có.

        Trả về:
            dict: Bảng token màu tương ứng trong `KAIO_PALETTES` (mặc định fallback `"dark"`).
        """
        # Tra bảng màu theo giá trị `appearance` hiện tại trong `self.data`
        return KAIO_PALETTES.get(self.data.get("appearance", "dark"), KAIO_PALETTES["dark"])

    def set(self, **values):
        """Cập nhật cấu hình, kiểm tra hợp lệ, ghi nguyên tử xuống JSON và phát tín hiệu `changed`.

        Tham số:
            **values: Các cặp khóa=giá trị cần thay đổi (chỉ nhận các khóa nằm trong `DEFAULTS`).

        Trả về:
            bool: True nếu ghi tệp cấu hình thành công, False nếu có lỗi I/O (`self.last_error`).
        """
        # Bước 1: Cập nhật các khóa hợp lệ vào bộ nhớ đệm rồi chuẩn hóa qua `validate()`
        self.data.update({k: v for k, v in values.items() if k in DEFAULTS})
        self.validate()
        # Bước 2: Đảm bảo thư mục cha tồn tại và ghi tệp nguyên tử qua QSaveFile để tránh hỏng JSON
        try:
            self.path.parent.mkdir(parents=True, exist_ok=True)
            f = QSaveFile(str(self.path))
            if not f.open(QIODevice.WriteOnly):
                raise OSError(f.errorString())
            # Tuần tự hóa JSON UTF-8 giữ nguyên dấu tiếng Việt để dễ đọc/kiểm tra
            payload = json.dumps(self.data, ensure_ascii=False, indent=2).encode("utf-8")
            # Chỉ commit khi toàn bộ byte đã được ghi đầy đủ xuống tệp tạm
            if f.write(payload) != len(payload) or not f.commit():
                raise OSError(f.errorString())
            self.last_error = ""
        except OSError as exc:
            # Ghi nhận lỗi để UI có thể cảnh báo nếu cần, nhưng vẫn đồng bộ trạng thái trên RAM
            self.last_error = str(exc)
        # Bước 3: Phát tín hiệu `changed` để các widget và âm thanh áp dụng ngay giá trị mới
        self.changed.emit()
        return not self.last_error

    def tr(self, vi, en):
        """Trả về chuỗi tiếng Việt hoặc tiếng Anh theo cài đặt ngôn ngữ hiện tại.

        Tham số:
            vi (str): Chuỗi hiển thị tiếng Việt.
            en (str): Chuỗi hiển thị tiếng Anh.

        Trả về:
            str: `en` nếu `language == "en"`, ngược lại trả về `vi`.
        """
        # Chọn chuỗi bản địa hóa dựa theo khóa `language` đã được chuẩn hóa
        return en if self.data["language"] == "en" else vi
