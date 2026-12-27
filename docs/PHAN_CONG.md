# Phân công hoàn thiện v1.0 & Bảo vệ BTL Lập trình mạng

Tài liệu này đồng bộ phân công sở hữu module, điểm quy đổi (**`41 / 41đ`**, khớp 100% giữa `docs/BAO_VE.md`, `Thực hành lập trình mạng.xlsx`, Google Sheet `BTL_Nhom1_BoSung`, Google Doc `ChiTietCongViec_BTL_Nhom1` và `Kịch bản bảo vệ LTM`).

Mỗi thành viên nắm trọn **1 trụ cột Lập trình mạng độc lập**:
- **Đinh Ngọc Khánh (`14đ`):** TCP Server `poll()` non-blocking 128 clients, slow client, Heartbeat `PING_PROBE`, Auth PBKDF2/Reconnect 15s, Log 2 chiều, Ghép trận Elo, Stress-test 64 client & Web Gateway.
- **Tạ Hoàng Việt (`14đ`):** TCP Framing 4-byte (`htonl`/`ntohl`, tách/gộp gói, lỗi 2 tầng), Authoritative Server Copy-then-Commit, Luật FIDE & SQLite 6 bảng, Elo K-động `32/24/16` + 5 bậc Rank, **AI Alpha-Beta `pthread` + `mutex`** & Custom FEN.
- **Nguyễn Sĩ Lộc (`13đ`):** Đồng bộ trận `MOVE`/`STATE`/Idempotency, PGN, Điều khiển ván & Rematch, **Kênh UDP Spectator đầu–cuối (`≤1400B`, `seq`) + Wireshark Lua Dissector**, Giải đấu Knockout, Đồng hồ, Chat 2 kênh, Client C `net_worker.c`/`bridge.c`, Giao diện Kaio PySide6 + Âm thanh + GTK 4.

---

## 1. Bảng phân công bảo vệ (21 dòng — 41 điểm, 100% *Demo và vấn đáp*)

| STT | Tính năng | Điểm | Thành viên | File nguồn chính |
|---:|---|---:|---|---|
| 1 | Xử lý truyền dòng TCP (framing 4B big-endian, tách/gộp gói, partial send/recv) | 2đ | **Tạ Hoàng Việt** | `common/protocol.c/.h` |
| 2 | Cơ chế vào/ra socket server (`poll()` non-blocking 128 clients, RTT, Heartbeat) | 2đ | **Đinh Ngọc Khánh** | `common/net.c`, `server/main.c` |
| 3 | Đăng ký và quản lý tài khoản (OpenSSL PBKDF2-HMAC-SHA256 + salt) | 2đ | **Đinh Ngọc Khánh** | `server/auth.c`, `server/crypto.c` |
| 4 | Đăng nhập, quản lý phiên & khôi phục kết nối (token 64-hex, grace 15s) | 2đ | **Đinh Ngọc Khánh** | `server/auth.c`, `server/main.c` |
| 5 | Danh sách người chơi sẵn sàng (Lobby snapshot, Elo, trạng thái, RTT) | 2đ | **Đinh Ngọc Khánh** | `server/main.c`, `desktop/views/lobby_view.py` |
| 6 | Chuyển lời thách đấu (hàng đợi 8 lời mời theo `#queue_pos`, hết hạn 30s) | 2đ | **Đinh Ngọc Khánh** | `server/app.h`, `server/main.c` |
| 7 | Từ chối / Nhận lời thách đấu (chọn đối thủ theo `invite_id`) | 1đ | **Đinh Ngọc Khánh** | `server/main.c` |
| 8 | Chuyển nước đi & đồng bộ trận đấu 1–1 (`MOVE`/`STATE`, Idempotency) | 2đ | **Nguyễn Sĩ Lộc** | `server/match.c`, `client/net_worker.c` |
| 9 | Kiểm tra tính hợp lệ nước đi (luật FIDE: nhập thành, en passant, phong cấp) | 3đ | **Tạ Hoàng Việt** | `server/chess.c/.h`, `tests/test_core.c` |
| 10 | Xác định kết quả ván cờ (chiếu hết, stalemate, lặp 3 lần, 50 nước, thiếu quân, timeout, disconnect) | 1đ | **Tạ Hoàng Việt** | `server/chess.c`, `server/match.c` |
| 11 | Ghi log hoạt động realtime 2 chiều (`RECV`/`SEND` + byte, `WARN/ERROR`, ẩn password/token) | 1đ | **Đinh Ngọc Khánh** | `server/log.c`, `server/main.c` |
| 12 | Chuyển kết quả và biên bản ván cờ (`GAME_OVER`, biến động Elo, xuất PGN) | 2đ | **Nguyễn Sĩ Lộc** | `server/match.c`, `desktop/main.py` |
| 13 | Lưu thông tin ván đấu, thống kê & phát lại (SQLite 6 bảng, Replay slider) | 2đ | **Tạ Hoàng Việt** | `server/storage.c/.h`, `desktop/main.py` |
| 14 | Hệ thống tính điểm Elo (K-động `32/24/16`, 5 bậc Rank, `elo_history`, BXH, Biểu đồ) | 3đ | **Tạ Hoàng Việt** | `server/rating.c/.h`, `desktop/widgets/elo_chart.py` |
| 15 | Xin ngừng ván cờ / tạm dừng / mời hòa (`RESIGN`, `PAUSE`/`RESUME`, `DRAW_*`) | 1đ | **Nguyễn Sĩ Lộc** | `server/match.c`, `desktop/views/match_view.py` |
| 16 | Xin đấu lại người chơi vừa chơi (`REMATCH` tự đổi màu, giữ cấu hình giờ) | 1đ | **Nguyễn Sĩ Lộc** | `server/match.c`, `desktop/main.py` |
| 17a | Nâng cao: Kênh UDP Spectator (`≤1400B`, `seq`, `UDP_HELLO`) + Wireshark Lua Dissector | 2đ | **Nguyễn Sĩ Lộc** | `server/udp.c`, `client/net_worker.c`, `scripts/chess_dissector.lua` |
| 17b | Nâng cao: Giải đấu Knockout + Đồng hồ `1/3+2/10/20/30p` + Chat 2 kênh + Nhạc nền/5 SFX | 2đ | **Nguyễn Sĩ Lộc** | `server/tournament.c`, `server/clock.c`, `desktop/core/audio_manager.py` |
| 17c | Nâng cao: AI Alpha-Beta `pthread` + Hint + `EvalBar` + Custom FEN & Validate thế cờ | 3đ | **Tạ Hoàng Việt** | `server/ai.c`, `server/match.c`, `server/chess.c`, `desktop/widgets/eval_bar.py` |
| 17d | Nâng cao: Ghép trận Elo + Chịu tải 128 clients (`stress 64`) + Heartbeat `PING_PROBE` + Web Gateway | 2đ | **Đinh Ngọc Khánh** | `server/matchmake.c`, `server/main.c`, `tests/stress_test.py`, `web_gateway/` |
| 18 | Giao diện đồ họa (Kaio Desktop PySide6 Light/Dark + SVG + C bridge + GTK 4 thuần C) | 3đ | **Nguyễn Sĩ Lộc** | `desktop/*`, `client/bridge.c`, `client/*` |

