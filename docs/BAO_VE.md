# Kịch bản Bảo vệ & Demo BTL Lập trình mạng — Nhóm 1 (15–20 phút)

**Đề tài 4:** *Xây dựng ứng dụng chơi game trực tuyến dạng theo lượt (Cờ vua — Chess Network Lab v1.0)*  
**Thành viên Nhóm 1 (Tổng điểm phân bổ: 41 / 41đ — Khớp 100% Phiếu nhóm 1 đã nộp):**
1. **Đinh Ngọc Khánh** — MSSV `20235752` — **14 điểm** *(11đ cơ bản + 3đ nâng cao: TCP Server `poll()`, Heartbeat/RTT, Auth PBKDF2/15s Resume, Lobby & Invite Queue, Ghép trận Elo, AI `pthread` + Hint + `EvalBar`, Chịu tải 128 clients, Web Gateway)*
2. **Tạ Hoàng Việt** — MSSV `20235872` — **14 điểm** *(12đ cơ bản + 2đ nâng cao: Framing 4B & Giao thức/Ngoại lệ, Luật FIDE & Xác định kết quả, Ghi log realtime 2 chiều, SQLite 6 bảng & Replay, Elo K-động & BXH/Biểu đồ, Custom FEN & kiểm chứng nâng cao)*
3. **Nguyễn Sĩ Lộc** — MSSV `20235766` — **13 điểm** *(9đ cơ bản + 4đ nâng cao: Chuyển nước đi & đồng bộ trận đấu, Chuyển kết quả & PGN, Điều khiển ván & Rematch, Kênh UDP Spectator đầu–cuối & Wireshark Dissector, Đồng hồ, Chat 2 kênh, Giải đấu Knockout, Client C `net_worker.c`/`bridge.c`, Giao diện Kaio PySide6 + Âm thanh SFX/BGM + GTK 4)*

---

## TIMELINE TỔNG THỂ (18 PHÚT — DỰ PHÒNG 2 PHÚT)

| Khung giờ | Giai đoạn | Người nói chính | Người thao tác hỗ trợ |
|---|---|---|---|
| **00:00 – 01:30** (1.5p) | **Phần 1:** Giới thiệu đề tài & Bảng phân công (100% *Demo và vấn đáp*, 14/14/13đ) | **Khánh** | Việt mở sẵn file Excel/Bảng phân công |
| **01:30 – 04:30** (3.0p) | **Phần 2:** Trình bày Kiến trúc Hệ thống *(tuyệt đối ≤ 3 phút)* | **Khánh** (1p) → **Việt** (1p) → **Lộc** (1p) | Mở sơ đồ `docs/KIEN_TRUC.md` |
| **04:30 – 13:30** (9.0p) | **Phần 3:** Demo thực tế + Công cụ mạng (Wireshark, Log, SQLite, Proof, Stress) | **Ai phụ trách mục nào thì trực tiếp bấm & giải thích mục đó** | 2 bạn còn lại phối hợp đóng vai đối thủ / khán giả |
| **13:30 – 18:30** (5.0p) | **Phần 4:** Vấn đáp cá nhân & Mở code theo yêu cầu GV | **Khánh / Việt / Lộc** (từng người trả lời phần mình) | Mở sẵn đúng file nguồn trong VS Code |

---

## CHUẨN BỊ MÔI TRƯỜNG TRƯỚC KHI VÀO PHÒNG (5 PHÚT TRƯỚC GIỜ G)

Mở sẵn đúng **5 cửa sổ** (chạy tại thư mục dự án `Thuc-hanh-LTM`):

1. **Terminal 1 — Server C + Log 2 chiều realtime:**
   ```powershell
   wsl ./build/chess-server 0.0.0.0 5555 chess.db server.log
   ```
2. **Terminal 2 — Wireshark + Lua Dissector (`CHESS-TCP` / `CHESS-UDP`):**
   ```powershell
   .\scripts\wireshark_wsl.ps1
   ```
3. **2–3 cửa sổ Desktop Kaio PySide6** (chỉnh nhỏ hoặc tắt tạm nhạc nền lúc nói, bật lên vài giây khi giới thiệu âm thanh):
   ```powershell
   python -m desktop.main
   ```
4. **DB Browser for SQLite** mở sẵn file `chess.db` (tab *Browse Data* để sẵn bảng `users`, `games`, `moves`, `elo_history`).
5. **Terminal 3** để chạy sẵn 2 lệnh chứng minh tầng mạng & chịu tải:
   - `wsl python3 scripts/demo_network_proof.py`
   - `wsl python3 tests/stress_test.py --clients 64`
   - *(Tùy chọn nếu thầy muốn cho cả lớp vào thử)*: `.\scripts\start_public_demo.ps1` → gửi link `https://....trycloudflare.com` lên nhóm lớp.
