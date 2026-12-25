"""Validated, atomic settings persistence. No passwords or session tokens on disk."""
import json
import os
from pathlib import Path
from PySide6.QtCore import QObject, Signal, QStandardPaths, QSaveFile, QIODevice

THEMES = {"green": ("#EEEED2", "#769656"), "wood": ("#F0D9B5", "#B58863"),
          "slate": ("#4B5563", "#1F2937")}
DEFAULTS = dict(theme="green", pieces="classic", renderer="2d", coordinates=True,
                sound=True, highlights=True, language="vi", host="127.0.0.1", port=5555)


class ThemeManager(QObject):
    changed = Signal()

    def __init__(self, path=None):
        super().__init__()
        base = Path(QStandardPaths.writableLocation(QStandardPaths.AppConfigLocation))
        self.path = Path(path or os.environ.get("CHESS_CONFIG", base / "config.json"))
        self.data = DEFAULTS.copy()
        self.last_error = ""
        try:
            raw = json.loads(self.path.read_text(encoding="utf-8"))
            if isinstance(raw, dict):
                self.data.update({k: v for k, v in raw.items() if k in DEFAULTS})
        except FileNotFoundError:
            pass
        except (OSError, ValueError) as exc:
            self.last_error = str(exc)
        self.validate()

    def validate(self):
        for key, options in {"theme": THEMES, "pieces": ("classic", "neo"),
                             "renderer": ("2d",), "language": ("vi", "en")}.items():
            if not isinstance(self.data[key], str) or self.data[key] not in options:
                self.data[key] = DEFAULTS[key]
        for k in ("coordinates", "sound", "highlights"):
            if type(self.data[k]) is not bool:
                self.data[k] = DEFAULTS[k]
        if not isinstance(self.data["host"], str):
            self.data["host"] = DEFAULTS["host"]
        if type(self.data["port"]) is not int or not 1 <= self.data["port"] <= 65535:
            self.data["port"] = 5555

    def set(self, **values):
        self.data.update({k: v for k, v in values.items() if k in DEFAULTS})
        self.validate()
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
        self.changed.emit()
        return not self.last_error

    def tr(self, vi, en):
        return en if self.data["language"] == "en" else vi


STYLE = """
QMainWindow, QDialog, QWidget#page { background:#191b1d; color:#e9e8e3; }
QWidget { color:#e9e8e3; font-family:'Segoe UI', sans-serif; font-size:14px; }
QFrame#card { background:#25282b; border:1px solid #34383c; border-radius:14px; }
QLabel#title { font-size:30px; font-weight:700; }
QLabel#subtitle { color:#a8afb4; font-size:14px; }
QLabel#hero { font-size:46px; font-weight:800; color:#f0f2e8; }
QLabel#badge { background:#30372b; color:#b6d881; padding:9px 14px; border-radius:8px; }
QPushButton, QToolButton { background:#35393d; border:1px solid #454a50;
 border-radius:8px; padding:10px 16px; font-weight:600; }
QPushButton:hover, QToolButton:hover { background:#454b50; border-color:#809b59; }
QPushButton:pressed { background:#222629; }
QPushButton:disabled { color:#73797e; background:#2a2e31; border-color:#33373a; }
QPushButton#primary { background:#81a64a; color:#fff; border:1px solid #93b95a; }
QPushButton#primary:hover { background:#92b85a; }
QPushButton#danger { color:#ffaaa3; }
QLineEdit, QSpinBox, QComboBox { background:#1d2023; border:1px solid #44494f;
 border-radius:8px; padding:10px; selection-background-color:#708f46; min-height:20px; }
QLineEdit:focus { border-color:#a4c975; }
QComboBox QAbstractItemView { background:#25282b; selection-background-color:#506638; }
QListWidget, QTextBrowser, QPlainTextEdit, QTableWidget { background:#202326;
 border:1px solid #353a3f; border-radius:8px; padding:8px; selection-background-color:#405432; }
QListWidget::item { padding:12px; border-bottom:1px solid #30353a; }
QListWidget::item:selected { background:#3b4b30; border-radius:6px; }
QHeaderView::section { background:#303539; padding:8px; border:0; }
QTabWidget::pane { border:0; }
QTabBar::tab { padding:12px 20px; background:#25282b; }
QTabBar::tab:selected { color:#b6d881; border-bottom:2px solid #91b45b; }
QScrollArea { border:0; background:transparent; }
QGroupBox { border:1px solid #3a4045; border-radius:8px; margin-top:15px; padding:15px; }
QGroupBox::title { subcontrol-origin:margin; left:12px; }
QMenu { background:#292d30; border:1px solid #4b5359; padding:6px; }
QMenu::item { padding:9px 22px; } QMenu::item:selected { background:#4b6235; }
QCheckBox { spacing:10px; padding:5px; }
QSplitter::handle { background:#343a3e; width:5px; }
QToolTip { background:#333a30; color:white; border:1px solid #7d9d55; padding:6px; }
"""
