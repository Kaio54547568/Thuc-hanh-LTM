import math
from PySide6.QtGui import QPainter, QColor, QFont, QPainterPath
from PySide6.QtCore import Qt, QRectF
from PySide6.QtWidgets import QWidget


class EvalBar(QWidget):
    def __init__(self):
        super().__init__()
        self.cp = 0
        self.flipped = False
        self.setFixedWidth(30)

    def paintEvent(self, _):
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)
        clip = QPainterPath()
        clip.addRoundedRect(QRectF(self.rect()).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10)
        p.setClipPath(clip)
        p.fillRect(self.rect(), QColor("#2e2a21"))
        fraction = 1 / (1 + math.exp(-max(-3000, min(3000, self.cp)) / 350))
        h = int(self.height() * fraction)
        p.fillRect(0, 0 if self.flipped else self.height() - h, self.width(), h, QColor("#fff8f1"))
        p.setPen(QColor("#1f1b13") if (fraction > 0.5) else QColor("#fff8f1"))
        p.setFont(QFont("Be Vietnam Pro", 8, QFont.Bold))
        text = ("+M" if self.cp > 0 else "−M") if abs(self.cp) >= 29000 else f"{max(-99, min(99, self.cp / 100)):+.1f}"
        p.drawText(self.rect(), Qt.AlignCenter, text)
        p.setClipping(False)
        p.setPen(QColor(129, 118, 99, 120))
        p.drawPath(clip)
