# Phân công hoàn thiện v1.0 & Bảo vệ BTL Lập trình mạng

Tài liệu này đồng bộ phân công sở hữu module, điểm quy đổi (**`40,5 / 41đ`**, **3 thành viên bằng điểm tuyệt đối `13,5 / 13,5 / 13,5`**, chuẩn 100% trần từng dòng khung Đề tài 4 trong `ThongTin_BTL.pdf`, khớp đồng bộ giữa `docs/BAO_VE.md`, `Thực hành lập trình mạng.xlsx` *(bản lưu ngoài Git trên Google Drive/local)*, Google Sheet `BTL_Nhom1_BoSung`, Google Doc `ChiTietCongViec_BTL_Nhom1` và `Kịch bản bảo vệ LTM`).

Mỗi thành viên nắm trọn **1 trụ cột Lập trình mạng độc lập**:
- **Đinh Ngọc Khánh (`13,5đ`):** TCP Server `poll()` non-blocking 128 clients, DNS `getaddrinfo`/Winsock, slow client, Heartbeat `PING_PROBE`, Auth PBKDF2/Reconnect 15s, Log 2 chiều, Chịu tải 64 client, `SERVER_STATS`, Web Gateway & Cloudflare Public Demo.
- **Tạ Hoàng Việt (`13,5đ`):** TCP Framing 4-byte (`htonl`/`ntohl`, tách/gộp gói, lỗi 2 tầng), Authoritative Server Copy-then-Commit, Luật FIDE & SQLite 6 bảng, Elo K-động `32/24/16` + 5 bậc Rank, **Ghép trận theo Elo (`matchmake.c`)**, **AI Alpha-Beta `pthread` + `mutex`** & Custom FEN.
- **Nguyễn Sĩ Lộc (`13,5đ`):** Đồng bộ trận `MOVE`/`STATE`/Idempotency, PGN, Điều khiển ván & Rematch, **Kênh UDP Spectator đầu–cuối (`≤1400B`, `seq`, `LIST_ROOMS`) + Wireshark Lua Dissector**, Giải đấu Knockout (`TOURNAMENT_LIST_DATA`), Đồng hồ, Chat 2 kênh, Client C `net_worker.c`/`bridge.c`, Giao diện CheckNet PySide6 (VI/EN, animation 2D, `LEGAL_MOVES` highlight) + Âm thanh + GTK 4.

---

## 1. Bảng phân công bảo vệ (23 dòng STT — `40,5 / 41đ`, 100% *Demo và vấn đáp*)