6. **VS Code** mở sẵn 3 nhóm tab code theo từng thành viên để thầy hỏi đâu chỉ ngay tới đó.

---

## PHẦN 1 — GIỚI THIỆU TÍNH NĂNG & PHÂN CÔNG (00:00 – 01:30 | Khánh nói chính)

> **Lời mở đầu gợi ý (Khánh):** *"Thưa thầy, nhóm 1 chúng em thực hiện Đề tài 4 — Ứng dụng chơi Cờ vua trực tuyến theo lượt bằng C11 thuần socket TCP + UDP. Toàn bộ các hạng mục tính năng (tổng 41/41 điểm) nhóm đã hoàn thiện, phân bổ cân bằng cho 3 thành viên (Khánh 14đ, Việt 14đ, Lộc 13đ) khớp với phiếu đăng ký đầu kỳ, và nhóm xin đăng ký hình thức **Demo và vấn đáp** cho tất cả 100% hạng mục."*

### Bảng Phân công & Hình thức Đánh giá (Đúng mẫu GV — Tổng 41đ)

| STT | Tính năng (theo tiêu chí Đề tài 4) | Điểm | Thành viên phụ trách | Hình thức đánh giá | File nguồn chính |
|---:|---|---:|---|---|---|
| 1 | Xử lý truyền dòng TCP (framing 4B big-endian, tách/gộp gói, partial send/recv) | 2đ | **Tạ Hoàng Việt** | Demo và vấn đáp | `common/protocol.c/.h` |
| 2 | Cài đặt cơ chế vào/ra socket server (`poll()` non-blocking 128 clients, RTT, Heartbeat) | 2đ | **Đinh Ngọc Khánh** | Demo và vấn đáp | `common/net.c`, `server/main.c` |
| 3 | Đăng ký và quản lý tài khoản (OpenSSL PBKDF2-HMAC-SHA256 + salt ngẫu nhiên) | 2đ | **Đinh Ngọc Khánh** | Demo và vấn đáp | `server/auth.c`, `server/crypto.c` |
| 4 | Đăng nhập, quản lý phiên & khôi phục kết nối (token 64-hex, grace 15s, chống chiếm tên) | 2đ | **Đinh Ngọc Khánh** | Demo và vấn đáp | `server/auth.c`, `server/main.c` |
| 5 | Cung cấp danh sách người chơi sẵn sàng (Lobby snapshot, Elo, trạng thái, RTT) | 2đ | **Đinh Ngọc Khánh** | Demo và vấn đáp | `server/main.c`, `desktop/views/lobby_view.py` |
| 6 | Chuyển lời thách đấu (hàng đợi 8 lời mời theo thứ tự `#queue_pos`, hết hạn 30s) | 2đ | **Đinh Ngọc Khánh** | Demo và vấn đáp | `server/app.h`, `server/main.c` |
| 7 | Từ chối / Nhận lời thách đấu (chọn đối thủ theo `invite_id`, tự đóng lời mời thừa) | 1đ | **Đinh Ngọc Khánh** | Demo và vấn đáp | `server/main.c` |
| 8 | Chuyển thông tin nước đi & đồng bộ trận đấu 1–1 (`MOVE`/`STATE`, Idempotency) | 2đ | **Nguyễn Sĩ Lộc** | Demo và vấn đáp | `server/match.c`, `client/net_worker.c` |
| 9 | Kiểm tra tính hợp lệ nước đi (luật FIDE đầy đủ: nhập thành, en passant, phong cấp) | 3đ | **Tạ Hoàng Việt** | Demo và vấn đáp | `server/chess.c/.h`, `tests/test_core.c` |
| 10 | Xác định kết quả ván cờ (chiếu hết, stalemate, lặp 3 lần, 50 nước, thiếu quân, timeout, disconnect) | 1đ | **Tạ Hoàng Việt** | Demo và vấn đáp | `server/chess.c`, `server/match.c` |
| 11 | Ghi log hoạt động realtime 2 chiều (`RECV`/`SEND` + byte, `WARN/ERROR`, ẩn password/token) | 1đ | **Tạ Hoàng Việt** | Demo và vấn đáp | `server/log.c`, `server/main.c` |
| 12 | Chuyển kết quả và log/biên bản ván cờ (`GAME_OVER`, biến động Elo, xuất chuẩn PGN) | 2đ | **Nguyễn Sĩ Lộc** | Demo và vấn đáp | `server/match.c`, `desktop/main.py` |
| 13 | Lưu thông tin ván đấu, thống kê & phát lại (SQLite 6 bảng, `PROFILE`/`HISTORY`/`REPLAY` slider) | 2đ | **Tạ Hoàng Việt** | Demo và vấn đáp | `server/storage.c/.h`, `desktop/main.py` |
| 14 | Hệ thống tính điểm Elo (K-factor động 32/24/16, 5 bậc Rank, `elo_history`, BXH, Biểu đồ) | 3đ | **Tạ Hoàng Việt** | Demo và vấn đáp | `server/rating.c/.h`, `desktop/widgets/elo_chart.py` |
| 15 | Xin ngừng ván cờ / tạm dừng / mời hòa (`RESIGN`, `PAUSE`/`RESUME`, `DRAW_*`) | 1đ | **Nguyễn Sĩ Lộc** | Demo và vấn đáp | `server/match.c`, `desktop/views/match_view.py` |
| 16 | Xin đấu lại người chơi vừa chơi (`REMATCH`, tự đổi màu quân & giữ cấu hình giờ) | 1đ | **Nguyễn Sĩ Lộc** | Demo và vấn đáp | `server/match.c`, `desktop/main.py` |
| 17a | **Nâng cao — Kênh UDP Spectator (`≤1400B`, `seq`, `UDP_HELLO`) + Wireshark Dissector + Đồng hồ 1/3+2/10/20/30p + Chat 2 kênh + Nhạc nền/SFX + Giải đấu Knockout** | 4đ | **Nguyễn Sĩ Lộc** | Demo và vấn đáp | `server/udp.c`, `server/clock.c`, `server/tournament.c`, `scripts/chess_dissector.lua`, `desktop/core/audio_manager.py` |
| 17b | **Nâng cao — Custom FEN & Validate thế cờ tùy biến + Bộ kiểm chứng giao thức/perft (`demo_network_proof.py` framing/luật, 264 unit checks, `start_public_demo.sh`)** | 2đ | **Tạ Hoàng Việt** | Demo và vấn đáp | `server/chess.c`, `server/match.c`, `tests/test_core.c`, `scripts/demo_network_proof.py` |
| 17c | **Nâng cao — AI Alpha-Beta `pthread` + Hint + `EvalBar` + Ghép trận Elo + Chịu tải 128 clients (`stress_test` 64 clients) + Server Heartbeat `PING_PROBE` + Web Gateway** | 3đ | **Đinh Ngọc Khánh** | Demo và vấn đáp | `server/ai.c`, `server/match.c`, `server/matchmake.c`, `server/main.c`, `tests/stress_test.py`, `web_gateway/` |
| 18 | **Giao diện đồ họa** (Kaio Desktop PySide6 Light/Dark + SVG + C bridge + GTK 4 thuần C) | 3đ | **Nguyễn Sĩ Lộc** | Demo và vấn đáp | `desktop/*`, `client/bridge.c`, `client/*` |

