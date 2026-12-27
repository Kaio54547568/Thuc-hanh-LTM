"""
pieces.py - Bộ định nghĩa hình dáng vector SVG gốc và bộ nhớ đệm `QSvgRenderer` cho quân cờ.

Mục đích: tự dựng đường nét SVG tối giản cho hai bộ quân (`classic` và `neo`) ngay trong mã nguồn
(không phụ thuộc font ký tự Unicode hay ảnh ngoài), đồng thời cache đối tượng `QSvgRenderer`
theo cặp `(mã_quân, phong_cách)` để việc vẽ lại 64 ô mỗi khung hình animation đạt tốc độ cao.

Luồng xử lý chính:
  1. Tra cứu khóa `(piece, style)` trong `CACHE`.
  2. Nếu chưa tồn tại, chọn màu nền/viền theo phe Trắng/Đen và bộ đường nét `PATHS`/`NEO_PATHS`.
  3. Ghép bóng đổ dưới chân đế và phần đế quân thành tài liệu SVG hoàn chỉnh rồi biên dịch vào cache.

Người phụ trách: Nguyễn Sĩ Lộc (STT 18 Widgets GUI PySide6).
"""
from PySide6.QtCore import QByteArray
from PySide6.QtSvg import QSvgRenderer

# Đường nét SVG bộ quân Classic (mềm mại, cổ điển); `{edge}` sẽ được thay bằng màu viền theo phe.
PATHS = {
    "P": '<circle cx="50" cy="27" r="12"/><path d="M40 40 Q32 46 41 53 L37 68 H63 L59 53 Q68 46 60 40 Z"/>',
    "R": '<path d="M25 19 H37 V31 H45 V19 H55 V31 H63 V19 H75 V40 L65 48 V68 H35 V48 L25 40 Z"/><path d="M35 45 H65 M35 57 H65" fill="none"/>',
    "N": '<path d="M30 68 L37 50 L27 52 L22 42 L37 29 L43 14 L54 26 Q78 30 74 68 Z"/><path d="M43 32 L54 39 L40 51 M45 18 L45 29" fill="none"/><circle cx="44" cy="36" r="2.7" fill="{edge}" stroke="none"/>',
    "B": '<path d="M50 14 Q28 31 34 44 Q38 51 45 51 L36 68 H64 L55 51 Q71 47 66 33 Q63 25 50 14 Z"/><path d="M54 25 L43 42 M39 56 H61" fill="none"/><circle cx="50" cy="13" r="4"/>',
    "Q": '<path d="M28 35 L38 66 H62 L72 35 L59 49 L50 27 L41 49 Z"/><circle cx="26" cy="30" r="5"/><circle cx="50" cy="22" r="5"/><circle cx="74" cy="30" r="5"/><path d="M36 59 H64" fill="none"/>',
    "K": '<path d="M45 15 H55 V23 H63 V31 H55 V39 H45 V31 H37 V23 H45 Z"/><path d="M50 42 Q28 27 28 47 Q29 58 38 66 H62 Q71 58 72 47 Q72 27 50 42 Z"/><path d="M50 42 V60 M35 59 H65" fill="none"/>',
}
# Bộ nhớ đệm dùng chung: ánh xạ (ký tự quân, tên bộ quân) -> đối tượng QSvgRenderer đã phân tích.
CACHE = {}
# Đường nét SVG bộ quân Neo (góc cạnh, hiện đại) dùng tông màu xanh băng/xám đá.
NEO_PATHS = {
    "P": '<circle cx="50" cy="26" r="13"/><path d="M40 42 H60 L56 51 L64 68 H36 L44 51 Z"/>',
    "R": '<path d="M24 20 H37 V30 H45 V20 H55 V30 H63 V20 H76 V42 H65 L61 68 H39 L35 42 H24 Z"/><path d="M35 42 H65 M39 57 H61" fill="none"/>',
    "N": '<path d="M32 68 L45 47 L27 50 L22 40 L42 25 L48 13 L58 24 L70 32 L75 68 Z"/><path d="M44 31 L56 40 L44 47" fill="none"/><circle cx="45" cy="35" r="3" fill="{edge}"/>',
    "B": '<path d="M50 12 L70 36 L58 50 L65 68 H35 L42 50 L30 36 Z"/><path d="M58 25 L44 42 M39 59 H61" fill="none"/>',
    "Q": '<path d="M25 27 L39 45 L50 20 L61 45 L75 27 L64 68 H36 Z"/><path d="M35 56 H65" fill="none"/><circle cx="25" cy="24" r="4"/><circle cx="50" cy="17" r="4"/><circle cx="75" cy="24" r="4"/>',
    "K": '<path d="M45 12 H55 V23 H65 V32 H55 V40 L70 46 L62 68 H38 L30 46 L45 40 V32 H35 V23 H45 Z"/><path d="M37 57 H63 M50 42 V57" fill="none"/>',
}


def piece_renderer(piece, style):
    """Lấy (hoặc khởi tạo rồi lưu cache) bộ dựng SVG `QSvgRenderer` cho một quân cờ.

    Args:
        piece: Ký tự quân cờ chuẩn FEN (`PNBRQK` cho Trắng, `pnbrqk` cho Đen).
        style: Tên bộ quân (`"classic"` hoặc `"neo"`).

    Returns:
        Đối tượng `QSvgRenderer` sẵn sàng gọi `.render(painter, rect)`.
    """
    key = (piece, style)
    if key not in CACHE:
        # Bước 1: Xác định phe từ chữ hoa/thường để chọn cặp màu tô và màu viền.
        white = piece.isupper()
        fill = ("#fff6df" if white else "#303940") if style == "classic" else ("#e3f2ff" if white else "#234153")
        edge = "#3a332c" if white else "#a8b4b9"
        # Bước 2: Thay thế placeholder `{edge}` (chấm mắt quân Mã) và ghép khung SVG kèm bóng đế.
        drawing = (NEO_PATHS if style == "neo" else PATHS)[piece.upper()].replace("{edge}", edge)
        svg = f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 100">
        <ellipse cx="50" cy="84" rx="31" ry="5" fill="#000" opacity=".20"/>
        <g fill="{fill}" stroke="{edge}" stroke-width="2.5" stroke-linejoin="round" stroke-linecap="round">
        {drawing}<path d="M33 68 H67 L72 77 H28 Z"/><path d="M27 78 H73 V84 H27 Z"/>
        </g></svg>'''
        # Bước 3: Biên dịch SVG một lần duy nhất rồi lưu vào CACHE cho các lần vẽ sau.
        CACHE[key] = QSvgRenderer(QByteArray(svg.encode()))
    return CACHE[key]