| STT | Tính năng | Khung PDF | Điểm | Thành viên | File nguồn chính |
|---:|---|---:|---:|---|---|
| 1 | Xử lý truyền dòng TCP (framing 4B big-endian, tách/gộp gói, partial send/recv) | 1đ | 1đ | **Tạ Hoàng Việt** | `common/protocol.c/.h` |
| 2 | Cơ chế vào/ra socket server (`poll()` non-blocking 128 clients, DNS `getaddrinfo`, Winsock, RTT) | 2đ | 2đ | **Đinh Ngọc Khánh** | `common/net.c/.h`, `server/main.c` |
| 3 | Đăng ký và quản lý tài khoản (OpenSSL PBKDF2-HMAC-SHA256 + salt) | 2đ | 2đ | **Đinh Ngọc Khánh** | `server/auth.c/.h`, `server/crypto.c/.h` |
| 4 | Đăng nhập, quản lý phiên & khôi phục kết nối (token 64-hex, grace 15s) | 2đ | 2đ | **Đinh Ngọc Khánh** | `server/auth.c/.h`, `server/main.c` |
| 5 | Danh sách người chơi sẵn sàng (Lobby snapshot, Elo, trạng thái, RTT) | 2đ | 2đ | **Đinh Ngọc Khánh** | `server/main.c`, `desktop/views/lobby_view.py` |
| 6 | Chuyển lời thách đấu (hàng đợi 8 lời mời theo `#queue_pos`, hết hạn 30s) | 2đ | 2đ | **Đinh Ngọc Khánh** | `server/app.h`, `server/main.c` |
| 7 | Từ chối / Nhận lời thách đấu (chọn đối thủ theo `invite_id`) | 1đ | 1đ | **Đinh Ngọc Khánh** | `server/main.c` |
| 8 | Chuyển nước đi & đồng bộ trận đấu 1–1 (`MOVE`/`STATE`, Idempotency) | 2đ | 2đ | **Nguyễn Sĩ Lộc** | `server/match.c`, `client/net_worker.c` |
| 9 | Kiểm tra tính hợp lệ nước đi (luật FIDE: nhập thành, en passant, phong cấp, `LEGAL_MOVES`) | 1–3đ | 2,5đ | **Tạ Hoàng Việt** | `server/chess.c/.h`, `tests/test_core.c` |
| 10 | Xác định kết quả ván cờ (chiếu hết, stalemate, lặp 3 lần, 50 nước, thiếu quân, timeout, disconnect) | 1đ | 1đ | **Tạ Hoàng Việt** | `server/chess.c/.h`, `server/match.c` |
| 11 | Ghi log hoạt động realtime 2 chiều (`RECV`/`SEND` + byte, `WARN/ERROR`, ẩn password/token) | 1đ | 1đ | **Đinh Ngọc Khánh** | `server/log.c/.h`, `server/main.c` |
| 12 | Chuyển kết quả và biên bản ván cờ (`GAME_OVER`, biến động Elo, xuất PGN) | 2đ | 2đ | **Nguyễn Sĩ Lộc** | `server/match.c`, `desktop/main.py` |
| 13 | Lưu thông tin ván đấu, thống kê & phát lại (SQLite 6 bảng, Replay slider) | 2đ | 2đ | **Tạ Hoàng Việt** | `server/storage.c/.h`, `desktop/main.py` |
| 14 | Hệ thống tính điểm Elo (K-động `32/24/16`, 5 bậc Rank, `elo_history`, BXH, Biểu đồ `elo_chart.py`) | 1–3đ | 3đ | **Tạ Hoàng Việt** | `server/rating.c/.h`, `desktop/widgets/elo_chart.py` |
| 15 | Xin ngừng ván cờ / tạm dừng / mời hòa (`RESIGN`, `PAUSE`/`RESUME`, `DRAW_*`) | 1đ | 1đ | **Nguyễn Sĩ Lộc** | `server/match.c`, `desktop/views/match_view.py` |
| 16 | Xin đấu lại người chơi vừa chơi (`REMATCH` tự đổi màu, giữ cấu hình giờ) | 1đ | 1đ | **Nguyễn Sĩ Lộc** | `server/match.c`, `desktop/main.py` |
| 17a | Nâng cao: Kênh UDP Spectator (`≤1400B`, `seq`, `UDP_HELLO`, `LIST_ROOMS`) + Wireshark Lua Dissector | *(thuộc 17)* | 2đ | **Nguyễn Sĩ Lộc** | `server/udp.c/.h`, `client/net_worker.c`, `scripts/chess_dissector.lua`, `scripts/wireshark_wsl.ps1` |
| 17b | Nâng cao: Giải đấu Knockout (`TOURNAMENT_LIST_DATA`) + Đồng hồ `1/3+2/10/20/30p` + Chat 2 kênh + Nhạc nền/5 SFX | *(thuộc 17)* | 2,5đ | **Nguyễn Sĩ Lộc** | `server/tournament.c/.h`, `server/clock.c/.h`, `desktop/core/audio_manager.py` |
| 17c | Nâng cao: AI Alpha-Beta `pthread` + Hint + `EvalBar` | *(thuộc 17)* | 2đ | **Tạ Hoàng Việt** | `server/ai.c/.h`, `server/match.c`, `desktop/widgets/eval_bar.py` |
| 17d | Nâng cao: Tự thiết lập thế cờ (Custom FEN & kiểm tra hợp lệ vị trí 2 vua) | *(thuộc 17)* | 1đ | **Tạ Hoàng Việt** | `server/chess.c/.h`, `server/match.c` |
| 17e | Nâng cao: Ghép trận theo trình độ Elo (mở rộng biên độ `100→400` theo thời gian chờ) | *(thuộc 17)* | 1đ | **Tạ Hoàng Việt** | `server/matchmake.c/.h`, `server/main.c` |
| 17f | Nâng cao: Chịu tải 128 clients (`stress 64`) + Heartbeat `PING_PROBE` + `SERVER_STATS` + Web Gateway & Cloudflare Public Demo | *(thuộc 17)* | 1,5đ | **Đinh Ngọc Khánh** | `server/main.c`, `tests/stress_test.py`, `web_gateway/`, `scripts/start_public_demo.ps1`, `scripts/start_public_demo.sh` |
| 18 | Giao diện đồ họa (CheckNet Desktop PySide6 Light/Dark + SVG + song ngữ VI/EN + animation 2D + `LEGAL_MOVES` highlight + C bridge + GTK 4 thuần C + bộ test GUI) | 3đ | 3đ | **Nguyễn Sĩ Lộc** | `desktop/*`, `client/bridge.c/.h`, `client/i18n.c/.h`, `client/*`, `scripts/run_desktop.py`, `tests/test_desktop.py`, `tests/test_gui.c`, `tests/gui_smoke.py` |

