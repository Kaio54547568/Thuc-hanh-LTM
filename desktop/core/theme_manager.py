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
QMainWindow, QDialog, QWidget#page { background:#14171c; color:#f2efe9; }
QWidget { color:#f2efe9; font-family:'Be Vietnam Pro','Segoe UI', sans-serif; font-size:14px; }
QFrame#card { background:#1d2128; border:1px solid #2e3440; border-radius:16px; }
QLabel#title { font-size:28px; font-weight:700; color:#f8f6f1; }
QLabel#subtitle { color:#9ca5b4; font-size:14px; }
QLabel#hero { font-size:44px; font-weight:800; color:#f8f6f1; letter-spacing:-0.5px; }
QLabel#badge { background:#232f24; color:#b8e082; border:1px solid #395035; padding:8px 14px; border-radius:10px; font-weight:600; }
QLabel#udpBadge { background:#1b2c3a; color:#7cd4fd; border:1px solid #2b4c65; padding:8px 14px; border-radius:10px; font-weight:600; }
QLabel#clockActive { background:#6c8f3d; color:#ffffff; border:1px solid #96be5f; padding:8px 14px; border-radius:10px; font-weight:700; }
QPushButton, QToolButton { background:#272c35; border:1px solid #3a414f;
 border-radius:10px; padding:10px 16px; font-weight:600; }
QPushButton:hover, QToolButton:hover { background:#323945; border-color:#87ad52; }
QPushButton:pressed { background:#1e2229; }
QPushButton:disabled { color:#6e7684; background:#1f232a; border-color:#2a2f38; }
QPushButton#primary { background:#7ba344; color:#ffffff; border:1px solid #94be59; }
QPushButton#primary:hover { background:#8bb551; }
QPushButton#danger { background:#352224; color:#ffb4ab; border:1px solid #5c3338; }
QPushButton#danger:hover { background:#472a2d; border-color:#e06c75; }
QLineEdit, QSpinBox, QComboBox { background:#16191f; border:1px solid #383f4d;
 border-radius:10px; padding:10px 12px; selection-background-color:#708f46; min-height:20px; }
QLineEdit:focus, QSpinBox:focus, QComboBox:focus { border-color:#9cc665; }
QComboBox QAbstractItemView { background:#1d2128; border:1px solid #3a414f; selection-background-color:#445a2f; }
QListWidget, QTextBrowser, QPlainTextEdit, QTableWidget { background:#171a20;
 border:1px solid #2e3440; border-radius:10px; padding:8px; selection-background-color:#3a4f2b; }
QListWidget::item { padding:11px 12px; border-bottom:1px solid #252a33; }
QListWidget::item:selected { background:#324526; border-radius:8px; color:#f8f6f1; }
QHeaderView::section { background:#252a33; padding:8px; border:0; font-weight:600; }
QTabWidget::pane { border:0; }
QTabBar::tab { padding:11px 20px; background:#1d2128; border-top-left-radius:10px; border-top-right-radius:10px; margin-right:4px; }
QTabBar::tab:selected { background:#262d26; color:#bfe68a; border-bottom:2px solid #8eb855; font-weight:700; }
QScrollArea { border:0; background:transparent; }
QGroupBox { border:1px solid #303744; border-radius:12px; margin-top:15px; padding:15px; font-weight:600; }
QGroupBox::title { subcontrol-origin:margin; left:12px; padding:0 6px; color:#c8d0dc; }
QMenu { background:#21262e; border:1px solid #3d4656; border-radius:10px; padding:6px; }
QMenu::item { padding:9px 22px; border-radius:6px; } QMenu::item:selected { background:#445c2f; }
QCheckBox { spacing:10px; padding:5px; }
QSplitter::handle { background:#282e38; width:5px; }
QToolTip { background:#262c24; color:#f8f6f1; border:1px solid #85ab53; padding:6px 10px; border-radius:6px; }
"""
