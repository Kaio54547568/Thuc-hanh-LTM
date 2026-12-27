# CheckNet — Chess Network Lab (v1.0)

Ứng dụng chơi cờ vua trực tuyến dạng theo lượt cho bài tập lớn học phần **Thực hành Lập trình mạng (IT4062)** — **Đề tài 4**, **Nhóm 1**:

- **Đinh Ngọc Khánh** (`20235752`)
- **Tạ Hoàng Việt** (`20235872`)
- **Nguyễn Sĩ Lộc** (`20235766`)

## Kiến trúc tổng quan

- **Server lõi (`server/`, `common/`):** Viết bằng **C11** trên chuẩn **POSIX Socket / Winsock**, dùng event loop `poll()` đơn luồng non-blocking (tối đa `128` slot TCP và `64` phòng đấu), đóng khung JSON tiền tố độ dài 4 byte big-endian (`htonl`/`ntohl`), kênh **UDP Spectator** (`<= 1400B`, có số thứ tự `seq`), tác vụ AI Alpha-Beta tách ra luồng `pthread` độc lập, xác thực mật khẩu **OpenSSL PBKDF2-HMAC-SHA256** (`100.000` vòng + salt ngẫu nhiên 16 byte) và cơ sở dữ liệu **SQLite 6 bảng**.
- **Giao diện chính — CheckNet Desktop (`desktop/`):** Viết bằng **PySide6**, bàn cờ SVG, Light/Dark theme, song ngữ VI/EN, hoạt ảnh di chuyển quân, nhạc nền và 5 hiệu ứng âm thanh. Giao diện **không mở socket bằng Python** mà giao tiếp bất đồng bộ qua `QProcess` (JSON-lines) với tiến trình cầu nối C `build/chess-bridge` (`client/bridge.c` + `client/net_worker.c`).
- **Client GTK 4 (`client/`):** Giao diện thuần C dùng GTK 4 được giữ song song để tương thích và kiểm thử headless.
- **Web Gateway (`web_gateway/`, tùy chọn):** Adapter `aiohttp` chuyển tiếp WebSocket ↔ TCP/UDP thô của `chess-server` để chơi/xem qua trình duyệt.

---

## Tính năng chính (v1.0)

| Nhóm chức năng | Chi tiết đã triển khai |
|---|---|
| **TCP, Framing & Session** | `poll()` non-blocking (`128` client), phân giải DNS `getaddrinfo`, tương thích Winsock; framing 4 byte big-endian (`FRAME_MAX = 65536B`, buffer `256 KB`), xử lý tách/gộp khung và gửi/nhận từng phần; giữ chỗ khôi phục ván `15s` (`RESUME`), heartbeat `PING_PROBE`, đo RTT (`PING`/`PONG`), `SERVER_STATS`, log TCP 2 chiều (`RECV`/`SEND` kèm số byte, ẩn mật khẩu/token) |
| **Tài khoản & Sảnh chờ** | `REGISTER` / `LOGIN` / `RESUME` (PBKDF2-HMAC-SHA256 + token 64-hex) và chế độ khách (`HELLO`); sảnh `LOBBY` hiển thị Elo/trạng thái/RTT; hàng đợi tối đa `8` lời mời (`invite_id`, `queue_pos`, hết hạn `30s`); ghép trận tự động theo Elo (`MATCHMAKE_JOIN`, biên độ mở rộng `100` → `400`) |
| **Luật cờ & Đồng hồ** | Đầy đủ luật FIDE (nhập thành, bắt tốt qua đường, phong cấp, `LEGAL_MOVES`, chiếu hết, hòa pat, lặp lại 3 lần, 50 nước, thiếu quân); 6 mức đồng hồ (`1+0`, `3+2`, `10+0`, `20+0`, `30+0`, `untimed`) và định dạng kiểm thử `sec:<giây>`, tự xử thua khi hết giờ hoặc mất kết nối |
| **Đồng bộ & Điều khiển ván** | `MOVE`/`STATE` chống xử lý lặp qua `last_game_req_id`, `GAME_OVER`, xuất chuẩn `EXPORT_PGN`; xin thua (`RESIGN`), hòa (`DRAW_OFFER`/`DRAW_ACCEPT`/`DRAW_DECLINE`), tạm dừng/tiếp tục (`PAUSE_REQ`/`PAUSE_RES`/`RESUME_GAME`), đấu lại (`REMATCH_REQ`/`REMATCH_RES`), chat 2 kênh (trận đấu & khán giả) |
| **AI & Thế cờ tùy chỉnh** | AI Negamax Alpha-Beta (độ sâu `1/2/3`, MVV-LVA, Quiescence Search, PST + vật chất qua `ai_eval()`) chạy nền trên `pthread` + `mutex` không gây race condition; gợi ý nước đi (`HINT`), thanh đánh giá `EvalBar`, tự thiết lập thế cờ Custom FEN (`chess_from_fen()`, kiểm tra đủ 6 trường) |
| **Lưu trữ, Elo & Replay** | SQLite 6 bảng (`users`, `games`, `moves`, `elo_history`, `tournaments`, `tournament_matches`), transaction Copy-then-Commit; Elo K động (`32/24/16`), 5 bậc Rank (`bronze`–`master`), `PROFILE`, `LEADERBOARD`, `HISTORY` phân trang, `REPLAY` (thanh trượt + phím/nút `←`/`→`) và biểu đồ Elo |
| **UDP Spectator & Giải đấu** | `LIST_ROOMS`, `WATCH_JOIN`/`WATCH_LEAVE`, phát luồng `UDP_STATE` (`<= 1400B`, số thứ tự `seq`); giải đấu Knockout (`TOURNAMENT_LIST_DATA`, ghép cặp tự động); Lua dissector `scripts/chess_dissector.lua` phân tích `CHESS-TCP` & `CHESS-UDP` trên Wireshark |
| **Giao diện & Triển khai Web** | CheckNet Desktop (PySide6, SVG, VI/EN, Light/Dark, BGM + 5 SFX), client GTK 4 thuần C, Web Gateway `aiohttp` + script demo công khai qua Cloudflare (`scripts/start_public_demo.ps1`) |

