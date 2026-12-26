# Hồ sơ Bảo vệ BTL Lập trình mạng — Nhóm 1 (Chess Network Lab v1.0)

**Thời lượng bảo vệ:** 15–20 phút (≤ 3 phút kiến trúc + ~10 phút demo & công cụ mạng + ~5–7 phút vấn đáp cá nhân).  
**Đề tài 4:** *Xây dựng ứng dụng chơi game trực tuyến dạng theo lượt (Cờ vua)* — **Thang điểm tối đa: 29–41 điểm**.

---

## 1. Bảng Phân công & Hình thức Đánh giá (Theo đúng mẫu GV)

> **Lưu ý:** Toàn bộ 18 hạng mục dưới đây đã hoàn thiện và kiểm thử tự động; nhóm đăng ký **"Demo và vấn đáp"** để đánh giá trên 100% thang điểm.

| STT | Tính năng (theo tiêu chí Đề tài 4) | Thang điểm | Thành viên phụ trách | Hình thức đánh giá | File mã nguồn chính |
|---:|---|---:|---|---|---|
| 1 | Xử lý truyền dòng TCP (framing 4B big-endian, tách/gộp gói, partial send/recv) | 1đ | **Tạ Hoàng Việt** | Demo và vấn đáp | `common/protocol.c/.h`, `tests/integration.py` |
| 2 | Cài đặt cơ chế vào/ra socket trên server (`poll()` non-blocking, đa client, RTT, stress-test) | 2đ | **Đinh Ngọc Khánh** | Demo và vấn đáp | `common/net.c/.h`, `server/main.c`, `tests/stress_test.py` |
| 3 | Đăng ký và quản lý tài khoản (OpenSSL PBKDF2-HMAC-SHA256 + salt, validate) | 2đ | **Đinh Ngọc Khánh** | Demo và vấn đáp | `server/auth.c`, `server/crypto.c`, `server/storage.c` |
| 4 | Đăng nhập, quản lý phiên & khôi phục kết nối (session token 64-hex, reconnect grace 15s) | 2đ | **Đinh Ngọc Khánh** | Demo và vấn đáp | `server/auth.c`, `server/main.c`, `server/match.c` |
| 5 | Cung cấp danh sách người chơi sẵn sàng (Lobby snapshot, Elo, trạng thái, RTT) | 2đ | **Đinh Ngọc Khánh** | Demo và vấn đáp | `server/main.c`, `desktop/views/lobby_view.py` |
| 6 | Chuyển lời thách đấu (hàng đợi tối đa 8 lời mời theo thứ tự `queue_pos`, hết hạn 30s) | 2đ | **Đinh Ngọc Khánh** | Demo và vấn đáp | `server/main.c` (`handle_request` CHALLENGE) |
| 7 | Từ chối / Nhận lời thách đấu (chọn đối thủ theo `invite_id`, tự đóng lời mời thừa) | 1đ | **Đinh Ngọc Khánh** | Demo và vấn đáp | `server/main.c` (`ACCEPT`/`DECLINE`, `close_invite_slot`) |
| 8 | Chuyển thông tin nước đi & quản lý phòng 1–1 (đồng bộ `STATE`, idempotency `request_id`) | 2đ | **Tạ Hoàng Việt** | Demo và vấn đáp | `server/match.c`, `client/net_worker.c` |
| 9 | Kiểm tra tính hợp lệ của nước đi (luật cờ vua FIDE đầy đủ, nhập thành, en passant, phong cấp) | 3đ | **Tạ Hoàng Việt** | Demo và vấn đáp | `server/chess.c/.h`, `tests/test_core.c` |
| 10 | Xác định kết quả ván cờ (chiếu hết, stalemate, lặp 3 lần, 50 nước, thiếu quân, timeout, disconnect) | 1đ | **Tạ Hoàng Việt** | Demo và vấn đáp | `server/chess.c`, `server/match.c` |
| 11 | Ghi log hoạt động realtime (timestamp, `NET/INFO/WARN/ERROR`, 2 chiều `RECV`/`SEND` + byte, ẩn mật khẩu/token, file log) | 1đ | **Đinh Ngọc Khánh** | Demo và vấn đáp | `server/log.c/.h`, `server/main.c`, `server/udp.c` |
| 12 | Chuyển kết quả và biên bản ván cờ (`GAME_OVER`, biến động Elo, xuất chuẩn PGN) | 2đ | **Tạ Hoàng Việt** | Demo và vấn đáp | `server/match.c` (`end_room`, `handle_export_pgn`) |
| 13 | Lưu thông tin ván đấu, thống kê & phát lại (SQLite 6 bảng, `PROFILE`/`HISTORY`/`REPLAY` slider) | 2đ | **Tạ Hoàng Việt** | Demo và vấn đáp | `server/storage.c/.h`, `desktop/main.py`, `client/ui_replay.c` |
| 14 | Xây dựng hệ thống tính điểm Elo ($K=32$, lưu `elo_history`, BXH `LEADERBOARD`) | 3đ | **Tạ Hoàng Việt** | Demo và vấn đáp | `server/rating.c/.h`, `server/match.c` |
| 15 | Xin ngừng ván cờ / tạm dừng / mời hòa (`RESIGN`, `PAUSE_REQ/RES`, `RESUME_GAME`, `DRAW_*`) | 1đ | **Nguyễn Sĩ Lộc** | Demo và vấn đáp | `server/match.c`, `desktop/views/match_view.py` |
| 16 | Xin đấu lại người chơi vừa chơi (`REMATCH_REQ/RES`, tự đổi màu quân & giữ cấu hình giờ) | 1đ | **Nguyễn Sĩ Lộc** | Demo và vấn đáp | `server/match.c` (`handle_rematch`), `desktop/main.py` |
| 17 | **Chức năng nâng cao** (UDP Spectator `≤1400B` + `seq`, AI Alpha-Beta chạy nền `pthread` + `HINT` + `eval_cp`, Custom FEN, Đồng hồ 10/20/30p, Ghép trận Elo, Giải đấu Knockout, Chat 2 kênh) | 10đ | **Khánh, Việt, Lộc** | Demo và vấn đáp | `server/udp.c`, `server/ai.c`, `server/matchmake.c`, `server/tournament.c`, `server/clock.c` |
| 18 | **Giao diện đồ họa** (PySide6 native Windows + SVG 2 bộ quân + 3 theme + animation + vua chiếu đỏ + song ngữ VI/EN + badge RTT/UDP, giữ song song GTK 4) | 3đ | **Nguyễn Sĩ Lộc** | Demo và vấn đáp | `desktop/*`, `client/bridge.c`, `client/*` |