**Tổng điểm theo thành viên:** **Đinh Ngọc Khánh = 14đ** · **Tạ Hoàng Việt = 14đ** · **Nguyễn Sĩ Lộc = 13đ** (**Tổng = 41 / 41đ**, mỗi thành viên đều vượt mốc 10đ tối đa).

---

## PHẦN 2 — TRÌNH BÀY KIẾN TRÚC HỆ THỐNG (01:30 – 04:30 | ĐÚNG ≤ 3 PHÚT)

Mở sơ đồ tại `docs/KIEN_TRUC.md`, mỗi bạn nói đúng **50–60 giây**:

### 01:30 – 02:30 | Khánh (Tổng quan, Công nghệ, Server `poll()`, AI `pthread` & Ghép trận Elo)
- **Kiến trúc Client–Server lai TCP + UDP**, toàn bộ tầng mạng và Backend viết **100% thuần C11** bằng POSIX Socket / Winsock (không dùng framework mạng cấp cao).
- **2 kênh song song:** TCP `:5555` cho mọi luồng tin cậy (Auth, Lobby, Nước đi, Chat, Replay, Giải đấu) và UDP `:5556` cho khán giả vãng lai xem trận.
- **Thư viện chuẩn được phép:** OpenSSL (`-lcrypto` cho PBKDF2 & `RAND_bytes`), `pthread` (tách AI chạy nền), SQLite 3 (`-lsqlite3` với 6 bảng), `cJSON`.
- **Event loop đơn luồng `poll()` non-blocking** phục vụ tối đa **128 TCP clients / 64 phòng / 128 khán giả UDP**, bảo vệ slow client (`SEND_OVERFLOW`), chủ động `PING_PROBE` sau 20s im lặng để phát hiện rớt mạng ngầm, và hỗ trợ **Ghép trận Elo** (`server/matchmake.c`).
- **Xử lý song song:** AI Alpha-Beta chạy trên luồng nền `pthread` độc lập (copy `Chess`, không đụng socket/DB), trả nước đi qua mutex queue để không làm khựng trận PvP khác.

