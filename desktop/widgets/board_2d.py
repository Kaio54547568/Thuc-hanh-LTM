"""Responsive, vector board. Hints are supplied exclusively by the C server."""
from PySide6.QtCore import Qt, QRectF, QSize, QVariantAnimation, QEasingCurve
from PySide6.QtGui import QPainter, QColor, QPen, QRadialGradient, QFont
from PySide6.QtWidgets import QSizePolicy, QMenu
from .board_renderer import BoardRenderer
from .pieces import piece_renderer
from desktop.core.theme_manager import THEMES

INITIAL = "rnbqkbnrpppppppp" + "." * 32 + "PPPPPPPPRNBQKBNR"


def square(text):
    return (8 - int(text[1])) * 8 + ord(text[0]) - 97


def coord(index):
    return chr(97 + index % 8) + str(8 - index // 8)


class Board2D(BoardRenderer):
    def __init__(self, settings, parent=None):
        super().__init__(parent)
        self.settings = settings
        self.state = {"board": INITIAL, "turn": "white"}
        self.flipped = False
        self.interactive = False
        self.selected = -1
        self.legal = []
        self.check_square = -1
        self.hint = ""
        self.animation = QVariantAnimation(self)
        self.animation.setDuration(160)
        self.animation.setStartValue(0.0)
        self.animation.setEndValue(1.0)
        self.animation.setEasingCurve(QEasingCurve.OutCubic)
        self.animation.valueChanged.connect(lambda _: self.update())
        self.animation.finished.connect(self.update)
        self.animated_move = ""
        self.setMinimumSize(280, 280)
        self.setSizePolicy(QSizePolicy.Expanding, QSizePolicy.Expanding)
        settings.changed.connect(self.update)
        self.setMouseTracking(True)
        self.setAccessibleName("Chess board")

    def board_rect(self):
        side = min(self.width(), self.height())
        return QRectF((self.width() - side) / 2, (self.height() - side) / 2, side, side)

    def set_orientation(self, flipped):
        self.flipped = bool(flipped)
        self.update()

    def sizeHint(self):
        return QSize(600, 600)

    def set_state(self, state, interactive=False):
        if len(state.get("board", "")) != 64:
            return
        self.animation.stop()
        self.animated_move = ""
        last = state.get("last_move", "")
        if (len(last) >= 4 and state.get("room_id") == self.state.get("room_id")
                and state.get("ply", 0) > self.state.get("ply", 0)):
            self.animated_move = last
        self.state = dict(state)
        self.interactive = interactive
        self.selected = -1
        self.legal = []
        king = "K" if state.get("turn") == "white" else "k"
        self.check_square = state["board"].find(king) if state.get("check") else -1
        if self.animated_move:
            self.animation.start()
        self.update()

    def paintEvent(self, _):
        p = QPainter(self)
        p.setRenderHints(QPainter.Antialiasing | QPainter.SmoothPixmapTransform)
        box = self.board_rect()
        unit = box.width() / 8
        light, dark = THEMES[self.settings.data["theme"]]
        board = self.state["board"]
        last = self.state.get("last_move", "")
        recent = [square(last[:2]), square(last[2:4])] if len(last) >= 4 else []
        targets = {square(m[2:4]) for m in self.legal if len(m) >= 4 and square(m[:2]) == self.selected}
        for view in range(64):
            sq = 63 - view if self.flipped else view
            row, col = divmod(view, 8)
            r = QRectF(box.x() + col * unit, box.y() + row * unit, unit, unit)
            p.fillRect(r, QColor(light if (row + col) % 2 == 0 else dark))
            if self.settings.data["highlights"] and sq in recent:
                p.fillRect(r, QColor(246, 224, 78, 125))
            if sq == self.selected:
                p.fillRect(r, QColor(245, 211, 68, 165))
                p.setPen(QPen(QColor("#f9df7a"), 3))
                p.drawRect(r.adjusted(2, 2, -2, -2))
            if sq == self.check_square:
                gradient = QRadialGradient(r.center(), unit * .70)
                gradient.setColorAt(0, QColor("#ff3b30"))
                gradient.setColorAt(.5, QColor(255, 59, 48, 180))
                gradient.setColorAt(1, QColor(255, 59, 48, 0))
                p.fillRect(r, gradient)
                p.setPen(QPen(QColor("#ff3b30"), 3))
                p.drawRect(r.adjusted(2, 2, -2, -2))
            piece = board[sq]
            animating = self.animation.state() == QVariantAnimation.Running
            destination = square(self.animated_move[2:4]) if self.animated_move else -1
            if piece in "PNBRQKpnbrqk" and not (animating and sq == destination):
                piece_renderer(piece, self.settings.data["pieces"]).render(p, r.adjusted(unit * .025, unit * .025, -unit * .025, -unit * .025))
            if self.settings.data["highlights"] and sq in targets:
                p.setPen(QPen(QColor(28, 38, 24, 125), unit * .07))
                p.setBrush(QColor(28, 38, 24, 95) if piece == "." else Qt.NoBrush)
                radius = unit * (.12 if piece == "." else .43)
                p.drawEllipse(r.center(), radius, radius)
            if len(self.hint) >= 4 and coord(sq) in (self.hint[:2], self.hint[2:4]):
                p.setPen(QPen(QColor("#36cbb3"), 3))
                p.setBrush(Qt.NoBrush)
                p.drawRect(r.adjusted(4, 4, -4, -4))
            if self.settings.data["coordinates"]:
                p.setFont(QFont("Segoe UI", max(8, int(unit * .13)), QFont.Bold))
                p.setPen(QColor(dark if (row + col) % 2 == 0 else light))
                if col == 0:
                    p.drawText(r.adjusted(4, 2, -2, -2), Qt.AlignLeft | Qt.AlignTop, coord(sq)[1])
                if row == 7:
                    p.drawText(r.adjusted(2, 2, -4, -2), Qt.AlignRight | Qt.AlignBottom, coord(sq)[0])
        if self.animation.state() == QVariantAnimation.Running and self.animated_move:
            source, destination = square(self.animated_move[:2]), square(self.animated_move[2:4])
            a, b = (63 - source, 63 - destination) if self.flipped else (source, destination)
            t = float(self.animation.currentValue())
            x = (a % 8) * (1 - t) + (b % 8) * t
            y = (a // 8) * (1 - t) + (b // 8) * t
            r = QRectF(box.x() + x * unit, box.y() + y * unit, unit, unit)
            piece = board[destination]
            if piece in "PNBRQKpnbrqk":
                piece_renderer(piece, self.settings.data["pieces"]).render(p, r)

    def mousePressEvent(self, event):
        r = self.board_rect()
        if not self.interactive or not r.contains(event.position()):
            return
        cell = r.width() / 8
        view = int((event.position().y() - r.y()) / cell) * 8 + int((event.position().x() - r.x()) / cell)
        sq = 63 - view if self.flipped else view
        if self.selected >= 0:
            prefix = coord(self.selected) + coord(sq)
            options = [m for m in self.legal if m.startswith(prefix)]
            if options:
                if any(len(m) == 5 for m in options):
                    menu = QMenu(self)
                    for code, vi, en in [("q", "Hậu", "Queen"), ("r", "Xe", "Rook"), ("b", "Tượng", "Bishop"), ("n", "Mã", "Knight")]:
                        action = menu.addAction(self.settings.tr(vi, en))
                        action.setData(prefix + code)
                    chosen = menu.exec(self.mapToGlobal(event.position().toPoint()))
                    if chosen:
                        self.move_requested.emit(chosen.data())
                else:
                    self.move_requested.emit(options[0])
                self.selected = -1
                self.update()
                return
        piece = self.state["board"][sq]
        own = piece != "." and piece.isupper() == (self.state.get("turn") == "white")
        self.selected = sq if own else -1
        if own:
            self.selection_requested.emit(sq)
        self.update()