---

## 2. Kịch bản Trình bày Kiến trúc Hệ thống (Đúng ≤ 3 phút)

### Phút 0:00 – 1:00 | Tổng quan & Công nghệ
- **Kiến trúc Client–Server lai TCP + UDP**, toàn bộ tầng socket viết thuần bằng **C11 + POSIX Socket / Winsock** (không dùng framework mạng cấp cao).
- **Kênh TCP (`:5555`)** cho mọi nghiệp vụ tin cậy: Auth, Lobby, Invite Queue, Nước đi, Chat, Replay, Giải đấu.
- **Kênh UDP (`:5556`)** cho luồng **Khách vãng lai xem trận đấu** (`UDP_HELLO` keep-alive 5s, `UDP_STATE ≤ 1400 byte`, chống đảo gói bằng số thứ tự `seq`).
- **Thư viện hỗ trợ chuẩn:** OpenSSL (`-lcrypto` cho PBKDF2-HMAC-SHA256 & `RAND_bytes`), POSIX Threads (`-pthread` tách AI chạy nền), SQLite 3 (6 bảng, prepared statements + transaction), `cJSON`, Giao diện **PySide6** (bọc trực tiếp `client/net_worker.c` qua `client/bridge.c`) và **GTK 4**.

### Phút 1:00 – 2:00 | Luồng dữ liệu & Framing
```text
TCP Frame:  [ 4 byte uint32 big-endian (htonl/ntohl) ] [ N byte JSON UTF-8 ]   (1 <= N <= 65536)
UDP Packet: [ JSON UTF-8 "magic":"CHESSUDP","type":"UDP_STATE","seq":k,... ]   (<= 1400 byte, không phân mảnh MTU)
```
- Vì TCP là **dòng byte (byte stream)**, `Stream` (256 KB) gom dữ liệu cho đến khi đủ `4 + N` byte → xử lý trọn vẹn cả trường hợp 1 gói bị chia nhỏ lẫn nhiều gói bị gộp chung.
- Mọi lệnh có `request_id` (1–64 byte) để đối chiếu phản hồi và chống gửi đúp (**Idempotency**) cho `MOVE`/`RESIGN`.

