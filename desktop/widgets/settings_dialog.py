"""
settings_dialog.py - Hộp thoại cài đặt giao diện, bàn cờ và âm thanh cho CheckNet.

Mục đích: gom các thiết lập hiển thị, bàn cờ SVG và âm lượng nhạc nền/SFX theo nhóm rõ ràng,
tự lưu tức thì qua `ThemeManager.set()` mà không ảnh hưởng tới kết nối mạng đang chạy.

Người phụ trách: Nguyễn Sĩ Lộc (STT 18 Widgets GUI PySide6).
"""
from PySide6.QtCore import Qt
from PySide6.QtWidgets import (
    QDialog, QFormLayout, QVBoxLayout, QHBoxLayout, QCheckBox, QLabel, QSlider,
)
from .common import combo, label, button, divider


class SettingsDialog(QDialog):
    """Hộp thoại cấu hình giao diện, bàn cờ, ngôn ngữ và âm lượng thời gian thực."""

    def __init__(self, settings, parent=None):
        """Khởi tạo các điều khiển giao diện, bàn cờ, ngôn ngữ và âm lượng."""
        super().__init__(parent)
        self.setWindowTitle(settings.tr("Cài đặt · CheckNet", "Settings · CheckNet"))
        self.setMinimumWidth(440)
        self.settings = settings

        root = QVBoxLayout(self)
        root.setContentsMargins(22, 20, 22, 18)
        root.setSpacing(14)

        root.addWidget(label(settings.tr("Giao diện & Bàn cờ", "Appearance & Board"), "section"))
        form = QFormLayout()
        form.setHorizontalSpacing(16)
        form.setVerticalSpacing(10)

        for key, title, choices in [
            ("appearance", settings.tr("Chế độ màu", "Color mode"), [
                (settings.tr("Tối (Dark)", "Dark"), "dark"),
                (settings.tr("Sáng (Light)", "Light"), "light"),
            ]),
            ("theme", settings.tr("Màu bàn cờ", "Board theme"), [
                (settings.tr("Xanh cổ điển", "Classic Green"), "green"),
                (settings.tr("Gỗ tự nhiên", "Warm Wood"), "wood"),
                (settings.tr("Ngà trầm", "Muted Ivory"), "kaio"),
                (settings.tr("Đá xám", "Slate"), "slate"),
            ]),
            ("pieces", settings.tr("Bộ quân SVG", "Piece set"), [
                ("Classic", "classic"),
                ("Neo", "neo"),
            ]),
            ("renderer", settings.tr("Bộ vẽ", "Renderer"), [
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
            if key == "renderer":
                w.model().item(1).setEnabled(False)
            w.currentIndexChanged.connect(lambda _, k=key, box=w: self.save(**{k: box.currentData()}))
            form.addRow(label(title, "fieldLabel"), w)

        for key, vi, en in [
            ("coordinates", "Hiển thị tọa độ bàn cờ", "Show board coordinates"),
            ("highlights", "Đánh dấu nước đi && ô hợp lệ", "Show move highlights && targets"),
        ]:
            w = QCheckBox(settings.tr(vi, en))
            w.setChecked(settings.data[key])
            w.toggled.connect(lambda value, k=key: self.save(**{k: value}))
            form.addRow("", w)

        root.addLayout(form)
        root.addWidget(divider())

        root.addWidget(label(settings.tr("Âm thanh", "Audio"), "section"))
        audio_form = QFormLayout()
        audio_form.setHorizontalSpacing(16)
        audio_form.setVerticalSpacing(10)

        for key, vi, en in [
            ("music", "Nhạc nền", "Background music"),
            ("sound", "Hiệu ứng âm thanh cờ vua (SFX)", "Chess sound effects (SFX)"),
        ]:
            w = QCheckBox(settings.tr(vi, en))
            w.setChecked(settings.data[key])
            w.toggled.connect(lambda value, k=key: self.save(**{k: value}))
            audio_form.addRow("", w)

        for key, vi, en in [
            ("music_volume", "Âm lượng nhạc nền", "Music volume"),
            ("sfx_volume", "Âm lượng hiệu ứng", "SFX volume"),
        ]:
            row_w = QHBoxLayout()
            row_w.setSpacing(10)
            sl = QSlider(Qt.Horizontal)
            sl.setRange(0, 100)
            val = int(settings.data.get(key, 50))
            sl.setValue(val)
            pct = QLabel(f"{val}%")
            pct.setObjectName("caption")
            pct.setFixedWidth(36)
            pct.setAlignment(Qt.AlignRight | Qt.AlignVCenter)
            sl.valueChanged.connect(lambda v, k=key, p=pct: (p.setText(f"{int(v)}%"), self.save(**{k: int(v)})))
            row_w.addWidget(sl, 1)
            row_w.addWidget(pct)
            audio_form.addRow(label(settings.tr(vi, en), "fieldLabel"), row_w)

        root.addLayout(audio_form)

        self.error = QLabel()
        self.error.setObjectName("errorText")
        self.error.setWordWrap(True)
        self.error.hide()
        root.addWidget(self.error)

        btn_row = QHBoxLayout()
        btn_row.addStretch()
        btn_row.addWidget(button(settings.tr("Đóng", "Close"), self.accept, primary=True))
        root.addLayout(btn_row)

    def save(self, **kwargs):
        """Lưu các tùy chọn thay đổi vào cấu hình và hiển thị lỗi nếu ghi thất bại."""
        if not self.settings.set(**kwargs):
            self.error.setText(self.settings.last_error)
            self.error.show()
        else:
            self.error.hide()
