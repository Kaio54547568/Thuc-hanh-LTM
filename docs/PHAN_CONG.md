# Phân công công việc — CheckNet (Chess Network Lab)

**Học phần:** Thực hành Lập trình mạng (IT4062) — **Đề tài 4:** Ứng dụng chơi cờ vua trực tuyến dạng theo lượt.  
Tài liệu này tổng hợp phạm vi phụ trách, danh mục tính năng theo khung đánh giá và các tệp mã nguồn tương ứng của Nhóm 1.

## 1. Thông tin nhóm & phạm vi phụ trách

| Thành viên | MSSV | Phạm vi chính | Tổng trọng số |
|---|---|---|---:|
| **Đinh Ngọc Khánh** | `20235752` | Server TCP `poll()` non-blocking, DNS/Winsock, xác thực PBKDF2, quản lý phiên & reconnect 15s, sảnh chờ, hàng đợi thách đấu, log 2 chiều, kiểm thử chịu tải, Web Gateway | 13,5đ |
| **Tạ Hoàng Việt** | `20235872` | Framing TCP 4 byte & thiết kế giao thức, kiểm tra luật FIDE & điều kiện kết thúc ván, SQLite 6 bảng & phát lại (Replay), Elo K-động & BXH/biểu đồ, AI Alpha-Beta (`pthread`), Custom FEN, ghép trận Elo | 13,5đ |
| **Nguyễn Sĩ Lộc** | `20235766` | Đồng bộ trận đấu `MOVE`/`STATE`, biên bản PGN, điều khiển ván & đấu lại, kênh khán giả UDP & Wireshark Lua dissector, giải đấu Knockout, đồng hồ, chat 2 kênh, âm thanh, tầng mạng client C & giao diện CheckNet (PySide6 / GTK 4) | 13,5đ |

**Tổng trọng số đăng ký:** `40,5 / 41đ` (mục 1–16: `27,5đ`; mục 17 nâng cao: `10,0đ`; mục 18 giao diện: `3,0đ`).

---

## 2. Bảng phân công theo tính năng (23 mục)