**Tổng điểm:** Khánh **`14đ`** (`12` CB + `2` NC) · Việt **`14đ`** (`11` CB + `3` NC) · Lộc **`13đ`** (`9` CB + `4` NC) · **Tổng = `41 / 41đ`**.

---

## 2. Ánh xạ 26 hạng mục chi tiết (`BTL_Nhom1_BoSung` & `ChiTietCongViec_BTL_Nhom1` — `41,0đ`)

| Thành viên | Số mục | Điểm | Danh sách STT (`điểm`) | Module sở hữu chính |
|---|---:|---:|---|---|
| **Đinh Ngọc Khánh** | 8 mục | **14,0đ** | `1` (3,5) · `2` (1) · `3` (2,5) · `4` (1,5) · `5` (2) · `6` (1) · `9` (1,5) · `15` (1) | `common/net.c/.h`, `server/main.c`, `server/app.h`, `server/log.c/.h`, `server/auth.c/.h`, `server/crypto.c/.h`, `server/matchmake.c/.h`, `tests/stress_test.py`, `web_gateway/` |
| **Tạ Hoàng Việt** | 8 mục | **14,0đ** | `10` (3,5) · `11` (2,5) · `12` (1,5) · `13` (2) · `14` (1) · `16` (2) · `18` (1) · `19` (0,5) | `common/protocol.c/.h`, `docs/GIAO_THUC.md`, `server/chess.c/.h`, `server/storage.c/.h`, `server/rating.c/.h`, `server/ai.c/.h`, `desktop/widgets/elo_chart.py`, `desktop/widgets/eval_bar.py`, `tests/test_core.c`, `scripts/demo_network_proof.py` |
| **Nguyễn Sĩ Lộc** | 10 mục | **13,0đ** | `7` (2) · `8` (1) · `17` (1) · `20` (2) · `21` (2) · `22` (1) · `23` (1) · `24` (1) · `25` (1) · `26` (1) | `server/udp.c/.h`, `server/tournament.c/.h`, `server/clock.c/.h`, `client/net_worker.c`, `client/bridge.c/.h`, `client/*`, `desktop/*`, `scripts/chess_dissector.lua`, `scripts/wireshark_wsl.ps1`, `tests/test_desktop.py`, `tests/test_gui.c` |

> **File dùng chung:** `server/match.c` (Khánh: reconnect 15s; Việt: Copy-then-Commit, AI `pthread`, API Profile/History/Replay; Lộc: đồng bộ `MOVE`/`STATE`, điều khiển ván, `REMATCH`, `EXPORT_PGN`), `tests/integration.py`, `Makefile`, `scripts/build.py`.

---

## 3. Quy tắc phối hợp & kiểm thử bắt buộc
- `docs/GIAO_THUC.md` và `server/app.h` là hợp đồng tích hợp chung; mọi thay đổi tên lệnh/trường JSON phải cập nhật đồng thời giao thức và test.
- Trước khi bảo vệ hoặc merge: chạy sạch `make clean && make all && make test && make integration && make stress-test` (và `tests/test_desktop.py` khi sửa giao diện PySide6).
