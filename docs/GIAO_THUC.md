# Hợp đồng Giao thức Chess Network Lab — v1.0

Tài liệu này là hợp đồng giao tiếp chung giữa **Server C11** (Khánh, Việt, Lộc) và **các Client** (Desktop CheckNet PySide6 qua `chess-bridge`, Client GTK 4 thuần C, và Web Gateway `aiohttp`).
Mọi tính năng đều tuân thủ đúng tên `type`, kiểu trường JSON, mã lỗi và cấu trúc gói UDP dưới đây.

> **Trạng thái triển khai:** Toàn bộ các lệnh **v0.1** và **v1.0** đã được hoàn thiện trên cả Server và Client, vượt qua đầy đủ kiểm thử đơn vị (`264` checks), tích hợp 3 giai đoạn, hồi quy (`tests/regression_astra.py` 5/5) và kiểm thử giao diện Desktop (`tests/test_desktop.py`).

---

## 1. Tầng truyền tải (TCP, UDP & Đo độ trễ)

### 1.1. Kênh TCP chính (tin cậy, có thứ tự)
* **Framing:** Mỗi frame = `uint32` độ dài **network byte order (big-endian)** + đúng số byte JSON UTF-8.
* **Giới hạn:** `1 ≤ length ≤ 65536` (`FRAME_MAX = 65536`, `STREAM_CAP = 262144`). Không gửi ký tự NUL (`\0`) hay xuống dòng ngoài payload. Mỗi payload bắt buộc là **1 JSON object**.
* **Định danh request:** Mọi request từ client đều phải có `"request_id"` (chuỗi 1–64 ký tự). Server trả lại cùng `"request_id"` trong phản hồi trực tiếp (`OK`, `ERROR`, `AUTH_OK`, `PONG`, `REPLAY_DATA`...).
* **Chống gửi đúp (Idempotency):** Server lưu `last_request_id` gần nhất của phiên đối với lệnh `MOVE`/`RESIGN` để tránh thực thi lặp khi client reconnect và gửi lại.

### 1.2. Đo độ trễ (RTT) & Server Heartbeat Ping (khi người chơi không phản hồi)
```json
// Client -> Server (đo RTT chủ động)
{"type":"PING","request_id":"p1","ts":1733040000123,"last_rtt_ms":14}
// Server -> Client
{"type":"PONG","request_id":"p1","ts":1733040000123,"server_ts":1733040000130}

// Server -> Client (Server chủ động thăm dò khi client im lặng quá 20s)
{"type":"PING","request_id":"srv-ping-0-1733040020","ts":1733040020000}
// Client (client/net_worker.c tự động phản hồi ngay) -> Server
{"type":"PONG","request_id":"srv-ping-0-1733040020","ts":1733040020000}
```
Client tính `rtt_ms = now_ms - ts` và gửi kèm `last_rtt_ms` ở lần `PING` kế tiếp để server cập nhật `latency_ms` trong `LOBBY` và `SERVER_STATS`. Ngược lại, nếu client im lặng quá `CHESS_IDLE_PING_SEC` (mặc định **20 giây**), server chủ động gửi `PING` thăm dò (`PING_PROBE`); nếu sau `CHESS_PONG_TIMEOUT_SEC` (mặc định **10 giây**) không nhận được `PONG`, server ghi log `HEARTBEAT_TIMEOUT` và ngắt kết nối (kích hoạt thời gian chờ khôi phục `RESUME` 15 giây nếu đang trong trận).

### 1.3. Kênh UDP cho Khách xem (Spectator)
* **Cổng UDP:** Server mở socket UDP tại `udp_port` (mặc định `tcp_port + 1`, trả về trong `AUTH_OK` / `WATCH_OK`).
* **Đăng ký & giữ kết nối:** Client trước tiên gửi `WATCH_JOIN` qua TCP để kiểm tra phòng hợp lệ và lấy trạng thái đầu; sau đó gửi datagram UDP `UDP_HELLO` mỗi **5 giây** tới `udp_port` để server ghi nhận địa chỉ IP:port UDP. Server xóa khán giả nếu quá **15 giây** không nhận `UDP_HELLO`.
* **Kích thước datagram:** `≤ 1400 byte` (tránh phân mảnh IP/MTU).

```json
// Client -> Server (UDP)
{"magic":"CHESSUDP","type":"UDP_HELLO","room_id":1,"token":"..."}

// Server -> Client (UDP broadcast/unicast tới khán giả phòng 1)
{
  "magic":"CHESSUDP",
  "type":"UDP_STATE",
  "room_id":1,
  "seq":18,
  "ply":12,
  "board":"rnbqkbnr...",
  "turn":"white",
  "check":false,
  "last_move":"g8f6",
  "white_time_ms":174200,
  "black_time_ms":168900,
  "spectators_count":3,
  "eval_cp":35,
  "result":"",
  "reason":""
}
```
*(Client spectator bỏ qua mọi gói có `seq <= last_seq` đã nhận để chống đảo thứ tự gói UDP.)*

