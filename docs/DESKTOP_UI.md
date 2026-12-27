# Desktop Python / Qt — CheckNet (PySide6)

## Kiến trúc

Frontend trước đây là GTK 4/C. Frontend chính hiện tại tại `desktop/` (**CheckNet**) dùng PySide6 chạy
trực tiếp trên Windows, macOS và Linux, không cần WSLg để hiển thị. Server và giao thức C giữ nguyên.
Client GTK được giữ để tương thích, entry point mới là `python -m desktop.main`.

```text
Qt main thread / QStackedWidget
  ↕ QProcess signals, private JSON-lines IPC
client/bridge.c ↔ GAsyncQueue ↔ client/net_worker.c
  ↕ TCP length-prefixed JSON / UDP CHESSUDP
Server C → SQLite / engine / AI
```

Worker mạng C hiện có được dùng lại nguyên luồng TCP/UDP. Python không tạo socket
game. QProcess hoạt động bất đồng bộ, không chặn UI thread. Password qua stdin
riêng, không qua argv/config/log; token chỉ giữ trong bộ nhớ. Server vẫn xác nhận
nước đi, đồng hồ, Elo và mọi quyền thao tác.

## File mới và file sửa

- `desktop/main.py`: session, sự kiện, điều hướng, PGN/replay, ping TCP.
- `desktop/views/auth_view.py`: login/register/guest, nâng cao mặc định đóng.
- `desktop/views/lobby_view.py`: người chơi, lời mời, AI, profile, history,
  leaderboard, phòng xem UDP và giải đấu.
- `desktop/views/match_view.py`: bàn cờ lớn, đồng hồ, nước đi/chat, cụm điều khiển.
- `desktop/widgets/board_renderer.py`: interface renderer nhận chung state.
- `desktop/widgets/board_2d.py`: SVG, animation, tọa độ, highlight, check_square,
  legal targets từ C server, popup phong cấp ngay trên bàn.
- `desktop/widgets/pieces.py`: 2 bộ SVG Classic/Ivory, Neo/Arctic tự viết, không
  dùng glyph font hay asset của Chess.com. Hình dáng và màu khác nhau.
- `desktop/widgets/eval_bar.py`, `captured_pieces.py`, `settings_dialog.py`:
  ưu thế dọc, quân đã ăn SVG, cài đặt tức thì (kèm thanh trượt âm lượng BGM/SFX).
- `desktop/widgets/icons.py`, `common.py`, `elo_chart.py`:
  bộ icon vector SVG & logo quân mã CheckNet, component dùng chung Dark/Light, biểu đồ lịch sử Elo.
- `desktop/core/theme_manager.py`: mặc định Dark Mode CheckNet (hỗ trợ Dark/Light, 4 màu bàn cờ Xanh cổ điển / Gỗ tự nhiên / Ngà trầm / Đá xám), đọc/ghi config nguyên tử, xác thực giá trị.
- `desktop/core/audio_manager.py`: nhạc nền MP3 (BGM) + 5 hiệu ứng âm thanh (SFX) với 2 nút bật/tắt độc lập đồng bộ trên cả 3 màn Auth/Lobby/Match.
- `desktop/core/transport.py`: QProcess IPC có giới hạn buffer/hàng đợi.
- `client/bridge.c`, `bridge.h`: adapter GLib không phụ thuộc GTK.
- `client/net_worker.c`: conditional header và wrapper để dùng cùng worker với GTK.
- `Makefile`, `scripts/build.py`: target python-ui, khai báo POSIX localtime_r.
- `scripts/run_desktop.py`: launcher; `tests/test_desktop.py`: Qt/C end-to-end.

3D chưa triển khai: `board_3d.py` là extension point; tùy chọn 3D được vô hiệu hóa
và ghi rõ chưa tích hợp. Không có nút giả, không tải WebEngine/Three.js từ CDN.

## Chạy trên Windows hiện tại

PowerShell tại thư mục dự án:

```powershell
python -m pip install -r desktop/requirements.txt
python scripts/run_desktop.py --server
# Client thứ hai, terminal khác
python scripts/run_desktop.py
```

`--server` build core/bridge trong WSL mặc định (hoặc distro chỉ định qua `CHESS_WSL_DISTRO`), mở server nếu chưa có tiến trình,
rồi chạy Qt native. Có thể chạy từng bước:

```powershell
wsl -- make core python-ui
wsl -- ./build/chess-server 127.0.0.1 5555 chess.db server.log
# Terminal khác
python -m desktop.main
```

