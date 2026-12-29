/*
 * main.c - Vòng lặp sự kiện TCP server đơn luồng và điều phối lobby/thách đấu
 *
 * Người phụ trách: Đinh Ngọc Khánh
 *
 * Mục đích module:
 *   Sở hữu mảng `clients`, `rooms`, đối tượng `db` và `udp_hub` trong một
 *   event loop duy nhất dùng `poll()` để xử lý đồng thời nhiều kết nối TCP
 *   non-blocking cùng kênh khán giả UDP mà không cần khóa mutex giữa các phòng.
 *
 * Luồng xử lý chính:
 *   net_listen() -> poll() -> accept() -> recv()/stream_next() -> handle_request() -> stream_flush()
 *   Mọi tác vụ chặn chậm (như tính nước đi AI) được tách ra luồng nền riêng;
 *   slow client làm tràn hàng đợi gửi (`SEND_OVERFLOW`) sẽ được đánh dấu `closing`
 *   để giải phóng ở cuối vòng lặp mà không ảnh hưởng các kết nối khác.
 */

#include "app.h"
#include "auth.h"
#include "tournament.h"
#include "matchmake.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <signal.h>

Client clients[MAX_CLIENTS];
Room rooms[MAX_ROOMS];
Storage db;
UdpHub udp_hub;

static volatile sig_atomic_t running = 1; /* Cờ duy trì event loop; an toàn khi ghi trong signal handler */
static time_t server_started_at = 0;      /* Mốc thời gian khởi động server để tính uptime */
static int next_invite_id = 1;            /* Bộ đếm tăng dần cấp mã định danh cho từng lời mời thách đấu */

/**
 * @brief Đọc ngưỡng thời gian im lặng (giây) trước khi server gửi PING thăm dò client.
 *
 * Giá trị lấy từ biến môi trường `CHESS_IDLE_PING_SEC` (0 để tắt probe).
 * Nếu không cấu hình hoặc không hợp lệ thì dùng mặc định 20 giây.
 *
 * @return Số giây chờ im lặng trong khoảng [0, 3600].
 */
static int server_idle_ping_sec(void) {
    const char *env = getenv("CHESS_IDLE_PING_SEC");
    if (!env || !*env) return 20;
    char *end = NULL;
    long v = strtol(env, &end, 10);
    if (!end || *end || v < 0 || v > 3600) return 20;
    return (int)v;
}

/**
 * @brief Đọc thời gian tối đa (giây) chờ phản hồi PONG sau khi server gửi PING thăm dò.
 *
 * Giá trị lấy từ biến môi trường `CHESS_PONG_TIMEOUT_SEC`.
 * Nếu không cấu hình hoặc ngoài khoảng [1, 300] thì dùng mặc định 10 giây.
 *
 * @return Số giây timeout chờ PONG.
 */
static int server_pong_timeout_sec(void) {
    const char *env = getenv("CHESS_PONG_TIMEOUT_SEC");
    if (!env || !*env) return 10;
    char *end = NULL;
    long v = strtol(env, &end, 10);
    if (!end || *end || v < 1 || v > 300) return 10;
    return (int)v;
}

/**
 * @brief Signal handler dừng server an toàn khi nhận SIGINT hoặc SIGTERM.
 *
 * Chỉ gán biến `volatile sig_atomic_t running = 0` để tránh gọi hàm
 * không async-signal-safe bên trong ngữ cảnh tín hiệu.
 *
 * @param signum Mã tín hiệu POSIX nhận được (không dùng trực tiếp).
 */
static void stop_server(int signum) {
    (void)signum;
    running = 0;
}

/**
 * @brief Đóng khung bản tin JSON và xếp vào hàng đợi gửi non-blocking của client `i`.
 *
 * Luồng xử lý:
 *   - Bước 1: Gọi `stream_queue()` để mã hóa JSON kèm tiền tố độ dài 4-byte
 *     big-endian (`htonl`). Nếu slow client làm tràn hàng đợi (`SEND_OVERFLOW`),
 *     đặt `clients[i].closing = 1` để main loop dọn dẹp, tránh ăn cạn RAM server.
 *   - Bước 2: Ghi log chiều gửi (bỏ qua PONG để giảm nhiễu, không ghi token nhạy cảm).
 *
 * @param i Chỉ số slot client trong mảng `clients`.
 * @param j Đối tượng JSON cần gửi.
 */
void emit(int i, const cJSON *j) {
    /* Bước 1: Đóng khung [4-byte big-endian + JSON] vào hàng đợi gửi non-blocking. */
    size_t before = clients[i].out.size;
    if (stream_queue(&clients[i].out, j) != 0) {
        /* Slow client làm tràn bộ đệm gửi -> đánh dấu closing để vòng lặp poll() ngắt kết nối an toàn. */
        log_write(LOG_WARN, "SEND_OVERFLOW slot=%d user=%s",
                  i, clients[i].name[0] ? clients[i].name : "<anon>");
        clients[i].closing = 1;
        return;
    }

    /* Bước 2: Ghi log chiều gửi TCP (đối xứng với RECV, bỏ qua PONG, tuyệt đối ẩn token). */
    const char *type = json_string(j, "type");
    if (*type && strcmp(type, "PONG") != 0) {
        const char *req_id = json_string(j, "request_id");
        size_t framed_bytes = clients[i].out.size - before;
        log_write(LOG_NET, "SEND slot=%d user=%s type=%s bytes=%zu req_id=%s",
                  i, clients[i].name[0] ? clients[i].name : "<anon>",
                  type, framed_bytes, *req_id ? req_id : "-");
    }
}