### 02:30 – 03:30 | Việt (Framing TCP, Luật FIDE, Log 2 chiều, SQLite 6 bảng, Elo K-động & Custom FEN)
- **Framing TCP:** `[4-byte uint32 big-endian (htonl/ntohl)][N-byte JSON UTF-8]` (`1 ≤ N ≤ 65536`) qua `Stream` 256 KB xử lý trọn vẹn tách gói (split) và gộp gói (coalesced).
- **Authoritative Server & Copy-then-Commit:** Mọi nước đi kiểm tra luật FIDE trên bản sao `Chess` → commit nguyên tử vào SQLite 6 bảng (`users`, `games`, `moves`, `elo_history`, `tournaments`, `tournament_matches`) → cập nhật Elo K-động rồi mới trả trạng thái để phát đi.
- **Ghi log 2 chiều realtime & Custom FEN:** ghi đồng bộ `RECV`/`SEND` kèm số byte, timestamp, mức log (tuyệt đối ẩn mật khẩu/token) và validate thế cờ FEN 6 trường tùy biến trước khi tạo phòng.

### 03:30 – 04:30 | Lộc (Đồng bộ trận đấu, UDP Spectator, Giải đấu Knockout & Kiến trúc Client bất đồng bộ)
- **Đồng bộ 1–1, Giải đấu Knockout & UDP Spectator:** Luồng `MOVE`/`STATE`/`GAME_OVER`/`PGN` đảm bảo Idempotency theo `request_id`; `server/tournament.c` quản lý nhánh đấu loại trực tiếp tự động ghép cặp. Với khán giả vãng lai: `WATCH_JOIN` (TCP) lấy `token` + `udp_port` → gửi `UDP_HELLO` (UDP) keep-alive 5s (server xóa sau 15s im lặng) → nhận `UDP_STATE ≤ 1400B` (không phân mảnh MTU) có `seq` tăng dần chống đảo gói.
- **Kiến trúc Client:** Cả GTK 4 (`chess-client`, 100% C) và Desktop Kaio PySide6 (`desktop/` giao tiếp qua `QProcess` với `build/chess-bridge` C) đều dùng chung `client/net_worker.c` chạy `poll()` nền trên 2 socket TCP + UDP — **Python không tự mở socket game**.
- *(Note ngắn minh bạch)*: Nhóm viết thêm `web_gateway/` mỏng (Protocol Adapter WebSocket ↔ raw TCP/UDP) chỉ để cả lớp mở điện thoại vào thử tải trực tiếp cùng server C.

---

## PHẦN 3 — KỊCH BẢN DEMO CHI TIẾT (04:30 – 13:30 | 9 PHÚT)

> **Nguyên tắc vàng:** Giảng viên chọn mục nào thì thành viên phụ trách mục đó trực tiếp thao tác và giải thích. Dưới đây là mạch 6 cảnh liên hoàn nếu thầy để nhóm tự dẫn:

### Cảnh 1 — Đăng ký, Bảo mật, Lobby, RTT & Hàng đợi lời mời (04:30 – 06:00 | **Khánh**)
1. **Thao tác:**
   - Cửa sổ 1: Đăng ký `Loc` (`123456`). Cửa sổ 2: Đăng ký `Viet`. Cửa sổ 3: Vào Khách `Khach`.
   - Nhập sai mật khẩu 1 lần → chỉ báo `AUTH_FAILED`, không đơ nút.
   - Bấm **Thống kê server** → hiện `3 / 128` kết nối TCP, RTT trung bình.
   - Cả `Loc` và `Khach` cùng thách đấu `Viet` (chọn `10 phút` / `3 phút + 2s`).
