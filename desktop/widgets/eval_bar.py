import math
from PySide6.QtGui import QPainter, QColor, QFont
from PySide6.QtCore import Qt
from PySide6.QtWidgets import QWidget


class EvalBar(QWidget):
    def __init__(self):
        super().__init__()
        self.cp = 0
        self.flipped = False
        self.setFixedWidth(30)

    def paintEvent(self, _):
        p = QPainter(self)
        p.fillRect(self.rect(), QColor("#333638"))
        fraction = 1 / (1 + math.exp(-max(-3000, min(3000, self.cp)) / 350))
        h = int(self.height() * fraction)
        p.fillRect(0, 0 if self.flipped else self.height() - h, self.width(), h, QColor("#f1f0e5"))
        p.setPen(QColor("#111") if (fraction > .5) else QColor("#fff"))
        p.setFont(QFont("Segoe UI", 8, QFont.Bold))
        text = ("+M" if self.cp > 0 else "−M") if abs(self.cp) >= 29000 else f"{max(-99, min(99, self.cp / 100)):+.1f}"
        p.drawText(self.rect(), Qt.AlignCenter, text)
