# Kiến trúc Hệ thống Chess Network Lab — v1.0

Tài liệu mô tả kiến trúc tổng thể, ranh giới module, thiết kế **Quản lý phòng đấu 1–1** và cơ chế **Xử lý song song** (`poll()` + `pthread`) cho buổi bảo vệ BTL môn **Lập trình mạng**.

---

## 1. Sơ đồ Kiến trúc Tổng thể

```mermaid
flowchart LR
    subgraph ClientA["Client Desktop (PySide6 / GTK 4)"]
        UI["GUI Thread\n(Auth / Lobby / Match / Replay / Tourney)"]
        Q["GAsyncQueue / QProcess IPC\n(incoming / outgoing)"]
        NW["client/net_worker.c (C)\npoll() 2 sockets: TCP + UDP"]
        UI <--> Q <--> NW
    end

    subgraph Server["Server C (build/chess-server)"]
        EV["server/main.c\nSingle-threaded poll() Event Loop\n(TCP :5555 + UDP :5556)"]
        AUTH["server/auth.c + crypto.c\nOpenSSL PBKDF2 + Session 15s"]
        MATCH["server/match.c + chess.c\nRoom Lifecycle, Clock, Elo, Rules"]
        AI["server/ai.c (pthread Worker)\nAlpha-Beta Depth 1-3 + HINT"]
        UDP["server/udp.c\nSpectator Hub (<=1400B, seq)"]
        MOD["matchmake.c + tournament.c\nElo Queue & Knockout Bracket"]
        LOG["server/log.c\nRealtime stderr + server.log"]
        EV --> AUTH
        EV --> MATCH
        EV --> UDP
        EV --> MOD
        MATCH -.->|copy board / mutex queue| AI
        EV --> LOG
    end

    DB[("SQLite 3 (chess.db)\n6 bảng + Prepared Statements\n+ Atomic Transactions")]

    NW <==>|"TCP :5555\n[4B Len BE][JSON]"| EV
    NW <-.->|"UDP :5556\nCHESSUDP <=1400B"| UDP
    AUTH --> DB
    MATCH --> DB
    MOD --> DB
```

---

## 2. Ranh giới Module & Lý do Thiết kế