### Phút 2:00 – 3:00 | Đồng thời (`poll()` + `pthread`) & Độ tin cậy
- Server dùng **1 vòng lặp `poll()` non-blocking** phục vụ đồng thời TCP listener + **128 client (64 phòng đấu 1–1 & 128 khán giả UDP)** + UDP socket; slow client tràn buffer bị ngắt riêng (`SEND_OVERFLOW`), client im lặng quá 20s được server chủ động `PING` thăm dò (`PING_PROBE`) và ngắt sau 10s không phản hồi (`HEARTBEAT_TIMEOUT`).
- **Phân định ngôn ngữ minh bạch:** Toàn bộ Backend Server (`chess-server`), tầng mạng Client (`net_worker.c`, `chess-bridge`) và Client GTK 4 viết **100% thuần C11**; chỉ lớp vỏ giao diện Desktop nâng cao (`desktop/`, Kaio Material 3 Light/Dark) dùng **Python/PySide6** gọi `chess-bridge` C (không tự mở socket).
- AI Alpha-Beta chạy trên **luồng nền `pthread`** (sao chép thế cờ → đẩy kết quả qua `pthread_mutex_t`) để không làm khựng các trận PvP khác.
- Server luôn là nguồn sự thật duy nhất (**Authoritative Server**): thử nước đi trên bản sao → commit SQLite transaction → mới phát `STATE` & `UDP_STATE`.

---

## 3. Checklist Chuẩn bị & Kịch bản Demo 10 phút (Kèm Công cụ Mạng)

### Chuẩn bị sẵn 4 cửa sổ trước khi vào phòng bảo vệ
1. **Terminal 1 (Server + Log realtime):**
   ```bash
   # Trên WSL Ubuntu (chấp nhận cả LAN bằng 0.0.0.0)
   ./build/chess-server 0.0.0.0 5555 chess.db server.log
   ```
2. **Wireshark + Lua Dissector (`scripts/chess_dissector.lua`):**
   - Đã cài sẵn dissector tại `%APPDATA%\Wireshark\plugins\chess_dissector.lua` → Wireshark hiển thị thẳng cột **`CHESS-TCP`** (tách rõ 4-byte length + `type` + `request_id` + JSON) và **`CHESS-UDP`** (tách `room_id`, `seq`, `ply`, kích thước `≤1400B`).
   - **Nếu demo 1 máy (Server chạy trong WSL2):** chạy trực tiếp 1 lệnh PowerShell để live-stream từ card `lo` của WSL2 sang Wireshark Windows:
     ```powershell
     .\scripts\wireshark_wsl.ps1
     ```
   - **Nếu demo 2 máy qua LAN/Wi-Fi:** mở Wireshark chọn card Wi-Fi/Ethernet và đặt Display Filter: `chess_tcp || chess_udp || tcp.port == 5555 || udp.port == 5556`
3. **2 cửa sổ Desktop PySide6** (trên 2 máy hoặc 2 cửa sổ cạnh nhau):
   ```powershell
   python -m desktop.main
   ```
4. **DB Browser for SQLite** (hoặc terminal `sqlite3 chess.db`) + **Terminal 2** chạy script chứng minh tầng mạng.

