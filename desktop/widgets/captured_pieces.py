"""Compact SVG material strip, sharing the board's selected piece set."""
from PySide6.QtGui import QPainter
from PySide6.QtCore import QRectF
from PySide6.QtWidgets import QWidget
from .pieces import piece_renderer


class CapturedPieces(QWidget):
    def __init__(self, settings):
        super().__init__()
        self.pieces = []
        self.settings = settings
        self.setFixedHeight(26)
        settings.changed.connect(self.update)

    def paintEvent(self, _):
        p = QPainter(self)
        p.setRenderHints(QPainter.Antialiasing | QPainter.SmoothPixmapTransform)
        for i, piece in enumerate(self.pieces):
            piece_renderer(piece, self.settings.data["pieces"]).render(p, QRectF(i * 17, 0, 26, 26))
