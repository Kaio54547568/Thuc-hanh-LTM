/*
 * auth.c - Quản lý tài khoản, xác thực mật khẩu OpenSSL và phiên RESUME
 *
 * Người phụ trách: Đinh Ngọc Khánh
 * Mục đích module: xử lý toàn bộ nghiệp vụ REGISTER, LOGIN, RESUME; lưu bảng phiên
 *                  trong bộ nhớ (SessionEntry), bảo vệ tên đang giữ chỗ reconnect
 *                  trong thời gian ân hạn (grace 15s) và khôi phục phòng khi rớt mạng.
 * Luồng xử lý chính:
 *   - REGISTER: kiểm tra hợp lệ tên/mật khẩu -> chặn trùng online, grace và DB ->
 *               băm PBKDF2 -> ghi DB -> cấp session_token và gắn vào slot.
 *   - LOGIN: xác thực mật khẩu trong DB -> chặn đăng nhập trùng slot online ->
 *            cập nhật last_login_at -> cấp/tái sử dụng phiên (giữ phòng nếu cùng ván).
 *   - RESUME: tra token 64-hex còn hạn -> chặn nếu tên đang online -> đồng bộ chỉ số
 *             Elo/thành tích mới nhất từ DB -> gắn lại phòng nếu còn chỗ trống.
 */

#include "auth.h"
#include "app.h"
#include "crypto.h"
#include "rating.h"
#include "tournament.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#define MAX_SESSIONS    (MAX_CLIENTS * 2) /* Gấp đôi MAX_CLIENTS để chứa cả client online lẫn phiên đang chờ grace */
#define SESSION_TTL_SEC (24 * 3600)       /* Thời hạn sống mặc định của session_token (24 giờ) */

/*
 * SessionEntry - Bản ghi phiên đăng nhập trong bộ nhớ của server
 * Lưu thông tin định danh, chỉ số Elo/thành tích tạm và liên kết phòng đang chờ
 * reconnect (room_idx/game_id/side/disconnected_at) khi người chơi rớt mạng.
 */
typedef struct {
    int active;             /* 1 nếu slot phiên đang được sử dụng */
    char token[65];         /* Token ngẫu nhiên 64 ký tự hex (32 byte) + '\0' */
    char username[25];      /* Tên tài khoản hoặc tên khách (guest) */
    int user_id;            /* > 0 đối với tài khoản DB, 0 đối với guest */
    int elo;                /* Điểm Elo gần nhất gắn với phiên */
    int wins, losses, draws;/* Thống kê thắng, thua, hòa gần nhất */
    int room_idx;           /* >= 0 nếu đang giữ chỗ reconnect vào phòng trong rooms[] */
    int game_id;            /* Mã games.id của phòng đang chờ reconnect (tránh khôi phục nhầm phòng tái sử dụng slot) */
    int side;               /* Phe trong phòng: 0 = Trắng, 1 = Đen */
    int receipt_game_id;    /* Biên nhận idempotency: game_id gần nhất đã commit */
    char receipt_req_id[65];/* request_id gần nhất đã commit (giữ qua RESUME & GAME_OVER) */
    char receipt_type[16];  /* Loại lệnh đã commit ("MOVE" hoặc "RESIGN") */
    time_t disconnected_at; /* Mốc thời gian rớt mạng (0 nếu đang online) */
    time_t expires_at;      /* Mốc hết hạn tuyệt đối của session_token */
} SessionEntry;

static SessionEntry sessions[MAX_SESSIONS];

/**
 * @brief Kiểm tra tên lệnh JSON có thuộc nhóm xác thực (REGISTER, LOGIN, RESUME) không.
 * @param type Chuỗi loại bản tin cần kiểm tra.
 * @return 1 nếu thuộc nhóm auth, 0 nếu không.
 */
int auth_is_command(const char *type) {
    return strcmp(type, "REGISTER") == 0 ||
           strcmp(type, "LOGIN") == 0 ||
           strcmp(type, "RESUME") == 0;
}

/**
 * @brief Tìm phiên còn hạn theo chuỗi session_token (tự thu hồi slot nếu đã hết hạn).
 * @param token Chuỗi token 64 ký tự hex cần tra cứu.
 * @return Con trỏ SessionEntry hợp lệ hoặc NULL nếu không tìm thấy / hết hạn.
 */
