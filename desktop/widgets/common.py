from PySide6.QtCore import Qt
from PySide6.QtWidgets import QLabel, QPushButton, QFrame, QVBoxLayout, QComboBox


def label(text, role=None):
    w = QLabel(text)
    w.setWordWrap(True)
    if role:
        w.setObjectName(role)
    w.setTextFormat(Qt.PlainText)
    return w


def button(text, callback=None, primary=False):
    w = QPushButton(text)
    w.setCursor(Qt.PointingHandCursor)
    if primary:
        w.setObjectName("primary")
    if callback:
        w.clicked.connect(callback)
    return w


def card():
    w = QFrame()
    w.setObjectName("card")
    layout = QVBoxLayout(w)
    layout.setContentsMargins(24, 24, 24, 24)
    layout.setSpacing(14)
    return w, layout


def combo(items):
    w = QComboBox()
    for text, value in items:
        w.addItem(text, value)
    return w