| Tầng | File nguồn | Trách nhiệm chính |
|---|---|---|
| **Tầng Socket đa nền tảng** | `common/net.c/.h` | Đóng gói khác biệt POSIX (`poll()`, `O_NONBLOCK`, `TCP_NODELAY`) và Winsock (`WSAPoll()`), cộng socket UDP `net_udp_bind/sendto/recvfrom`. |
| **Tầng Framing & Giao thức** | `common/protocol.c/.h` | Đóng/mở khung TCP `[4-byte uint32 big-endian][JSON UTF-8]`, `Stream` 256 KB xử lý chia/gộp dòng byte (`partial send/recv`), không chứa logic cờ. |
| **Event Loop & Điều phối** | `server/main.c` | Sở hữu duy nhất mảng `clients[128]` và `rooms[64]` trong 1 vòng lặp `poll(30ms)`. Xử lý Lobby, Invite Queue (tối đa 8 lời mời/người), `PING`/`PONG` RTT, **Server Heartbeat Ping** (thăm dò sau 20s im lặng, timeout 10s), `SERVER_STATS`, timeout handshake 15s & invite 30s. |
| **Bảo mật & Phiên** | `server/auth.c/.h`, `server/crypto.c/.h` | Đăng ký/đăng nhập dùng **OpenSSL `PKCS5_PBKDF2_HMAC` (SHA-256) + salt ngẫu nhiên**, sinh `session_token` 64-hex (`RAND_bytes`), hỗ trợ **`RESUME` khôi phục ván trong grace period 15 giây**. |
| **Luật cờ & Trận đấu** | `server/match.c`, `server/chess.c/.h`, `server/clock.c/.h` | Luật FIDE đầy đủ (nhập thành, bắt tốt qua đường, phong cấp, chiếu hết, stalemate, hòa 3 lần lặp, hòa 50 nước, thiếu lực lượng), đồng hồ cờ vua, idempotency theo `request_id`, copy-then-commit DB trước khi broadcast `STATE`. |
| **Xử lý song song AI** | `server/ai.c/.h`, `server/match.c` | Thuật toán Alpha-Beta + quiescence/eval centipawn chạy trên **luồng nền `pthread`** (copy trạng thái bàn cờ thuần túy → trả kết quả qua mutex queue → event loop commit), **không bao giờ chặn vòng lặp `poll()`**. |
| **Kênh UDP Spectator** | `server/udp.c/.h` | Quản lý danh sách khán giả `LIST_ROOMS` / `WATCH_JOIN` / `WATCH_LEAVE` qua TCP, phát luồng `UDP_STATE` (`≤ 1400B`, kèm `seq` tăng dần, keep-alive `UDP_HELLO` 5s / timeout 15s) qua UDP `:port+1`. |
| **Elo, Matchmaking & Giải đấu** | `server/rating.c/.h`, `server/matchmake.c/.h`, `server/tournament.c/.h` | Tính Elo chuẩn ($K=32$), hàng đợi ghép cặp mở rộng ngưỡng Elo theo thời gian chờ, giải đấu Knockout 4/8 người (hỗ trợ `fill_ai`). |
| **Cơ sở dữ liệu** | `server/storage.c/.h` | SQLite 3 với 6 bảng (`users`, `games`, `moves`, `elo_history`, `tournaments`, `tournament_matches`), 100% prepared statement (`sqlite3_prepare_v2`), khóa tệp độc quyền `*.db.lock` chống mở trùng tiến trình server, và quyết toán Elo nguyên tử qua `storage_settle_game()`. |
| **Ghi nhật ký mạng** | `server/log.c/.h` | Ghi đồng bộ ra `stderr` (flush tức thì) và file log (`CHESS_LOG_FILE` / tham số CLI 4) theo chuẩn `[YYYY-MM-DD HH:MM:SS] [NET|INFO|WARN|ERROR]`, tuyệt đối không ghi mật khẩu hay token. |
| **Client & Giao diện** | `client/*`, `desktop/*` | Cả GTK 4 (`client/main.c`) và CheckNet PySide6 (`desktop/main.py` qua `client/bridge.c`, kèm `desktop/widgets/{icons,common,elo_chart}.py`, `desktop/core/audio_manager.py`) đều dùng chung `client/net_worker.c` (C socket TCP+UDP + `GAsyncQueue`). GUI không bao giờ tự phán quyết luật cờ. |

---

## 3. Thiết kế Quản lý Phòng đấu 1–1 (Room Lifecycle)

Đây là thiết kế chi tiết cho vòng đời mỗi phòng trong `Room rooms[MAX_ROOMS]` (`MAX_ROOMS = 16`):

```mermaid
stateDiagram-v2
    [*] --> FREE: Khởi động server (active=0)
    FREE --> ACTIVE: match_create_room()\n(ACCEPT / MATCHMAKE / REMATCH / AI_START / TOURNAMENT)\nGhi games vào SQLite -> gán room_id
    ACTIVE --> PAUSED: PAUSE_REQ + PAUSE_RES(accept=true)\nĐóng băng time_left_ms
    PAUSED --> ACTIVE: RESUME_GAME\nĐặt lại last_turn_ms
    ACTIVE --> GRACE_DISCONNECT: 1 bên rớt TCP\nGiữ phòng 15s, lưu session_token
    GRACE_DISCONNECT --> ACTIVE: RESUME(session_token)\nGán lại socket + gửi lại STATE mới nhất
    GRACE_DISCONNECT --> ENDING: Quá 15s (match_tick)\nXử thua disconnect
    ACTIVE --> ENDING: Checkmate / Draw / Resign / Timeout\nGhi SQLite + cập nhật Elo
    ENDING --> FREE: end_room()\nPhát GAME_OVER (TCP + UDP), xóa session phòng,\nactive=0, phát LOBBY mới
```