static SessionEntry *find_session_by_token(const char *token) {
    if (!token || strlen(token) != 64) return NULL;
    time_t now = time(NULL);
    for (int k = 0; k < MAX_SESSIONS; k++) {
        if (!sessions[k].active) continue;
        if (now > sessions[k].expires_at) {
            sessions[k].active = 0;
            continue;
        }
        if (strcmp(sessions[k].token, token) == 0) return &sessions[k];
    }
    return NULL;
}

/**
 * @brief Tìm chỉ số client đang online (chưa đóng kết nối) có trùng tên người chơi.
 * @param name Tên người chơi cần kiểm tra.
 * @return Chỉ số slot trong clients[] nếu đang online, -1 nếu không tìm thấy.
 */
static int find_online_slot_by_name(const char *name) {
    for (int k = 0; k < MAX_CLIENTS; k++) {
        if (clients[k].fd != NET_INVALID && !clients[k].closing &&
            strcmp(clients[k].name, name) == 0) {
            return k;
        }
    }
    return -1;
}

/**
 * @brief Tìm phiên đang giữ chỗ reconnect trong cửa sổ ân hạn (grace 15s) theo tên.
 *
 * Đối chiếu đồng thời room_idx, rooms[].active, games.id và thời gian kể từ lúc
 * rớt mạng nhỏ hơn match_reconnect_grace_sec() (mặc định 15s) để đảm bảo không
 * nhận nhầm phòng cũ đã kết thúc hoặc slot phòng vừa được tái sử dụng.
 *
 * @param name Tên người chơi cần tra cứu.
 * @return Con trỏ SessionEntry đang trong thời gian grace, hoặc NULL nếu không có.
 */
static SessionEntry *find_grace_session_by_name(const char *name) {
    time_t now = time(NULL);
    int grace = match_reconnect_grace_sec();
    for (int k = 0; k < MAX_SESSIONS; k++) {
        SessionEntry *se = &sessions[k];
        if (!se->active || strcmp(se->username, name) != 0) continue;
        if (now > se->expires_at) {
            se->active = 0;
            continue;
        }
        if (se->room_idx >= 0 && se->disconnected_at > 0 && grace > 0 &&
            rooms[se->room_idx].active && rooms[se->room_idx].game == se->game_id &&
            (now - se->disconnected_at) < grace) {
            return se;
        }
    }
    return NULL;
}

/**
 * @brief Cấp phát hoặc tái sử dụng SessionEntry cho người chơi và sinh token mới.
 *
 * Ưu tiên tái sử dụng slot cũ của cùng username để tránh tích tụ nhiều token rác;
 * nếu slot cũ đang gắn với một ván đấu chưa kết thúc thì giữ lại room_idx/game_id/side
 * để cho phép người chơi nối lại sau khi LOGIN.
 *
 * @param username Tên người chơi.
 * @param user_id ID tài khoản DB (> 0) hoặc 0 đối với guest.
 * @param elo Điểm Elo hiện tại (tự đưa về ELO_DEFAULT nếu <= 0).
 * @param wins Số trận thắng.
 * @param losses Số trận thua.
 * @param draws Số trận hòa.
 * @return Con trỏ SessionEntry mới đã cấp token, hoặc NULL nếu sinh RNG thất bại.
 */
