"""
settings_dialog.py - Hộp thoại cài đặt giao diện, bàn cờ, ngôn ngữ và âm thanh.

Mục đích: cho phép người dùng chỉnh trực tiếp chế độ sáng/tối, chủ đề bàn cờ, bộ quân SVG,
ngôn ngữ song ngữ Việt/Anh, bật/tắt tọa độ, highlight, nhạc nền, SFX và mức âm lượng mà
thay đổi được áp dụng và lưu ngay lập tức thông qua đối tượng `settings`.

Luồng xử lý chính:
  1. Dựng form gồm các combobox tùy chọn hiển thị (khóa tạm mục 3D chưa tích hợp).
  2. Dựng các checkbox bật/tắt âm thanh, tọa độ và gợi ý nước đi hợp lệ.
  3. Dựng hai thanh trượt âm lượng (0..100) và nối mọi thay đổi vào hàm `save()`.
  4. Hiển thị thông báo lỗi nếu quá trình ghi cấu hình xuống đĩa thất bại.

Người phụ trách: Nguyễn Sĩ Lộc (STT 18 Widgets GUI PySide6).
"""
from PySide6.QtCore import Qt
from PySide6.QtWidgets import QDialog, QFormLayout, QCheckBox, QDialogButtonBox, QLabel, QSlider
from .common import combo


class SettingsDialog(QDialog):
    """Hộp thoại QDialog chỉnh cấu hình hiển thị và âm thanh của ứng dụng desktop."""

    def __init__(self, settings, parent=None):
        """Khởi tạo các điều khiển cài đặt đồng bộ với giá trị hiện tại trong `settings`.

        Args:
            settings: Đối tượng quản lý cấu hình hỗ trợ `data`, `set()`, `tr()` và `last_error`.
            parent: Cửa sổ hoặc widget cha trong Qt (tùy chọn).
        """
        super().__init__(parent)
        self.setWindowTitle(settings.tr("Cài đặt giao diện & âm thanh", "Appearance & Audio"))
        self.setMinimumWidth(470)
        self.settings = settings
        form = QFormLayout(self)
        form.setContentsMargins(24, 24, 24, 24)
        form.setSpacing(15)
        # Bước 1: Tạo các hộp chọn cho chế độ màu, theme bàn cờ, bộ quân, renderer và ngôn ngữ.
        for key, title, choices in [
            ("appearance", settings.tr("Chế độ màu", "Color mode"), [
                (settings.tr("Sáng ấm · Kaio Light", "Warm Light · Kaio"), "light"),
                (settings.tr("Tối ấm · Kaio Dark", "Warm Dark · Kaio"), "dark"),
            ]),
            ("theme", settings.tr("Bàn cờ", "Board"), [
                ("Green • Classic", "green"),
                ("Wood • Atelier", "wood"),
                ("Kaio • Warm Ivory", "kaio"),
                ("Slate • Midnight", "slate"),
            ]),
            ("pieces", settings.tr("Bộ quân SVG", "SVG pieces"), [
                ("Classic • Ivory", "classic"),
                ("Neo • Arctic", "neo"),
            ]),
            ("renderer", settings.tr("Hiển thị", "Renderer"), [
                ("2D SVG", "2d"),
                (settings.tr("3D — chưa tích hợp", "3D — not installed"), "3d"),
            ]),
            ("language", settings.tr("Ngôn ngữ", "Language"), [
                ("Tiếng Việt", "vi"),
                ("English", "en"),
            ]),
        ]:
            w = combo(choices)
            w.setCurrentIndex(max(0, w.findData(settings.data[key])))
            # Khóa mục 3D ở chỉ số 1 vì backend 3D cục bộ mới chỉ là lớp giữ chỗ.
            if key == "renderer":
                w.model().item(1).setEnabled(False)
            # Dùng tham số mặc định `k=key, box=w` để tránh lỗi closure giữ giá trị vòng lặp cuối.
            w.currentIndexChanged.connect(lambda _, k=key, box=w: self.save(**{k: box.currentData()}))
            form.addRow(title, w)

        # Bước 2: Tạo các ô đánh dấu bật/tắt âm thanh và lớp trợ giúp trực quan trên bàn cờ.
        for key, vi, en in [
            ("music", "Nhạc nền (Kaio Chess Theme)", "Background music (Kaio Theme)"),
            ("sound", "Hiệu ứng âm thanh cờ vua (SFX)", "Chess sound effects (SFX)"),
            ("coordinates", "Tọa độ bàn cờ", "Coordinates"),
            ("highlights", "Highlight & gợi ý hợp lệ", "Highlights & legal targets"),
        ]:
            w = QCheckBox(settings.tr(vi, en))
            w.setChecked(settings.data[key])
            w.toggled.connect(lambda value, k=key: self.save(**{k: value}))
            form.addRow(w)

        # Bước 3: Tạo thanh trượt điều chỉnh âm lượng nhạc nền và hiệu ứng (0..100%).
        for key, vi, en in [
            ("music_volume", "Âm lượng nhạc nền", "Music volume"),
            ("sfx_volume", "Âm lượng hiệu ứng", "SFX volume"),
        ]:
            sl = QSlider(Qt.Horizontal)
            sl.setRange(0, 100)
            sl.setValue(int(settings.data.get(key, 50)))
            sl.valueChanged.connect(lambda value, k=key: self.save(**{k: int(value)}))
            form.addRow(settings.tr(vi, en), sl)

        # Bước 4: Thêm nhãn báo lỗi lưu cấu hình và nút đóng hộp thoại.
        self.error = QLabel()
        self.error.setObjectName("errorText")
        self.error.setWordWrap(True)
        form.addRow(self.error)
        close = QDialogButtonBox(QDialogButtonBox.Close)
        close.rejected.connect(self.accept)
        form.addRow(close)

    def save(self, **kwargs):
        """Lưu các khóa cấu hình thay đổi qua `self.settings` và báo lỗi nếu ghi thất bại.

        Args:
            **kwargs: Các cặp `tên_khóa=giá_trị_mới` cần cập nhật.
        """
        if not self.settings.set(**kwargs):
            self.error.setText(self.settings.last_error)