### Trình tự Demo mượt trong 10 phút
| Bước | Thời lượng | Thao tác Demo | Bằng chứng cần chỉ cho thầy |
|---|---:|---|---|
| **B1** | 1.5 phút | **Đăng ký & Đăng nhập** 2 tài khoản (`Loc`, `Viet`) | Mở **SQLite** chỉ bảng `users`: `password_hash` đã băm PBKDF2 + salt; chỉ **Log Server** `RECV REGISTER/LOGIN` không hề lộ mật khẩu. |
| **B2** | 1.5 phút | **Lobby, Hàng đợi lời mời & Đồng hồ 10/20/30p**: gửi lời mời, đổi giờ 10 phút, nhận lời tạo phòng | Chỉ **Lobby** hiện Elo + trạng thái + `RTT TCP ms`; chỉ `ss -tulnp \| grep chess` hoặc `netstat -ano \| findstr "5555 5556"` (1 PID mở cả TCP :5555 & UDP :5556). |
| **B3** | 2.0 phút | **Chơi 1–1 & Xem trực tiếp qua UDP**: máy thứ 3 vào tab Live → `WATCH_JOIN`; 2 máy đi 4 nước Fool's Mate (`f2f3 e7e5 g2g4 d8h4#`) | Chỉ **Wireshark**: TCP 4-byte framing (`00 00 00 xx` + JSON) và gói **UDP :5556** (`UDP_HELLO`, `UDP_STATE ≤ 1400B`, `seq` tăng dần); chỉ hiệu ứng **vua đỏ**, badge **UDP Live · seq #**, biến động **Elo (+16/-16)** và **Replay slider + Xuất PGN**. |
| **B4** | 1.5 phút | **Tính năng nâng cao**: Đấu **AI** (chỉ log `AI_THREAD start/done` chứng minh `pthread`) + bấm **Gợi ý (`HINT`)** + thanh `eval_bar` + **Custom FEN** phong cấp / **Giải đấu Knockout** | Chỉ **Log Server** thấy AI chạy trên luồng nền song song không chặn client khác. |
| **B5** | 2.0 phút | **Chứng minh các ca không bấm được trên GUI** — chạy trực tiếp 1 lệnh: `python3 scripts/demo_network_proof.py --host 127.0.0.1 --port 5555 --db chess.db` | Cho thầy thấy trực tiếp trên terminal + Wireshark: **split frame 1 byte/lần**, **coalesced frame**, **ngắt riêng client gửi > 65536B**, **idempotency trùng `request_id`**, **chặn gian lận sai lượt/phạm luật**, **rớt mạng & `RESUME` 15s**. |
| **B6** | 1.5 phút | **Chịu tải server (cả lớp thử) & cấu hình phần cứng** — chạy `python3 tests/stress_test.py --clients 64` | Chỉ số liệu thật: **64 client đồng thời** (20 phòng PvP + 16 UDP spectator + 4 giải đấu + 4 client độ trễ cao), `avg RTT 32ms / p95 55.5ms`, `Peak RSS 9.6 MB`, giới hạn `MAX_CLIENTS=128 / MAX_ROOMS=64` trên máy 12 cores / 7.6 GB RAM. |

### Lệnh SQLite kiểm tra nhanh lúc demo
```bash
sqlite3 -header -column chess.db "SELECT id, username, substr(password_hash,1,36)||'...' AS hash, elo, wins, losses FROM users LIMIT 10;"
sqlite3 -header -column chess.db "SELECT id, white, black, mode, time_control, result, reason FROM games ORDER BY id DESC LIMIT 5;"
sqlite3 -header -column chess.db "SELECT game_id, ply, uci, san, eval_cp FROM moves ORDER BY game_id DESC, ply ASC LIMIT 10;"
```

---

## 4. Bộ Câu hỏi Vấn đáp Dự kiến & Vị trí Mở Code Nhanh