static SessionEntry *alloc_session_for_user(const char *username, int user_id,
                                            int elo, int wins, int losses, int draws) {
    time_t now = time(NULL);
    int slot = -1;
    /* Bước 1: Tìm slot cũ của cùng username, hoặc slot trống / hết hạn đầu tiên. */
    for (int k = 0; k < MAX_SESSIONS; k++) {
        if (sessions[k].active && strcmp(sessions[k].username, username) == 0) {
            /* Tái sử dụng slot cũ nếu trùng username để tránh phát sinh nhiều token rác. */
            slot = k;
            break;
        }
        if (slot < 0 && (!sessions[k].active || now > sessions[k].expires_at)) {
            slot = k;
        }
    }
    if (slot < 0) slot = 0;

    /* Bước 2: Bảo lưu thông tin phòng đang hoạt động (nếu có) trước khi xóa trắng slot. */
    SessionEntry preserved = sessions[slot];
    int keep_room = (preserved.active && strcmp(preserved.username, username) == 0 &&
                     preserved.room_idx >= 0 && rooms[preserved.room_idx].active &&
                     rooms[preserved.room_idx].game == preserved.game_id);

    /* Bước 3: Khởi tạo phiên mới, sinh session_token 32 byte (64 hex) và gia hạn TTL. */
    SessionEntry *se = &sessions[slot];
    memset(se, 0, sizeof(*se));
    se->active = 1;
    if (!crypto_random_hex(se->token, 32)) {
        se->active = 0;
        return NULL;
    }
    snprintf(se->username, sizeof(se->username), "%s", username);
    se->user_id = user_id;
    se->elo = (elo > 0) ? elo : ELO_DEFAULT;
    se->wins = wins;
    se->losses = losses;
    se->draws = draws;
    se->room_idx = keep_room ? preserved.room_idx : -1;
    se->game_id = keep_room ? preserved.game_id : 0;
    se->side = keep_room ? preserved.side : -1;
    if (preserved.active && strcmp(preserved.username, username) == 0) {
        se->receipt_game_id = preserved.receipt_game_id;
        snprintf(se->receipt_req_id, sizeof(se->receipt_req_id), "%s", preserved.receipt_req_id);
        snprintf(se->receipt_type, sizeof(se->receipt_type), "%s", preserved.receipt_type);
    }
    se->expires_at = now + SESSION_TTL_SEC;
    return se;
}

/**
 * @brief Gửi bản tin AUTH_OK kèm thông tin tài khoản, session_token và cổng UDP.
 * @param i Chỉ số client trong mảng clients[].
 * @param req Gói tin yêu cầu gốc (để dội lại request_id nếu có).
 * @param active_room_id Mã games.id của phòng vừa khôi phục (-1 nếu không ở phòng nào).
 */
static void send_auth_ok(int i, const cJSON *req, int active_room_id) {
    Client *c = &clients[i];
    cJSON *resp = message("AUTH_OK");
    const char *id = json_string(req, "request_id");
    if (*id) cJSON_AddStringToObject(resp, "request_id", id);
    cJSON_AddNumberToObject(resp, "user_id", c->user_id);
    cJSON_AddStringToObject(resp, "username", c->name);
    cJSON_AddNumberToObject(resp, "elo", c->elo);
    cJSON_AddNumberToObject(resp, "wins", c->wins);
    cJSON_AddNumberToObject(resp, "losses", c->losses);
    cJSON_AddNumberToObject(resp, "draws", c->draws);
    cJSON_AddStringToObject(resp, "session_token", c->session_token);
    cJSON_AddNumberToObject(resp, "udp_port", (udp_hub.fd != NET_INVALID) ? (double)udp_hub.port : 0.0);
    cJSON_AddNumberToObject(resp, "active_room_id", active_room_id);
    emit(i, resp);
    cJSON_Delete(resp);
}

/**
 * @brief Gắn phiên vào Client slot i và khôi phục vào phòng cũ nếu còn chỗ trong grace.
 *
 * Sau khi gắn lại slot người chơi vào Room, server xóa mốc disconnect_at của phe đó,
 * gửi AUTH_OK -> cập nhật sảnh (lobby) -> gửi lại STATE mới nhất để client đồng bộ bàn cờ.
 *
 * @param i Chỉ số client trong mảng clients[].
 * @param se Phiên SessionEntry cần gắn.
 * @param req Gói tin yêu cầu gốc.
 * @return 1 khi hoàn tất gắn phiên.
 */