`CHESS_WSL_DISTRO` cho phép chỉ định distro WSL cụ thể nếu máy có nhiều distro (mặc định dùng WSL distro mặc định). Nếu có `build/chess-bridge.exe`,
Qt ưu tiên bridge native. Build native cần GLib cùng toolchain:
`python scripts/build.py python-ui`. Nếu không có GLib native thì dùng bridge WSL.
Python/PySide6 cần cài trên Windows để tránh WSLg. Đường dẫn Unicode được truyền
trực tiếp bằng QProcess, không ghép lệnh shell chứa dữ liệu người dùng.

Linux: cài `build-essential pkg-config libglib2.0-dev libsqlite3-dev libssl-dev`,
cài requirements bằng pip, chạy `make core python-ui`, mở server và
`python3 -m desktop.main`. GTK chỉ cần nếu build client GTK cũ.

## Kiểm tra các luồng

1. **Auth → Lobby:** Đăng ký rồi Đăng nhập, hoặc hai tên guest khác nhau.
   IPv4/Port nằm trong Cấu hình nâng cao, không xuất hiện ở Match.
2. **Lobby → Match:** chọn người chơi và 1 trong 6 mức thời gian (`10+0`, `20+0`, `30+0`, `3+2`, `1+0`, `untimed`)
   rồi bấm Thách đấu. Đối thủ thấy thời gian trong lời mời trước khi chấp nhận.
   Đấu AI và tạo giải có ô chọn thời gian riêng. Mặc định là 10 phút mỗi bên.
   Tìm trận theo Elo ghép hai người chọn cùng mức.
3. **Match:** click quân → đích. Server C xác nhận mới đổi bàn. Bàn tự xoay
   theo màu; Lật bàn chỉ thay góc nhìn. Chat hiển thị plain text.
4. **Settings:** đổi Dark/Light, Xanh cổ điển/Gỗ tự nhiên/Ngà trầm/Đá xám, Classic/Neo, tọa độ, âm thanh BGM/SFX & âm lượng,
   highlight, VI/EN trong trận. Socket/worker/room không bị tải lại.
5. **Vua đỏ:** đi `f2f3 e7e5 g2g4 d8h4`. Vua e1 có radial gradient đỏ,
   viền đỏ; checkmate hiện kết quả và khóa bàn. Góc nhìn Đen vẫn đúng e1.
6. **Phong cấp:** nhập FEN `7k/P7/8/8/8/8/7p/7K w - - 0 1`, đấu AI cầm
   Trắng, đi a7→a8; popup chọn Hậu/Xe/Tượng/Mã ngay trên bàn.
7. **PGN & replay:** PGN mở hộp thoại có Lưu; history nhấp đúp ván mở replay,
   slider kèm 2 nút `←`/`→` và phím mũi tên trái/phải duyệt từng thế cờ. Pause/resume/rematch/hint trong Tùy chọn; quyền do
   server kiểm tra. Rời trận đang đấu cần xác nhận đầu hàng.
8. **Live & giải:** nhấp đúp phòng để WATCH_JOIN TCP và nhận UDP_STATE.
   Spectator không gửi MOVE, thoát gửi WATCH_LEAVE. Các nút tạo/join/start/leave
   giải gửi đúng giao thức cũ, bảng vòng đấu hiển thị khi nhận TOURNAMENT_STATE.

RTT hiển thị là **TCP**, đúng PING/PONG đang có. UDP dành cho spectator; không
tạo một con số ping UDP giả khi server chưa có lệnh đo đó.

## Cài đặt và kiểm thử

`config.json` nằm trong `QStandardPaths.AppConfigLocation`. Biến `CHESS_CONFIG`
chỉ định file khác. Chỉ lưu tùy chọn, host/port; không lưu password/token.
File hỏng dùng mặc định, lỗi ghi hiển thị trong Settings. Âm thanh dùng `audio_manager.py` (nhạc nền MP3 + 5 SFX qua `QMediaPlayer`/`QSoundEffect`, có nút bật/tắt riêng trên cả 3 màn hình).

```powershell
python -m unittest discover -s tests -p test_desktop.py -v
wsl -- make all test integration stress-test gui-test
```

Test Qt chạy server cổng riêng/database tạm, không dùng chess.db chính. Bao gồm:
register/login/guest, lobby/invite, click quân thật, clock/chat, đổi theme giữ PID
worker, checkmate/check_square, spectator UDP, PGN/replay, AI và popup phong cấp Mã.
Exception trong Qt callback làm test fail.

Ảnh QA: `build/desktop-auth.png`, `desktop-lobby.png`, `desktop-checkmate.png`.
Đây là render ứng dụng thật, không phải mockup.