### A. Đinh Ngọc Khánh (TCP Server `poll()`, Auth/OpenSSL, Reconnect 15s, Invite Queue, Logging, Stress-test)
1. **Tại sao chọn `poll()` đơn luồng cho I/O mạng thay vì tạo 1 thread cho mỗi client?**
   - *Trả lời:* Tránh overhead tạo hàng chục thread và tránh race condition/deadlock trên dữ liệu dùng chung (`clients[]`, `rooms[]`, `lobby`). Với `O_NONBLOCK` + `Stream` out-buffer + `POLLOUT`, 1 client mạng chậm không thể chặn toàn server; nếu buffer tràn `256 KB` thì server tự ngắt riêng slow client đó.
   - *Mở code:* `server/main.c` (`main` → vòng lặp `while (running)` + `net_poll`).
2. **Xử lý rớt mạng giữa trận như thế nào? Chống kẻ khác chiếm tên lúc rớt mạng ra sao?**
   - *Trả lời:* Khi đăng nhập/HELLO thành công, server sinh `session_token` 64-hex bằng OpenSSL `RAND_bytes`. Khi rớt TCP giữa trận, `disconnect_client()` giữ phòng trong `15s` (`disconnect_at[side]`), đồng thời `auth_name_in_grace()` chặn mọi người khác dùng `HELLO` chiếm tên đó. Người chơi gửi `RESUME` kèm token hợp lệ trong 15s sẽ được gán lại slot và nhận ngay `STATE` mới nhất; quá 15s `match_tick()` xử thua `disconnect`.
   - *Mở code:* `server/auth.c`, `server/main.c` (`disconnect_client`), `server/match.c` (`match_tick`).
3. **Mật khẩu được bảo vệ thế nào?**
   - *Trả lời:* Băm bằng **OpenSSL `PKCS5_PBKDF2_HMAC` (SHA-256)** với salt ngẫu nhiên 16 byte lưu trong SQLite (`server/crypto.c`), so sánh constant-time, và log server (`server/log.c`, `server/main.c`) tuyệt đối không ghi password hay token.
4. **Hàng đợi nhiều lời mời hoạt động thế nào khi có nhiều người cùng thách đấu 1 người?**
   - *Trả lời:* Mỗi `Client` có mảng `invites[8]`, mỗi lời mời có `invite_id` tăng dần, `queue_pos` và `created_at` (hết hạn sau 30s). Người bị thách đấu chọn `ACCEPT` theo `invite_id`; khi chấp nhận 1 lời mời, server tự đóng tất cả lời mời còn lại bằng `INVITE_CLOSED (accepted_other)`.
   - *Mở code:* `server/app.h` (`InviteItem`), `server/main.c` (`CHALLENGE`, `ACCEPT`/`DECLINE`).

### B. Tạ Hoàng Việt (Framing TCP, Giao thức & Ngoại lệ, Luật FIDE, SQLite, Elo, AI `pthread`, Tournament)
1. **Tại sao phải thêm header 4-byte độ dài trước JSON trên TCP? `htonl`/`ntohl` dùng để làm gì?**
   - *Trả lời:* TCP là luồng byte liên tục không bảo toàn ranh giới gói tin — 1 lần `recv()` có thể nhận nửa gói (split) hoặc 2–3 gói dính nhau (coalesced). Header 4-byte `uint32` cho biết chính xác độ dài payload JSON; dùng `htonl`/`ntohl` để chuyển sang **network byte order (big-endian)** đảm bảo tương thích giữa các kiến trúc CPU khác endianness.
   - *Mở code:* `common/protocol.c` (`stream_feed`, `stream_next`, `stream_queue`, `stream_flush`).
2. **Xử lý lỗi & ngoại lệ ở tầng giao thức và tầng nghiệp vụ khác nhau ra sao?**
   - *Trả lời:* Lỗi tầng khung/giao thức (độ dài `0` hoặc `> 65536B`, JSON sai cú pháp, tràn buffer) → **đóng kết nối ngay** chỉ với client vi phạm. Lỗi nghiệp vụ (`ILLEGAL_MOVE`, `NOT_YOUR_TURN`, `BAD_ROOM`, `GAME_PAUSED`...) → trả `ERROR` kèm `code` và `request_id`, **giữ nguyên kết nối** để người dùng chơi tiếp.
   - *Mở code:* `common/protocol.c`, `server/main.c`, `server/match.c`.