2. **Bằng chứng chỉ cho thầy:**
   - **DB Browser (`users`):** `password_hash` dạng `pbkdf2$100000$...` (không lưu plaintext).
   - **Terminal 1 (Server Log — Việt chỉ nhanh):** `[NET] RECV ... REGISTER` & `[NET] SEND ... AUTH_OK bytes=...` — **không lộ mật khẩu/token**.
   - **Cửa sổ `Viet`:** danh sách lời mời có thứ tự **`#1 · Loc`**, **`#2 · Khach`** → `Viet` chọn `Loc` bấm **Chấp nhận** → lời mời `Khach` tự đóng (`accepted_other`).

### Cảnh 2 — Đồng bộ 1–1, Điều khiển ván, PGN, Âm thanh & UDP Live (06:00 – 08:30 | **Lộc**)
1. **Thao tác:**
   - Ở cửa sổ `Khach`: sang tab **Xem Live & Giải đấu** → nhấp đúp phòng `Loc vs Viet`.
   - Bật nhanh nút **Nhạc nền: Bật** vài giây để thầy nghe *Kaio Chess Theme* + SFX gỗ đặt quân/chiếu vua (rồi tắt nhạc cho rõ tiếng nói).
   - `Loc` và `Viet` thử **Chat trận đấu**, thử **Tạm dừng → Tiếp tục**, thử **Mời hòa (từ chối)**, rồi đi nhanh 4 nước Fool's Mate (`f2f3`, `e7e5`, `g2g4`, `d8h4#`).
   - `Khach` gửi 1 tin chat khán giả (chứng minh tách 2 kênh `match` và `spectator`).
   - Sau chiếu hết: bấm **Lật bàn**, bấm **PGN** (xem & lưu biên bản), bấm **Tùy chọn → Đấu lại (`Rematch`)** (tự đổi màu quân). Nếu thầy hỏi giải đấu, mở nhanh tab **Giải đấu Knockout** để trình diễn nhánh đấu.
2. **Bằng chứng chỉ cho thầy:**
   - **Cửa sổ `Khach`:** badge **`UDP Live · seq #1 → #5 · 1 khán giả`** tự tăng mỗi nước đi.
   - **Wireshark:** cột Protocol **`CHESS-TCP`** (bung cây `Frame Length 4B`, `Message Type`, `Request ID`, `JSON`) và **`CHESS-UDP`** (`UDP_HELLO`, `UDP_STATE room=#1 seq=2 ply=1 (294B ≤ 1400B)`).
   - **Bàn cờ:** **vua sáng đỏ**, **EvalBar**, **SFX**, và kết quả **`0-1 · checkmate · Elo 1200 → 1216 (+16)`**.

### Cảnh 3 — Luật FIDE, Elo K-động, Replay, Custom FEN, Log 2 chiều & AI `pthread` (08:30 – 10:00 | **Việt & Khánh**)
1. **Thao tác (Việt):**
   - Sang tab **Bảng xếp hạng**: chỉ bảng 6 cột (Hạng, Kỳ thủ, **Huy hiệu 5 màu bậc Rank**, Elo, W/L/D, Win%). Chọn `Viet` bấm **Xem hồ sơ đã chọn**.
   - Sang tab **Hồ sơ & Xem lại**: chỉ **Biểu đồ đường biến động Elo**, nhấp đúp ván vừa đấu → kéo **thanh trượt Replay** tua lại từng nước.
   - Sang tab **Sàn đấu** chọn **Thế cờ mẫu → Phong cấp tốt (`a7-a8`)** → đi `a7a8` kiểm chứng validate FEN và chọn quân phong cấp.
   - Chỉ nhanh **Terminal 1 (`server.log`)**: log 2 chiều `RECV`/`SEND` kèm số byte, timestamp, mức log và không lộ mật khẩu/token.
2. **Thao tác (Khánh):**
   - Vào **Đấu AI (Medium)** → đi nước mở đầu + bấm **Tùy chọn → Gợi ý (`Hint`)** và chỉ **`EvalBar`** (nếu thầy hỏi **Ghép trận Elo**, thao tác nhanh hàng đợi `MATCHMAKE_JOIN`).
3. **Bằng chứng chỉ cho thầy:**
   - **Terminal 1 (Server Log):** `[INFO] AI_THREAD start ...` và `[INFO] AI_THREAD done ...` (Khánh chỉ) chứng minh AI chạy `pthread` không chặn event loop.
   - **DB Browser:** bảng `games`, `moves` (`uci`, `san`, `eval_cp`) và `elo_history` (Việt chỉ).

