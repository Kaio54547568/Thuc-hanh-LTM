"""
settings_dialog.py - Hộp thoại cài đặt giao diện, bàn cờ và âm thanh cho CheckNet.

Mục đích: gom các thiết lập hiển thị, bàn cờ SVG và âm lượng nhạc nền/SFX theo nhóm rõ ràng,
tự lưu tức thì qua `ThemeManager.set()` mà không ảnh hưởng tới kết nối mạng đang chạy.

Vai trò trong kiến trúc CheckNet:
  - Nhận đối tượng `settings` (`ThemeManager`) từ cửa sổ chính hoặc thanh điều hướng.
  - Mỗi thay đổi trên `QComboBox`, `QCheckBox`, `QSlider` gọi trực tiếp `self.save(**kwargs)`
    để ghi JSON cấu hình và phát signal `settings.changed` cập nhật toàn bộ UI theo thời gian thực.

Người phụ trách: Nguyễn Sĩ Lộc (STT 18 Widgets GUI PySide6).
"""
from PySide6.QtCore import Qt
from PySide6.QtWidgets import (
    QDialog, QFormLayout, QVBoxLayout, QHBoxLayout, QCheckBox, QLabel, QSlider,
)
from .common import combo, label, button, divider


class SettingsDialog(QDialog):
    """Hộp thoại cấu hình giao diện, bàn cờ, ngôn ngữ và âm lượng thời gian thực.

    Thuộc tính chính:
        settings: Thể hiện `ThemeManager` giữ trạng thái cấu hình và chuỗi dịch `tr()`.
        error: `QLabel` hiển thị thông báo lỗi nếu quá trình lưu cấu hình thất bại.
    """

    def __init__(self, settings, parent=None):
        """Khởi tạo các điều khiển giao diện, bàn cờ, ngôn ngữ và âm lượng.

        Args:
            settings: Thể hiện `ThemeManager` quản lý cấu hình và i18n.
            parent: Widget cha (thường là `MainWindow`) để căn giữa hộp thoại.
        """
        # Bước 1: Thiết lập thuộc tính cơ bản của QDialog và lưu tham chiếu `settings`.
        super().__init__(parent)
        self.setWindowTitle(settings.tr("Cài đặt · CheckNet", "Settings · CheckNet"))
        self.setMinimumWidth(440)
        self.settings = settings

        # Bước 2: Khởi tạo layout dọc gốc với khoảng lề và khoảng cách giữa các nhóm cài đặt.
        root = QVBoxLayout(self)
        root.setContentsMargins(22, 20, 22, 18)
        root.setSpacing(14)

        # Bước 3: Xây dựng nhóm "Giao diện & Bàn cờ" gồm các danh sách chọn (QComboBox).
        root.addWidget(label(settings.tr("Giao diện & Bàn cờ", "Appearance & Board"), "section"))
        form = QFormLayout()
        form.setHorizontalSpacing(16)
        form.setVerticalSpacing(10)

        # Duyệt từng cặp (khóa cấu hình, nhãn hiển thị, danh sách lựa chọn) để tạo combobox đồng nhất.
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
            # Chọn đúng mục đang lưu trong `settings.data[key]` (lùi về 0 nếu không khớp).
            w.setCurrentIndex(max(0, w.findData(settings.data[key])))
            if key == "renderer":
                # Khóa tùy chọn 3D (index 1) vì bản hiện tại chỉ hỗ trợ bộ vẽ 2D SVG.
                w.model().item(1).setEnabled(False)
            # Lưu tức thì khi người dùng chọn giá trị mới; dùng default arg để tránh lỗi closure vòng lặp.
            w.currentIndexChanged.connect(lambda _, k=key, box=w: self.save(**{k: box.currentData()}))
            form.addRow(label(title, "fieldLabel"), w)

        # Bước 4: Tạo các hộp kiểm (QCheckBox) cho tùy chọn hiển thị tọa độ và đánh dấu nước đi.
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

        # Bước 5: Xây dựng nhóm "Âm thanh" gồm checkbox bật/tắt nhạc nền và hiệu ứng SFX.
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

        # Bước 6: Tạo các thanh trượt âm lượng (0..100%) kèm nhãn hiển thị phần trăm tức thì.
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
            # Khi kéo thanh trượt: cập nhật chữ phần trăm bên phải đồng thời lưu giá trị mới.
            sl.valueChanged.connect(lambda v, k=key, p=pct: (p.setText(f"{int(v)}%"), self.save(**{k: int(v)})))
            row_w.addWidget(sl, 1)
            row_w.addWidget(pct)
            audio_form.addRow(label(settings.tr(vi, en), "fieldLabel"), row_w)

        root.addLayout(audio_form)

        # Bước 7: Thêm nhãn lỗi ẩn mặc định (hiện khi lưu file cấu hình thất bại) và nút Đóng.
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
        """Lưu các tùy chọn thay đổi vào cấu hình và hiển thị lỗi nếu ghi thất bại.

        Args:
            **kwargs: Các cặp `key=value` cấu hình cần cập nhật vào `ThemeManager`.
        """
        # Bước 1: Ghi thay đổi qua `ThemeManager.set()`; nếu lỗi thì hiển thị `last_error`, ngược lại ẩn nhãn lỗi.
        if not self.settings.set(**kwargs):
            self.error.setText(self.settings.last_error)
            self.error.show()
        else:
            self.error.hide()
