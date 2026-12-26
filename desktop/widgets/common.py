"""Shared Kaio M3 widgets: ambient backdrop, tonal/floating cards, pills, and avatars."""
from PySide6.QtCore import Qt, QPointF
from PySide6.QtGui import QPainter, QColor, QRadialGradient
from PySide6.QtWidgets import (
    QWidget, QLabel, QPushButton, QFrame, QVBoxLayout, QComboBox,
    QGraphicsDropShadowEffect,
)
from desktop.core.theme_manager import KAIO_PALETTES


class AmbientBackdrop(QWidget):
    """Subtle warm radial wash behind Kaio frosted-glass chrome (zero blur filters)."""
    def __init__(self, settings):
        super().__init__()
        self._settings = settings
        self.setObjectName("page")
        self.setAttribute(Qt.WA_StyledBackground, True)
        settings.changed.connect(self.update)

    def paintEvent(self, _):
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)
        pal = KAIO_PALETTES.get(self._settings.data.get("appearance", "light"), KAIO_PALETTES["light"])
        p.fillRect(self.rect(), QColor(pal["bg"]))

        w, h = float(self.width()), float(self.height())
        r1 = max(w, h) * 0.58
        g1 = QRadialGradient(QPointF(w * 0.12, h * 0.14), r1)
        g1.setColorAt(0.0, QColor(*pal["ambient_a"]))
        g1.setColorAt(1.0, QColor(0, 0, 0, 0))
        p.fillRect(self.rect(), g1)

        r2 = max(w, h) * 0.52
        g2 = QRadialGradient(QPointF(w * 0.88, h * 0.82), r2)
        g2.setColorAt(0.0, QColor(*pal["ambient_b"]))
        g2.setColorAt(1.0, QColor(0, 0, 0, 0))
        p.fillRect(self.rect(), g2)


def apply_float_shadow(widget, blur=30, offset_y=10, alpha=26):
    shadow = QGraphicsDropShadowEffect(widget)
    shadow.setBlurRadius(blur)
    shadow.setOffset(0, offset_y)
    shadow.setColor(QColor(15, 23, 42, alpha))
    widget.setGraphicsEffect(shadow)


def label(text, role=None):
    w = QLabel(text)
    w.setWordWrap(True)
    if role:
        w.setObjectName(role)
    w.setTextFormat(Qt.PlainText)
    return w


def button(text, callback=None, primary=False, role=None):
    w = QPushButton(text)
    w.setCursor(Qt.PointingHandCursor)
    if role:
        w.setObjectName(role)
    elif primary:
        w.setObjectName("primary")
    if callback:
        w.clicked.connect(callback)
    return w


def card(floating=False, role=None, padding=24, spacing=14):
    w = QFrame()
    w.setObjectName(role or ("floatCard" if floating else "card"))
    if floating:
        apply_float_shadow(w)
    layout = QVBoxLayout(w)
    layout.setContentsMargins(padding, padding, padding, padding)
    layout.setSpacing(spacing)
    return w, layout


def avatar_circle(text="?", size=38):
    w = QLabel(text[:1].upper() if text else "?")
    w.setObjectName("avatar")
    w.setFixedSize(size, size)
    w.setAlignment(Qt.AlignCenter)
    return w


def chip(text, role="chipSecondary"):
    w = QLabel(text)
    w.setObjectName(role)
    w.setTextFormat(Qt.PlainText)
    return w


def combo(items):
    w = QComboBox()
    for text, value in items:
        w.addItem(text, value)
    return w