| STT | Tính năng | Điểm | Thành viên phụ trách | File nguồn chính |
|---:|---|---:|---|---|
| 1 | Xử lý truyền dòng TCP và thiết kế giao thức client–server (JSON tiền tố độ dài 4 byte big-endian `htonl`/`ntohl`, tách/gộp bản tin, gửi/nhận từng phần, `request_id`, mã lỗi và xử lý ngoại lệ) | 1đ | Tạ Hoàng Việt | `common/protocol.c/.h`, `server/main.c`, `docs/GIAO_THUC.md` |
| 2 | Cơ chế vào/ra socket server (`poll()` non-blocking 128 client, phân giải DNS `getaddrinfo`, tương thích Winsock, đo RTT) | 2đ | Đinh Ngọc Khánh | `common/net.c/.h`, `server/main.c` |
| 3 | Đăng ký và quản lý tài khoản (OpenSSL PBKDF2-HMAC-SHA256 kèm salt ngẫu nhiên 16 byte) | 2đ | Đinh Ngọc Khánh | `server/auth.c/.h`, `server/crypto.c/.h` |
| 4 | Đăng nhập, quản lý phiên và khôi phục ván bằng token trong thời gian giữ chỗ 15 giây | 2đ | Đinh Ngọc Khánh | `server/auth.c/.h`, `server/main.c` |
| 5 | Cung cấp danh sách người chơi sẵn sàng (Lobby snapshot, Elo, trạng thái, RTT) | 2đ | Đinh Ngọc Khánh | `server/main.c`, `desktop/views/lobby_view.py` |
| 6 | Chuyển lời thách đấu (hàng đợi tối đa 8 lời mời theo `queue_pos`, hết hạn sau 30 giây) | 2đ | Đinh Ngọc Khánh | `server/app.h`, `server/main.c` |
| 7 | Nhận hoặc từ chối lời thách đấu theo `invite_id`, đóng lời mời thừa và đưa hai người chơi vào phòng 1–1 (phối hợp với Lộc) | 1đ | Đinh Ngọc Khánh | `server/main.c` |
| 8 | Chuyển nước đi và đồng bộ trận đấu 1–1 (`MOVE`/`STATE`, xử lý yêu cầu lặp qua `last_game_req_id`) | 2đ | Nguyễn Sĩ Lộc | `server/match.c`, `client/net_worker.c` |
| 9 | Kiểm tra tính hợp lệ nước đi theo luật FIDE (nhập thành, bắt tốt qua đường, phong cấp, `LEGAL_MOVES`) | 2,5đ | Tạ Hoàng Việt | `server/chess.c/.h`, `tests/test_core.c` |
| 10 | Xác định kết quả ván cờ (chiếu hết, hòa pat, lặp lại 3 lần, 50 nước, thiếu quân, hết giờ, ngắt kết nối) | 1đ | Tạ Hoàng Việt | `server/chess.c/.h`, `server/match.c` |
| 11 | Ghi log TCP hai chiều (`RECV`/`SEND` kèm số byte khung, cảnh báo/lỗi, ẩn mật khẩu và token) | 1đ | Đinh Ngọc Khánh | `server/log.c/.h`, `server/main.c` |
| 12 | Chuyển kết quả và biên bản ván cờ (`GAME_OVER`, biến động Elo, xuất chuẩn PGN) | 2đ | Nguyễn Sĩ Lộc | `server/match.c`, `desktop/main.py` |
| 13 | Lưu thông tin ván đấu, thống kê và phát lại (SQLite 6 bảng, `PROFILE`/`HISTORY`/`REPLAY`) | 2đ | Tạ Hoàng Việt | `server/storage.c/.h`, `server/match.c`, `desktop/main.py`, `desktop/views/match_view.py` |
| 14 | Hệ thống tính điểm Elo (K động `32/24/16`, 5 bậc hạng `bronze`–`master`, `elo_history`, bảng xếp hạng và biểu đồ) | 3đ | Tạ Hoàng Việt | `server/rating.c/.h`, `desktop/widgets/elo_chart.py` |
| 15 | Xin ngừng ván, tạm dừng và mời hòa (`RESIGN`, `PAUSE_REQ`/`PAUSE_RES`/`RESUME_GAME`, `DRAW_OFFER`/`DRAW_ACCEPT`/`DRAW_DECLINE`) | 1đ | Nguyễn Sĩ Lộc | `server/match.c`, `desktop/views/match_view.py` |
| 16 | Xin đấu lại người chơi vừa chơi (`REMATCH_REQ`/`REMATCH_RES`, tự đổi màu quân và giữ cấu hình giờ) | 1đ | Nguyễn Sĩ Lộc | `server/match.c`, `desktop/main.py` |
| 17a | Nâng cao: Kênh UDP Spectator (`<= 1400B`, `seq`, `UDP_HELLO`, `LIST_ROOMS`) và Wireshark Lua dissector | 2đ | Nguyễn Sĩ Lộc | `server/udp.c/.h`, `client/net_worker.c`, `scripts/chess_dissector.lua`, `scripts/wireshark_wsl.ps1` |
| 17b | Nâng cao: Giải đấu Knockout (`TOURNAMENT_LIST_DATA`), đồng hồ (`1/3+2/10/20/30p`, `untimed`), chat 2 kênh, nhạc nền và 5 hiệu ứng âm thanh | 2,5đ | Nguyễn Sĩ Lộc | `server/tournament.c/.h`, `server/clock.c/.h`, `desktop/core/audio_manager.py` |
| 17c | Nâng cao: AI Negamax Alpha-Beta chạy trên `pthread` (`ai_eval`), gợi ý nước đi (`HINT`) và thanh đánh giá `EvalBar` | 2đ | Tạ Hoàng Việt | `server/ai.c/.h`, `server/match.c`, `desktop/widgets/eval_bar.py` |
| 17d | Nâng cao: Tự thiết lập thế cờ (Custom FEN qua `chess_from_fen()`, kiểm tra hợp lệ 6 trường và vị trí 2 vua) | 1đ | Tạ Hoàng Việt | `server/chess.c/.h`, `server/match.c` |
| 17e | Nâng cao: Ghép trận tự động theo trình độ Elo (biên độ mở rộng `100` → `400` qua `rating_match_window()`) | 1đ | Tạ Hoàng Việt | `server/matchmake.c/.h`, `server/rating.c`, `server/main.c` |
| 17f | Nâng cao: Kiểm thử chịu tải (tối đa 128 slot TCP, kịch bản 64 client), heartbeat `PING_PROBE`, `SERVER_STATS`, Web Gateway và demo công khai qua Cloudflare | 1,5đ | Đinh Ngọc Khánh | `server/main.c`, `tests/stress_test.py`, `web_gateway/`, `scripts/start_public_demo.ps1` |
| 18 | Giao diện đồ họa CheckNet (PySide6 Light/Dark, icon SVG, song ngữ VI/EN, hoạt ảnh 2D, tô sáng nước hợp lệ `LEGAL_MOVES`, cầu nối C `chess-bridge`, client GTK 4 và bộ kiểm thử GUI) | 3đ | Nguyễn Sĩ Lộc | `desktop/*`, `client/bridge.c/.h`, `client/i18n.c/.h`, `client/*`, `scripts/run_desktop.py`, `tests/test_desktop.py`, `tests/test_gui.c`, `tests/gui_smoke.py` |