---

## Yêu cầu hệ thống & Cài đặt

### 1. Ubuntu / Debian / WSL2

Cài đặt trình biên dịch và các thư viện C cần thiết:

```bash
sudo apt update
sudo apt install -y build-essential pkg-config libsqlite3-dev libssl-dev libglib2.0-dev libgtk-4-dev python3 python3-pip python3-venv fonts-dejavu-core
```

*(Lưu ý: gói `libglib2.0-dev` là **bắt buộc** để biên dịch cầu nối `build/chess-bridge` qua `make python-ui`, kể cả khi bạn không dùng client GTK 4. Nếu không cần biên dịch client GTK 4, có thể bỏ gói `libgtk-4-dev`. Nếu muốn chạy `make gui-test` ở chế độ không màn hình, cài thêm `sudo apt install -y xvfb xauth`.)*

Tạo môi trường ảo Python và cài thư viện giao diện CheckNet Desktop *(khuyên dùng để tránh lỗi `externally-managed-environment` theo PEP 668 trên Ubuntu 24.04+)*:

```bash
python3 -m venv .venv
source .venv/bin/activate
python3 -m pip install -r desktop/requirements.txt
```

Nếu muốn chạy thêm **Web Gateway** (`web_gateway/server.py`), cài thêm `aiohttp`:

```bash
python3 -m pip install aiohttp
```

### 2. macOS (Homebrew)

Cài Xcode Command Line Tools và các thư viện phụ thuộc:

```bash
xcode-select --install
brew install pkg-config sqlite openssl@3 glib gtk4
```

*(Nếu chỉ dùng giao diện CheckNet Desktop PySide6 và không build client GTK 4, bạn chỉ cần `brew install pkg-config sqlite openssl@3 glib`; gói `glib` là bắt buộc để biên dịch `build/chess-bridge`.)*

Trên máy Apple Silicon hoặc khi `pkg-config` chưa tự nhận `openssl@3` / `sqlite`, khai báo biến môi trường trước khi biên dịch:

```bash
export PKG_CONFIG_PATH="$(brew --prefix openssl@3)/lib/pkgconfig:$(brew --prefix sqlite)/lib/pkgconfig:$PKG_CONFIG_PATH"
```

Tạo môi trường ảo Python và cài thư viện giao diện Desktop *(cài thêm `aiohttp` nếu chạy Web Gateway)*:

```bash
python3 -m venv .venv
source .venv/bin/activate
python3 -m pip install -r desktop/requirements.txt
```

### 3. Windows 10/11

- **Cách khuyến nghị (WSL2 + Python native):**
  1. Cài **WSL2 Ubuntu**, mở Ubuntu và cài các gói biên dịch C (gồm cả `libglib2.0-dev` cho `chess-bridge`):
     ```bash
     sudo apt update
     sudo apt install -y build-essential pkg-config libsqlite3-dev libssl-dev libglib2.0-dev python3
     ```
  2. Biên dịch server và cầu nối C trong WSL2:
     ```powershell
     wsl -- make core python-ui
     ```
  3. Trên Windows PowerShell, cài **Python 3.10+**, (khuyên dùng) tạo môi trường ảo và cài PySide6 để giao diện chạy trực tiếp trên Windows không cần WSLg:
     ```powershell
     python -m venv .venv
     .\.venv\Scripts\Activate.ps1
     python -m pip install -r desktop/requirements.txt
     ```
  4. Chạy ứng dụng bằng `python scripts/run_desktop.py --server` (tự bật `chess-server` trong WSL2) hoặc mở tách server/client theo hướng dẫn bên dưới.