### Nguyên tắc an toàn phòng đấu
1. **Copy-then-Commit:** Mọi nước đi được thử trên bản sao `Chess next = room->chess`. Chỉ khi hợp lệ **và** `storage_move_ex()` commit SQLite thành công thì mới cập nhật `rooms[r]` và phát `STATE` (TCP) + `UDP_STATE` (UDP).
2. **Idempotency chống gửi đúp:** Mỗi `Client` lưu `last_game_req_id`; nếu client gửi lại cùng `request_id` của lệnh `MOVE`/`RESIGN` đã commit, server trả ngay `OK` mà không thực thi lại.
3. **Đồng hồ phía Server (Authoritative Clock):** `match_tick()` kiểm tra mỗi ≤ 30ms; khi hết giờ tự động ghi DB `timeout` và đóng phòng.
4. **Dọn tài nguyên sạch:** Khi server nhận `SIGINT`/`SIGTERM`, chờ worker `pthread` AI kết thúc (`match_wait_ai_jobs()`), đánh dấu các ván dang dở là `aborted` (`server_shutdown`) và đóng toàn bộ socket/DB sạch sẽ.

---

## 4. Thiết kế Xử lý Song song, Chịu tải & Phân định Ngôn ngữ

- **Tầng I/O mạng (Concurrent I/O):** Dùng **I/O Multiplexing `poll()` / `WSAPoll()` non-blocking** quản lý đồng thời `listener + 128 TCP clients + 1 UDP socket` (64 phòng đấu 1–1 & 128 khán giả UDP) trong 1 tiến trình duy nhất, loại bỏ chi phí context-switch và race condition trên trạng thái phòng/lobby.
- **Tầng tính toán nặng (Parallel Compute):** Khi đấu với AI (`AI_START` / giải đấu `fill_ai`), `server/match.c` sao chép thế cờ và tạo **luồng nền `pthread` (`pthread_create` + `pthread_detach`)** để chạy Alpha-Beta, sau đó đẩy nước đi tốt nhất về event loop qua `pthread_mutex_t`. Nhờ đó các trận PvP khác và kênh UDP không bị khựng ngay cả khi AI chạy độ sâu `hard`.
- **Bảo vệ Slow Client & Phát hiện treo mạng:** Mỗi client có bộ đệm `Stream` giới hạn 256 KB; slow client tràn hàng đợi bị ngắt riêng (`SEND_OVERFLOW`). Client im lặng quá 20s được server chủ động `PING` thăm dò (`PING_PROBE`); sau 10s không phản hồi `PONG` → `HEARTBEAT_TIMEOUT`.

### Phân định ngôn ngữ sử dụng (Ghi chú minh bạch cho GV)
| Thành phần | Ngôn ngữ | Ghi chú |
|---|---|---|
| **Backend Server (`chess-server`)** | **100% C11** | POSIX Socket / Winsock, `poll()`, `pthread`, OpenSSL (`-lcrypto`), SQLite 3 (`-lsqlite3`), `cJSON`. Không dùng ngôn ngữ backend khác. |
| **Tầng Mạng phía Client (`net_worker.c`, `chess-bridge`)** | **100% C11** | Socket TCP + UDP non-blocking, framing 4-byte, tự động trả `PONG` khi server thăm dò. |
| **Client GTK 4 (`chess-client`)** | **100% C11** | Giao diện Linux thuần C + GTK 4. |
| **Client Desktop nâng cao (`desktop/`)** | **Python 3 + PySide6** | Chỉ làm lớp vỏ giao diện đồ họa (CheckNet Dark/Light); **không tự mở socket game**, giao tiếp 100% qua tiến trình C `chess-bridge`. |
| **Web Gateway cho lớp thử tải (`web_gateway/`)** | **Python 3 (`aiohttp`) + HTML/JS** | Protocol Adapter mỏng (không chứa luật cờ/DB): chuyển tiếp mỗi phiên WebSocket thành **1 kết nối raw TCP `:5555` + UDP `:5556` thật** vào `chess-server` C để cả lớp vào chơi chung qua trình duyệt mà không cần cài app. |
| **Kiểm thử & Công cụ Demo (`tests/`, `scripts/`)** | **Python 3 / Lua / PowerShell** | Stress-test chịu tải, integration test, `tests/regression_astra.py`, `demo_network_proof.py`, `scripts/start_public_demo.ps1` (và bản `.sh` trên nhánh demo macOS) và Wireshark Lua dissector. |