static int attach_session_to_client(int i, SessionEntry *se, const cJSON *req) {
    // Bước 1: Sao chép thông tin định danh, Elo, thành tích và session_token từ phiên sang Client đang kết nối
    Client *c = &clients[i];
    snprintf(c->name, sizeof(c->name), "%s", se->username);
    c->user_id = se->user_id;
    c->elo = (se->elo > 0) ? se->elo : ELO_DEFAULT;
    c->wins = se->wins;
    c->losses = se->losses;
    c->draws = se->draws;
    snprintf(c->session_token, sizeof(c->session_token), "%s", se->token);

    // Bước 2: Nếu phiên đang giữ chỗ trong phòng hợp lệ (khớp cả room_idx lẫn game_id) và ghế còn trống -> nối lại phòng cũ
    int resumed_room = -1;
    int resumed_side = -1;
    int active_room_id = -1;
    if (se->room_idx >= 0 && se->room_idx < MAX_ROOMS) {
        int r = se->room_idx;
        Room *room = &rooms[r];
        if (room->active && room->game == se->game_id &&
            (se->side == 0 || se->side == 1) && room->players[se->side] < 0) {
            // Gắn lại kết nối TCP mới vào ghế cũ và xóa mốc rớt mạng (dừng đếm 15s grace period)
            room->players[se->side] = i;
            room->disconnect_at[se->side] = 0;
            c->room = r;
            c->last_game_id = room->game;
            int other = room->players[1 - se->side];
            c->last_opponent = other;
            if (other >= 0) clients[other].last_opponent = i;
            c->last_side = se->side;
            snprintf(c->last_time_control, sizeof(c->last_time_control), "%s", room->time_control);
            resumed_room = r;
            resumed_side = se->side;
            active_room_id = room->game;
        }
    }

    // Bước 3: Xóa cờ chờ reconnect và gia hạn thời gian sống token thêm 24 giờ
    se->room_idx = -1;
    se->game_id = 0;
    se->side = -1;
    se->disconnected_at = 0;
    se->expires_at = time(NULL) + SESSION_TTL_SEC;

    // Cập nhật lại slot mới của người chơi trong các giải đấu Knockout đang diễn ra (nếu có)
    tournament_on_client_resume(i, c->user_id, c->name);

    // Bước 4: Gửi AUTH_OK, đẩy Lobby mới và phát lại toàn bộ STATE bàn cờ nếu vừa khôi phục ván đấu
    send_auth_ok(i, req, active_room_id);
    lobby();
    if (resumed_room >= 0) {
        Room *room = &rooms[resumed_room];
        state(resumed_room, room->last_move, json_string(req, "request_id"));
        // Phát lại lời đề nghị tạm dừng / xin hòa đang chờ đối phương phản hồi (nếu có) để không bị kẹt sau RESUME
        if (room->pause_offer_side == 1 - resumed_side) {
            cJSON *pev = message("PAUSE_OFFERED");
            cJSON_AddNumberToObject(pev, "room_id", room->game);
            cJSON_AddStringToObject(pev, "from", room->player_names[1 - resumed_side]);
            emit(i, pev);
            cJSON_Delete(pev);
        }
        if (room->draw_offer_side == 1 - resumed_side) {
            cJSON *dev = message("DRAW_OFFERED");
            cJSON_AddNumberToObject(dev, "room_id", room->game);
            cJSON_AddStringToObject(dev, "from", (1 - resumed_side) ? "black" : "white");
            emit(i, dev);
            cJSON_Delete(dev);
        }
    }
    return 1;
}

/**
 * @brief Cấp phiên tạm (session_token 64 ký tự hex) cho khách khi đăng nhập bằng HELLO.
 * @param i Chỉ số client trong mảng clients[].
 * @param out_token Bộ đệm nhận chuỗi token hex (64 ký tự + '\0').
 */
void auth_issue_guest_token(int i, char out_token[65]) {
    out_token[0] = '\0';
    SessionEntry *se = alloc_session_for_user(clients[i].name, 0, ELO_DEFAULT, 0, 0, 0);
    if (!se) return;
    snprintf(clients[i].session_token, sizeof(clients[i].session_token), "%s", se->token);
    snprintf(out_token, 65, "%s", se->token);
}

/**
 * @brief Cập nhật trạng thái phiên khi client i ngắt kết nối để giữ chỗ reconnect.
 * @param i Chỉ số client vừa ngắt kết nối.
 * @param room_idx Chỉ số phòng đang chơi (>= 0 nếu đang trong ván, -1 nếu ở sảnh).
 * @param game_id Mã định danh ván đấu (games.id) dùng để đối chiếu khi nối lại.
 * @param side Phe của người chơi trong phòng (0 = Trắng, 1 = Đen).
 */