**Tổng điểm:** Khánh **`13,5đ`** (`12` CB + `1,5` NC) · Việt **`13,5đ`** (`9,5` CB + `4` NC) · Lộc **`13,5đ`** (`9` CB + `4,5` NC) · **Tổng = `40,5 / 41đ`** (**Mục 17 = `10,0đ`**, **Mục 18 = `3,0đ`**).

---

## 2. Ánh xạ 26 hạng mục chi tiết (`BTL_Nhom1_BoSung` & `ChiTietCongViec_BTL_Nhom1` — `40,5đ`)

| Thành viên | Số mục | Điểm | Danh sách STT (`điểm`) | Module sở hữu chính |
|---|---:|---:|---|---|
| **Đinh Ngọc Khánh** | 7 mục | **13,5đ** | `1` (3,5) · `2` (1) · `3` (2,5) · `4` (1,5) · `5` (2) · `6` (1) · `9` (2,0) | `common/net.c/.h`, `server/main.c`, `server/app.h`, `server/log.c/.h`, `server/auth.c/.h`, `server/crypto.c/.h`, `tests/stress_test.py`, `web_gateway/`, `scripts/start_public_demo.*` |
| **Tạ Hoàng Việt** | 9 mục | **13,5đ** | `10` (2,5) · `11` (2,0) · `12` (1,5) · `13` (2) · `14` (1) · `15` (1) · `16` (2) · `18` (1) · `19` (0,5) | `common/protocol.c/.h`, `docs/GIAO_THUC.md`, `server/chess.c/.h`, `server/storage.c/.h`, `server/rating.c/.h`, `server/matchmake.c/.h`, `server/ai.c/.h`, `desktop/widgets/elo_chart.py`, `desktop/widgets/eval_bar.py`, `tests/test_core.c` |
| **Nguyễn Sĩ Lộc** | 10 mục | **13,5đ** | `7` (2) · `8` (1,5) · `17` (1) · `20` (2) · `21` (2) · `22` (1) · `23` (1) · `24` (1) · `25` (1) · `26` (1) | `server/udp.c/.h`, `server/tournament.c/.h`, `server/clock.c/.h`, `client/net_worker.c`, `client/bridge.c/.h`, `client/i18n.c/.h`, `client/*`, `desktop/*`, `scripts/chess_dissector.lua`, `scripts/wireshark_wsl.ps1`, `scripts/run_desktop.py`, `tests/test_desktop.py`, `tests/test_gui.c`, `tests/gui_smoke.py` |

---

## 3. File & Hạ tầng dùng chung
- **`server/match.c`:** Khánh (reconnect grace 15s); Việt (Copy-then-Commit SQLite, AI `pthread` + `HINT` + `eval_cp`, Custom FEN, API `PROFILE`/`LEADERBOARD`/`HISTORY`/`REPLAY`, kết quả ván cờ); Lộc (đồng bộ `MOVE`/`STATE`/Idempotency, `GAME_OVER`, `EXPORT_PGN`, điều khiển ván, `CHAT` 2 kênh, phát `UDP_STATE`).
- **`server/app.h`, `desktop/main.py` & `docs/GIAO_THUC.md`:** Dùng chung cho cả nhóm (giao diện Hồ sơ/BXH/Replay/AI/FEN gọi API của Việt, khung chính của Lộc).
- **Build, CI & Kiểm thử tích hợp:** `Makefile`, `scripts/build.py`, `.github/workflows/ci.yml`, `tests/integration.py`, `scripts/demo_network_proof.py` *(Việt: Ca 1, 4, 6; Khánh: Ca 2, 3, 5, 7)*.

---

## 4. Quy tắc phối hợp & kiểm thử bắt buộc
- `docs/GIAO_THUC.md` và `server/app.h` là hợp đồng tích hợp chung; mọi thay đổi tên lệnh/trường JSON phải cập nhật đồng thời giao thức và test.
- Trước khi bảo vệ hoặc merge: chạy sạch `make clean && make all && make test && make integration && python3 tests/regression_astra.py && make stress-test` (và `tests/test_desktop.py` khi sửa giao diện PySide6).