### Cảnh 4 — Chứng minh 7 ca tầng mạng không thấy trên GUI (10:00 – 11:45 | **Việt & Khánh**)
Chạy 1 lệnh trên Terminal 3:
```powershell
wsl python3 scripts/demo_network_proof.py
```
- **Việt** giải thích mục **1, 4**: Framing 4B big-endian + gửi tách từng **1 byte/lần (95 lần `send()`)** + gửi **gộp 2 frame**; chặn gian lận sai lượt/sai luật. *(Lộc bổ sung nhanh 1 câu về Idempotency `request_id` & `UDP_STATE` ở mục 4.)*
- **Khánh** giải thích mục **2, 3, 5, 6, 7**: Hash PBKDF2 trong SQLite; ngắt riêng client gửi gói **`> 65536B`**; rớt mạng giữa trận + chặn chiếm tên `NAME_TAKEN` + `RESUME` 15s; **AI `pthread` chạy nền**; **Server chủ động `PING_PROBE` khi client im lặng và ngắt client treo không trả `PONG`**.

### Cảnh 5 — Mô phỏng chịu tải 64 client (Cả lớp thử) & Cấu hình phần cứng (11:45 – 13:00 | **Khánh**)
Chạy 1 lệnh trên Terminal 3:
```powershell
wsl python3 tests/stress_test.py --clients 64
```
- **Khánh** đọc số liệu thật: **64 client đồng thời** (20 phòng PvP + 16 khán giả UDP + 4 giải đấu + 4 client độ trễ cao), `avg RTT ~32 ms`, `p95 ~55 ms`, `~101 frames/s`, máy `12 cores / 7.6 GB RAM / ulimit -n 10240`, giới hạn `MAX_CLIENTS = 128`, **Peak RSS ~9.6 MB**.
- *(Tùy chọn cho cả lớp thử)*: chạy `.\scripts\start_public_demo.ps1` lấy link Cloudflare gửi lớp → các bạn mở điện thoại vào Lobby đấu trực tiếp với máy nhóm trong khi Wireshark vẫn bắt gói.

### Cảnh 6 — Tổng kết kiểm thử (13:00 – 13:30 | **Việt**)
- Biên dịch `-std=c11 -O2 -Wall -Wextra -Wpedantic` **0 warning**, PASS **264/264 unit checks** (`make test`), PASS `make integration`, PASS `test_desktop.py`.

---

## PHẦN 4 — CHUẨN BỊ VẤN ĐÁP CÁ NHÂN (13:30 – 18:30 | 5–6 PHÚT)

### A. Đinh Ngọc Khánh (14đ) — Server `poll()`, Kết nối, Phiên, AI `pthread`, Ghép trận Elo & Chịu tải

| Chủ đề thầy hỏi | Ý trả lời chuẩn & súc tích | File mở nhanh |
|---|---|---|
| **1. Luồng xử lý Server & Lý do chọn `poll()` đơn luồng** | `net_listen()` → `poll(30ms)` theo dõi đồng thời `listener + 128 TCP clients + 1 UDP socket` với `O_NONBLOCK`. Chọn `poll()` đơn luồng để tránh overhead tạo hàng trăm thread và tránh race condition/deadlock trên `clients[]`/`rooms[]`. | `server/main.c` (`main`, vòng `while (running)`) |
| **2. Xử lý slow client & rớt mạng ngầm (ngoại lệ)** | Socket non-blocking nên `send()` không bao giờ chặn client khác; tràn buffer gửi `256 KB` → ghi `SEND_OVERFLOW` và ngắt riêng slow client đó. Với mất mạng ngầm (không có FIN/RST): im lặng 20s → server gửi `PING_PROBE`; quá 10s không có `PONG` → `HEARTBEAT_TIMEOUT`, ngắt socket và giữ phòng **15s grace** cho `RESUME` (chặn chiếm tên `NAME_TAKEN`). | `server/main.c` (`emit`, heartbeat), `server/auth.c` |
| **3. Bảo mật PBKDF2 & Khôi phục phiên 15s** | Mật khẩu băm bằng OpenSSL `PKCS5_PBKDF2_HMAC` (SHA-256, 100.000 vòng + salt ngẫu nhiên 16 byte), token phiên 64-hex từ `RAND_bytes`. Khi rớt mạng giữa trận, bảng session token + `auth_name_in_grace()` chặn chiếm tên và phát lại `STATE` ngay khi `RESUME` hợp lệ. | `server/crypto.c`, `server/auth.c` |
| **4. Phối hợp AI `pthread` không gây Race Condition** | Luồng chính copy struct `Chess` độc lập (kèm `game_id`, `expected_ply`) đưa cho luồng `ai_worker_main` (chỉ tính CPU, không đụng socket/DB). Tính xong worker khóa `pthread_mutex_t` ghi kết quả vào `g_ai_results[]`; event loop chính thu ở `match_tick()`, bỏ kết quả cũ nếu phòng đã đóng/đổi lượt rồi mới commit DB & gửi `STATE`. | `server/match.c` (`ai_worker_main`, `poll_ai_results`), `server/ai.c` |
| **5. Hàng đợi thách đấu, Ghép trận Elo & Chịu tải** | Mỗi `Client` có mảng `invites[8]` gắn `invite_id`, `queue_pos`, hết hạn 30s (`accepted_other` khi nhận 1 lời). Ghép trận Elo mở rộng cửa sổ `100 → 400` (`+50` mỗi 5s chờ). Với 128 slot `poll()` rất nhẹ (`Peak RSS 9.6 MB` cho 64 client); nếu mở rộng C10K sẽ chuyển sang `epoll` (O(1)) + PostgreSQL. | `server/app.h`, `server/matchmake.c`, `tests/stress_test.py` |