void auth_on_disconnect(int i, int room_idx, int game_id, int side) {
    SessionEntry *se = find_session_by_token(clients[i].session_token);
    if (!se) return;
    se->elo = clients[i].elo;
    se->wins = clients[i].wins;
    se->losses = clients[i].losses;
    se->draws = clients[i].draws;
    se->disconnected_at = time(NULL);
    if (room_idx >= 0 && game_id > 0 && (side == 0 || side == 1)) {
        se->room_idx = room_idx;
        se->game_id = game_id;
        se->side = side;
    } else {
        se->room_idx = -1;
        se->game_id = 0;
        se->side = -1;
    }
}

/**
 * @brief Xóa liên kết phòng khỏi mọi phiên đang trỏ tới ván đấu game_id đã kết thúc.
 * @param game_id Mã định danh ván đấu đã kết thúc.
 */
void auth_clear_room_sessions(int game_id) {
    if (game_id <= 0) return;
    for (int k = 0; k < MAX_SESSIONS; k++) {
        if (sessions[k].active && sessions[k].game_id == game_id) {
            sessions[k].room_idx = -1;
            sessions[k].game_id = 0;
            sessions[k].side = -1;
        }
    }
}

/**
 * @brief Kiểm tra tên người chơi có đang giữ chỗ reconnect trong cửa sổ grace (15s) không.
 *
 * Dùng khi xử lý REGISTER hoặc HELLO (khách) để ngăn người khác chiếm mất tên của
 * người chơi vừa rớt mạng tạm thời trong khi phòng vẫn đang chờ nối lại.
 *
 * @param name Tên người chơi cần kiểm tra.
 * @return 1 nếu tên đang trong thời gian grace, 0 nếu không.
 */
int auth_name_in_grace(const char *name) {
    return find_grace_session_by_name(name) != NULL;
}

// Ghi lại biên nhận idempotency (request_id gần nhất đã commit) vào phiên để chống xử lý lặp MOVE/RESIGN qua RESUME
void auth_record_receipt(int i, int game_id, const char *req_id, const char *type) {
    if (i < 0 || i >= MAX_CLIENTS || game_id <= 0 || !req_id || !*req_id || !type || !*type) return;
    SessionEntry *se = find_session_by_token(clients[i].session_token);
    if (!se) return;
    se->receipt_game_id = game_id;
    snprintf(se->receipt_req_id, sizeof(se->receipt_req_id), "%s", req_id);
    snprintf(se->receipt_type, sizeof(se->receipt_type), "%s", type);
}

// Kiểm tra xem lệnh (game_id, request_id, type) đã được xử lý ở phiên này chưa (trả về 1 nếu trùng)
int auth_has_receipt(int i, int game_id, const char *req_id, const char *type) {
    if (i < 0 || i >= MAX_CLIENTS || game_id <= 0 || !req_id || !*req_id || !type || !*type) return 0;
    SessionEntry *se = find_session_by_token(clients[i].session_token);
    if (!se) return 0;
    return (se->receipt_game_id == game_id &&
            strcmp(se->receipt_req_id, req_id) == 0 &&
            strcmp(se->receipt_type, type) == 0);
}

/**
 * @brief Xử lý các lệnh REGISTER, LOGIN, RESUME cho client tại slot i.
 *
 * Chống chiếm tên xuyên suốt cả ba nhánh:
 *   - Bước 1: Từ chối nếu slot hiện tại đã định danh (tránh đổi tên giữa phiên).
 *   - Bước 2 (RESUME): tra token còn hạn, chặn nếu tên đó đang online ở slot khác,
 *     đồng bộ lại Elo/thành tích từ DB (nếu là tài khoản) rồi khôi phục phiên/phòng.
 *   - Bước 3 (REGISTER): kiểm tra độ dài mật khẩu, chặn trùng với người đang online,
 *     tên đang trong cửa sổ grace 15s, hoặc tài khoản đã có trong DB; sau đó băm mật khẩu
 *     PBKDF2 và tạo tài khoản mới.
 *   - Bước 4 (LOGIN): xác thực mật khẩu DB, chặn đăng nhập trùng slot đang online,
 *     cập nhật last_login_at và tái sử dụng phiên (giữ phòng nếu còn trong grace).
 *
 * @param i Chỉ số client trong mảng clients[].
 * @param req Gói tin JSON yêu cầu.
 */
