"""theme_manager.py - Hệ thống giao diện Kaio Material 3, nạp font chữ và lưu cấu hình JSON an toàn.

Mục đích module:
    Định nghĩa bảng màu sáng/tối (`KAIO_PALETTES`), bộ màu bàn cờ (`THEMES`),
    sinh stylesheet Qt (`build_stylesheet`), nạp bộ font chữ đi kèm ứng dụng
    và quản lý đọc/ghi cấu hình người dùng một cách nguyên tử (atomic).

Luồng xử lý chính:
    1. Nạp font chữ Be Vietnam Pro / Bricolage Grotesque một lần khi khởi động.
    2. Áp dụng bảng màu sáng hoặc tối thông qua hàm `build_stylesheet()`.
    3. Đọc, kiểm tra tính hợp lệ (`validate`) và ghi nguyên tử tệp cấu hình JSON bằng `QSaveFile`.
       Tuyệt đối không lưu mật khẩu hay session token xuống ổ đĩa.

Người phụ trách: Nguyễn Sĩ Lộc (STT 18 Giao diện Kaio PySide6 & chess-bridge).
"""
import json
import os
from pathlib import Path
from PySide6.QtCore import QObject, Signal, QStandardPaths, QSaveFile, QIODevice
from PySide6.QtGui import QFontDatabase, QFont
from PySide6.QtWidgets import QApplication

THEMES = {
    "green": ("#EEEED2", "#769656"),
    "wood": ("#F0D9B5", "#B58863"),
    "kaio": ("#FBF1E3", "#B5835A"),
    "slate": ("#4B5563", "#1F2937"),
}
DEFAULTS = dict(
    appearance="light",
    theme="green",
    pieces="classic",
    renderer="2d",
    coordinates=True,
    sound=True,
    music=True,
    music_volume=30,
    sfx_volume=80,
    highlights=True,
    language="vi",
    host="127.0.0.1",
    port=5555,
)

_FONTS_LOADED = False


def load_kaio_fonts():
    """Nạp một lần các font TTF đi kèm (Be Vietnam Pro & Bricolage Grotesque) cho ứng dụng.

    Sử dụng cờ `_FONTS_LOADED` để tránh đăng ký lặp lại font khi tạo nhiều cửa sổ.
    Trên Windows, nếu không tìm thấy font nào đã đăng ký thì fallback sang Segoe UI
    để đảm bảo giao diện luôn hiển thị được tiếng Việt có dấu.
    """
    global _FONTS_LOADED
    if _FONTS_LOADED:
        return
    # Bước 1: Quét và nạp toàn bộ tệp TTF nằm trong thư mục assets/fonts.
    fonts_dir = Path(__file__).resolve().parents[1] / "assets" / "fonts"
    if fonts_dir.is_dir():
        for ttf in sorted(fonts_dir.glob("*.ttf")):
            QFontDatabase.addApplicationFont(str(ttf))
    # Bước 2: Thiết lập font mặc định cho QApplication nếu đã được khởi tạo.
    app = QApplication.instance()
    if app is not None:
        families = set(QFontDatabase.families())
        if "Be Vietnam Pro" in families:
            app.setFont(QFont("Be Vietnam Pro", 10))
        elif not families and os.name == "nt":
            QFontDatabase.addApplicationFont(
                str(Path(os.environ.get("WINDIR", "C:/Windows")) / "Fonts" / "segoeui.ttf")
            )
            app.setFont(QFont("Segoe UI", 10))
    _FONTS_LOADED = True