*Ghi chú:* Mục 7 và mục 8 phối hợp chung trên vòng đời phòng đấu 1–1 (tạo phòng, gán hai người chơi, phân màu và giải phóng tài nguyên khi kết thúc ván).

---

## 3. Tệp & thành phần dùng chung

- **`server/match.c`:** Khánh phụ trách ngưỡng giữ chỗ `match_reconnect_grace_sec()` (mặc định 15 giây); Việt phụ trách luồng Copy-then-Commit xuống SQLite, điều phối AI `pthread`/`HINT`, Custom FEN, kết quả ván cờ và các API `PROFILE`/`LEADERBOARD`/`HISTORY`/`REPLAY`; Lộc phụ trách đồng bộ `MOVE`/`STATE`/chống lặp, `GAME_OVER`, `EXPORT_PGN`, điều khiển ván, `CHAT` 2 kênh và phát `UDP_STATE`.
- **`server/app.h`, `desktop/main.py`, `docs/GIAO_THUC.md`:** Dùng chung giữa các thành viên (khung giao diện chính gọi các API hồ sơ, xếp hạng, phát lại, AI và Custom FEN).
- **Hạ tầng build, CI và kiểm thử:** `Makefile`, `scripts/build.py`, `.github/workflows/ci.yml`, `tests/integration.py`, `scripts/demo_network_proof.py` *(Ca 1, 4, 6: Việt; Ca 2, 3, 5, 7: Khánh)*.

---

## 4. Quy ước phối hợp & kiểm thử

- `docs/GIAO_THUC.md` và `server/app.h` là hợp đồng tích hợp chung; mọi thay đổi tên bản tin, trường JSON hoặc mã lỗi phải cập nhật đồng thời tài liệu, mã nguồn và kiểm thử.
- Trước khi hợp nhất nhánh hoặc đóng gói nộp bài, cần chạy sạch bộ kiểm thử:
  - Biên dịch và unit test lõi: `make clean && make all && make test`
  - Kiểm thử tích hợp TCP + UDP: `make integration`
  - Kiểm thử hồi quy: `python3 tests/regression_astra.py`
  - Kiểm thử giao diện Desktop (khi sửa `desktop/`): `python3 -m unittest tests/test_desktop.py`