---

## 2. Tài khoản, Phiên & Khôi phục kết nối (`server/auth.*`)

* **Chế độ Guest (v0.1, giữ cho test tự động):** `{"type":"HELLO","request_id":"1","name":"Loc"}` → `{"type":"WELCOME","request_id":"1","session_token":"<64-hex>"}`. *(Token cho phép Guest dùng `RESUME` trong thời gian grace `15 giây` khi rớt mạng.)*
* **Đăng ký & Đăng nhập (v1.0):**

```json
{"type":"REGISTER","request_id":"r1","username":"Viet","password":"secret123"}
{"type":"LOGIN","request_id":"r2","username":"Viet","password":"secret123"}
{"type":"RESUME","request_id":"r3","session_token":"<64-hex>"}
```

Phản hồi thành công:
```json
{
  "type":"AUTH_OK",
  "request_id":"r2",
  "user_id":2,
  "username":"Viet",
  "elo":1200,
  "wins":0,
  "losses":0,
  "draws":0,
  "session_token":"<64-hex>",
  "udp_port":5556,
  "active_room_id":-1
}
```
*(Nếu `active_room_id > 0` sau khi `RESUME`, server gửi ngay `STATE` mới nhất của phòng đó.)*

---

## 3. Lobby, Danh sách phòng & Hàng đợi Thách đấu (`server/main.c`)

### 3.1. Danh sách người chơi & phòng đang đấu
```json
// Client -> Server
{"type":"LIST","request_id":"l1"}
{"type":"LIST_ROOMS","request_id":"l2"}

// Server -> Client (LOBBY)
{
  "type":"LOBBY",
  "players":[
    {"name":"Loc","status":"ready","elo":1240,"wins":5,"losses":2,"draws":1,"latency_ms":12},
    {"name":"Viet","status":"playing","elo":1215,"wins":3,"losses":3,"draws":0,"latency_ms":9}
  ]
}

// Server -> Client (ROOMS_LIST)
{
  "type":"ROOMS_LIST",
  "request_id":"l2",
  "rooms":[
    {"room_id":1,"white":"Loc","black":"Viet","white_elo":1240,"black_elo":1215,"ply":14,"mode":"pvp","time_control":"5+0","spectators_count":2}
  ]
}
```
Các giá trị `status`: `ready`, `playing`, `spectating`, `matching`, `in_tournament`.

### 3.2. Hàng đợi thách đấu (hỗ trợ nhiều lời mời & chọn đối thủ)
```json
// Client -> Server
{"type":"CHALLENGE","request_id":"c1","target":"Viet","time_control":"5+0","fen":""}
{"type":"ACCEPT","request_id":"c2","invite_id":101}      // v0.1 có thể bỏ invite_id nếu chỉ có 1 lời mời
{"type":"DECLINE","request_id":"c3","invite_id":101}

// Server -> Người gửi
{"type":"CHALLENGE_SENT","request_id":"c1","invite_id":101,"expires_in":30}

// Server -> Người nhận (có thể nhận nhiều INVITE vào hàng đợi theo thứ tự gửi)
{"type":"INVITE","invite_id":101,"from":"Loc","from_elo":1240,"time_control":"5+0","fen":"","expires_in":30,"queue_pos":1}

// Server -> Hai bên khi lời mời đóng
{"type":"INVITE_CLOSED","invite_id":101,"reason":"declined"} // declined | expired | disconnect | accepted_other | cancelled
```

---

## 4. Trận đấu, Luật cờ, Đồng hồ & Điều khiển ván (`server/match.c`, `server/chess.*`)

### 4.1. Nước đi, `STATE` và `GAME_OVER`
```json
// Client -> Server
{"type":"MOVE","request_id":"m1","room_id":1,"uci":"e2e4"}
{"type":"RESIGN","request_id":"m2","room_id":1}
```