/**
 * @brief Gửi bản tin phản hồi ngắn có sao chép `request_id` từ request gốc.
 *
 * Giúp client ghép cặp đúng phản hồi bất đồng bộ với yêu cầu đã gửi đi.
 *
 * @param i Chỉ số slot client nhận phản hồi.
 * @param type Loại bản tin phản hồi (vd "OK", "ERROR").
 * @param req Bản tin yêu cầu gốc (có thể NULL).
 * @param code Mã kết quả/mã lỗi tùy chọn (có thể NULL).
 */
void reply(int i, const char *type, const cJSON *req, const char *code) {
    cJSON *j = message(type);
    const char *id = json_string(req, "request_id");
    if (*id) cJSON_AddStringToObject(j, "request_id", id);
    if (code) cJSON_AddStringToObject(j, "code", code);
    emit(i, j);
    cJSON_Delete(j);
}

/**
 * @brief Ghi log cảnh báo và gửi bản tin `ERROR` kèm mã lỗi cho client `i`.
 *
 * @param i Chỉ số slot client gặp lỗi.
 * @param code Mã lỗi giao thức (vd "BAD_REQUEST_ID", "BUSY").
 * @param req Bản tin yêu cầu gốc gây lỗi (có thể NULL).
 */
void error(int i, const char *code, const cJSON *req) {
    const char *id = req ? json_string(req, "request_id") : "";
    const char *type = req ? json_string(req, "type") : "";
    log_write(LOG_WARN, "ERROR slot=%d user=%s type=%s code=%s req_id=%s",
              i, clients[i].name[0] ? clients[i].name : "<anon>",
              *type ? type : "-", code ? code : "-", *id ? id : "-");
    reply(i, "ERROR", req, code);
}

/**
 * @brief Dựng danh sách người chơi đang online và phát bản tin `LOBBY` cho tất cả client.
 *
 * Loại bỏ các client đang chờ đóng (`closing`) khỏi danh sách để giao diện sảnh
 * không hiển thị người chơi sắp rời mạng. Trạng thái ưu tiên: playing > in_tournament > matching > spectating > ready.
 */
void lobby(void) {
    cJSON *j = message("LOBBY");
    cJSON *list = cJSON_AddArrayToObject(j, "players");

    // Lấy danh sách mọi client đã định danh và chưa bị đánh dấu đóng để đẩy cho sảnh
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].fd != NET_INVALID && clients[i].name[0] && !clients[i].closing) {
            cJSON *p = cJSON_CreateObject();
            cJSON_AddStringToObject(p, "name", clients[i].name);
            // Xác định trạng thái hiển thị theo thứ tự ưu tiên: đang đấu > giải đấu > ghép trận > xem live > sẵn sàng
            cJSON_AddStringToObject(p, "status",
                clients[i].room >= 0 ? "playing" :
                (tournament_is_playing(i) ? "in_tournament" :
                (matchmake_is_queued(i) ? "matching" :
                (clients[i].watching_room > 0 ? "spectating" : "ready"))));
            cJSON_AddNumberToObject(p, "elo", clients[i].elo > 0 ? clients[i].elo : 1200);
            cJSON_AddNumberToObject(p, "wins", clients[i].wins);
            cJSON_AddNumberToObject(p, "losses", clients[i].losses);
            cJSON_AddNumberToObject(p, "draws", clients[i].draws);
            cJSON_AddNumberToObject(p, "latency_ms", clients[i].latency_ms);
            cJSON_AddItemToArray(list, p);
        }
    }

    // Gửi đồng loạt (Push) danh sách Lobby mới nhất cho tất cả client đang online
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].fd != NET_INVALID && clients[i].name[0]) {
            emit(i, j);
        }
    }
    cJSON_Delete(j);
}

/**
 * @brief Đóng một slot lời mời cụ thể và gửi `INVITE_CLOSED` cho cả người gửi lẫn người nhận.
 *
 * @param target Chỉ số slot client đang giữ lời mời trong hàng đợi `invites[]`.
 * @param slot Vị trí lời mời trong mảng `invites` của `target`.
 * @param reason Lý do đóng lời mời (vd "expired", "declined", "disconnect", "accepted_other").
 */
static void close_invite_slot(int target, int slot, const char *reason) {
    InviteItem *inv = &clients[target].invites[slot];
    if (!inv->active) return;

    int other = inv->from_slot;
    cJSON *j = message("INVITE_CLOSED");
    cJSON_AddNumberToObject(j, "invite_id", inv->invite_id);
    cJSON_AddStringToObject(j, "reason", reason);
    if (clients[target].fd != NET_INVALID) emit(target, j);
    if (other >= 0 && other < MAX_CLIENTS && clients[other].fd != NET_INVALID) emit(other, j);
    cJSON_Delete(j);

    memset(inv, 0, sizeof(*inv));
}

/**
 * @brief Hủy toàn bộ lời mời liên quan tới client `i` (đã nhận hoặc đã gửi).
 *
 * @param i Chỉ số slot client cần dọn lời mời.
 * @param reason Lý do hủy để thông báo cho phía bên kia qua `INVITE_CLOSED`.
 */
static void clear_invites(int i, const char *reason) {
    for (int m = 0; m < MAX_PENDING_INVITES; m++) {
        if (clients[i].invites[m].active) {
            close_invite_slot(i, m, reason);
        }
    }
    for (int k = 0; k < MAX_CLIENTS; k++) {
        if (clients[k].fd == NET_INVALID) continue;
        for (int m = 0; m < MAX_PENDING_INVITES; m++) {
            if (clients[k].invites[m].active && clients[k].invites[m].from_slot == i) {
                close_invite_slot(k, m, reason);
            }
        }
    }
}

