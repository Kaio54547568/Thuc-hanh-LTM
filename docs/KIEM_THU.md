# Kiểm thử và nghiệm thu

## Kết quả nghiệm thu v1.0 (Bản bảo vệ BTL — 26/12/2026)

Môi trường kiểm thử thực tế: **Windows 11 + WSL2 Ubuntu 22.04** (`12 cores`, `RAM 7.6 GB`, `ulimit -n = 10240`) với GCC (`-std=c11 -O2 -Wall -Wextra -Wpedantic`), GLib 2.72.4, GTK 4.6.9, SQLite 3.37.2, OpenSSL 3.0.2, Python 3.10 + PySide6 6.12.1, Wireshark 5.0.1.

| Bộ kiểm thử | Lệnh chạy | Kết quả thực tế |
|---|---|---|
| Biên dịch sạch toàn bộ (`server`, `test-core`, `chess-client`, `chess-bridge`) | `make clean && make all` | **0 warning / 0 error** |
| Unit test lõi (luật FIDE, perft, FEN, framing, UDP/DNS, SQLite 6 bảng, AI, Elo, clock, PBKDF2) | `make test` | **PASS 264/264 checks** |
| Kiểm thử hồi quy nâng cao (khóa tệp `*.db.lock`, quyết toán Elo nguyên tử, en passant, giải đấu, đồng bộ khung 2 chiều) | `python3 tests/regression_astra.py` | **ALL 5/5 ASTRA REGRESSION SUITES PASSED!** |
| Kiểm thử tích hợp TCP + UDP toàn trình (Auth/PBKDF2, Multi-invite, Reconnect 15s, UDP Spectator `≤1400B`, AI, Tournament, Replay/PGN) | `make integration` | **PASS toàn bộ 3 giai đoạn (Core + Stage 5 + Stage 6)** |
| Mô phỏng chịu tải server + kết nối độ trễ cao + đo phần cứng | `python3 tests/stress_test.py --clients 64` | **PASS: 64 client đồng thời** (20 phòng PvP + 16 UDP spectator + 4 giải đấu + 4 client độ trễ cao) · **avg RTT = 32.0 ms · p95 = 55.5 ms · p99 = 134.9 ms · ~101 frames/s · Peak RSS = 9.6 MB** (`MAX_CLIENTS=128`, `MAX_ROOMS=64`) |
| Kiểm thử chứng minh tầng mạng cho bảo vệ (split/coalesced frame, PBKDF2, frame `>65536B`, idempotency, UDP `seq`, `RESUME` 15s, AI `pthread`, **Server Heartbeat Ping/Pong**) | `python3 scripts/demo_network_proof.py` | **PASS 7/7 kịch bản** (`MOVE` 2.6 ms, `AI_THREAD` pthread 49.7 ms, `UDP_STATE` 289–294B, `PING_PROBE` phát hiện & ngắt client treo sau 2s) |
| Kiểm thử giao diện Desktop PySide6 (CheckNet Light/Dark) ↔ C bridge ↔ C server thật | `python -m unittest discover -s tests -p test_desktop.py -v` | **PASS 2/2 (3.59s)** (3 cửa sổ đồng thời, đăng ký/đăng nhập, mời đấu, đồng hồ, UDP Live, Fool's Mate, PGN, Replay, AI, Custom FEN phong cấp) |
| Kiểm thử Wireshark 5.0.1 + Lua Dissector (`scripts/chess_dissector.lua`) | `tshark -r ... -Y "chess_tcp \|\| chess_udp"` | **PASS** — giải mã đúng `CHESS-TCP` (split/coalesced/`INVALID_FRAME_LEN=65537`) và `CHESS-UDP` (`UDP_HELLO`, `UDP_STATE`, `seq`, `ply`) |

### Đo kiểm bổ sung trên macOS Apple Silicon (28/12/2026)

Môi trường: **macOS Darwin 27.3.0 (arm64, 8 cores, `ulimit -n = 1048575`)** với Apple clang 21.0.0, OpenSSL 4.1.0, SQLite 3.50.6, GTK 4.24.2, Python 3.14 / PySide6 6.12.1:

- `make clean && make all`: **0 warning / 0 error**.
- `make test`: **PASS 264 checks**.
- `make integration`: **PASS 3/3 giai đoạn** (`TCP`, `TCP Stage 5`, `TCP+UDP Stage 6`).
- `python3 tests/regression_astra.py`: **ALL 5/5 ASTRA REGRESSION SUITES PASSED!**.
- `test_desktop.py`: **PASS 2/2 (2,15–2,37 s)** (bao gồm nút `←`/`→` và phím mũi tên Replay, nút Nhạc nền/Tiếng riêng).
- `python3 tests/stress_test.py`: **PASS 64 client đồng thời (100%)** · **avg RTT = 13,9 ms · p95 = 16,2 ms · p99 = 25,1 ms · ~139 frames/s trong 5,38 s**.

---

## Bổ sung SV04/UI03 — 26/10/2026 (Lịch sử mốc cũ)

Chạy trên Ubuntu 22.04 trong WSL, GTK 4.6.9. `make all test integration` và `make gui-test`.

- TCP thật: request_id thiếu/rỗng/sai kiểu/quá dài, type sai kiểu, khóa JSON trùng,
  lệnh không tồn tại, schema REGISTER/LOGIN và NOT_IMPLEMENTED; kết nối còn dùng được sau ERROR.
- LIST trả snapshot chỉ cho người yêu cầu và echo ID; sự kiện chủ động không mang ID của LIST.
- Guest có online=true, elo=null; ready → online/busy khi có lời mời → playing → ready;
  loại người đã mất kết nối. MOVE có OK cùng ID sau commit, STATE vẫn đồng bộ hai bên.
- Widget GTK: hiển thị Elo 1450, 0 và Unrated bằng fixture riêng; đếm người online/ready;
  chọn hàng điền đối thủ, khóa tự mời/người bận/không còn trong danh sách,
  cập nhật lại người ready và dọn lobby khi mất kết nối.
- Hai process GTK với server thật: chọn đối thủ trực tiếp từ hàng, Refresh,
  thách đấu/nhận lời, bốn nước tới chiếu hết, khóa bàn và chụp ảnh.

Fixture Elo chỉ kiểm tra khả năng hiển thị của UI03. Server guest thực tế luôn trả null;
chưa triển khai tính Elo hoặc xác thực mật khẩu. Các số phiên bản bên dưới thuộc báo cáo mốc trước.

## Kết quả đã quan sát tại máy phát triển

Môi trường: Windows với GCC MSYS2 UCRT64/SQLite; đã chuẩn bị thêm Ubuntu/WSL với GCC,
GTK 4.22.4, SQLite 3.46.1 và Xvfb để kiểm tra môi trường đích.

| Hạng mục | Kết quả |
|---|---|
| Biên dịch server và test C với -Wall -Wextra -Wpedantic | Đạt trên Windows và Ubuntu |
| Unit tests | PASS 135 kiểm tra |
| Perft vị trí đầu | Depth 1 = 20, depth 2 = 400, depth 3 = 8902 |
| Hai client TCP thật | PASS bằng Python harness, không phải mock server |
| SQLite transaction/rollback | PASS; duplicate ply và ghi vào ván đã kết thúc không làm hỏng dữ liệu |
| Biên dịch/chạy GUI GTK | Đạt trên Ubuntu/WSL; có cảnh báo -Wpedantic trong header GTK 4.22.4 của hệ thống |
| Hai GUI với server thật | Đạt: gọi signal clicked của widget, lời mời, 4 nước tới checkmate, khóa bàn sau kết thúc |
| Ảnh render GTK | Đã xem ảnh hai bên ở build/gui-Loc.png, build/gui-Viet.png |
| Hai máy LAN / demo tương tác thủ công | Chưa xác minh |
| GitHub Actions | Đã tạo workflow; chưa có remote/run để xác minh |

Unit tests bao gồm: lượt, đường đi, vua bị chiếu, chiếu hết, stalemate, nhập thành,
nhập thành qua ô bị tấn công, phong cấp, bắt tốt qua đường, en passant làm hở vua,
không bắt vua, framing chia từng byte/gộp frame/JSON sai/quá giới hạn và SQLite rollback.

Integration test khởi động server tạm, dùng database riêng, không ghi đè `chess.db` của người dùng.
Kiểm tra tên trùng, danh sách online, tự thách đấu, từ chối/nhận lời mời, sai lượt, sai phòng,
nước bất hợp lệ, đồng bộ hai bên, Fool's mate, chịu thua, mất kết nối, frame lỗi và dữ liệu đã lưu.

## Lệnh chạy

```bash
make all
make test
make integration
make gui-test
```

Hoặc:

```text
python scripts/build.py test
python scripts/build.py integration
python scripts/build.py gui
```

## Nghiệm thu thủ công tiếp theo

Smoke test tự động đã chạy qua các callback GTK thật với hai process GUI và một server thật,
không phải dữ liệu giả. Cần tiếp tục kiểm tra các tình huống tương tác, lỗi và môi trường LAN dưới đây.

1. Trên Ubuntu cài các dependency trong README, `make all` phải build được client.
2. Mở server và hai client với tên khác nhau. Cửa sổ không lỗi font quân cờ, không cắt bàn/nút.
3. Thấy cả hai tên trong lobby. Thử từ chối lời mời, thử nhận lời mời và để hết hạn 30 giây.
4. Trắng đi e2e4, đen đi e7e5: hai cửa sổ có cùng bàn, bên đen nhìn xoay bàn.
5. Thử đi khi chưa đến lượt, đi quân xuyên quân cản và để vua bị chiếu: bàn giữ nguyên, có lỗi rõ ràng.
6. Thực hiện ván `f2f3 e7e5 g2g4 d8h4`: cả hai thấy checkmate, kết quả 0-1 và nút đi bị khóa.
7. Thách đấu lại bằng luồng lobby; thử nút Resign có xác nhận, kết quả đúng phía thắng.
8. Đóng một client đang chơi: phía kia được thông báo thắng vì disconnect, lobby dọn tên.
9. Server dừng: client không treo; kết nối lại được khi server mở lại (ván cũ không resume).
10. Thử cửa sổ nhỏ, phóng to, đóng cửa sổ khi đang kết nối; không crash/treo.
11. Chơi thêm các tình huống nhập thành, en passant và phong cấp, gồm chọn rook/bishop/knight.
12. Lặp lại luồng cơ bản trên hai máy trong LAN, ghi hệ điều hành/phiên bản GTK và ảnh chụp demo.

## Kiểm tra database thủ công

Nếu có sqlite3 CLI:

```bash
sqlite3 chess.db "SELECT id,white,black,result,reason FROM games;"
sqlite3 chess.db "SELECT game_id,ply,uci,fen FROM moves ORDER BY game_id,ply;"
```

Các con số test không chứng minh toàn bộ luật cờ/GUI hoàn hảo. Đặc biệt quy tắc hòa còn nằm ngoài mốc này.