`STATE` (Server → hai kỳ thủ, và kèm `eval_cp` cho Spectator/Replay):
| Trường | Kiểu | Ý nghĩa |
|---|---|---|
| `type` | string | `"STATE"` |
| `room_id` | int | ID ván đấu trong DB (`games.id`) |
| `ply` | int | Số nửa nước đã đi, bắt đầu từ `0` |
| `white` / `black` | string | Tên hai bên (`"AI-Medium"` nếu đấu máy) |
| `board` | string | Đúng 64 ký tự (`a8..h8`, ..., `a1..h1`), `PNBRQK` / `pnbrqk` / `.` |
| `fen` | string | FEN đầy đủ 6 trường |
| `turn` | string | `"white"` hoặc `"black"` |
| `check` | bool | Bên đến lượt có đang bị chiếu không |
| `last_move` | string | UCI nước vừa đi (`""` lúc bắt đầu) |
| `mode` | string | `"pvp"` / `"vs_ai"` / `"custom"` / `"tournament"` |
| `time_control` | string | Client Desktop/Web cho chọn 6 mức: `"10+0"`, `"20+0"`, `"30+0"`, `"3+2"`, `"1+0"`, `"untimed"`. Server cũng nhận `"<phút>[+<giây>]"` và `"sec:<giây>[+<inc>]"` khi test tự động. |
| `white_time_ms` / `black_time_ms` | int | Thời gian còn lại của mỗi bên (ms, `0` nếu `untimed`) |
| `paused` | bool | Trận có đang tạm dừng không |
| `draw_offer_from` | string | `""` / `"white"` / `"black"` |
| `eval_cp` | int | Điểm đánh giá thế cờ cho Trắng (centipawn) |
| `request_id` | string | ID của lệnh gây ra sự kiện |

`GAME_OVER` (Server → hai kỳ thủ, phát sau `STATE` cuối):
```json
{
  "type":"GAME_OVER",
  "room_id":1,
  "result":"0-1",
  "reason":"checkmate",
  "white_elo_before":1200,
  "white_elo_after":1184,
  "black_elo_before":1200,
  "black_elo_after":1216
}
```
* `result`: `"1-0"`, `"0-1"`, `"1/2-1/2"`, `"aborted"`.
* `reason`: `"checkmate"`, `"stalemate"`, `"insufficient_material"`, `"fifty_move"`, `"threefold_repetition"`, `"resign"`, `"timeout"`, `"draw_agreed"`, `"disconnect"`, `"server_shutdown"`.

### 4.2. Điều khiển ván & Nước đi hợp lệ
```json
{"type":"LEGAL_MOVES","request_id":"lm1","room_id":1}
// Phản hồi: {"type":"LEGAL_MOVES_LIST","request_id":"lm1","room_id":1,"moves":["e2e4","g1f3",...]}

{"type":"DRAW_OFFER","request_id":"d1","room_id":1}
{"type":"DRAW_ACCEPT","request_id":"d2","room_id":1}
{"type":"DRAW_DECLINE","request_id":"d3","room_id":1}
{"type":"PAUSE_REQ","request_id":"p1","room_id":1}
{"type":"PAUSE_RES","request_id":"p2","room_id":1,"accept":true}
{"type":"RESUME_GAME","request_id":"p3","room_id":1}
{"type":"REMATCH_REQ","request_id":"rm1","room_id":1}
{"type":"REMATCH_RES","request_id":"rm2","room_id":1,"accept":true}
```
Server phát sự kiện thông báo tương ứng (`DRAW_OFFERED`, `DRAW_DECLINED`, `PAUSE_OFFERED`, `PAUSE_DECLINED`, `REMATCH_OFFERED`, `REMATCH_CLOSED`, hoặc `STATE`/`GAME_OVER` mới).

---

## 5. AI, Thế cờ FEN/PGN, Gợi ý (Hint) & Chat

```json
// Bắt đầu ván với máy hoặc thế cờ tùy biến (FEN)
{"type":"AI_START","request_id":"a1","difficulty":"easy|medium|hard","color":"white|black|random","time_control":"untimed","fen":""}

// Xin gợi ý nước đi (chế độ vs_ai / luyện tập)
{"type":"HINT","request_id":"h1","room_id":1}
// Phản hồi
{"type":"HINT_RESULT","request_id":"h1","room_id":1,"best_uci":"g1f3","eval_cp":35}

// Xuất biên bản PGN
{"type":"EXPORT_PGN","request_id":"pg1","game_id":1}
// Phản hồi
{"type":"PGN_DATA","request_id":"pg1","game_id":1,"pgn":"[Event \"...\"]\n..."}

// Chat tách kênh (kỳ thủ vs khán giả)
{"type":"CHAT","request_id":"ch1","room_id":1,"channel":"match|spectator","text":"Good luck!"}
// Broadcast
{"type":"CHAT_MSG","room_id":1,"channel":"match|spectator","from":"Loc","text":"Good luck!","ts":1733040120}
```

---

## 6. Ghép trận, Hồ sơ, BXH, Khách xem, Giải đấu & Giám sát