void auth_handle(int i, const cJSON *req) {
    Client *c = &clients[i];
    const char *type = json_string(req, "type");

    // Bước 1: Chặn một kết nối đã đăng nhập gửi lại lệnh xác thực để đổi tên giữa phiên
    if (c->name[0]) {
        error(i, "ALREADY_JOINED", req);
        return;
    }

    // Bước 2: Luồng RESUME — khôi phục phiên bằng session_token 64 hex (hỗ trợ cả tài khoản lẫn khách)
    if (strcmp(type, "RESUME") == 0) {
        const char *tok = json_string(req, "session_token");
        SessionEntry *se = find_session_by_token(tok);
        if (!se) {
            error(i, "SESSION_EXPIRED", req);
            return;
        }
        // Không cho phép mở 2 kết nối song song dùng chung 1 tên đang online
        if (find_online_slot_by_name(se->username) >= 0) {
            error(i, "ALREADY_JOINED", req);
            return;
        }
        // Đồng bộ lại điểm Elo và thắng/thua/hòa mới nhất từ SQLite trước khi gắn lại phiên
        if (se->user_id > 0) {
            StorageUser u;
            if (storage_find_user(&db, se->username, &u)) {
                se->elo = u.elo;
                se->wins = u.wins;
                se->losses = u.losses;
                se->draws = u.draws;
            }
        }
        attach_session_to_client(i, se, req);
        log_write(LOG_INFO, "Client slot=%d resumed '%s' (user_id=%d, room=%d)",
                  i, c->name, c->user_id, c->room);
        return;
    }

    const char *username = json_string(req, "username");
    const char *password = json_string(req, "password");
    if (!valid_name(username)) {
        error(i, "BAD_NAME", req);
        return;
    }

    // Bước 3: Luồng REGISTER — kiểm tra hợp lệ, chặn trùng tên, băm mật khẩu PBKDF2 rồi lưu SQLite
    if (strcmp(type, "REGISTER") == 0) {
        if (strlen(password) < 6 || strlen(password) > 128) {
            error(i, "BAD_PASSWORD", req);
            return;
        }
        // Chặn trùng tên trên cả 3 nguồn: đang online, đang giữ chỗ grace 15s và đã tồn tại trong DB
        StorageUser existing;
        if (find_online_slot_by_name(username) >= 0 ||
            auth_name_in_grace(username) ||
            storage_find_user(&db, username, &existing)) {
            error(i, "NAME_TAKEN", req);
            return;
        }

        // Băm mật khẩu bằng OpenSSL PBKDF2-HMAC-SHA256 kèm salt ngẫu nhiên 16 byte (không lưu plaintext)
        char hash[CRYPTO_HASH_MAX];
        if (!crypto_hash_password(password, hash, sizeof(hash))) {
            error(i, "STORAGE_ERROR", req);
            return;
        }
        int uid = storage_create_user(&db, username, hash, ELO_DEFAULT);
        if (uid <= 0) {
            error(i, "NAME_TAKEN", req);
            return;
        }
        // Tạo phiên mới trong RAM và đăng nhập luôn cho người dùng vừa đăng ký
        SessionEntry *se = alloc_session_for_user(username, uid, ELO_DEFAULT, 0, 0, 0);
        if (!se) {
            error(i, "STORAGE_ERROR", req);
            return;
        }
        attach_session_to_client(i, se, req);
        log_write(LOG_INFO, "Registered user '%s' id=%d slot=%d", c->name, uid, i);
        return;
    }

    // Bước 4: Luồng LOGIN — tra DB, xác minh mật khẩu bằng PBKDF2 constant-time, cập nhật last_login_at và cấp token
    StorageUser user;
    if (!storage_find_user(&db, username, &user) ||
        !crypto_verify_password(password, user.password_hash)) {
        error(i, "AUTH_FAILED", req);
        return;
    }
    // Chặn hai kết nối đồng thời đăng nhập cùng một tài khoản đang online
    if (find_online_slot_by_name(username) >= 0) {
        error(i, "ALREADY_JOINED", req);
        return;
    }

    storage_touch_login(&db, user.id);
    SessionEntry *se = alloc_session_for_user(user.username, user.id,
                                              user.elo, user.wins, user.losses, user.draws);
    if (!se) {
        error(i, "STORAGE_ERROR", req);
        return;
    }
    attach_session_to_client(i, se, req);
    log_write(LOG_INFO, "Logged in user '%s' id=%d elo=%d slot=%d",
              c->name, c->user_id, c->elo, i);
}
