"""Renderer contract shared by 2D and future 3D backends."""
from PySide6.QtCore import Signal
from PySide6.QtWidgets import QWidget


class BoardRenderer(QWidget):
    move_requested = Signal(str)
    selection_requested = Signal(int)

    def set_state(self, state, interactive=False):
        raise NotImplementedError

    def set_orientation(self, flipped):
        raise NotImplementedError