KAIO_PALETTES = {
    "light": {
        "bg": "#fff8f1",
        "surface_lowest": "#ffffff",
        "surface_low": "#fcf2e5",
        "surface_container": "#f6eddf",
        "surface_high": "#f0e7d9",
        "surface_highest": "#eae1d4",
        "glass_rail": "rgba(255, 252, 247, 228)",
        "glass_card": "rgba(255, 255, 255, 238)",
        "ink": "#0b3c5d",
        "on_surface": "#1f1b13",
        "on_surface_variant": "#4f4635",
        "outline": "#817663",
        "outline_variant": "#d2c5af",
        "primary": "#d41511",
        "primary_hover": "#b8110e",
        "primary_pressed": "#990d0a",
        "on_primary": "#ffffff",
        "primary_container": "#ffdad5",
        "on_primary_container": "#410000",
        "secondary": "#0f79ad",
        "secondary_hover": "#0c6591",
        "secondary_container": "#c9e6ff",
        "on_secondary_container": "#001e2f",
        "tertiary_container": "#cee5ff",
        "on_tertiary_container": "#001d32",
        "danger_bg": "#ffdad6",
        "danger_fg": "#8c1414",
        "danger_border": "#e8a59e",
        "danger_hover": "#ffcac4",
        "rtt_good_bg": "#dcf5e7",
        "rtt_good_fg": "#0b5a34",
        "rtt_good_border": "#96d4b3",
        "rtt_mid_bg": "#fef0d1",
        "rtt_mid_fg": "#7a4c00",
        "rtt_mid_border": "#e5be70",
        "rtt_bad_bg": "#ffdad6",
        "rtt_bad_fg": "#8c1414",
        "rtt_bad_border": "#e89f97",
        "elo_bg": "#fff0cc",
        "elo_fg": "#6b4500",
        "elo_border": "#e6c373",
        "udp_bg": "#c9e6ff",
        "udp_fg": "#003f5e",
        "udp_border": "#7dc1eb",
        "clock_idle_bg": "#f0e7d9",
        "clock_idle_fg": "#1f1b13",
        "avatar_bg": "#0b3c5d",
        "avatar_fg": "#fff8f1",
        "scroll_handle": "#c7baa3",
        "scroll_hover": "#a6977f",
        "ambient_a": (212, 21, 17, 24),
        "ambient_b": (15, 121, 173, 24),
    },
    "dark": {
        "bg": "#16130b",
        "surface_lowest": "#110e07",
        "surface_low": "#1f1b13",
        "surface_container": "#231f17",
        "surface_high": "#2e2a21",
        "surface_highest": "#39342b",
        "glass_rail": "rgba(35, 31, 23, 232)",
        "glass_card": "rgba(38, 33, 25, 242)",
        "ink": "#f5ede0",
        "on_surface": "#eae1d4",
        "on_surface_variant": "#d2c5af",
        "outline": "#9b8f7b",
        "outline_variant": "#4f4635",
        "primary": "#d9382e",
        "primary_hover": "#ea493f",
        "primary_pressed": "#b82920",
        "on_primary": "#ffffff",
        "primary_container": "#5e1a16",
        "on_primary_container": "#ffdad5",
        "secondary": "#8bceff",
        "secondary_hover": "#a9dcff",
        "secondary_container": "#004b6f",
        "on_secondary_container": "#c9e6ff",
        "tertiary_container": "#1f4a6c",
        "on_tertiary_container": "#cee5ff",
        "danger_bg": "#4d1a19",
        "danger_fg": "#ffb4ab",
        "danger_border": "#7a2c29",
        "danger_hover": "#632220",
        "rtt_good_bg": "#153826",
        "rtt_good_fg": "#8ce6b3",
        "rtt_good_border": "#265c40",
        "rtt_mid_bg": "#3f2e0f",
        "rtt_mid_fg": "#ffd27d",
        "rtt_mid_border": "#6b4f1b",
        "rtt_bad_bg": "#4d1a19",
        "rtt_bad_fg": "#ffb4ab",
        "rtt_bad_border": "#7a2c29",
        "elo_bg": "#3c2c10",
        "elo_fg": "#f7d07a",
        "elo_border": "#694d1c",
        "udp_bg": "#0b344d",
        "udp_fg": "#8bceff",
        "udp_border": "#1d5d82",
        "clock_idle_bg": "#2e2a21",
        "clock_idle_fg": "#eae1d4",
        "avatar_bg": "#8bceff",
        "avatar_fg": "#00344e",
        "scroll_handle": "#584f3e",
        "scroll_hover": "#7a6e59",
        "ambient_a": (217, 56, 46, 30),
        "ambient_b": (139, 206, 255, 22),
    },
}


