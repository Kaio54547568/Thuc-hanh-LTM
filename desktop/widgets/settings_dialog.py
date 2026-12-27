from PySide6.QtCore import Qt
from PySide6.QtWidgets import QDialog, QFormLayout, QCheckBox, QDialogButtonBox, QLabel, QSlider
from .common import combo


class SettingsDialog(QDialog):
    def __init__(self, settings, parent=None):
        super().__init__(parent)
        self.setWindowTitle(settings.tr("Cài đặt giao diện & âm thanh", "Appearance & Audio"))
        self.setMinimumWidth(470)
        self.settings = settings
        form = QFormLayout(self)
        form.setContentsMargins(24, 24, 24, 24)
        form.setSpacing(15)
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
            if key == "renderer":
                w.model().item(1).setEnabled(False)
            w.currentIndexChanged.connect(lambda _, k=key, box=w: self.save(**{k: box.currentData()}))
            form.addRow(title, w)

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

        for key, vi, en in [
            ("music_volume", "Âm lượng nhạc nền", "Music volume"),
            ("sfx_volume", "Âm lượng hiệu ứng", "SFX volume"),
        ]:
            sl = QSlider(Qt.Horizontal)
            sl.setRange(0, 100)
            sl.setValue(int(settings.data.get(key, 50)))
            sl.valueChanged.connect(lambda value, k=key: self.save(**{k: int(value)}))
            form.addRow(settings.tr(vi, en), sl)

        self.error = QLabel()
        self.error.setObjectName("errorText")
        self.error.setWordWrap(True)
        form.addRow(self.error)
        close = QDialogButtonBox(QDialogButtonBox.Close)
        close.rejected.connect(self.accept)
        form.addRow(close)

    def save(self, **kwargs):
        if not self.settings.set(**kwargs):
            self.error.setText(self.settings.last_error)