- **Cách thay thế (MSYS2 UCRT64 native):**
  Nếu đã cài GCC, `pkg-config`, SQLite và OpenSSL của MSYS2 UCRT64 trong `PATH`, có thể dùng `scripts/build.py` (tránh lỗi GNU Make với đường dẫn có dấu tiếng Việt):
  ```powershell
  python scripts/build.py core
  python scripts/build.py python-ui
  python scripts/build.py test
  ```

---

## Biên dịch (Build)

Trong thư mục gốc dự án (trên Windows dùng thêm tiền tố `wsl --` trước lệnh `make`):

| Lệnh | Mục đích | Đầu ra trong `build/` |
|---|---|---|
| `make all` | Biên dịch toàn bộ (`core` + `gui` + `python-ui`) | `chess-server`, `test-core`, `chess-client`, `chess-bridge` |
| `make core` | Chỉ biên dịch server C và bộ unit test lõi | `chess-server`, `test-core` |
| `make python-ui` | Biên dịch cầu nối socket C cho giao diện PySide6 | `chess-bridge` |
| `make gui` | Biên dịch client GTK 4 thuần C | `chess-client` |
| `make clean` | Xóa toàn bộ tệp build tạm trong `build/` | — |

---

## Hướng dẫn chạy chương trình

### Cách 1: Chạy nhanh (tự biên dịch lõi, tự bật Server & mở CheckNet Desktop)

```bash
# Cửa sổ 1: biên dịch core + python-ui, bật chess-server nền (127.0.0.1:5555) và mở client đầu tiên
python3 scripts/run_desktop.py --server

# Cửa sổ 2 (và các cửa sổ tiếp theo): kết nối vào server đang chạy
python3 scripts/run_desktop.py
```

*(Trên Windows PowerShell, thay `python3` bằng `python` — script sẽ tự gọi `wsl` để biên dịch và khởi chạy `chess-server`.)*

### Cách 2: Chạy tách Server và Client (theo dõi log / demo LAN)

Đảm bảo đã biên dịch trước (`make core python-ui` nếu dùng CheckNet Desktop PySide6, hoặc `make all` nếu dùng thêm client GTK 4) để có sẵn `build/chess-server` và `build/chess-bridge`.

Cú pháp khởi chạy server:

```bash
./build/chess-server [IPv4] [port] [database] [log_file]
```

Mặc định: `127.0.0.1 5555 chess.db` (cổng UDP Spectator tự động mở tại `port + 1`, tức `5556`).

```bash
# Terminal 1: chạy server và ghi log TCP 2 chiều ra server.log
./build/chess-server 0.0.0.0 5555 chess.db server.log

# Terminal 2 & 3: mở CheckNet Desktop (PySide6)
python3 -m desktop.main

# Hoặc mở client GTK 4 thuần C
./build/chess-client
```

**Lưu ý khi chơi qua mạng LAN:**
- Server bind `0.0.0.0` (nghe trên mọi giao diện mạng); phía client nhập **IPv4 LAN thật** của máy server (không nhập `0.0.0.0`).
- Mở cổng TCP (mặc định `5555`) và UDP (mặc định `5556`) trên tường lửa máy chủ nếu bị chặn.

### Cách 3: Chạy Web Gateway (tùy chọn)

Chuyển tiếp WebSocket ↔ TCP/UDP thô của `chess-server` để truy cập bằng trình duyệt.

- **Điều kiện cài đặt:**
  - Cài `aiohttp` cho Web Gateway: `python3 -m pip install aiohttp`
  - Nếu muốn mở đường dẫn công khai bằng Cloudflare Quick Tunnel (chạy `start_public_demo.ps1` không kèm `-NoTunnel`), cài thêm `cloudflared`:
    - Windows: `winget install Cloudflare.cloudflared`
    - macOS: `brew install cloudflared`

```bash
python3 web_gateway/server.py --listen-host 127.0.0.1 --listen-port 8080 --tcp-host 127.0.0.1 --tcp-port 5555
```

Sau đó mở `http://127.0.0.1:8080` trên trình duyệt. Trên Windows (WSL2 + Cloudflare Tunnel), có thể dùng sẵn script:

```powershell
# Chạy cục bộ (không cần cloudflared)
.\scripts\start_public_demo.ps1 -NoTunnel

# Mở demo công khai qua Cloudflare Quick Tunnel (cần cài sẵn cloudflared)
.\scripts\start_public_demo.ps1
```

### Phân tích gói tin bằng Wireshark