def build_stylesheet(appearance="light"):
    """Sinh chuỗi QSS (Qt Style Sheet) theo bảng màu sáng hoặc tối của Kaio Material 3.

    Tham số:
        appearance (str): Chế độ giao diện ("light" hoặc "dark"). Giá trị lạ sẽ
            fallback an toàn về bảng màu "light".

    Trả về:
        str: Toàn bộ stylesheet QSS dùng cho `QMainWindow.setStyleSheet()`.
    """
    p = KAIO_PALETTES.get(appearance, KAIO_PALETTES["light"])
    return f"""
QMainWindow, QDialog {{
    background: {p['bg']};
    color: {p['on_surface']};
}}
QWidget {{
    color: {p['on_surface']};
    font-family: 'Be Vietnam Pro', 'Segoe UI', sans-serif;
    font-size: 14px;
}}
QWidget#page {{
    background: transparent;
}}
QFrame#card {{
    background: {p['surface_low']};
    border: 1px solid {p['outline_variant']};
    border-radius: 20px;
}}
QFrame#floatCard {{
    background: {p['glass_card']};
    border: 1px solid {p['outline_variant']};
    border-radius: 24px;
}}
QFrame#navRail {{
    background: {p['glass_rail']};
    border: 1px solid {p['outline_variant']};
    border-radius: 24px;
}}
QFrame#boardFrame {{
    background: {p['surface_lowest']};
    border: 1px solid {p['outline_variant']};
    border-radius: 20px;
}}
QLabel#hero {{
    font-family: 'Bricolage Grotesque', 'Be Vietnam Pro', 'Segoe UI', sans-serif;
    font-size: 40px;
    font-weight: 800;
    color: {p['ink']};
    letter-spacing: -0.6px;
}}
QLabel#title {{
    font-family: 'Bricolage Grotesque', 'Be Vietnam Pro', 'Segoe UI', sans-serif;
    font-size: 25px;
    font-weight: 700;
    color: {p['ink']};
}}
QLabel#section {{
    font-family: 'Bricolage Grotesque', 'Be Vietnam Pro', 'Segoe UI', sans-serif;
    font-size: 17px;
    font-weight: 700;
    color: {p['ink']};
}}
QLabel#eyebrow {{
    font-size: 11px;
    font-weight: 700;
    color: {p['secondary']};
    letter-spacing: 1px;
}}
QLabel#subtitle {{
    color: {p['on_surface_variant']};
    font-size: 13px;
}}
QLabel#errorText {{
    color: {p['danger_fg']};
    font-size: 13px;
    font-weight: 600;
}}
QLabel#badge {{
    background: {p['elo_bg']};
    color: {p['elo_fg']};
    border: 1px solid {p['elo_border']};
    padding: 7px 14px;
    border-radius: 14px;
    font-weight: 600;
}}
QLabel#rttGood {{
    background: {p['rtt_good_bg']};
    color: {p['rtt_good_fg']};
    border: 1px solid {p['rtt_good_border']};
    padding: 6px 12px;
    border-radius: 14px;
    font-size: 12px;
    font-weight: 600;
}}
QLabel#rttMid {{
    background: {p['rtt_mid_bg']};
    color: {p['rtt_mid_fg']};
    border: 1px solid {p['rtt_mid_border']};
    padding: 6px 12px;
    border-radius: 14px;
    font-size: 12px;
    font-weight: 600;
}}
QLabel#rttBad {{
    background: {p['rtt_bad_bg']};
    color: {p['rtt_bad_fg']};
    border: 1px solid {p['rtt_bad_border']};
    padding: 6px 12px;
    border-radius: 14px;
    font-size: 12px;
    font-weight: 600;
}}
QLabel#udpBadge {{
    background: {p['udp_bg']};
    color: {p['udp_fg']};
    border: 1px solid {p['udp_border']};
    padding: 7px 14px;
    border-radius: 14px;
    font-weight: 700;
}}
QLabel#chipPrimary {{
    background: {p['primary_container']};
    color: {p['on_primary_container']};
    border-radius: 12px;
    padding: 5px 12px;
    font-size: 12px;
    font-weight: 600;
}}
QLabel#chipSecondary {{
    background: {p['secondary_container']};
    color: {p['on_secondary_container']};
    border-radius: 12px;
    padding: 5px 12px;
    font-size: 12px;
    font-weight: 600;
}}
QLabel#chipTertiary {{
    background: {p['tertiary_container']};
    color: {p['on_tertiary_container']};
    border-radius: 12px;
    padding: 5px 12px;
    font-size: 12px;
    font-weight: 600;
}}
QLabel#clockActive {{
    background: {p['primary']};
    color: {p['on_primary']};
    border: 1px solid {p['primary_hover']};
    padding: 8px 18px;
    border-radius: 16px;
    font-family: 'Bricolage Grotesque', 'Be Vietnam Pro', monospace;
    font-size: 18px;
    font-weight: 800;
}}
QLabel#clockIdle {{
    background: {p['clock_idle_bg']};
    color: {p['clock_idle_fg']};
    border: 1px solid {p['outline_variant']};
    padding: 8px 18px;
    border-radius: 16px;
    font-family: 'Bricolage Grotesque', 'Be Vietnam Pro', monospace;
    font-size: 17px;
    font-weight: 700;
}}
QLabel#avatar {{
    background: {p['avatar_bg']};
    color: {p['avatar_fg']};
    border-radius: 19px;
    font-family: 'Bricolage Grotesque', 'Be Vietnam Pro', sans-serif;
    font-size: 16px;
    font-weight: 800;
}}
QPushButton, QToolButton {{
    background: {p['surface_container']};
    color: {p['on_surface']};
    border: 1px solid {p['outline_variant']};
    border-radius: 18px;
    padding: 10px 18px;
    font-weight: 600;
}}
QPushButton:hover, QToolButton:hover {{
    background: {p['surface_high']};
    border-color: {p['secondary']};
}}
QPushButton:pressed {{
    background: {p['surface_highest']};
}}
QPushButton:disabled {{
    color: {p['outline']};
    background: {p['surface_container']};
    border-color: {p['outline_variant']};
}}
QPushButton#primary {{
    background: {p['primary']};
    color: {p['on_primary']};
    border: 1px solid {p['primary']};
    font-weight: 700;
}}
QPushButton#primary:hover {{
    background: {p['primary_hover']};
    border-color: {p['primary_hover']};
}}
QPushButton#primary:pressed {{
    background: {p['primary_pressed']};
}}
QPushButton#tonal {{
    background: {p['secondary_container']};
    color: {p['on_secondary_container']};
    border: 1px solid {p['udp_border']};
}}
QPushButton#tonal:hover {{
    border-color: {p['secondary']};
}}
QPushButton#danger {{
    background: {p['danger_bg']};
    color: {p['danger_fg']};
    border: 1px solid {p['danger_border']};
}}
QPushButton#danger:hover {{
    background: {p['danger_hover']};
    border-color: {p['primary']};
}}
QPushButton#navItem {{
    background: transparent;
    color: {p['on_surface_variant']};
    border: 1px solid transparent;
    border-radius: 18px;
    padding: 11px 16px;
    text-align: left;
    font-weight: 600;
}}
QPushButton#navItem:hover {{
    background: {p['surface_container']};
    color: {p['on_surface']};
}}
QPushButton#navItem[active="true"] {{
    background: {p['secondary_container']};
    color: {p['on_secondary_container']};
    border: 1px solid {p['udp_border']};
    font-weight: 700;
}}
QLineEdit, QSpinBox, QComboBox {{
    background: {p['surface_lowest']};
    color: {p['on_surface']};
    border: 1.5px solid {p['outline_variant']};
    border-radius: 14px;
    padding: 10px 14px;
    selection-background-color: {p['secondary_container']};
    selection-color: {p['on_secondary_container']};
    min-height: 20px;
}}
QLineEdit:focus, QSpinBox:focus, QComboBox:focus {{
    border: 1.5px solid {p['secondary']};
}}
QComboBox::drop-down {{
    border: 0;
    width: 28px;
}}
QComboBox QAbstractItemView {{
    background: {p['surface_lowest']};
    color: {p['on_surface']};
    border: 1px solid {p['outline_variant']};
    border-radius: 12px;
    padding: 4px;
    selection-background-color: {p['secondary_container']};
    selection-color: {p['on_secondary_container']};
}}
QListWidget, QTextBrowser, QPlainTextEdit, QTableWidget {{
    background: {p['surface_lowest']};
    color: {p['on_surface']};
    border: 1px solid {p['outline_variant']};
    border-radius: 16px;
    padding: 8px;
    selection-background-color: {p['secondary_container']};
    selection-color: {p['on_secondary_container']};
}}
QListWidget::item {{
    padding: 11px 14px;
    border-bottom: 1px solid {p['surface_container']};
    border-radius: 10px;
}}
QListWidget::item:hover {{
    background: {p['surface_low']};
}}
QListWidget::item:selected {{
    background: {p['secondary_container']};
    color: {p['on_secondary_container']};
    font-weight: 600;
}}
QTableWidget {{
    gridline-color: {p['surface_container']};
    alternate-background-color: {p['surface_low']};
}}
QTableWidget::item {{
    padding: 8px 10px;
}}
QHeaderView::section {{
    background: {p['surface_container']};
    color: {p['ink']};
    border: 0;
    border-bottom: 1px solid {p['outline_variant']};
    padding: 9px 10px;
    font-weight: 700;
}}
QMenu {{
    background: {p['surface_lowest']};
    color: {p['on_surface']};
    border: 1px solid {p['outline_variant']};
    border-radius: 16px;
    padding: 6px;
}}
QMenu::item {{
    padding: 9px 22px;
    border-radius: 10px;
}}
QMenu::item:selected {{
    background: {p['secondary_container']};
    color: {p['on_secondary_container']};
}}
QCheckBox {{
    spacing: 10px;
    padding: 5px;
}}
QSplitter::handle {{
    background: transparent;
    width: 8px;
}}
QStatusBar {{
    background: {p['surface_low']};
    color: {p['on_surface_variant']};
    border-top: 1px solid {p['outline_variant']};
    padding: 4px 14px;
    font-size: 12px;
}}
QScrollBar:vertical {{
    background: transparent;
    width: 8px;
    margin: 4px 2px;
}}
QScrollBar::handle:vertical {{
    background: {p['scroll_handle']};
    border-radius: 4px;
    min-height: 28px;
}}
QScrollBar::handle:vertical:hover {{
    background: {p['scroll_hover']};
}}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {{
    height: 0px;
}}
QToolTip {{
    background: {p['ink']};
    color: {p['surface_lowest']};
    border: 0;
    padding: 7px 12px;
    border-radius: 10px;
    font-size: 12px;
}}
"""