/**
 * @brief Dọn dẹp toàn bộ tài nguyên và trạng thái gắn với client `i` khi ngắt kết nối.
 *
 * Nếu client đang ở trong ván đấu và `match_reconnect_grace_sec() > 0`, server
 * giữ nguyên phòng chờ trong thời gian ân hạn (reconnect grace) thay vì xử thua ngay,
 * đồng thời lưu thông tin phiên vào `auth_on_disconnect()` để client có thể `RESUME`.
 *
 * @param i Chỉ số slot client bị ngắt kết nối.
 */
static void disconnect_client(int i) {
    int r = clients[i].room;
    int grace = match_reconnect_grace_sec();

    // Bước 1: Dọn sạch mọi lời mời, hàng đợi ghép trận, đăng ký xem UDP và trạng thái giải đấu của client
    clear_invites(i, "disconnect");
    matchmake_remove_client(i);
    udp_remove_client(i, &udp_hub);
    tournament_remove_client(i);

    // Bước 2: Nếu client đang trong phòng đấu 1-1 -> giữ phòng 15s (grace period) cho RESUME, hoặc xử thua ngay nếu grace = 0
    if (r >= 0 && rooms[r].active) {
        int side = (rooms[r].players[0] == i) ? 0 : 1;
        // Hủy đề nghị tạm dừng/hòa do chính người vừa rớt mạng gửi để tránh kẹt trạng thái phòng
        if (rooms[r].pause_offer_side == side) rooms[r].pause_offer_side = -1;
        if (rooms[r].draw_offer_side == side) rooms[r].draw_offer_side = -1;
        if (grace > 0) {
            // Lưu liên kết phòng vào bảng phiên (auth.c) và ghi nhận mốc thời gian rớt mạng
            auth_on_disconnect(i, r, rooms[r].game, side);
            rooms[r].players[side] = -1;
            rooms[r].disconnect_at[side] = time(NULL);
        } else {
            auth_on_disconnect(i, -1, 0, -1);
            const char *res = (side == 0) ? "0-1" : "1-0";
            if (!match_settle_and_end_room(r, res, "disconnect")) {
                // Không đóng phòng hay cộng Elo giả nếu lưu DB thất bại; giữ lại để match_tick thử lại sau
                log_write(LOG_ERROR, "Failed to persist disconnect result for game %d; keeping room for retry",
                          rooms[r].game);
                rooms[r].players[side] = -1;
                rooms[r].disconnect_at[side] = time(NULL);
            }
        }
    } else {
        auth_on_disconnect(i, -1, 0, -1);
    }

    // Bước 3: Xóa tham chiếu đối thủ gần nhất, đóng socket, trả slot về rỗng và báo Lobby cập nhật
    for (int k = 0; k < MAX_CLIENTS; k++) {
        if (clients[k].last_opponent == i) clients[k].last_opponent = -1;
        if (clients[k].rematch_from == i) clients[k].rematch_from = -1;
    }
    log_write(LOG_NET, "Disconnected slot=%d name=%s", i,
              clients[i].name[0] ? clients[i].name : "<guest>");

    net_close(clients[i].fd);
    memset(&clients[i], 0, sizeof(Client));
    clients[i].fd = NET_INVALID;
    clients[i].room = -1;
    clients[i].last_opponent = -1;
    clients[i].rematch_from = -1;
    lobby();
}

/**
 * @brief Kiểm tra tên người chơi khách có hợp lệ theo quy ước giao thức hay không.
 *
 * @param s Chuỗi tên cần kiểm tra (chỉ chấp nhận ASCII chữ, số và `_`, dài 1..24).
 * @return 1 nếu hợp lệ, 0 nếu không hợp lệ.
 */
int valid_name(const char *s) {
    size_t n = strlen(s);
    if (n == 0 || n > 24) return 0;
    for (size_t k = 0; k < n; k++) {
        int ok = (s[k] >= 'a' && s[k] <= 'z') ||
                 (s[k] >= 'A' && s[k] <= 'Z') ||
                 (s[k] >= '0' && s[k] <= '9') ||
                 s[k] == '_';
        if (!ok) return 0;
    }
    return 1;
}

/**
 * @brief Kiểm tra client `i` có lời mời thách đấu nào đang hoạt động (nhận hoặc gửi) không.
 *
 * Dùng để chặn các thao tác xung đột trạng thái như bắt đầu ván với AI khi còn lời mời treo.
 *
 * @param i Chỉ số slot client cần kiểm tra.
 * @return 1 nếu còn ít nhất một lời mời đang mở, 0 nếu không có.
 */
int lobby_has_invite(int i) {
    for (int m = 0; m < MAX_PENDING_INVITES; m++) {
        if (clients[i].invites[m].active) return 1;
    }
    for (int k = 0; k < MAX_CLIENTS; k++) {
        if (clients[k].fd == NET_INVALID) continue;
        for (int m = 0; m < MAX_PENDING_INVITES; m++) {
            if (clients[k].invites[m].active && clients[k].invites[m].from_slot == i) return 1;
        }
    }
    return 0;
}

