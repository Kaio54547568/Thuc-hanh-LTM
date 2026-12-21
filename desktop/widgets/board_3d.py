"""Future local 3D renderer extension point. No external WebEngine/network assets."""
from .board_renderer import BoardRenderer


class Board3D(BoardRenderer):
    available = False
    reason = "3D renderer is not installed. Use the SVG renderer."