### B. Tạ Hoàng Việt (14đ) — Framing, Luật FIDE, Log 2 chiều, SQLite 6 bảng, Elo K-động & Custom FEN

| Chủ đề thầy hỏi | Ý trả lời chuẩn & súc tích | File mở nhanh |
|---|---|---|
| **1. Vì sao cần Framing 4-byte trên TCP? Lỗi khung vs lỗi nghiệp vụ** | TCP là dòng byte không giữ ranh giới bản tin → gói có thể bị tách nhỏ (split) hoặc gộp chung (coalesced). Dùng header 4-byte `uint32` big-endian (`htonl`/`ntohl`) + `Stream` 256 KB để cắt đúng JSON. Lỗi tầng khung (`len == 0`, `> 65536B`, JSON hỏng) → **ngắt kết nối ngay**; lỗi nghiệp vụ (`ILLEGAL_MOVE`, `NOT_YOUR_TURN`) → trả `ERROR` giữ kết nối. | `common/protocol.c` (`stream_feed`, `stream_next`, `stream_queue`) |
| **2. Kiểm tra luật FIDE & Copy-then-Commit** | Thử `chess_move(&next)` trên bản sao `Chess` → commit SQLite transaction (`storage_move_ex`) → thành công mới cập nhật `rooms[r]` để tránh sai lệch RAM và DB khi lỗi ghi đĩa. | `server/chess.c`, `server/match.c` (`commit_room_move`) |
| **3. Vì sao vẫn dùng SQLite 6 bảng?** | Đã nâng cấp lên **6 bảng chuẩn hóa** có Foreign Key (`users`, `games`, `moves`, `elo_history`, `tournaments`, `tournament_matches`), 100% Prepared Statement + Atomic Transaction. Vì server là `poll()` đơn luồng tuần tự hóa truy vấn DB nên SQLite3 C API rất gọn và ổn định; toàn bộ truy vấn đã trừu tượng hóa qua `server/storage.h` nên dễ đổi sang PostgreSQL (`libpq`) mà không sửa tầng mạng hay luật cờ. | `server/storage.h`, `server/storage.c` |
| **4. Ghi log 2 chiều realtime & Custom FEN validate** | Log ghi đồng bộ ra `stderr` + `server.log` với timestamp, mức `NET/INFO/WARN/ERROR`, đối xứng 2 chiều `RECV`/`SEND` kèm số byte (khớp Wireshark) và tuyệt đối ẩn password/token. Với Custom FEN: parse và validate đủ 6 trường (bàn cờ 8×8, lượt đi, quyền nhập thành, en passant, 2 vua hợp lệ) trước khi cho tạo phòng. | `server/log.c`, `server/main.c`, `server/chess.c` |
| **5. Hệ thống Elo K-động & Khó khăn giải quyết** | Công thức kỳ vọng chuẩn `E = 1 / (1 + 10^((Rb - Ra)/400))` với K-factor động (`K=32` <1600, `K=24` 1600–1999, `K=16` ≥2000) + 5 bậc Rank (`bronze` → `master`), ghi `elo_history` vẽ biểu đồ. Khó khăn lớn nhất là các nước FIDE đặc biệt (en passant hở vua, nhập thành qua ô bị chiếu, hòa 3 lần lặp) — giải quyết bằng 264 unit checks & perft. | `server/rating.c`, `server/chess.c`, `tests/test_core.c` |