/**
 * @brief Định tuyến một bản tin JSON đã tách khung từ client `i` tới handler tương ứng.
 *
 * Luồng xử lý theo thứ tự bước:
 *   - Bước 0: Lệnh xác thực tài khoản/khôi phục phiên (`REGISTER`, `LOGIN`, `RESUME`).
 *   - Bước 1: Định danh khách (`HELLO`) — bắt buộc trước mọi lệnh nghiệp vụ.
 *   - Bước 2: Tiện ích kết nối (`PONG`, `PING`, `LIST`, `SERVER_STATS`).
 *   - Bước 3: Gửi lời thách đấu (`CHALLENGE`) có kiểm tra hàng đợi, trùng lặp, FEN và đồng hồ.
 *   - Bước 4: Phản hồi lời mời (`ACCEPT`/`DECLINE`) và tạo phòng chơi 1-1.
 *   - Bước 5: Ủy quyền lệnh trong ván/AI/hồ sơ/lịch sử sang `match.c`.
 *   - Bước 6: Ủy quyền lệnh mở rộng sang UDP spectator, giải đấu và matchmaking.
 *
 * @param i Chỉ số slot client gửi bản tin.
 * @param req Đối tượng JSON yêu cầu đã giải mã hợp lệ.
 */
static void handle_request(int i, cJSON *req) {
    Client *c = &clients[i];
    const char *type = json_string(req, "type");
    const char *id = json_string(req, "request_id");

    /* Ghi log mọi bản tin mạng đến (tuyệt đối không ghi password hay session_token). */
    if (strcmp(type, "PING") != 0 && strcmp(type, "PONG") != 0) {
        log_write(LOG_NET, "RECV slot=%d user=%s type=%s req_id=%s",
                  i, c->name[0] ? c->name : "<anon>",
                  *type ? type : "-", *id ? id : "-");
    }

    if (!*id || strlen(id) > 64) {
        error(i, "BAD_REQUEST_ID", req);
        return;
    }

    /* Bước 0: Các lệnh xác thực tài khoản/phiên (REGISTER, LOGIN, RESUME). */
    if (auth_is_command(type)) {
        auth_handle(i, req);
        return;
    }

    // Bước 1: Định danh khách (HELLO) — kiểm tra tên hợp lệ và không trùng người online/đang giữ chỗ grace 15s
    if (strcmp(type, "HELLO") == 0) {
        if (c->name[0]) {
            error(i, "ALREADY_JOINED", req);
            return;
        }
        const char *name = json_string(req, "name");
        if (!valid_name(name)) {
            error(i, "BAD_NAME", req);
            return;
        }
        // Chặn trùng tên với người chơi đang online
        for (int k = 0; k < MAX_CLIENTS; k++) {
            if (clients[k].fd != NET_INVALID && strcmp(name, clients[k].name) == 0) {
                error(i, "NAME_TAKEN", req);
                return;
            }
        }
        // Chặn chiếm tên người chơi đang rớt mạng trong thời gian ân hạn 15 giây
        if (auth_name_in_grace(name)) {
            error(i, "NAME_TAKEN", req);
            return;
        }
        snprintf(c->name, sizeof(c->name), "%s", name);
        c->user_id = 0;
        c->elo = 1200;

        // Cấp session_token tạm để khách vẫn có thể RESUME lại trận nếu rớt mạng
        char tok[65];
        auth_issue_guest_token(i, tok);
        log_write(LOG_INFO, "Client slot=%d joined as '%s'", i, c->name);

        cJSON *w = message("WELCOME");
        cJSON_AddStringToObject(w, "request_id", id);
        if (*tok) cJSON_AddStringToObject(w, "session_token", tok);
        emit(i, w);
        cJSON_Delete(w);
        lobby();
        return;
    }

    // Mọi lệnh sau bước này đều bắt buộc đã đăng nhập hoặc định danh HELLO
    if (!c->name[0]) {
        error(i, "HELLO_REQUIRED", req);
        return;
    }

    // Bước 2: Các lệnh đo độ trễ RTT, phản hồi Heartbeat (PONG), làm mới sảnh (LIST) và thống kê tải (SERVER_STATS)
    if (strcmp(type, "PONG") == 0) {
        // Client trả lời PING_PROBE do server gửi -> tính RTT bằng đồng hồ đơn điệu và tắt cờ chờ PONG
        if (c->awaiting_pong) {
            int64_t rtt_ms = clock_now_ms() - c->ping_sent_ms;
            if (rtt_ms < 0) rtt_ms = 0;
            if (rtt_ms > 60000) rtt_ms = 60000;
            c->latency_ms = (int)rtt_ms;
            c->awaiting_pong = 0;
            c->ping_sent_at = 0;
            log_write(LOG_NET, "PONG_OK slot=%d user=%s rtt_ms=%d",
                      i, c->name[0] ? c->name : "<anon>", c->latency_ms);
        }
        return;
    }
    if (strcmp(type, "PING") == 0) {
        // Nhận độ trễ gần nhất client tự đo (last_rtt_ms) để hiển thị trên Lobby, rồi dội lại PONG ngay
        const cJSON *rtt = cJSON_GetObjectItemCaseSensitive(req, "last_rtt_ms");
        if (cJSON_IsNumber(rtt) && rtt->valueint >= 0 && rtt->valueint <= 60000) {
            c->latency_ms = rtt->valueint;
        }
        cJSON *resp = message("PONG");
        cJSON_AddStringToObject(resp, "request_id", id);
        const cJSON *ts = cJSON_GetObjectItemCaseSensitive(req, "ts");
        if (cJSON_IsNumber(ts)) {
            cJSON_AddNumberToObject(resp, "ts", ts->valuedouble);
        }
        cJSON_AddNumberToObject(resp, "server_ts", (double)clock_epoch_ms());
        emit(i, resp);
        cJSON_Delete(resp);
        return;
    }
    if (strcmp(type, "LIST") == 0) {
        lobby();
        return;
    }
    if (strcmp(type, "SERVER_STATS") == 0) {
        // Tổng hợp thông số tải thời gian thực (số kết nối TCP, số phòng, khán giả UDP, RTT trung bình, uptime)
        int conns = 0, active_rooms = 0, spectators = 0;
        long rtt_sum = 0;
        int rtt_count = 0;
        for (int k = 0; k < MAX_CLIENTS; k++) {
            if (clients[k].fd != NET_INVALID && !clients[k].closing) {
                conns++;
                if (clients[k].latency_ms > 0) {
                    rtt_sum += clients[k].latency_ms;
                    rtt_count++;
                }
            }
        }
        for (int r = 0; r < MAX_ROOMS; r++) {
            if (rooms[r].active) active_rooms++;
        }
        for (int s = 0; s < UDP_MAX_SPECTATORS; s++) {
            if (udp_hub.spectators[s].active) spectators++;
        }
        cJSON *st = message("STATS_DATA");
        cJSON_AddStringToObject(st, "request_id", id);
        cJSON_AddNumberToObject(st, "connections", conns);
        cJSON_AddNumberToObject(st, "max_clients", MAX_CLIENTS);
        cJSON_AddNumberToObject(st, "active_rooms", active_rooms);
        cJSON_AddNumberToObject(st, "max_rooms", MAX_ROOMS);
        cJSON_AddNumberToObject(st, "spectators", spectators);
        cJSON_AddNumberToObject(st, "avg_rtt_ms", rtt_count ? (double)(rtt_sum / rtt_count) : 0.0);
        cJSON_AddNumberToObject(st, "uptime_sec",
                                (double)(server_started_at ? (time(NULL) - server_started_at) : 0));
        emit(i, st);
        cJSON_Delete(st);
        return;
    }

    // Bước 3: Xử lý thách đấu (CHALLENGE) — kiểm tra bận, hàng đợi tối đa 8 lời mời, không gửi trùng và kiểm tra FEN/đồng hồ
    if (strcmp(type, "CHALLENGE") == 0) {
        // Không cho phép gửi thách đấu khi người gửi đang trong trận, đang ghép trận hoặc đang đấu giải
        if (c->room >= 0 || matchmake_is_queued(i) || tournament_is_playing(i)) {
            error(i, "BUSY", req);
            return;
        }
        // Tìm đối thủ theo tên trong danh sách client đang kết nối
        const char *name = json_string(req, "target");
        int target = -1;
        for (int k = 0; k < MAX_CLIENTS; k++) {
            if (clients[k].fd != NET_INVALID && !clients[k].closing &&
                strcmp(clients[k].name, name) == 0) {
                target = k;
                break;
            }
        }
        if (target < 0 || target == i) {
            error(i, "BAD_TARGET", req);
            return;
        }
        if (clients[target].room >= 0 || matchmake_is_queued(target) || tournament_is_playing(target)) {
            error(i, "TARGET_BUSY", req);
            return;
        }

        // Quét hàng đợi lời mời của đối thủ: tìm slot trống, đếm số lời mời chờ và chặn gửi trùng
        int free_slot = -1, pending_count = 0, duplicate = 0;
        for (int m = 0; m < MAX_PENDING_INVITES; m++) {
            if (clients[target].invites[m].active) {
                pending_count++;
                if (clients[target].invites[m].from_slot == i) duplicate = 1;
            } else if (free_slot < 0) {
                free_slot = m;
            }
        }
        if (duplicate || free_slot < 0) {
            error(i, "TARGET_BUSY", req);
            return;
        }

        // Kiểm tra định dạng đồng hồ và tính hợp lệ của thế cờ tùy chỉnh FEN (nếu có) trước khi xếp hàng mời
        const char *tc = json_string(req, "time_control");
        const char *fen = json_string(req, "fen");
        if (*tc && !clock_parse_control(tc, NULL, NULL, NULL)) {
            error(i, "BAD_TIME_CONTROL", req);
            return;
        }
        if (*fen) {
            Chess tmp;
            char why[100];
            if (!chess_from_fen(&tmp, fen, why, sizeof(why))) {
                cJSON *err = message("ERROR");
                cJSON_AddStringToObject(err, "code", "INVALID_FEN");
                cJSON_AddStringToObject(err, "detail", why);
                cJSON_AddStringToObject(err, "request_id", id);
                emit(i, err);
                cJSON_Delete(err);
                return;
            }
            // Từ chối thế cờ FEN đã ở trạng thái kết thúc sẵn (chiếu bí/hòa)
            if (!chess_has_moves(&tmp) || chess_is_insufficient_material(&tmp) ||
                chess_is_fifty_move_draw(&tmp)) {
                cJSON *err = message("ERROR");
                cJSON_AddStringToObject(err, "code", "INVALID_FEN");
                cJSON_AddStringToObject(err, "detail", "FEN position is already finished");
                cJSON_AddStringToObject(err, "request_id", id);
                emit(i, err);
                cJSON_Delete(err);
                return;
            }
        }

        // Lưu lời mời vào hàng đợi của đối thủ kèm mã invite_id tăng dần và hạn 30 giây
        InviteItem *inv = &clients[target].invites[free_slot];
        memset(inv, 0, sizeof(*inv));
        inv->active = 1;
        inv->invite_id = next_invite_id++;
        inv->from_slot = i;
        inv->created_at = time(NULL);
        snprintf(inv->time_control, sizeof(inv->time_control), "%s", *tc ? tc : "untimed");
        snprintf(inv->fen, sizeof(inv->fen), "%s", fen);

        // Thông báo INVITE kèm vị trí thứ tự hàng đợi (queue_pos) cho người bị thách đấu
        cJSON *j = message("INVITE");
        cJSON_AddNumberToObject(j, "invite_id", inv->invite_id);
        cJSON_AddStringToObject(j, "from", c->name);
        cJSON_AddNumberToObject(j, "from_elo", c->elo > 0 ? c->elo : 1200);
        cJSON_AddStringToObject(j, "time_control", inv->time_control);
        if (*fen) cJSON_AddStringToObject(j, "fen", fen);
        cJSON_AddNumberToObject(j, "expires_in", 30);
        cJSON_AddNumberToObject(j, "queue_pos", pending_count + 1);
        emit(target, j);
        cJSON_Delete(j);

        // Xác nhận CHALLENGE_SENT về cho người gửi
        cJSON *sent = message("CHALLENGE_SENT");
        cJSON_AddStringToObject(sent, "request_id", id);
        cJSON_AddNumberToObject(sent, "invite_id", inv->invite_id);
        cJSON_AddNumberToObject(sent, "expires_in", 30);
        emit(i, sent);
        cJSON_Delete(sent);
        return;
    }

    // Bước 4: Phản hồi lời mời (ACCEPT / DECLINE) — cho phép chọn theo invite_id, đóng các lời mời còn lại và tạo phòng 1-1
    if (strcmp(type, "ACCEPT") == 0 || strcmp(type, "DECLINE") == 0) {
        const cJSON *iid = cJSON_GetObjectItemCaseSensitive(req, "invite_id");
        int wanted_id = cJSON_IsNumber(iid) ? iid->valueint : 0;
        int slot = -1;
        // Nếu client truyền invite_id thì chọn đúng lời mời đó; nếu không thì chọn lời mời cũ nhất (FIFO)
        for (int m = 0; m < MAX_PENDING_INVITES; m++) {
            InviteItem *it = &c->invites[m];
            if (!it->active) continue;
            if (wanted_id > 0) {
                if (it->invite_id == wanted_id) {
                    slot = m;
                    break;
                }
            } else if (slot < 0 || it->invite_id < c->invites[slot].invite_id) {
                slot = m;
            }
        }
        if (slot < 0) {
            error(i, "NO_INVITE", req);
            return;
        }

        // Kiểm tra lời mời đã quá hạn 30s hoặc người gửi đã thoát mạng chưa
        InviteItem chosen = c->invites[slot];
        int other = chosen.from_slot;
        if (time(NULL) - chosen.created_at >= 30) {
            close_invite_slot(i, slot, "expired");
            error(i, "NO_INVITE", req);
            return;
        }
        if (other < 0 || clients[other].fd == NET_INVALID || clients[other].closing) {
            close_invite_slot(i, slot, "disconnect");
            error(i, "NO_INVITE", req);
            return;
        }
        if (strcmp(type, "DECLINE") == 0) {
            close_invite_slot(i, slot, "declined");
            reply(i, "OK", req, NULL);
            return;
        }
        if (c->room >= 0 || clients[other].room >= 0 || matchmake_is_queued(other) ||
            tournament_is_playing(i) || tournament_is_playing(other)) {
            close_invite_slot(i, slot, "accepted_other");
            error(i, "BUSY", req);
            return;
        }

        // Khởi tạo phòng đấu 1-1 mới trong mảng rooms[] và lưu ván vào SQLite (người gửi cầm Trắng, người nhận cầm Đen)
        const char *mode = chosen.fen[0] ? "custom" : "pvp";
        int r = match_create_room(other, i, mode, chosen.time_control, chosen.fen);
        if (r == -1) { error(i, "SERVER_FULL", req); return; }
        if (r == -3) { error(i, "INVALID_FEN", req); return; }
        if (r == -4) { error(i, "BAD_TIME_CONTROL", req); return; }
        if (r < 0)   { error(i, "STORAGE_ERROR", req); return; }

        // Xóa lời mời đã chọn, đóng toàn bộ các lời mời chờ khác của cả hai bên rồi phát STATE và cập nhật Lobby
        memset(&c->invites[slot], 0, sizeof(c->invites[slot]));
        clear_invites(i, "accepted_other");
        clear_invites(other, "accepted_other");
        reply(i, "OK", req, NULL);
        state(r, "", id);
        lobby();
        return;
    }

    /* Bước 5: Các lệnh trong ván đấu, AI, gợi ý, hồ sơ/lịch sử ủy quyền cho match.c. */
    if (match_is_command(type)) {
        handle_game(i, req);
        return;
    }

    /* Bước 6: Định tuyến các nhóm lệnh mở rộng v1.0 sang module UDP, tournament và matchmaking. */
    if (udp_is_tcp_command(type)) {
        udp_handle_tcp(i, &udp_hub, req);
        return;
    }
    if (tournament_is_command(type)) {
        tournament_handle(i, req);
        return;
    }
    if (matchmake_is_command(type)) {
        matchmake_handle(i, req);
        return;
    }

    error(i, "UNKNOWN_COMMAND", req);
}