3. **Làm sao đảm bảo đồng nhất giữa RAM và SQLite khi xảy ra lỗi ghi đĩa hoặc gửi đúp lệnh?**
   - *Trả lời:* Áp dụng **Copy-then-Commit**: thử `chess_move(&next, ...)` trên bản sao → ghi DB trong 1 **SQLite transaction** (`storage_move_ex`) → ghi thành công mới gán `room->chess = next` và phát `STATE`. Chống gửi đúp bằng `last_game_req_id` (Idempotency).
   - *Mở code:* `server/match.c` (`commit_room_move`), `server/storage.c`.
4. **AI chạy song song kiểu gì để không làm treo server?**
   - *Trả lời:* Khi đến lượt AI, `perform_ai_turn()` sao chép struct `Chess` độc lập và tạo **luồng nền `pthread`** (`ai_worker_main`) chỉ chạy Alpha-Beta (không đụng socket/DB). Tính xong, worker khóa `pthread_mutex_t` ghi vào `g_ai_results[]`, event loop chính thu kết quả ở `match_tick()` và commit an toàn.
   - *Mở code:* `server/match.c` (`ai_worker_main`, `poll_ai_results`, `perform_ai_turn`), `server/ai.c`.

### C. Nguyễn Sĩ Lộc (UDP Spectator đầu–cuối, `net_worker.c`, Bridge C–Qt, Giao diện PySide6 & GTK 4)
1. **Kênh UDP cho khách xem hoạt động thế nào? Tại sao dùng UDP thay vì TCP và xử lý mất/đảo gói ra sao?**
   - *Trả lời:* Khán giả có thể rất đông và chỉ cần trạng thái bàn cờ mới nhất (không cần truyền lại nước đi cũ nếu rớt 1 gói), nên UDP giúp giảm độ trễ và tải server. Quy trình: khách gửi `WATCH_JOIN` (TCP) lấy `token` + `udp_port` + trạng thái đầu → gửi `UDP_HELLO` (UDP) định kỳ 5s (keep-alive; server tự xóa sau 15s im lặng) → nhận `UDP_STATE` kích thước `≤ 1400 byte` (tránh phân mảnh MTU). Client kiểm tra `seq <= last_seq` để bỏ qua gói đến muộn/đảo thứ tự.
   - *Mở code:* `server/udp.c`, `client/net_worker.c`.
2. **Tại sao luồng GUI không gọi `recv()` trực tiếp? Giao tiếp giữa PySide6 và C socket diễn ra như thế nào?**
   - *Trả lời:* Gọi `recv()` trên luồng GUI sẽ làm đơ cửa sổ. Trong GTK 4, `client/net_worker.c` chạy ở luồng nền dùng `net_poll()` theo dõi đồng thời cả socket TCP và UDP, trao đổi JSON với GUI qua `GAsyncQueue`. Ở giao diện PySide6 (`desktop/`), Qt nói chuyện bất đồng bộ qua `QProcess` với tiến trình C `build/chess-bridge` (bọc đúng `client/net_worker.c`), nên **100% socket mạng vẫn là C thuần**.
   - *Mở code:* `client/net_worker.c`, `client/bridge.c`, `desktop/core/transport.py`, `desktop/main.py`.
3. **Đồng hồ, nước đi hợp lệ và hiệu ứng bàn cờ ở client hoạt động ra sao để tránh gian lận?**
   - *Trả lời:* Client chỉ gửi yêu cầu `LEGAL_MOVES` / `MOVE` lên server; chỉ khi nhận `STATE` xác nhận từ server thì bàn cờ mới cập nhật và chạy animation. Đồng hồ ở client chỉ đếm ngược hiển thị mượt theo mốc `white_time_ms` / `black_time_ms` server gửi xuống; hết giờ thực tế do server phán quyết.
   - *Mở code:* `desktop/views/match_view.py`, `desktop/widgets/board_2d.py`.