### C. Nguyễn Sĩ Lộc (13đ) — Đồng bộ trận, UDP Spectator, Giải đấu Knockout, Client Socket C, Giao diện Kaio & Âm thanh

| Chủ đề thầy hỏi | Ý trả lời chuẩn & súc tích | File mở nhanh |
|---|---|---|
| **1. Luồng đồng bộ trận đấu, Idempotency & xuất PGN** | Client gửi `MOVE` kèm `request_id` → server kiểm tra `last_game_req_id` chống gửi đúp khi lag → sau khi commit DB mới phát `STATE` cho cả hai bên và `UDP_STATE` cho khán giả; kết thúc ván gửi `GAME_OVER` kèm biến động Elo và hỗ trợ `EXPORT_PGN` sinh biên bản chuẩn SAN. | `server/match.c` (`state`, `end_room`, `handle_export_pgn`), `desktop/main.py` |
| **2. Luồng hoạt động UDP Spectator & xử lý đặc thù UDP** | Chọn UDP cho khán giả để giảm độ trễ và tránh nghẽn TCP khi đông người xem. Quy trình: gửi `WATCH_JOIN` (TCP) lấy `token` + `udp_port` → gửi `UDP_HELLO` (UDP) mỗi 5s (keep-alive; server xóa sau 15s im lặng) → nhận `UDP_STATE ≤ 1400B` (dưới MTU 1500B, tránh phân mảnh IP). Chống đảo gói bằng số thứ tự `seq` tăng dần (`seq <= last_seq` bị bỏ qua). | `server/udp.c`, `client/net_worker.c`, `scripts/chess_dissector.lua` |
| **3. Giao diện PySide6 có mở socket bằng Python không?** | **Không.** Trong `desktop/` không có `import socket`. PySide6 giao tiếp bất đồng bộ qua `QProcess` với tiến trình C `build/chess-bridge` (`client/bridge.c`), vốn chạy chính `client/net_worker.c` dùng `poll()` theo dõi đồng thời socket TCP + UDP và tự trả `PONG` cho server. Nhóm cũng có sẵn bản thuần C GTK 4 (`build/chess-client`). | `client/net_worker.c`, `client/bridge.c`, `desktop/core/transport.py` |
| **4. Tránh đơ GUI, Giải đấu Knockout, điều khiển ván & Âm thanh** | Luồng mạng C tách khỏi luồng GUI nên `recv()` không làm đơ cửa sổ; client không tự quyết nước đi hay đồng hồ (luôn theo `STATE` server). `server/tournament.c` quản lý nhánh đấu loại trực tiếp & ghép cặp tự động. Hỗ trợ đủ `RESIGN`, `PAUSE`/`RESUME`, `DRAW`, `REMATCH`, đồng hồ 1/3+2/10/20/30p, Chat 2 kênh, giao diện Kaio Light/Dark + nhạc nền Flow Music & 5 SFX. | `server/tournament.c`, `desktop/views/match_view.py`, `desktop/core/audio_manager.py`, `desktop/core/theme_manager.py` |
| **5. Khó khăn gặp phải & cách giải quyết** | Bắt gói Wireshark khi server chạy trong WSL2 (gói đi qua card Linux `lo`/`eth0` nên Wireshark Windows không tự thấy). Giải quyết bằng script `scripts/wireshark_wsl.ps1` pipe trực tiếp `tcpdump -i any` sang Wireshark Windows kết hợp tự viết Lua Dissector `chess_dissector.lua` tách rõ khung `CHESS-TCP` & `CHESS-UDP`. | `scripts/wireshark_wsl.ps1`, `scripts/chess_dissector.lua` |

---

## CHECKLIST 30 GIÂY TRƯỚC KHI LÊN BÀN BẢO VỆ

- [ ] Chơi sẵn 2–3 ván mẫu sạch để tab **Bảng xếp hạng** và **Biểu đồ Elo** có sẵn dữ liệu đẹp ngay khi mở.
- [ ] Tắt bớt thông báo Windows/Zalo; chỉnh âm lượng loa vừa phải.
- [ ] Cả 3 thành viên mở sẵn đúng nhóm tab file code của mình trong VS Code.
- [ ] Bật sẵn Server C (`0.0.0.0:5555`), Wireshark live (`CHESS-TCP`/`CHESS-UDP`), 2–3 cửa sổ Desktop, DB Browser và Terminal 3 chờ chạy `demo_network_proof.py` + `stress_test.py --clients 64`.