/**
 * @brief Điểm vào chính của TCP server: khởi tạo mạng/DB/UDP và chạy event loop `poll()`.
 *
 * Luồng xử lý:
 *   - Bước 1: Đọc tham số dòng lệnh, khởi tạo log, thư viện mạng và cơ sở dữ liệu SQLite.
 *   - Bước 2: Tạo socket TCP lắng nghe non-blocking (`net_listen`) và mở kênh UDP tại `port + 1`.
 *   - Bước 3: Khởi tạo bảng `clients[]` và đăng ký signal handler dừng server an toàn.
 *   - Bước 4: Chạy vòng lặp `poll()` theo dõi listener, các client (kèm `POLLOUT` khi còn
 *     dữ liệu gửi) và socket UDP; timeout 30ms giúp `match_tick()`/`matchmake_tick()` chạy đều.
 *   - Bước 5: Nhận dữ liệu UDP khán giả và chấp nhận kết nối TCP mới (gán non-blocking ngay).
 *   - Bước 6: Đọc/tách khung lệnh, gửi `PING_PROBE` khi client im lặng, kiểm tra
 *     `HEARTBEAT_TIMEOUT`, hết hạn lời mời, flush hàng đợi gửi và dọn các client
 *     `closing` (kể cả slow client bị `SEND_OVERFLOW`).
 *   - Bước 7: Gọi tick định kỳ cho match, matchmaking và UDP hub.
 *   - Bước 8: Chờ các luồng AI nền kết thúc, đánh dấu ván dở là `aborted` và giải phóng tài nguyên.
 *
 * @param argc Số lượng tham số dòng lệnh.
 * @param argv Mảng tham số: `[IPv4] [port] [database] [log_file]`.
 * @return 0 nếu tắt bình thường, 1 nếu lỗi tham số hoặc khởi tạo.
 */