- **Trên Linux / macOS / Windows (nạp trực tiếp Lua dissector):**
  ```bash
  wireshark -X lua_script:scripts/chess_dissector.lua
  ```
- **Trên Windows kết nối WSL2 (tự động copy plugin và pipe `tcpdump` từ WSL2):**
  ```powershell
  .\scripts\wireshark_wsl.ps1
  ```
- Hai giao thức hiển thị: `CHESS-TCP` (cổng `5555`) và `CHESS-UDP` (cổng `5556`).
- Bộ lọc hiển thị gợi ý: `chess_tcp || chess_udp`

### Biến môi trường của Server

| Biến môi trường | Mặc định | Ý nghĩa |
|---|---:|---|
| `CHESS_RECONNECT_GRACE_SEC` | `15` | Thời gian giữ chỗ (giây) khi người chơi mất kết nối giữa ván trước khi xử thua |
| `CHESS_IDLE_PING_SEC` | `20` | Ngưỡng im lặng (giây) trước khi server gửi `PING_PROBE` (`0` để tắt) |
| `CHESS_PONG_TIMEOUT_SEC` | `10` | Thời gian tối đa (giây) chờ `PONG` sau khi gửi `PING_PROBE` |
| `CHESS_LOG_FILE` | *(stdout)* | Đường dẫn file ghi log khi không truyền đối số thứ 4 cho `chess-server` |

---

## Kiểm thử & Xác minh

Tất cả các bộ kiểm thử tự động đều chạy trên cổng và cơ sở dữ liệu tạm, không ghi đè `chess.db`:

```bash
# 1. Unit test lõi C (luật FIDE, perft, FEN, framing, SQLite, AI, Elo, clock, PBKDF2) — 264 checks
make test

# 2. Kiểm thử tích hợp TCP + UDP toàn trình (3 giai đoạn: Core, Stage 5, Stage 6)
make integration

# 3. Kiểm thử hồi quy nâng cao (5 bộ)
python3 tests/regression_astra.py

# 4. Kiểm thử giao diện CheckNet Desktop (PySide6)
python3 -m unittest tests/test_desktop.py

# 5. Kiểm thử client GTK 4 (headless qua Xvfb trên Linux)
make gui-test

# 6. Kiểm thử chịu tải (64 client đồng thời: 20 cặp PvP + 16 khán giả UDP + 4 giải đấu + 4 delay)
python3 tests/stress_test.py --clients 64
# hoặc: make stress-test

# 7. Minh họa 7 kịch bản tầng mạng (tách/gộp khung, PBKDF2, >64KB, luật, RESUME, AI pthread, Heartbeat)
python3 scripts/demo_network_proof.py
```

---

## Cấu trúc thư mục

```text
common/         Lớp socket POSIX/Winsock (net.c/.h) và TCP framing JSON (protocol.c/.h)
server/         Server event loop, xác thực, luật FIDE, AI pthread, SQLite, Elo, UDP, giải đấu
client/         Lõi mạng C (net_worker.c), cầu nối JSON-lines (bridge.c/.h) và client GTK 4
desktop/        Giao diện CheckNet Desktop (PySide6): views, widgets, core, assets (SVG/font/audio)
web_gateway/    Adapter WebSocket <-> Raw TCP/UDP bằng aiohttp và giao diện web index.html
scripts/        Script build, khởi chạy Desktop, demo công khai, minh họa mạng và Wireshark Lua
tests/          Unit test C, kiểm thử tích hợp, hồi quy, stress test và kiểm thử GUI
vendor/         Thư viện JSON cJSON v1.7.18 kèm giấy phép MIT gốc
docs/           Tài liệu kỹ thuật (phân công, giao thức, kiến trúc, kiểm thử, giao diện Desktop)
.github/        Workflow CI tự động build và kiểm thử trên Ubuntu
```

---

## Tài liệu liên quan

- [Phân công công việc](docs/PHAN_CONG.md)
- [Hợp đồng giao thức TCP/UDP](docs/GIAO_THUC.md)
- [Kiến trúc hệ thống](docs/KIEN_TRUC.md)
- [Kiểm thử và nghiệm thu](docs/KIEM_THU.md)
- [Kiến trúc giao diện Desktop CheckNet](docs/DESKTOP_UI.md)

## Giấy phép & Lưu ý

- Thư viện JSON nhúng: [`DaveGamble/cJSON`](https://github.com/DaveGamble/cJSON) tag **`v1.7.18`** (MIT License, xem `vendor/cJSON.LICENSE`).
- Giao thức TCP trực tiếp của `chess-server` chưa tích hợp mã hóa TLS, chỉ phục vụ học tập, kiểm thử và trình diễn trong mạng cục bộ hoặc qua lớp tunnel/gateway.