```json
// Ghép trận theo Elo
{"type":"MATCHMAKE_JOIN","request_id":"mm1","time_control":"5+0"}
{"type":"MATCHMAKE_CANCEL","request_id":"mm2"}
// Server -> Client
{"type":"MATCHMAKE_STATUS","request_id":"mm1","status":"queued|cancelled","time_control":"5+0"}
// Khi tìm được đối thủ phù hợp Elo, server tạo phòng và phát STATE + LOBBY tới hai bên.

// Hồ sơ, BXH, Lịch sử, Replay
{"type":"PROFILE","request_id":"pr1","username":"Viet"}
// Phản hồi: {"type":"PROFILE_DATA","request_id":"pr1","user_id":2,"username":"Viet","elo":1216,"tier":"silver","wins":1,"losses":0,"draws":0,"win_rate":100,"elo_history":[...]}
{"type":"LEADERBOARD","request_id":"lb1","limit":20}
// Phản hồi: {"type":"LEADERBOARD_DATA","request_id":"lb1","players":[{"rank":1,"user_id":2,"username":"Viet","elo":1216,"tier":"silver","wins":1,"losses":0,"draws":0,"win_rate":100}]}
{"type":"HISTORY","request_id":"hs1","username":"Viet","page":1,"limit":20}
// Phản hồi: {"type":"HISTORY_DATA","request_id":"hs1","username":"Viet","page":1,"limit":20,"games":[...]}
{"type":"REPLAY","request_id":"rp1","game_id":1}
// Phản hồi: {"type":"REPLAY_DATA","request_id":"rp1","game_id":1,"white":"Loc","black":"Viet","mode":"pvp","time_control":"untimed","initial_fen":"...","current_fen":"...","result":"0-1","reason":"checkmate","moves":[...]}

// Khách xem (điều khiển TCP + luồng UDP)
{"type":"WATCH_JOIN","request_id":"w1","room_id":1}
{"type":"WATCH_LEAVE","request_id":"w2","room_id":1}
// Phản hồi: WATCH_OK kèm udp_port và state ban đầu

// Giải đấu mini (Knockout 4/8 người)
{"type":"TOURNAMENT_LIST","request_id":"t1"}
// Phản hồi TOURNAMENT_LIST: TOURNAMENT_LIST_DATA (tournaments[])
{"type":"TOURNAMENT_CREATE","request_id":"t2","name":"Mini Cup","max_players":4,"time_control":"3+2","fill_ai":true}
{"type":"TOURNAMENT_JOIN","request_id":"t3","tournament_id":1}
{"type":"TOURNAMENT_LEAVE","request_id":"t4","tournament_id":1}
{"type":"TOURNAMENT_START","request_id":"t5","tournament_id":1}
// Broadcast: TOURNAMENT_STATE (tournament_id, status, round, matches[], winner)

// Giám sát tải server
{"type":"SERVER_STATS","request_id":"st1"}
// Phản hồi: STATS_DATA (connections, active_rooms, spectators, avg_rtt_ms, uptime_sec)
```

---

## 7. Quy tắc Xử lý Lỗi & Ngoại lệ

### 7.1. Khi nào Server ĐÓNG KẾT NỐI ngay
1. Frame header có độ dài `0` hoặc `> FRAME_MAX` (`65536`).
2. Payload không phải JSON object hợp lệ hoặc chứa byte NUL thừa (`end != body + n`).
3. Slow client làm tràn bộ đệm gửi (`STREAM_CAP`) hoặc client spam làm tràn bộ đệm nhận.
4. Quá `15 giây` sau khi `accept()` mà chưa gửi `HELLO` / `REGISTER` / `LOGIN` / `RESUME`.

### 7.2. Khi nào Server TRẢ `ERROR` và GIỮ KẾT NỐI
Format chung:
```json
{"type":"ERROR","request_id":"...","code":"ILLEGAL_MOVE","detail":"Move leaves king in check"}
```
Bảng mã lỗi chuẩn:
* **Khung & Phiên:** `BAD_REQUEST_ID`, `ALREADY_JOINED`, `BAD_NAME`, `BAD_PASSWORD`, `NAME_TAKEN`, `AUTH_FAILED`, `SESSION_EXPIRED`, `HELLO_REQUIRED`, `UNKNOWN_COMMAND`, `NOT_IMPLEMENTED`, `RATE_LIMITED`.
* **Lobby & Thách đấu:** `BUSY`, `BAD_TARGET`, `TARGET_BUSY`, `NO_INVITE`, `INVITE_EXPIRED`, `BAD_TIME_CONTROL`, `BAD_OPTION`, `SERVER_FULL`, `STORAGE_ERROR`.
* **Trận đấu & Luật:** `NOT_IN_GAME`, `BAD_ROOM`, `NOT_YOUR_TURN`, `GAME_PAUSED`, `ILLEGAL_MOVE`, `INVALID_FEN`, `DRAW_PENDING`, `HINT_NOT_ALLOWED`.
* **Giải đấu & Khán giả:** `TOURNAMENT_FULL`, `TOURNAMENT_STARTED`, `BAD_TOURNAMENT`.