STYLE = build_stylesheet("light")


class ThemeManager(QObject):
    """Quản lý cấu hình giao diện, âm thanh, ngôn ngữ và kết nối server với lưu trữ JSON an toàn.

    Phát tín hiệu `changed` mỗi khi cấu hình được cập nhật qua `set()` để toàn bộ
    cửa sổ, widget và AudioManager đồng bộ lại ngay lập tức.
    """
    changed = Signal()

    def __init__(self, path=None):
        """Khởi tạo ThemeManager và nạp cấu hình hiện có từ ổ đĩa (nếu có).

        Tham số:
            path: Đường dẫn tùy chỉnh tới tệp config JSON. Nếu để None sẽ ưu tiên
                biến môi trường `CHESS_CONFIG`, sau đó đến `AppConfigLocation/config.json`.
        """
        super().__init__()
        # Bước 1: Xác định đường dẫn tệp cấu hình và nạp giá trị mặc định.
        base = Path(QStandardPaths.writableLocation(QStandardPaths.AppConfigLocation))
        self.path = Path(path or os.environ.get("CHESS_CONFIG", base / "config.json"))
        self.data = DEFAULTS.copy()
        self.last_error = ""
        # Bước 2: Đọc cấu hình JSON hiện có, chỉ giữ lại các khóa hợp lệ nằm trong DEFAULTS.
        try:
            raw = json.loads(self.path.read_text(encoding="utf-8"))
            if isinstance(raw, dict):
                self.data.update({k: v for k, v in raw.items() if k in DEFAULTS})
        except FileNotFoundError:
            pass
        except (OSError, ValueError) as exc:
            self.last_error = str(exc)
        # Bước 3: Kiểm tra và sửa về mặc định mọi trường bị hỏng kiểu hoặc ngoài phạm vi.
        self.validate()

    def validate(self):
        """Kiểm tra kiểu dữ liệu và miền giá trị hợp lệ cho toàn bộ khóa cấu hình.

        Mọi trường không hợp lệ đều được khôi phục về giá trị mặc định trong `DEFAULTS`
        để tránh lỗi runtime khi người dùng chỉnh tay tệp JSON.
        """
        for key, options in {
            "appearance": ("light", "dark"),
            "theme": THEMES,
            "pieces": ("classic", "neo"),
            "renderer": ("2d",),
            "language": ("vi", "en"),
        }.items():
            if not isinstance(self.data[key], str) or self.data[key] not in options:
                self.data[key] = DEFAULTS[key]
        # Dùng `type(...) is not bool` vì trong Python `isinstance(True, int)` là True.
        for k in ("coordinates", "sound", "music", "highlights"):
            if type(self.data[k]) is not bool:
                self.data[k] = DEFAULTS[k]
        for k in ("music_volume", "sfx_volume"):
            if type(self.data[k]) is not int or not 0 <= self.data[k] <= 100:
                self.data[k] = DEFAULTS[k]
        if not isinstance(self.data["host"], str):
            self.data["host"] = DEFAULTS["host"]
        if type(self.data["port"]) is not int or not 1 <= self.data["port"] <= 65535:
            self.data["port"] = 5555

    def set(self, **values):
        """Cập nhật cấu hình, kiểm tra hợp lệ, ghi nguyên tử xuống JSON và phát tín hiệu `changed`.

        Tham số:
            **values: Các cặp khóa–giá trị cần thay đổi (chỉ nhận các khóa thuộc `DEFAULTS`).

        Trả về:
            bool: True nếu ghi tệp thành công không phát sinh lỗi I/O, False nếu ngược lại.
        """
        # Bước 1: Gộp khóa hợp lệ và chuẩn hóa dữ liệu trước khi ghi.
        self.data.update({k: v for k, v in values.items() if k in DEFAULTS})
        self.validate()
        # Bước 2: Dùng QSaveFile ghi ra tệp tạm rồi commit để tránh hỏng config nếu mất điện/crash.
        try:
            self.path.parent.mkdir(parents=True, exist_ok=True)
            f = QSaveFile(str(self.path))
            if not f.open(QIODevice.WriteOnly):
                raise OSError(f.errorString())
            payload = json.dumps(self.data, ensure_ascii=False, indent=2).encode("utf-8")
            if f.write(payload) != len(payload) or not f.commit():
                raise OSError(f.errorString())
            self.last_error = ""
        except OSError as exc:
            self.last_error = str(exc)
        # Bước 3: Luôn phát tín hiệu để UI cập nhật kể cả khi ghi ổ đĩa thất bại (vd thư mục chỉ đọc).
        self.changed.emit()
        return not self.last_error

    def tr(self, vi, en):
        """Trả về chuỗi tiếng Việt hoặc tiếng Anh theo cài đặt ngôn ngữ hiện tại.

        Tham số:
            vi (str): Văn bản tiếng Việt.
            en (str): Văn bản tiếng Anh.

        Trả về:
            str: Chuỗi phù hợp với `self.data["language"]`.
        """
        return en if self.data["language"] == "en" else vi
