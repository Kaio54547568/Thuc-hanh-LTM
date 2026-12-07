# Phân công v1.0 và cân bằng khối lượng Lập trình mạng

Tài liệu này chốt phân công sở hữu module, điểm quy đổi (`13,5đ/thành viên`, tổng `40,5đ`) và trọng tâm vấn đáp môn **Lập trình mạng** cho bản hoàn thiện **v1.0** (`commit 36475ca`).
Mỗi thành viên vừa có phần việc cốt lõi vừa phụ trách trực tiếp một mảng lập trình mạng đầu–cuối để đảm bảo cân bằng khi kiểm thử và bảo vệ đồ án.

---

## Tổng quan phân bổ (26 mục — 40,5 điểm)

| Thành viên | Số mục | Tổng điểm | Trọng tâm Lập trình mạng phụ trách | Tài liệu chi tiết |
|---|---:|---:|---|---|
| **Đinh Ngọc Khánh** | 9 mục (`1–6, 9, 15, 17`) | **13,5đ** | TCP Server & Event Loop `poll()`, RTT `PING`/`PONG`, OpenSSL Auth + Reconnect 15s, Lobby/Invite Queue, Matchmaking, Clock & Stress-test 24+ client | Tab `t.0` trên `ChiTietCongViec_BTL_Nhom1` |
| **Tạ Hoàng Việt** | 9 mục (`8, 10–14, 16, 18–19`) | **13,5đ** | Giao thức TCP/UDP v1.0 (`docs/GIAO_THUC.md`), Framing 4-byte & `Stream` partial send/recv, Idempotency, Kiểm thử mạng `integration.py`, Luật FIDE, SQLite 6 bảng, Elo/Replay, AI Engine & Giải đấu Knockout | Tab `t.x77kbym0kfbk` trên `ChiTietCongViec_BTL_Nhom1` |
| **Nguyễn Sĩ Lộc** | 8 mục (`7, 20–26`) | **13,5đ** | Kênh **UDP Spectator đầu–cuối** (`server/udp.*` + UDP client keep-alive/chống đảo gói `seq`), luồng `network_worker` (`poll()` 2 socket TCP+UDP, `GAsyncQueue`) & Toàn bộ GTK 4 UI (animation 60fps, song ngữ `VI`/`EN`, Replay, Tourney) | Tab `t.g9ix2unbvwpl` trên `ChiTietCongViec_BTL_Nhom1` |

---

## Chi tiết sở hữu module & nội dung cần giải thích khi vấn đáp

### 1. Đinh Ngọc Khánh — TCP Server, Xác thực, Đồng hồ & Chịu tải (`13,5đ`)
- **Module sở hữu:** `common/net.c/.h`, `server/main.c`, `server/log.c/.h`, `server/auth.c/.h`, `server/crypto.c/.h`, `server/matchmake.c/.h`, `server/clock.c/.h`, `tests/stress_test.py`.
- **Các mục phụ trách:** `1` (TCP server & RTT `3,5đ`), `2` (Logging `1,0đ`), `3` (OpenSSL Auth/Session/Reconnect 15s `2,5đ`), `4` (Lobby `1,0đ`), `5` (Invite Queue 8 slot `1,5đ`), `6` (Quản lý phòng `1,0đ`), `9` (Stress-test & `SERVER_STATS` `1,5đ`), `15` (Matchmaking `0,5đ`), `17` (Chess Clock `1,0đ`).
- **Trọng tâm giải thích:** vòng lặp `poll()`/`WSAPoll()` non-blocking, đo RTT qua `PING`/`PONG`, tránh slow-client chặn server, PBKDF2-HMAC-SHA256 & `session_token` khôi phục ván trong grace 15 giây, số liệu tải `24 client · avg RTT 13,2ms · p95 17,4ms`.

### 2. Tạ Hoàng Việt — Giao thức, Framing, Dữ liệu, AI & Giải đấu (`13,5đ`)
- **Module sở hữu:** `common/protocol.c/.h`, `docs/GIAO_THUC.md`, `server/chess.c/.h`, `server/storage.c/.h`, `server/rating.c/.h`, `server/ai.c/.h`, `server/tournament.c/.h`, `server/match.c`, `tests/test_core.c`, `tests/integration.py`.
- **Các mục phụ trách:** `10` (Giao thức v1.0 & ngoại lệ `3,5đ`), `11` (Luật FIDE & điều khiển ván `2,5đ`), `12` (SQLite 6 bảng `1,5đ`), `13` (Elo & BXH `1,0đ`), `14` (API Hồ sơ/Lịch sử/Replay/PGN `1,0đ`), `16` (AI Alpha-Beta `2,0đ`), `8` (Tournament Server Knockout `1,0đ`), `18` (FEN/PGN `0,5đ`), `19` (`HINT` & `eval_cp` `0,5đ`).
- **Trọng tâm giải thích:** vì sao TCP là dòng byte cần header 4-byte `htonl`/`ntohl` và `Stream` xử lý partial `send`/`recv`; idempotency theo `request_id`; copy-then-commit SQLite transaction trước khi phát `STATE`; cây nhánh đấu Knockout & AI Alpha-Beta.

### 3. Nguyễn Sĩ Lộc — Kênh UDP Spectator đầu–cuối & GTK 4 Client (`13,5đ`)
- **Module sở hữu:** `server/udp.c/.h`, toàn bộ thư mục `client/` (`client/app.h`, `client/main.c`, `client/net_worker.c`, `client/i18n.c/.h`, `client/ui_board.c`, `client/ui_lobby.c`, `client/ui_replay.c`, `client/ui_tournament.c`), `tests/test_gui.c`.
- **Các mục phụ trách:** `7` (UDP Spectator Server `1,5đ`), `20` (GTK 4 đa màn hình + Animation + `VI`/`EN` `2,5đ`), `21` (Đồng bộ mạng client & độ trễ `2,5đ`), `22` (UI Xem trực tiếp UDP & Chat khán giả `1,5đ`), `23` (Chat trận & điều khiển ván `1,0đ`), `24` (Hồ sơ/BXH/Replay Cairo `1,5đ`), `25` (UI AI/FEN/PGN `1,5đ`), `26` (UI Giải đấu Knockout/Clock/Eval `1,5đ`).
- **Trọng tâm giải thích:** thiết kế gói `UDP_STATE` `<= 1400B` tránh phân mảnh IP, cơ chế bắt tay `WATCH_JOIN` → `UDP_HELLO` keep-alive 5s/timeout 15s và lọc `seq` chống gói đến trước/trùng; luồng `network_worker` dùng `net_poll()` 2 socket TCP+UDP và giao tiếp luồng GTK an toàn qua `GAsyncQueue`.

---

## Quy tắc phối hợp & kiểm thử bắt buộc
- `docs/GIAO_THUC.md` (v1.0) và `server/app.h` là hợp đồng tích hợp chung; mọi thay đổi tên lệnh/trường JSON phải cập nhật đồng thời giao thức và test.
- Trước khi merge hoặc demo: chạy sạch `make clean && make all && make test && make integration && make stress-test && make gui-test` (và kiểm thử LAN `0.0.0.0` nhiều máy).