int main(int argc, char **argv) {
    const char *host = (argc > 1) ? argv[1] : "127.0.0.1";
    const char *db_path = (argc > 3) ? argv[3] : "chess.db";
    const char *log_path = (argc > 4) ? argv[4] : getenv("CHESS_LOG_FILE");
    char *end = NULL;
    long port = (argc > 2) ? strtol(argv[2], &end, 10) : 5555;

    if (port < 1 || port > 65535 || (end && *end)) {
        fprintf(stderr, "Usage: server [IPv4] [port] [database] [log_file]\n");
        return 1;
    }

    /* Bước 1: Khởi tạo hệ thống log, socket platform và cơ sở dữ liệu SQLite. */
    log_init(log_path);
    if (net_init() != 0) {
        log_write(LOG_ERROR, "Network initialization failed");
        log_close();
        return 1;
    }

    // Bước 2: Mở socket TCP lắng nghe non-blocking trước khi mở DB để tránh khởi động trùng server làm hỏng DB
    socket_t listener = net_listen(host, (unsigned short)port);
    if (listener == NET_INVALID) {
        log_write(LOG_ERROR, "Failed to listen on %s:%ld", host, port);
        log_close();
        return 1;
    }

    // Chiếm khóa độc quyền DB (.lock) theo tiến trình rồi mới mở SQLite và chạy phục hồi ván dở
    if (!storage_open(&db, db_path)) {
        log_write(LOG_ERROR, "Database initialization or lock acquisition failed (db=%s)", db_path);
        net_close(listener);
        log_close();
        return 1;
    }

    // Mở kênh UDP phát trạng thái cho khán giả xem trực tiếp tại cổng (port + 1)
    udp_hub.fd = NET_INVALID;
    if (port < 65535 && udp_hub_init(&udp_hub, host, (unsigned short)(port + 1)) == 0) {
        log_write(LOG_INFO, "UDP spectator channel listening on %s:%ld", host, port + 1);
    } else {
        log_write(LOG_WARN, "UDP spectator channel disabled (could not bind port %ld)", port + 1);
    }

    // Bước 3: Khởi tạo mảng 128 slot client về trạng thái trống và đăng ký tín hiệu tắt an toàn (Ctrl+C)
    for (int i = 0; i < MAX_CLIENTS; i++) {
        clients[i].fd = NET_INVALID;
        clients[i].room = -1;
        clients[i].last_opponent = -1;
        clients[i].rematch_from = -1;
    }
    server_started_at = time(NULL);
    signal(SIGINT, stop_server);
    signal(SIGTERM, stop_server);

    printf("Chess milestone server %s:%ld (guest mode, max %d clients)\n",
           host, port, MAX_CLIENTS);
    fflush(stdout);
    log_write(LOG_INFO, "Server listening on %s:%ld (db=%s)", host, port, db_path);

    // Bước 4: Vòng lặp sự kiện chính (Event Loop) — dùng poll() theo dõi đồng thời listener + 128 client + UDP
    while (running) {
        net_pollfd fds[MAX_CLIENTS + 2];
        memset(fds, 0, sizeof(fds));
        fds[0].fd = listener;
        fds[0].events = POLLIN;
        for (int i = 0; i < MAX_CLIENTS; i++) {
            fds[i + 1].fd = clients[i].fd;
            // Chỉ bật POLLOUT khi bộ đệm gửi (out) thực sự còn dữ liệu để tránh poll() tỉnh dậy liên tục (busy-wait)
            fds[i + 1].events = POLLIN | (clients[i].out.size ? POLLOUT : 0);
        }
        unsigned nfds = MAX_CLIENTS + 1;
        if (udp_hub.fd != NET_INVALID) {
            fds[nfds].fd = udp_hub.fd;
            fds[nfds].events = POLLIN;
            nfds++;
        }

        // Chờ sự kiện I/O tối đa 30ms rồi tỉnh dậy cập nhật đồng hồ, heartbeat và lời mời hết hạn
        if (net_poll(fds, nfds, 30) < 0) {
            if (net_would_block()) continue;
            break;
        }

        // Bước 5: Nhận gói UDP từ khán giả và chấp nhận kết nối TCP mới nếu cổng lắng nghe có khách vào
        if (udp_hub.fd != NET_INVALID && (fds[MAX_CLIENTS + 1].revents & POLLIN)) {
            udp_hub_poll_recv(&udp_hub);
        }

        if (fds[0].revents & POLLIN) {
            socket_t fd = accept(listener, NULL, NULL);
            if (fd != NET_INVALID) {
                // Tìm ô trống đầu tiên trong mảng clients[128]
                int slot = -1;
                for (int i = 0; i < MAX_CLIENTS; i++) {
                    if (clients[i].fd == NET_INVALID) {
                        slot = i;
                        break;
                    }
                }
                // Nếu đã đủ 128 client hoặc không chuyển được sang non-blocking thì đóng ngay kết nối mới
                if (slot < 0 || net_nonblock(fd) != 0) {
                    net_close(fd);
                } else {
                    time_t accept_now = time(NULL);
                    clients[slot].fd = fd;
                    clients[slot].connected = accept_now;
                    clients[slot].last_activity = accept_now;
                    clients[slot].awaiting_pong = 0;
                    clients[slot].ping_sent_at = 0;
                    log_write(LOG_NET, "Accepted connection slot=%d", slot);
                }
            }
        }

        // Bước 6: Duyệt từng client để đọc khung lệnh, kiểm tra heartbeat, hết hạn lời mời và đẩy dữ liệu gửi ra
        for (int i = 0; i < MAX_CLIENTS; i++) {
            Client *c = &clients[i];
            if (c->fd == NET_INVALID) continue;

            short ev = (fds[i + 1].fd == c->fd) ? fds[i + 1].revents : 0;
            // Socket báo lỗi hoặc bị đối tác đóng đột ngột -> đánh dấu đóng kết nối
            if (ev & (POLLERR | POLLHUP | POLLNVAL)) c->closing = 1;

            if (!c->closing && (ev & POLLIN)) {
                unsigned char buf[4096];
                int n = net_recv(c->fd, buf, sizeof(buf));
                // recv() == 0 nghĩa là client gửi TCP FIN đóng kết nối sạch; n < 0 (khác EAGAIN) là lỗi mạng thật
                if (n == 0 || (n < 0 && !net_would_block())) {
                    c->closing = 1;
                } else if (n > 0) {
                    c->last_activity = time(NULL);
                    // Nạp byte thô vào bộ đệm nhận và vòng lặp tách hết mọi frame hoàn chỉnh (xử lý cả gói dính và gói lẻ)
                    if (stream_feed(&c->in, buf, (size_t)n) != 0) {
                        c->closing = 1;
                    } else {
                        cJSON *req = NULL;
                        int rc;
                        while (!c->closing && (rc = stream_next(&c->in, &req)) == 1) {
                            handle_request(i, req);
                            cJSON_Delete(req);
                        }
                        if (!c->closing && rc < 0) c->closing = 1;
                    }
                }
            }

            // Ngắt các kết nối mở ra nhưng không gửi HELLO/LOGIN/REGISTER/RESUME quá 15 giây (chống chiếm slot rác)
            time_t inv_now = time(NULL);
            if (!c->name[0] && inv_now - c->connected >= 15) c->closing = 1;

            // Bước 6a: Heartbeat chủ động — im lặng quá 20s gửi PING_PROBE; quá 10s không có PONG thì cắt kết nối (mất Wi-Fi ngầm)
            int idle_ping_sec = server_idle_ping_sec();
            int pong_timeout_sec = server_pong_timeout_sec();
            if (!c->closing && c->name[0] && idle_ping_sec > 0) {
                if (!c->awaiting_pong && inv_now - c->last_activity >= idle_ping_sec) {
                    cJSON *probe = message("PING");
                    char pid[40];
                    snprintf(pid, sizeof(pid), "srv-ping-%d-%ld", i, (long)inv_now);
                    cJSON_AddStringToObject(probe, "request_id", pid);
                    cJSON_AddNumberToObject(probe, "ts", (double)clock_epoch_ms());
                    c->awaiting_pong = 1;
                    c->ping_sent_at = inv_now;
                    c->ping_sent_ms = clock_now_ms();
                    log_write(LOG_NET, "PING_PROBE slot=%d user=%s idle_sec=%ld",
                              i, c->name, (long)(inv_now - c->last_activity));
                    emit(i, probe);
                    cJSON_Delete(probe);
                } else if (c->awaiting_pong && inv_now - c->ping_sent_at >= pong_timeout_sec) {
                    log_write(LOG_WARN, "HEARTBEAT_TIMEOUT slot=%d user=%s wait_sec=%ld",
                              i, c->name, (long)(inv_now - c->ping_sent_at));
                    c->closing = 1;
                }
            }

            // Bước 6b: Tự động hủy lời mời thách đấu quá 30 giây, đẩy dữ liệu gửi còn dở (partial send) và dọn client lỗi
            for (int m = 0; m < MAX_PENDING_INVITES; m++) {
                if (c->invites[m].active && inv_now - c->invites[m].created_at >= 30) {
                    close_invite_slot(i, m, "expired");
                }
            }
            if (!c->closing && stream_flush(&c->out, c->fd) != 0) c->closing = 1;
            if (c->closing) disconnect_client(i);
        }

        // Bước 7: Cập nhật định kỳ đồng hồ ván đấu/grace 15s, ghép trận Elo, giải đấu và khán giả UDP quá hạn
        time_t now = time(NULL);
        match_tick();
        matchmake_tick(now);
        tournament_tick();
        udp_hub_prune_stale(&udp_hub, now);
    }

    // Bước 8: Tắt server an toàn — chờ các luồng AI kết thúc, đánh dấu ván đang dở là 'aborted' và giải phóng tài nguyên
    match_wait_ai_jobs();
    for (int r = 0; r < MAX_ROOMS; r++) {
        if (rooms[r].active) {
            storage_finish(&db, rooms[r].game, "aborted", "server_shutdown");
        }
    }
    for (int i = 0; i < MAX_CLIENTS; i++) net_close(clients[i].fd);
    udp_hub_close(&udp_hub);
    net_close(listener);
    storage_close(&db);
    log_close();
    return 0;
}
