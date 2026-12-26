# Chess Network Lab — v1.0 · C server & Python desktop

## Giao diện Python mới (PySide6)

Ba màn hình riêng: **Đăng nhập → Sảnh → Trận đấu**, bàn cờ SVG responsive,
theme Green/Wood/Slate, hai bộ quân, popup phong cấp và hiệu ứng Vua bị chiếu.
Qt chạy native trên Windows; TCP/UDP vẫn dùng worker C hiện có qua bridge.

```powershell
python -m pip install -r desktop/requirements.txt
python scripts/run_desktop.py --server
# Client thứ hai
python scripts/run_desktop.py
```

Xem [kiến trúc, file và cách kiểm tra UI mới](docs/DESKTOP_UI.md).
3D có interface renderer riêng nhưng chưa tích hợp; tùy chọn được ghi rõ và tắt.
Phần hướng dẫn GTK bên dưới tiếp tục áp dụng cho client C cũ.

Ứng dụng cờ vua trực tuyến cho bài tập lớn Lập trình mạng, nhóm **Khánh – Việt – Lộc**.
Mã ứng dụng viết bằng **C11**; client **GTK 4**, server **TCP/UDP POSIX Socket**, xác thực **OpenSSL (`-lcrypto`)**, dữ liệu **SQLite**.

## Chạy trên Ubuntu (môi trường đích)

```bash
sudo apt update
sudo apt install build-essential pkg-config libgtk-4-dev libsqlite3-dev libssl-dev python3 fonts-dejavu-core
make all
make test
make integration
make stress-test
```

Mở ba terminal trong thư mục dự án:

```bash
# Terminal 1: mặc định chỉ lắng nghe máy hiện tại
./build/chess-server 127.0.0.1 5555 chess.db
```

```bash
# Terminal 2: tên Loc, bấm Connect as guest
./build/chess-client
```

```bash
# Terminal 3: đổi tên thành Viet hoặc Khanh, rồi Connect as guest
./build/chess-client
```

Chọn một người **Ready** trong danh sách bên phải (hoặc nhập đúng tên) → **Challenge** → phía kia **Accept**.
Người gửi lời mời cầm trắng. Bấm quân rồi bấm ô đích; server xác nhận mới cập nhật bàn.
Chọn quân phong cấp ở danh sách **Promote to** trước khi đi tốt tới hàng cuối.
Người cầm đen nhìn bàn xoay 180°. Rê chuột lên ô để xem tọa độ.

Chơi trong LAN: chạy server với `0.0.0.0`, nhập **IPv4 LAN thật của máy server** trên hai client.
`0.0.0.0` là địa chỉ bind, không dùng làm địa chỉ kết nối client.
Mở cổng TCP đã chọn trong tường lửa nếu cần. Bản này dành cho thử nghiệm trong lớp/LAN,
chưa có TLS hay xác thực tài khoản để triển khai công khai.

## Máy Windows hiện tại

Trong lúc phát triển đã phát hiện GNU Make tại máy này lỗi với đường dẫn có dấu.
Đã cung cấp script build thay thế, không cần đổi tên thư mục:

```powershell
python scripts/build.py test
python scripts/build.py integration
```

GCC, `pkg-config`, SQLite của MSYS2 UCRT64 phải có trong PATH. Bản server/test có lớp tương thích
Winsock để kiểm thử trên Windows; mã Linux vẫn sử dụng socket và `poll()` của POSIX.
Nếu đã có thư viện phát triển GTK 4 cùng toolchain:

```powershell
python scripts/build.py gui
./build/chess-server.exe 127.0.0.1 5555 chess.db
./build/chess-client.exe
```

**Đã cài dependency và xác minh thêm trong Ubuntu/WSL của máy này:** build được server/client GTK,
135 kiểm tra C, kiểm thử TCP và hai cửa sổ GTK chơi một ván tới chiếu hết đều chạy đạt.
Đã kiểm tra ảnh render tại `build/gui-Loc.png`, `build/gui-Viet.png`.
GTK chưa được cài cho toolchain Windows bản địa; hãy chạy GUI qua Ubuntu/WSL hoặc máy Ubuntu.
Workflow GitHub Actions đã được chuẩn bị; chưa chạy trên GitHub vì chưa có remote.

Từ PowerShell trong thư mục này, có thể build qua Ubuntu đã được chuẩn bị:

```powershell
wsl -d Ubuntu -- make all
wsl -d Ubuntu -- ./build/chess-server 127.0.0.1 5555 chess.db
# Terminal khác, cần WSLg/X server để hiện cửa sổ
wsl -d Ubuntu -- ./build/chess-client
```

Kiểm thử GTK không cần màn hình thật:

```bash
sudo apt install xvfb xauth
make gui-test
```

## Phạm vi đã triển khai (v1.0)

| Nhóm chức năng | Hiện có |
|---|---|
| TCP & Session | Nonblocking I/O (`poll`), framing 4-byte, idempotency, grace period `15s` + `RESUME`, đo RTT (`PING`/`PONG`), `SERVER_STATS` |
| Tài khoản | `REGISTER` / `LOGIN` / `RESUME` dùng OpenSSL `PKCS5_PBKDF2_HMAC` + `RAND_bytes`, hỗ trợ chơi chung Guest (`HELLO`) |
| Lobby & Thách đấu | Hiển thị Elo/W-L-D/RTT, hàng đợi nhiều lời mời (`invite_id`, `queue_pos`), chọn `time_control` & Custom FEN, Matchmaking theo Elo |
| Luật & Đồng hồ | Đầy đủ luật FIDE (bao gồm lặp 3 lần, 50 nước, thiếu lực lượng), SAN/PGN, Chess Clock đếm ngược + increment + tự xử thua `timeout` |
| Điều khiển & AI | Hòa (`DRAW_*`), Tạm dừng/Tiếp tục (`PAUSE_*`/`RESUME_GAME`), Đấu lại (`REMATCH_*`), Chat kênh trận/khán giả, AI Alpha-Beta (PST + MVV-LVA + Quiescence), `HINT` & `eval_cp` |
| UDP Spectator & Giải đấu | `LIST_ROOMS`, `WATCH_JOIN`/`LEAVE`, luồng `UDP_STATE` (`<= 1400B`), giải đấu Knockout 4/8 người (`fill_ai`) |
| Lưu trữ & Replay | SQLite 6 bảng, Elo tự động, `PROFILE`, `LEADERBOARD`, `HISTORY` phân trang, `REPLAY` & `EXPORT_PGN` |
| GTK 4 Client | Tab **Play Arena** (Auth, bàn cờ, đồng hồ, eval bar, moves, chat, AI, matchmaking), **Profile & Replay** (biểu đồ Elo Cairo, BXH, phát lại từng nước), **Watch & Tourney** (xem UDP & sơ đồ nhánh giải đấu) |

## Bàn giao cân bằng

Mỗi người có **4 gói công việc nền tảng**. Đây là phân chia trách nhiệm và khối lượng tương đối,
không phải xác nhận đã hoàn thành toàn bộ các mã trong bảng kế hoạch gốc.

| Khánh — mạng và lobby | Việt — luật và dữ liệu | Lộc — GUI và đồng bộ |
|---|---|---|
| TCP listener + event loop | Mô hình bàn + lượt | Khung client GTK + luồng mạng |
| Framing JSON + partial send/recv | Nước đi hợp lệ + an toàn vua | Bàn 8×8 + thao tác + phong cấp |
| Guest/lobby + thách đấu | Luật đặc biệt + mate/stalemate | Lời mời + phản hồi + chịu thua |
| Dọn kết nối/phòng + log | SQLite + giao dịch lưu nước | Phát STATE/kết quả + đồng bộ GUI |

Đọc [phân công và việc tiếp theo](docs/PHAN_CONG.md), [giao thức](docs/GIAO_THUC.md),
[kiến trúc](docs/KIEN_TRUC.md), [kịch bản nghiệm thu](docs/KIEM_THU.md).

## Cấu trúc

```text
common/       Socket và framing dùng chung
server/       Server, điều phối trận, luật cờ, SQLite
client/       GUI GTK 4
vendor/       cJSON 1.7.18 và giấy phép MIT gốc
tests/        Kiểm thử C và kiểm thử TCP hai client bằng Python
scripts/      Build bằng Python khi Make không dùng được
docs/         Phân công, giao thức, kiến trúc, nghiệm thu
.github/      Workflow build/test trên Ubuntu
```

Python chỉ là công cụ build/kiểm thử; không thay thế phần ứng dụng C.
cJSON được lấy từ kho chính thức `DaveGamble/cJSON`, tag `v1.7.18`;
giữ nguyên giấy phép tại `vendor/cJSON.LICENSE`. Quân cờ hiện dùng ký tự Unicode từ font hệ thống.
