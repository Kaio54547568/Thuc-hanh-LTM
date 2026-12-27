/*
 * match.c - Điều phối ván đấu giữa mạng, luật cờ vua, đồng hồ, AI và lưu trữ SQLite
 *
 * Người phụ trách: Dùng chung cả nhóm (ranh giới từng phần):
 *   - Đinh Ngọc Khánh : Reconnect grace 15 giây (`match_reconnect_grace_sec`, nhánh hết hạn trong `match_tick`).
 *   - Tạ Hoàng Việt   : Mẫu Copy-then-Commit, AI chạy nền bằng `pthread` (`AiJob`/`AiResult`/`ai_worker_main`/
 *                       `poll_ai_results`), ván Custom FEN, Profile/Leaderboard/History/Replay,
 *                       và xác định kết quả ván đấu (chiếu hết, hòa, hết giờ).
 *   - Lộc             : Đồng bộ `MOVE`/`STATE`/Idempotency (`last_game_req_id`), `GAME_OVER`,
 *                       `EXPORT_PGN`, điều khiển ván (cầu hòa, tạm dừng, tái đấu),
 *                       `CHAT` 2 kênh (match/spectator) và phát `UDP_STATE` qua `udp_hub_broadcast_room`.
 *
 * Mục đích module:
 *   Làm lớp trung gian giữa tầng mạng TCP/UDP, engine cờ `chess.*`, engine AI `ai.*`
 *   và kho SQLite `storage.*`.
 *
 * Nguyên tắc an toàn (Copy-then-Commit):
 *   Luôn thử nước đi trên bản sao bàn cờ `next` và ghi transaction vào SQLite thành công
 *   rồi mới cập nhật trạng thái `Room` và phát `STATE`/`GAME_OVER` tới hai client.
 */

#include "app.h"
#include "ai.h"
#include "auth.h"
#include "matchmake.h"
#include "rating.h"
#include "tournament.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <pthread.h>
#include <unistd.h>
#endif

#define STD_INITIAL_FEN "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1" /* Thế cờ chuẩn ban đầu để nhận biết ván Custom FEN khi xuất PGN */

static int commit_room_move(int r, int side, int actor_idx, const char *uci,
                            const char *req_id, const cJSON *req_for_err, int *out_ended);
static void perform_ai_turn(int r);

#ifndef _WIN32
/* Gói công việc cấp phát trên heap truyền vào luồng nền pthread để tính nước đi AI không chặn event loop poll(). */
typedef struct {
    int room_idx;      /* Chỉ số phòng trong mảng `rooms[]` để đối chiếu khi nhận kết quả */
    int game_id;       /* Mã ván DB giúp loại bỏ kết quả cũ nếu phòng đã bị tái sử dụng cho ván khác */
    int expected_ply;  /* Số nửa nước tại thời điểm giao việc; tránh áp dụng stale result nếu bàn cờ đã đổi */
    int ai_side;       /* Phe AI cầm (0 = trắng, 1 = đen) */
    int depth;         /* Độ sâu tìm kiếm Minimax/Alpha-Beta */
    Chess board;       /* Bản sao độc lập của bàn cờ để luồng AI đọc mà không race condition với main thread */
} AiJob;

/* Kết quả do luồng AI ghi lại vào hàng đợi `g_ai_results[]` để main thread lấy về áp dụng an toàn. */
typedef struct {
    int valid;         /* Cờ 1 nếu ô đang chứa kết quả chưa được main thread thu hoạch */
    int room_idx;      /* Chỉ số phòng tương ứng */
    int game_id;       /* Mã ván DB để chống áp dụng nhầm sang ván mới */
    int expected_ply;  /* Số nửa nước kỳ vọng để phát hiện kết quả lỗi thời (stale) */
    int ai_side;       /* Phe AI tương ứng với nước đi được tính */
    int ok;            /* 1 nếu `ai_best_move()` tìm được nước đi hợp lệ, 0 nếu thất bại */
    int eval_cp;       /* Điểm đánh giá thế cờ tính theo centipawn */
    char uci[6];       /* Nước đi tốt nhất theo chuẩn UCI (vd "e2e4", "e7e8q") */
} AiResult;

static pthread_mutex_t g_ai_mutex = PTHREAD_MUTEX_INITIALIZER; /* Mutex bảo vệ `g_ai_results[]` và bộ đếm `g_ai_active_jobs` giữa main thread và các worker AI */
static AiResult g_ai_results[MAX_ROOMS];                       /* Bộ đệm kết quả chờ main thread thu thập trong `poll_ai_results()` */
static int g_ai_active_jobs = 0;                               /* Số luồng AI đang chạy nền; dùng khi server tắt để chờ hoàn tất an toàn */

/**
 * @brief Hàm thực thi của luồng nền POSIX (`pthread`) tính nước đi AI cho một phòng.
 *
 * Luồng xử lý:
 *   - Bước 1: Gọi `ai_best_move()` trên bản sao `job->board` (không giữ mutex khi tính
 *     toán nặng để tránh chặn event loop chính).
 *   - Bước 2: Khóa `g_ai_mutex`, ghi kết quả vào ô trống đầu tiên trong `g_ai_results[]`
 *     và giảm `g_ai_active_jobs`.
 *   - Bước 3: Mở khóa và giải phóng vùng nhớ `job` đã cấp phát bằng `malloc()`.
 *
 * @param arg Con trỏ tới `AiJob` đã cấp phát trên heap.
 * @return Luôn trả `NULL` theo quy ước `pthread_create`.
 */
static void *ai_worker_main(void *arg) {
    /* Bước 1: Tính nước đi tốt nhất trên bản sao bàn cờ độc lập ngoài vùng khóa mutex. */
    AiJob *job = (AiJob *)arg;
    char best_uci[6] = "";
    int eval_cp = 0;
    int ok = ai_best_move(&job->board, job->depth, best_uci, &eval_cp);

    /* Bước 2: Đẩy kết quả vào bộ đệm dùng chung dưới sự bảo vệ của `g_ai_mutex`. */
    pthread_mutex_lock(&g_ai_mutex);
    for (int k = 0; k < MAX_ROOMS; k++) {
        if (!g_ai_results[k].valid) {
            g_ai_results[k].valid = 1;
            g_ai_results[k].room_idx = job->room_idx;
            g_ai_results[k].game_id = job->game_id;
            g_ai_results[k].expected_ply = job->expected_ply;
            g_ai_results[k].ai_side = job->ai_side;
            g_ai_results[k].ok = ok;
            g_ai_results[k].eval_cp = eval_cp;
            snprintf(g_ai_results[k].uci, sizeof(g_ai_results[k].uci), "%s", best_uci);
            break;
        }
    }
    if (g_ai_active_jobs > 0) g_ai_active_jobs--;
    pthread_mutex_unlock(&g_ai_mutex);

    /* Bước 3: Giải phóng gói việc vì luồng chạy ở chế độ detached. */
    free(job);
    return NULL;
}

/**
 * @brief Thu hoạch kết quả từ các luồng AI nền và áp dụng vào phòng trên main thread.
 *
 * Vì chỉ main thread được phép sửa `rooms[]`, ghi SQLite và gọi `emit()`,
 * hàm này gom kết quả dưới mutex rồi mới kiểm tra tính mới (freshness) và commit.
 *
 * Luồng xử lý:
 *   - Bước 1: Khóa `g_ai_mutex`, chép toàn bộ kết quả `valid` ra mảng cục bộ `ready[]`
 *     và xóa cờ để giải phóng mutex thật nhanh.
 *   - Bước 2: Với từng kết quả, đối chiếu `room->active`, `room->game == game_id`
 *     (tránh kết quả của ván cũ khi slot phòng bị tái sử dụng), xóa cờ `ai_thinking`.
 *   - Bước 3: Kiểm tra `ok`, `!paused`, `room->ply == expected_ply` và đúng lượt AI
 *     để loại bỏ hoàn toàn stale result trước khi gọi `commit_room_move()`.
 */
static void poll_ai_results(void) {
    AiResult ready[MAX_ROOMS];
    int count = 0;

    /* Bước 1: Sao chép nhanh các kết quả sẵn sàng rồi nhả mutex ngay. */
    pthread_mutex_lock(&g_ai_mutex);
    for (int k = 0; k < MAX_ROOMS; k++) {
        if (g_ai_results[k].valid) {
            ready[count++] = g_ai_results[k];
            g_ai_results[k].valid = 0;
        }
    }
    pthread_mutex_unlock(&g_ai_mutex);

    /* Bước 2 & 3: Lọc stale result theo `game_id`, `expected_ply`, `paused` và lượt đi rồi mới commit. */
    for (int k = 0; k < count; k++) {
        int r = ready[k].room_idx;
        if (r < 0 || r >= MAX_ROOMS) continue;
        Room *room = &rooms[r];
        if (!room->active || room->game != ready[k].game_id) continue;
        room->ai_thinking = 0;
        if (!ready[k].ok || room->paused ||
            room->ply != ready[k].expected_ply ||
            room->chess.turn != ready[k].ai_side) {
            continue;
        }
        log_write(LOG_INFO, "AI_THREAD done room=%d game=%d uci=%s eval_cp=%d",
                  r, room->game, ready[k].uci, ready[k].eval_cp);
        int ended = 0;
        commit_room_move(r, ready[k].ai_side, -1, ready[k].uci, "", NULL, &ended);
    }
}

/**
 * @brief Chờ tối đa ~2 giây cho các luồng AI nền đang chạy kết thúc trước khi tắt server.
 *
 * Giúp tránh trường hợp luồng detached vẫn truy cập tài nguyên đã đóng khi `main()` thoát.
 */
void match_wait_ai_jobs(void) {
    struct timespec ts = {0, 10000000L};
    for (int step = 0; step < 200; step++) {
        pthread_mutex_lock(&g_ai_mutex);
        int pending = g_ai_active_jobs;
        pthread_mutex_unlock(&g_ai_mutex);
        if (pending == 0) break;
        nanosleep(&ts, NULL);
    }
}
#else
/* Bản stub khi biên dịch không bật pthread: không thực thi luồng nền AI. */
static void poll_ai_results(void) {}
/* Bản stub khi biên dịch không bật pthread: không cần chờ tác vụ AI. */
void match_wait_ai_jobs(void) {}
#endif

/**
 * @brief Đếm số lần thế cờ có khóa `key` đã xuất hiện trong lịch sử lặp vị trí của phòng.
 *
 * Dùng để phát hiện hòa do lặp lại thế cờ 3 lần (threefold repetition).
 *
 * @param room Con trỏ tới phòng đấu đang hoạt động.
 * @param key Khóa vị trí đã rút gọn từ `chess_position_key()`.
 * @return Số lần `key` xuất hiện trước đó trong `room->pos_history`.
 */
static int count_position_repeats(const Room *room, const char *key) {
    int count = 0;
    for (int i = 0; i < room->pos_count; i++) {
        if (strcmp(room->pos_history[i], key) == 0) count++;
    }
    return count;
}

/**
 * @brief Chuyển mã phe (0 hoặc 1) sang chuỗi JSON `"white"`/`"black"`.
 *
 * @param side Mã phe (0 = trắng, 1 = đen, giá trị khác trả chuỗi rỗng).
 * @return Chuỗi hằng mô tả phe.
 */
static const char *offer_side_str(int side) {
    if (side == 0) return "white";
    if (side == 1) return "black";
    return "";
}

/**
 * @brief Tính thời gian còn lại theo thời gian thực (mili-giây, không âm) cho phe `side`.
 *
 * Nếu ván đang chạy và đúng lượt của `side`, trừ thêm khoảng thời gian đã trôi qua
 * kể từ `room->last_turn_ms` để giá trị gửi cho client/UDP luôn chính xác.
 *
 * @param room Con trỏ tới phòng đấu.
 * @param side Phe cần tính đồng hồ (0 = trắng, 1 = đen).
 * @param now_ms Mốc thời gian monotonic hiện tại (ms).
 * @return Số ms còn lại (>= 0), hoặc 0 nếu ván không tính giờ.
 */
int64_t match_room_time_left_ms(const Room *room, int side, int64_t now_ms) {
    if (!room->timed) return 0;
    int64_t rem = room->time_left_ms[side];
    if (!room->paused && room->chess.turn == side) {
        rem -= (now_ms - room->last_turn_ms);
    }
    return rem > 0 ? rem : 0;
}

/**
 * @brief Wrapper nội bộ gọi `match_room_time_left_ms()` trong `match.c`.
 *
 * @param room Con trỏ tới phòng đấu.
 * @param side Phe cần tính (0 = trắng, 1 = đen).
 * @param now_ms Mốc thời gian monotonic hiện tại (ms).
 * @return Số ms còn lại (>= 0).
 */
static int64_t live_time_left_ms(const Room *room, int side, int64_t now_ms) {
    return match_room_time_left_ms(room, side, now_ms);
}

/**
 * @brief Xác minh client `i` đang ở trong phòng hợp lệ và khớp `room_id` gửi kèm.
 *
 * Nếu không khớp, hàm tự gửi mã lỗi `NOT_IN_GAME` hoặc `BAD_ROOM` cho client.
 *
 * @param i Chỉ số slot client gửi yêu cầu.
 * @param req Bản tin JSON chứa trường `room_id`.
 * @param out_room_idx Con trỏ nhận chỉ số phòng trong `rooms[]` (có thể NULL).
 * @param out_side Con trỏ nhận phe của client: 0 = trắng, 1 = đen (có thể NULL).
 * @return 1 nếu hợp lệ, 0 nếu đã trả lỗi cho client.
 */
static int require_active_room(int i, const cJSON *req, int *out_room_idx, int *out_side) {
    int r = clients[i].room;
    if (r < 0 || !rooms[r].active) {
        error(i, "NOT_IN_GAME", req);
        return 0;
    }
    Room *room = &rooms[r];
    const cJSON *rid = cJSON_GetObjectItemCaseSensitive(req, "room_id");
    if (!cJSON_IsNumber(rid) || rid->valuedouble != room->game) {
        error(i, "BAD_ROOM", req);
        return 0;
    }
    if (out_room_idx) *out_room_idx = r;
    if (out_side) *out_side = (room->players[0] == i) ? 0 : 1;
    return 1;
}

/**
 * @brief Khởi tạo phòng đấu mới, nạp bàn cờ (mặc định hoặc Custom FEN) và ghi bản ghi DB.
 *
 * Luồng xử lý:
 *   - Bước 1: Kiểm tra cú pháp chế độ thời gian `time_control` qua `clock_parse_control()`.
 *   - Bước 2: Tìm slot trống đầu tiên trong mảng `rooms[]`.
 *   - Bước 3: Dựng đối tượng `Room` cục bộ và nạp bàn cờ từ `custom_fen` (nếu có) hoặc thế chuẩn.
 *   - Bước 4: Lưu bản ghi ván mới vào SQLite bằng `storage_start_ex()` (chưa kích hoạt `rooms[r]` nếu lỗi DB).
 *   - Bước 5: Ghi nhận phòng vào `rooms[r]`, liên kết hai client (xóa `last_game_req_id` cũ để
 *     tránh đụng độ Idempotency với ván trước) và khởi động mốc `last_turn_ms`.
 *
 * @param white_idx Slot client cầm trắng (`-1` nếu là AI).
 * @param black_idx Slot client cầm đen (`-1` nếu là AI).
 * @param mode Chế độ chơi (`"pvp"`, `"vs_ai"`, `"custom"`, `"tournament"`).
 * @param time_control Chuỗi cấu hình đồng hồ (vd `"300+5"`, rỗng hoặc `"untimed"`).
 * @param custom_fen Chuỗi FEN tùy chỉnh (có thể NULL/rỗng để dùng thế chuẩn).
 * @return Chỉ số phòng `r >= 0` nếu thành công; `-1` hết phòng, `-2` lỗi DB, `-3` FEN lỗi, `-4` time_control lỗi.
 */
int match_create_room(int white_idx, int black_idx, const char *mode,
                      const char *time_control, const char *custom_fen) {
    /* Bước 1: Phân tích cấu hình đồng hồ thời gian. */
    int timed = 0;
    int64_t base_ms = 0, inc_ms = 0;
    const char *tc = (time_control && *time_control) ? time_control : "untimed";
    if (!clock_parse_control(tc, &timed, &base_ms, &inc_ms)) return -4;

    /* Bước 2: Tìm slot phòng trống. */
    int r = -1;
    for (int k = 0; k < MAX_ROOMS; k++) {
        if (!rooms[k].active) {
            r = k;
            break;
        }
    }
    if (r < 0) return -1;

    /* Bước 3: Dựng bản sao `Room` cục bộ và khởi tạo thế cờ (chuẩn hoặc Custom FEN). */
    Room room;
    memset(&room, 0, sizeof(room));
    room.players[0] = white_idx;
    room.players[1] = black_idx;
    room.pause_offer_side = -1;
    room.draw_offer_side = -1;
    room.ai_side = -1;
    snprintf(room.mode, sizeof(room.mode), "%s", (mode && *mode) ? mode : "pvp");
    snprintf(room.time_control, sizeof(room.time_control), "%s", tc);
    room.timed = timed;
    room.time_left_ms[0] = base_ms;
    room.time_left_ms[1] = base_ms;
    room.increment_ms = inc_ms;
    room.last_turn_ms = clock_now_ms();

    if (custom_fen && *custom_fen) {
        if (!chess_from_fen(&room.chess, custom_fen, NULL, 0)) return -3;
        if (!chess_has_moves(&room.chess) ||
            chess_is_insufficient_material(&room.chess) ||
            chess_is_fifty_move_draw(&room.chess)) {
            return -3;
        }
    } else {
        chess_init(&room.chess);
    }
    chess_fen(&room.chess, room.initial_fen);
    chess_position_key(&room.chess, room.pos_history[0]);
    room.pos_count = 1;
    room.last_eval_cp = ai_eval(&room.chess);

    int w_id = (white_idx >= 0) ? clients[white_idx].user_id : 0;
    int b_id = (black_idx >= 0) ? clients[black_idx].user_id : 0;
    int w_elo = (white_idx >= 0 && clients[white_idx].elo > 0) ? clients[white_idx].elo : 1200;
    int b_elo = (black_idx >= 0 && clients[black_idx].elo > 0) ? clients[black_idx].elo : 1200;
    const char *w_name = (white_idx >= 0) ? clients[white_idx].name : "AI";
    const char *b_name = (black_idx >= 0) ? clients[black_idx].name : "AI";

    snprintf(room.player_names[0], sizeof(room.player_names[0]), "%s", w_name);
    snprintf(room.player_names[1], sizeof(room.player_names[1]), "%s", b_name);
    room.player_user_ids[0] = w_id;
    room.player_user_ids[1] = b_id;
    room.player_elos[0] = w_elo;
    room.player_elos[1] = b_elo;

    /* Bước 4: Ghi bản ghi khởi tạo ván vào SQLite trước khi công bố phòng đang hoạt động. */
    room.game = storage_start_ex(&db, w_id, b_id, w_name, b_name,
                                 room.mode, room.time_control, w_elo, b_elo,
                                 room.initial_fen);
    if (room.game == 0) return -2;

    /* Bước 5: Kích hoạt phòng và cập nhật liên kết/trạng thái ván gần nhất cho hai người chơi. */
    room.active = 1;
    rooms[r] = room;

    if (white_idx >= 0) {
        clients[white_idx].room = r;
        clients[white_idx].last_game_id = room.game;
        clients[white_idx].last_opponent = black_idx;
        clients[white_idx].last_side = 0;
        snprintf(clients[white_idx].last_time_control,
                 sizeof(clients[white_idx].last_time_control), "%s", tc);
        clients[white_idx].rematch_from = -1;
        clients[white_idx].last_game_req_id[0] = '\0';
    }
    if (black_idx >= 0) {
        clients[black_idx].room = r;
        clients[black_idx].last_game_id = room.game;
        clients[black_idx].last_opponent = white_idx;
        clients[black_idx].last_side = 1;
        snprintf(clients[black_idx].last_time_control,
                 sizeof(clients[black_idx].last_time_control), "%s", tc);
        clients[black_idx].rematch_from = -1;
        clients[black_idx].last_game_req_id[0] = '\0';
    }

    rooms[r].last_turn_ms = clock_now_ms();
    log_write(LOG_INFO, "Match started room=%d game=%d mode=%s tc=%s (%s vs %s)",
              r, room.game, room.mode, room.time_control, w_name, b_name);
    return r;
}

/**
 * @brief Phát bản tin `STATE` đồng bộ toàn bộ trạng thái bàn cờ tới hai người chơi và kênh UDP.
 *
 * Gửi cả chuỗi 64 ký tự `board` lẫn chuỗi `fen` chuẩn, đồng hồ thời gian thực,
 * trạng thái tạm dừng/cầu hòa, điểm đánh giá `eval_cp`, sau đó gọi
 * `udp_hub_broadcast_room()` để phát `UDP_STATE` tới khán giả vãng lai.
 *
 * @param r Chỉ số phòng đấu trong `rooms[]`.
 * @param last Nước đi vừa thực hiện dạng UCI (chuỗi rỗng nếu không có).
 * @param request_id Mã `request_id` để gắn vào bản tin (có thể NULL/rỗng).
 */
void state(int r, const char *last, const char *request_id) {
    Room *room = &rooms[r];
    Chess *g = &room->chess;

    char board[65], fen[128];
    memcpy(board, g->board, 64);
    board[64] = '\0';
    chess_fen(g, fen);

    int64_t now_ms = clock_now_ms();
    int64_t w_ms = live_time_left_ms(room, 0, now_ms);
    int64_t b_ms = live_time_left_ms(room, 1, now_ms);

    cJSON *j = message("STATE");
    cJSON_AddNumberToObject(j, "room_id", room->game);
    cJSON_AddNumberToObject(j, "ply", room->ply);
    cJSON_AddStringToObject(j, "white", room->player_names[0]);
    cJSON_AddStringToObject(j, "black", room->player_names[1]);
    cJSON_AddStringToObject(j, "board", board);
    cJSON_AddStringToObject(j, "fen", fen);
    cJSON_AddStringToObject(j, "turn", g->turn ? "black" : "white");
    cJSON_AddBoolToObject(j, "check", chess_in_check(g, g->turn));
    cJSON_AddStringToObject(j, "last_move", last);
    cJSON_AddStringToObject(j, "mode", room->mode[0] ? room->mode : "pvp");
    cJSON_AddStringToObject(j, "time_control", room->time_control[0] ? room->time_control : "untimed");
    cJSON_AddNumberToObject(j, "white_time_ms", (double)w_ms);
    cJSON_AddNumberToObject(j, "black_time_ms", (double)b_ms);
    cJSON_AddBoolToObject(j, "paused", room->paused != 0);
    cJSON_AddStringToObject(j, "pause_offer_from", offer_side_str(room->pause_offer_side));
    cJSON_AddStringToObject(j, "draw_offer_from", offer_side_str(room->draw_offer_side));
    cJSON_AddBoolToObject(j, "game_over",
                          (!chess_has_moves(g) || chess_is_insufficient_material(g) ||
                           chess_is_fifty_move_draw(g)) ? 1 : 0);
    cJSON_AddNumberToObject(j, "eval_cp", room->last_eval_cp);
    if (request_id && *request_id) {
        cJSON_AddStringToObject(j, "request_id", request_id);
    }

    for (int side = 0; side < 2; side++) {
        if (room->players[side] >= 0) emit(room->players[side], j);
    }
    cJSON_Delete(j);
    udp_hub_broadcast_room(&udp_hub, r, last, "", "");
}

/**
 * @brief Chuẩn bị cấu trúc chốt kết quả & xếp hạng nguyên tử cho giao dịch SQLite.
 */
static void prepare_settlement(const Room *room, const char *result, StorageSettlement *out) {
    memset(out, 0, sizeof(*out));
    out->white_id = room->player_user_ids[0];
    out->black_id = room->player_user_ids[1];
    out->white_elo_before = out->white_elo_after =
        (room->player_elos[0] > 0) ? room->player_elos[0] : ELO_DEFAULT;
    out->black_elo_before = out->black_elo_after =
        (room->player_elos[1] > 0) ? room->player_elos[1] : ELO_DEFAULT;

    int ranked_mode = (strcmp(room->mode, "pvp") == 0 || strcmp(room->mode, "tournament") == 0);
    int rated_result = result &&
                       (strcmp(result, "1-0") == 0 || strcmp(result, "0-1") == 0 ||
                        strcmp(result, "1/2-1/2") == 0);
    out->ranked = (ranked_mode && rated_result && out->white_id > 0 && out->black_id > 0) ? 1 : 0;
}

/**
 * @brief Xác định kết quả khi phe flagged_side hết giờ theo FIDE 6.9 (xét khả năng chiếu hết của đối phương).
 */
static void adjudicate_timeout(const Room *room, int flagged_side,
                               const char **out_res, const char **out_reason) {
    int opponent = 1 - flagged_side;
    if (!chess_side_can_mate(&room->chess, opponent)) {
        *out_res = "1/2-1/2";
        *out_reason = "timeout_insufficient_material";
    } else {
        *out_res = (flagged_side == 0) ? "0-1" : "1-0";
        *out_reason = "timeout";
    }
}

/**
 * @brief Hoàn tất đóng phòng sau khi giao dịch SQLite (kết quả + Elo) đã COMMIT thành công.
 */
static void finish_room_after_commit(int r, const char *result, const char *reason,
                                     const StorageSettlement *committed) {
    Room *room = &rooms[r];
    int w_before = committed ? committed->white_elo_before :
                   ((room->player_elos[0] > 0) ? room->player_elos[0] : ELO_DEFAULT);
    int w_after  = committed ? committed->white_elo_after  : w_before;
    int b_before = committed ? committed->black_elo_before :
                   ((room->player_elos[1] > 0) ? room->player_elos[1] : ELO_DEFAULT);
    int b_after  = committed ? committed->black_elo_after  : b_before;

    if (committed && committed->ranked) {
        if (room->players[0] >= 0) {
            int wi = room->players[0];
            clients[wi].elo = w_after;
            clients[wi].wins += committed->white_w;
            clients[wi].losses += committed->white_l;
            clients[wi].draws += committed->white_d;
        }
        if (room->players[1] >= 0) {
            int bi = room->players[1];
            clients[bi].elo = b_after;
            clients[bi].wins += committed->black_w;
            clients[bi].losses += committed->black_l;
            clients[bi].draws += committed->black_d;
        }
    }

    /* Bước 2: Gửi bản tin GAME_OVER kèm Elo trước/sau cho cả hai người chơi. */
    cJSON *j = message("GAME_OVER");
    cJSON_AddNumberToObject(j, "room_id", room->game);
    cJSON_AddStringToObject(j, "result", result);
    cJSON_AddStringToObject(j, "reason", reason);
    cJSON_AddNumberToObject(j, "white_elo_before", w_before);
    cJSON_AddNumberToObject(j, "white_elo_after", w_after);
    cJSON_AddNumberToObject(j, "black_elo_before", b_before);
    cJSON_AddNumberToObject(j, "black_elo_after", b_after);

    for (int side = 0; side < 2; side++) {
        int i = room->players[side];
        if (i >= 0) {
            emit(i, j);
            clients[i].room = -1;
        }
    }

    /* Gui GAME_OVER qua kenh TCP tin cay cho moi khan gia dang dang ky xem phong nay. */
    cJSON *sj = cJSON_Duplicate(j, 1);
    if (sj) {
        cJSON_AddBoolToObject(sj, "spectator", 1);
        for (int k = 0; k < MAX_CLIENTS; k++) {
            if (clients[k].fd != NET_INVALID && !clients[k].closing &&
                clients[k].watching_room == room->game) {
                emit(k, sj);
                udp_remove_client(k, &udp_hub);
            }
        }
        cJSON_Delete(sj);
    }
    cJSON_Delete(j);

    /* Bước 3: Xóa session reconnect, phát kết quả qua kênh UDP, thông báo giải đấu và cập nhật lobby. */
    auth_clear_room_sessions(room->game);
    udp_hub_broadcast_room(&udp_hub, r, "", result, reason);
    tournament_on_game_finish(room->game, result);
    log_write(LOG_INFO, "Match ended room=%d game=%d result=%s reason=%s",
              r, room->game, result, reason);
    room->active = 0;
    lobby();
}

/**
 * @brief Quyết toán ván đấu, cập nhật Elo nguyên tử trong SQLite rồi dọn phòng và phát sự kiện.
 *
 * @param r Chỉ số phòng đấu trong mảng `rooms`.
 * @param result Chuỗi kết quả ("1-0", "0-1", "1/2-1/2", "aborted").
 * @param reason Lý do kết thúc ván cờ.
 * @return 1 nếu ghi DB và kết thúc phòng thành công, 0 nếu lỗi DB.
 */
int match_settle_and_end_room(int r, const char *result, const char *reason) {
    if (r < 0 || r >= MAX_ROOMS || !rooms[r].active) return 0;
    Room *room = &rooms[r];
    StorageSettlement settle;
    prepare_settlement(room, result, &settle);
    if (!storage_settle_game(&db, room->game, result, reason, &settle)) {
        return 0;
    }
    finish_room_after_commit(r, result, reason, &settle);
    return 1;
}

/**
 * @brief Kết thúc phòng đấu không tính điểm Elo (dùng khi hủy trận hoặc dọn phòng lúc tắt server).
 *
 * @param r Chỉ số phòng đấu trong mảng `rooms`.
 * @param result Chuỗi kết quả cần phát tới hai bên.
 * @param reason Lý do kết thúc phòng.
 */
void end_room(int r, const char *result, const char *reason) {
    if (r < 0 || r >= MAX_ROOMS || !rooms[r].active) return;
    StorageSettlement empty;
    prepare_settlement(&rooms[r], result, &empty);
    empty.ranked = 0;
    finish_room_after_commit(r, result, reason, &empty);
}

/**
 * @brief Đọc thời gian ân hạn reconnect (giây) trước khi xử thua người chơi mất kết nối.
 *
 * Đọc từ biến môi trường `CHESS_RECONNECT_GRACE_SEC` (0 để xử thua ngay lập tức).
 * Mặc định 15 giây nếu không đặt hoặc giá trị nằm ngoài khoảng [0, 300].
 *
 * @return Số giây reconnect grace.
 */
int match_reconnect_grace_sec(void) {
    const char *env = getenv("CHESS_RECONNECT_GRACE_SEC");
    if (!env || !*env) return 15;
    char *end = NULL;
    long v = strtol(env, &end, 10);
    if (end == env || *end != '\0' || v < 0 || v > 300) return 15;
    return (int)v;
}

/**
 * @brief Cập nhật định kỳ mọi phòng đấu trong event loop (thu kết quả AI, reconnect grace, hết giờ).
 *
 * Luồng xử lý:
 *   - Bước 1: Gọi `poll_ai_results()` để thu hoạch nước đi AI đã tính xong trên luồng nền.
 *   - Bước 2: Với từng phòng đang hoạt động, kiểm tra người chơi đang mất kết nối có quá
 *     hạn `match_reconnect_grace_sec()` hay không; nếu quá hạn thì ghi DB rồi xử thua.
 *   - Bước 3: Với ván có đồng hồ và không tạm dừng, kiểm tra phe đang đến lượt đã cạn giờ
 *     chưa; nếu hết giờ thì lưu DB, gửi `STATE` cuối (0ms) và gọi `end_room(..., "timeout")`.
 */
void match_tick(void) {
    /* Bước 1: Áp dụng kết quả từ các luồng AI nền (nếu có) trên main thread. */
    poll_ai_results();
    int64_t now_ms = clock_now_ms();
    time_t now_t = time(NULL);
    int grace = match_reconnect_grace_sec();

    for (int r = 0; r < MAX_ROOMS; r++) {
        Room *room = &rooms[r];
        if (!room->active) continue;

        /* Bước 2: Kiểm tra hết hạn grace period reconnect nếu có người chơi đang mất kết nối. */
        int expired_side = -1;
        for (int side = 0; side < 2; side++) {
            if (room->players[side] < 0 && room->disconnect_at[side] > 0 &&
                (now_t - room->disconnect_at[side]) >= grace) {
                expired_side = side;
                break;
            }
        }
        if (expired_side >= 0) {
            const char *res = (expired_side == 0) ? "0-1" : "1-0";
            match_settle_and_end_room(r, res, "disconnect");
            continue;
        }

        /* Bước 3: Kiểm tra hết giờ đồng hồ nếu ván có tính giờ và không tạm dừng. */
        if (!room->timed || room->paused) continue;

        int turn = room->chess.turn;
        int64_t rem = room->time_left_ms[turn] - (now_ms - room->last_turn_ms);
        if (rem <= 0) {
            room->time_left_ms[turn] = 0;
            const char *res = NULL, *reason = NULL;
            adjudicate_timeout(room, turn, &res, &reason);
            StorageSettlement settle;
            prepare_settlement(room, res, &settle);
            if (storage_settle_game(&db, room->game, res, reason, &settle)) {
                state(r, "", "");
                finish_room_after_commit(r, res, reason, &settle);
            }
        }
    }
}

/**
 * @brief Kiểm tra tên lệnh giao thức có thuộc nhóm xử lý của `match.c` hay không.
 *
 * @param type Giá trị trường `"type"` của bản tin JSON.
 * @return 1 nếu là lệnh ván đấu/AI/hồ sơ/lịch sử/replay, 0 nếu không.
 */
int match_is_command(const char *type) {
    return strcmp(type, "MOVE") == 0 ||
           strcmp(type, "RESIGN") == 0 ||
           strcmp(type, "DRAW_OFFER") == 0 ||
           strcmp(type, "DRAW_ACCEPT") == 0 ||
           strcmp(type, "DRAW_DECLINE") == 0 ||
           strcmp(type, "PAUSE_REQ") == 0 ||
           strcmp(type, "PAUSE_RES") == 0 ||
           strcmp(type, "RESUME_GAME") == 0 ||
           strcmp(type, "REMATCH_REQ") == 0 ||
           strcmp(type, "REMATCH_RES") == 0 ||
           strcmp(type, "LEGAL_MOVES") == 0 ||
           strcmp(type, "AI_START") == 0 ||
           strcmp(type, "HINT") == 0 ||
           strcmp(type, "EXPORT_PGN") == 0 ||
           strcmp(type, "CHAT") == 0 ||
           strcmp(type, "PROFILE") == 0 ||
           strcmp(type, "LEADERBOARD") == 0 ||
           strcmp(type, "HISTORY") == 0 ||
           strcmp(type, "REPLAY") == 0;
}

/**
 * @brief Trả về danh sách toàn bộ nước đi hợp lệ (UCI) của thế cờ hiện tại trong phòng.
 *
 * @param i Chỉ số slot client yêu cầu.
 * @param req Bản tin JSON `LEGAL_MOVES` chứa `room_id`.
 */
static void handle_legal_moves(int i, const cJSON *req) {
    int r = -1;
    if (!require_active_room(i, req, &r, NULL)) return;

    char moves[256][6];
    int count = chess_legal_moves(&rooms[r].chess, moves, 256);
    cJSON *j = message("LEGAL_MOVES_LIST");
    cJSON_AddStringToObject(j, "request_id", json_string(req, "request_id"));
    cJSON_AddNumberToObject(j, "room_id", rooms[r].game);
    cJSON *arr = cJSON_AddArrayToObject(j, "moves");
    for (int k = 0; k < count && k < 256; k++) {
        cJSON_AddItemToArray(arr, cJSON_CreateString(moves[k]));
    }
    emit(i, j);
    cJSON_Delete(j);
}

/**
 * @brief Xử lý quy trình đề nghị, chấp nhận hoặc từ chối hòa (`DRAW_OFFER`/`ACCEPT`/`DECLINE`).
 *
 * @param i Chỉ số slot client gửi yêu cầu.
 * @param type Loại lệnh (`"DRAW_OFFER"`, `"DRAW_ACCEPT"` hoặc `"DRAW_DECLINE"`).
 * @param req Bản tin JSON yêu cầu.
 */
static void handle_draw(int i, const char *type, const cJSON *req) {
    int r = -1, side = 0;
    if (!require_active_room(i, req, &r, &side)) return;
    Room *room = &rooms[r];

    if (strcmp(type, "DRAW_OFFER") == 0) {
        if (room->players[1 - side] < 0) {
            error(i, "BAD_TARGET", req);
            return;
        }
        if (room->paused) {
            error(i, "GAME_PAUSED", req);
            return;
        }
        if (room->draw_offer_side >= 0) {
            error(i, "DRAW_PENDING", req);
            return;
        }
        room->draw_offer_side = side;
        cJSON *ev = message("DRAW_OFFERED");
        cJSON_AddNumberToObject(ev, "room_id", room->game);
        cJSON_AddStringToObject(ev, "from", offer_side_str(side));
        emit(room->players[1 - side], ev);
        cJSON_Delete(ev);
        reply(i, "OK", req, NULL);
        return;
    }

    if (room->draw_offer_side != 1 - side) {
        error(i, "NO_INVITE", req);
        return;
    }

    if (strcmp(type, "DRAW_DECLINE") == 0) {
        room->draw_offer_side = -1;
        cJSON *ev = message("DRAW_DECLINED");
        cJSON_AddNumberToObject(ev, "room_id", room->game);
        emit(room->players[1 - side], ev);
        cJSON_Delete(ev);
        reply(i, "OK", req, NULL);
        return;
    }

    StorageSettlement settle;
    prepare_settlement(room, "1/2-1/2", &settle);
    if (!storage_settle_game(&db, room->game, "1/2-1/2", "draw_agreed", &settle)) {
        error(i, "STORAGE_ERROR", req);
        return;
    }
    reply(i, "OK", req, NULL);
    finish_room_after_commit(r, "1/2-1/2", "draw_agreed", &settle);
}

/**
 * @brief Xử lý tạm dừng và tiếp tục ván đấu (`PAUSE_REQ`/`PAUSE_RES`/`RESUME_GAME`).
 *
 * Với ván đấu AI (`players[1 - side] < 0`), cho phép tạm dừng trực tiếp mà không cần
 * chờ đối thủ đồng ý. Khi tiếp tục (`RESUME_GAME`), đặt lại `last_turn_ms` để khoảng
 * thời gian tạm dừng không bị trừ vào đồng hồ người chơi.
 *
 * @param i Chỉ số slot client gửi yêu cầu.
 * @param type Loại lệnh tạm dừng/tiếp tục.
 * @param req Bản tin JSON yêu cầu.
 */
static void handle_pause(int i, const char *type, const cJSON *req) {
    int r = -1, side = 0;
    if (!require_active_room(i, req, &r, &side)) return;
    Room *room = &rooms[r];
    const char *id = json_string(req, "request_id");

    if (strcmp(type, "PAUSE_REQ") == 0) {
        if (room->paused || room->pause_offer_side >= 0) {
            error(i, "BUSY", req);
            return;
        }
        if (room->players[1 - side] < 0) {
            if (room->timed) {
                room->time_left_ms[room->chess.turn] =
                    live_time_left_ms(room, room->chess.turn, clock_now_ms());
            }
            room->paused = 1;
            reply(i, "OK", req, NULL);
            state(r, "", id);
            return;
        }
        room->pause_offer_side = side;
        cJSON *ev = message("PAUSE_OFFERED");
        cJSON_AddNumberToObject(ev, "room_id", room->game);
        cJSON_AddStringToObject(ev, "from", clients[i].name);
        emit(room->players[1 - side], ev);
        cJSON_Delete(ev);
        reply(i, "OK", req, NULL);
        return;
    }

    if (strcmp(type, "PAUSE_RES") == 0) {
        if (room->pause_offer_side != 1 - side) {
            error(i, "NO_INVITE", req);
            return;
        }
        const cJSON *acc = cJSON_GetObjectItemCaseSensitive(req, "accept");
        room->pause_offer_side = -1;
        if (cJSON_IsTrue(acc)) {
            /* Đóng băng thời gian còn lại của người đang đến lượt trước khi tạm dừng. */
            if (room->timed) {
                room->time_left_ms[room->chess.turn] =
                    live_time_left_ms(room, room->chess.turn, clock_now_ms());
            }
            room->paused = 1;
            reply(i, "OK", req, NULL);
            state(r, "", id);
        } else {
            cJSON *ev = message("PAUSE_DECLINED");
            cJSON_AddNumberToObject(ev, "room_id", room->game);
            emit(room->players[1 - side], ev);
            cJSON_Delete(ev);
            reply(i, "OK", req, NULL);
        }
        return;
    }

    /* RESUME_GAME: đặt lại mốc bắt đầu lượt để thời gian tạm dừng không bị trừ. */
    if (!room->paused) {
        error(i, "BUSY", req);
        return;
    }
    room->paused = 0;
    room->last_turn_ms = clock_now_ms();
    reply(i, "OK", req, NULL);
    state(r, "", id);
    if (room->active && room->ai_side >= 0 && room->chess.turn == room->ai_side) {
        perform_ai_turn(r);
    }
}

/**
 * @brief Xử lý đề nghị và phản hồi tái đấu (`REMATCH_REQ`/`REMATCH_RES`), tự động đảo màu quân.
 *
 * @param i Chỉ số slot client gửi yêu cầu.
 * @param type Loại lệnh (`"REMATCH_REQ"` hoặc `"REMATCH_RES"`).
 * @param req Bản tin JSON chứa `room_id` của ván vừa kết thúc.
 */
static void handle_rematch(int i, const char *type, const cJSON *req) {
    Client *c = &clients[i];
    if (c->room >= 0 || tournament_is_playing(i)) {
        error(i, "BUSY", req);
        return;
    }
    const cJSON *rid = cJSON_GetObjectItemCaseSensitive(req, "room_id");
    if (!cJSON_IsNumber(rid) || rid->valueint <= 0) {
        error(i, "BAD_ROOM", req);
        return;
    }
    int game_id = rid->valueint;

    if (strcmp(type, "REMATCH_REQ") == 0) {
        int other = c->last_opponent;
        if (c->last_game_id != game_id || other < 0 || clients[other].fd == NET_INVALID ||
            clients[other].room >= 0 || tournament_is_playing(other) ||
            clients[other].last_game_id != game_id) {
            error(i, "BAD_TARGET", req);
            return;
        }
        clients[other].rematch_from = i;
        clients[other].rematch_game = game_id;

        cJSON *ev = message("REMATCH_OFFERED");
        cJSON_AddNumberToObject(ev, "room_id", game_id);
        cJSON_AddStringToObject(ev, "from", c->name);
        emit(other, ev);
        cJSON_Delete(ev);
        reply(i, "OK", req, NULL);
        return;
    }

    int other = c->rematch_from;
    if (other < 0 || c->rematch_game != game_id || clients[other].fd == NET_INVALID ||
        clients[other].room >= 0 || tournament_is_playing(other)) {
        error(i, "NO_INVITE", req);
        return;
    }
    const cJSON *acc = cJSON_GetObjectItemCaseSensitive(req, "accept");
    c->rematch_from = -1;
    c->rematch_game = 0;

    if (!cJSON_IsTrue(acc)) {
        cJSON *ev = message("REMATCH_CLOSED");
        cJSON_AddNumberToObject(ev, "room_id", game_id);
        cJSON_AddStringToObject(ev, "reason", "declined");
        emit(other, ev);
        emit(i, ev);
        cJSON_Delete(ev);
        reply(i, "OK", req, NULL);
        return;
    }

    int new_white = (c->last_side == 1) ? i : other;
    int new_black = (new_white == i) ? other : i;
    const char *tc = c->last_time_control[0] ? c->last_time_control : "untimed";
    int r = match_create_room(new_white, new_black, "pvp", tc, NULL);
    if (r == -1) {
        error(i, "SERVER_FULL", req);
        return;
    }
    if (r < 0) {
        error(i, "STORAGE_ERROR", req);
        return;
    }

    reply(i, "OK", req, NULL);
    state(r, "", json_string(req, "request_id"));
    lobby();
}

/**
 * @brief Xử lý trò chuyện 2 kênh tách biệt: `"match"` (hai đấu thủ) và `"spectator"` (khán giả phòng).
 *
 * Tách riêng hai kênh giúp khán giả không thể tiết lộ nước đi/chiến thuật cho người đang thi đấu.
 *
 * @param i Chỉ số slot client gửi tin nhắn.
 * @param req Bản tin JSON `CHAT` chứa `channel`, `room_id` và `text` (1..500 byte).
 */
static void handle_chat(int i, const cJSON *req) {
    const char *raw_channel = json_string(req, "channel");
    const char *channel = (*raw_channel) ? raw_channel : "match";
    const char *text = json_string(req, "text");
    if (!*text || strlen(text) > 500) {
        error(i, "BAD_NAME", req);
        return;
    }

    if (strcmp(channel, "spectator") == 0) {
        const cJSON *rid = cJSON_GetObjectItemCaseSensitive(req, "room_id");
        int room_id = cJSON_IsNumber(rid) ? rid->valueint : 0;
        int r = -1;
        for (int k = 0; k < MAX_ROOMS; k++) {
            if (rooms[k].active && rooms[k].game == room_id) {
                r = k;
                break;
            }
        }
        if (r < 0) {
            error(i, "BAD_ROOM", req);
            return;
        }
        int is_player = (clients[i].room == r);
        int is_watcher = (clients[i].watching_room == room_id);
        if (!is_player && !is_watcher) {
            error(i, "NOT_IN_GAME", req);
            return;
        }

        cJSON *ev = message("CHAT_MSG");
        cJSON_AddNumberToObject(ev, "room_id", room_id);
        cJSON_AddStringToObject(ev, "channel", "spectator");
        cJSON_AddStringToObject(ev, "from", clients[i].name);
        cJSON_AddStringToObject(ev, "text", text);
        cJSON_AddNumberToObject(ev, "ts", (double)time(NULL));
        for (int k = 0; k < MAX_CLIENTS; k++) {
            if (clients[k].fd != NET_INVALID && !clients[k].closing &&
                clients[k].watching_room == room_id) {
                emit(k, ev);
            }
        }
        cJSON_Delete(ev);
        reply(i, "OK", req, NULL);
        return;
    }

    if (strcmp(channel, "match") != 0) {
        error(i, "NOT_IMPLEMENTED", req);
        return;
    }

    int r = -1;
    if (!require_active_room(i, req, &r, NULL)) return;

    cJSON *ev = message("CHAT_MSG");
    cJSON_AddNumberToObject(ev, "room_id", rooms[r].game);
    cJSON_AddStringToObject(ev, "channel", "match");
    cJSON_AddStringToObject(ev, "from", clients[i].name);
    cJSON_AddStringToObject(ev, "text", text);
    cJSON_AddNumberToObject(ev, "ts", (double)time(NULL));
    for (int side = 0; side < 2; side++) {
        if (rooms[r].players[side] >= 0) emit(rooms[r].players[side], ev);
    }
    cJSON_Delete(ev);
    reply(i, "OK", req, NULL);
}

/**
 * @brief Xuất biên bản ván đấu chuẩn PGN (`EXPORT_PGN`) từ dữ liệu lịch sử trong SQLite.
 *
 * Luồng xử lý:
 *   - Bước 1: Kiểm tra `game_id` và nạp thông tin ván đấu từ SQLite (`storage_get_game`).
 *   - Bước 2: Cấp phát bộ đệm động trên heap cho danh sách nước đi và văn bản PGN
 *     (tránh chiếm quá lớn stack frame của server).
 *   - Bước 3: Dựng header PGN; nếu ván khởi tạo từ Custom FEN thì thêm cặp thẻ
 *     `[SetUp "1"]` và `[FEN "..."]` theo đúng chuẩn PGN quốc tế.
 *   - Bước 4: Mô phỏng lại từ `initial_fen` để chuyển từng nước UCI sang ký hiệu SAN
 *     (nếu DB chưa lưu sẵn SAN) và đánh số lượt trắng/đen.
 *   - Bước 5: Lưu cache PGN vào SQLite, gửi `PGN_DATA` cho client và giải phóng bộ nhớ.
 *
 * @param i Chỉ số slot client yêu cầu xuất PGN.
 * @param req Bản tin JSON `EXPORT_PGN` chứa `game_id`.
 */
static void handle_export_pgn(int i, const cJSON *req) {
    /* Bước 1: Xác minh `game_id` và đọc bản ghi ván đấu từ DB. */
    const cJSON *gid = cJSON_GetObjectItemCaseSensitive(req, "game_id");
    if (!cJSON_IsNumber(gid) || gid->valueint <= 0) {
        error(i, "BAD_ROOM", req);
        return;
    }

    StorageGame game;
    if (!storage_get_game(&db, gid->valueint, &game)) {
        error(i, "BAD_ROOM", req);
        return;
    }

    /* Bước 2: Cấp phát heap cho mảng nước đi và chuỗi PGN (tối đa 16 KB). */
    StorageMove *moves = (StorageMove *)calloc(512, sizeof(StorageMove));
    char *pgn = (char *)malloc(16384);
    if (!moves || !pgn) {
        free(moves);
        free(pgn);
        error(i, "STORAGE_ERROR", req);
        return;
    }

    /* Bước 3: Đọc toàn bộ nước đi và ghi phần header PGN (kèm SetUp/FEN nếu là ván Custom FEN). */
    int n = storage_game_moves(&db, gid->valueint, moves, 512);
    if (n < 0) n = 0;

    int pos = snprintf(pgn, 16384,
                       "[Event \"Chess Network Lab\"]\n"
                       "[White \"%s\"]\n"
                       "[Black \"%s\"]\n"
                       "[Result \"%s\"]\n",
                       game.white, game.black, game.result);
    if (strcmp(game.initial_fen, STD_INITIAL_FEN) != 0) {
        pos += snprintf(pgn + pos, (size_t)(16384 - pos),
                        "[SetUp \"1\"]\n[FEN \"%s\"]\n", game.initial_fen);
    }
    pos += snprintf(pgn + pos, (size_t)(16384 - pos), "\n");

    /* Bước 4: Mô phỏng bàn cờ để sinh ký hiệu SAN cho từng nước đi và nối kết quả cuối ván. */
    Chess sim;
    if (!chess_from_fen(&sim, game.initial_fen, NULL, 0)) chess_init(&sim);
    for (int k = 0; k < n && pos < 16000; k++) {
        int move_num = sim.fullmove;
        int turn_before = sim.turn;
        char san[16];
        const char *label = moves[k].san[0] ? moves[k].san : moves[k].uci;
        if (!moves[k].san[0] && chess_move_san(&sim, moves[k].uci, san)) {
            label = san;
        }
        chess_move(&sim, moves[k].uci, NULL, 0);

        if (turn_before == 0) {
            pos += snprintf(pgn + pos, (size_t)(16384 - pos), "%s%d. %s",
                            (k > 0) ? " " : "", move_num, label);
        } else if (k == 0) {
            pos += snprintf(pgn + pos, (size_t)(16384 - pos), "%d... %s",
                            move_num, label);
        } else {
            pos += snprintf(pgn + pos, (size_t)(16384 - pos), " %s", label);
        }
    }
    snprintf(pgn + pos, (size_t)(16384 - pos), "%s%s\n", (n > 0) ? " " : "", game.result);

    /* Bước 5: Lưu cache PGN xuống SQLite, trả phản hồi PGN_DATA và giải phóng bộ nhớ tạm. */
    storage_set_pgn(&db, gid->valueint, pgn);
    cJSON *resp = message("PGN_DATA");
    cJSON_AddStringToObject(resp, "request_id", json_string(req, "request_id"));
    cJSON_AddNumberToObject(resp, "game_id", gid->valueint);
    cJSON_AddStringToObject(resp, "pgn", pgn);
    emit(i, resp);
    cJSON_Delete(resp);

    free(moves);
    free(pgn);
}

/**
 * @brief Truy vấn hồ sơ tài khoản kèm tối đa 32 điểm lịch sử biến động Elo (`PROFILE_DATA`).
 *
 * @param i Chỉ số slot client gửi yêu cầu.
 * @param req Bản tin JSON `PROFILE` (nếu thiếu `username` thì lấy chính client `i`).
 */
static void handle_profile(int i, const cJSON *req) {
    const char *uname = json_string(req, "username");
    if (!uname || !*uname) uname = clients[i].name;

    StorageUser user;
    if (!*uname || !storage_find_user(&db, uname, &user)) {
        error(i, "BAD_TARGET", req);
        return;
    }

    StorageEloPoint points[32];
    int n = storage_elo_history(&db, user.id, points, 32);
    if (n < 0) {
        error(i, "STORAGE_ERROR", req);
        return;
    }

    int total_games = user.wins + user.losses + user.draws;
    int win_rate = total_games > 0 ? (user.wins * 100) / total_games : 0;

    cJSON *resp = message("PROFILE_DATA");
    cJSON_AddStringToObject(resp, "request_id", json_string(req, "request_id"));
    cJSON_AddNumberToObject(resp, "user_id", user.id);
    cJSON_AddStringToObject(resp, "username", user.username);
    cJSON_AddNumberToObject(resp, "elo", user.elo);
    cJSON_AddStringToObject(resp, "tier", rating_tier_name(user.elo));
    cJSON_AddNumberToObject(resp, "wins", user.wins);
    cJSON_AddNumberToObject(resp, "losses", user.losses);
    cJSON_AddNumberToObject(resp, "draws", user.draws);
    cJSON_AddNumberToObject(resp, "win_rate", win_rate);

    cJSON *hist = cJSON_AddArrayToObject(resp, "elo_history");
    for (int k = 0; k < n; k++) {
        cJSON *pt = cJSON_CreateObject();
        cJSON_AddNumberToObject(pt, "game_id", points[k].game_id);
        cJSON_AddNumberToObject(pt, "old_elo", points[k].old_elo);
        cJSON_AddNumberToObject(pt, "new_elo", points[k].new_elo);
        cJSON_AddNumberToObject(pt, "delta", points[k].delta);
        cJSON_AddStringToObject(pt, "recorded_at", points[k].recorded_at);
        cJSON_AddItemToArray(hist, pt);
    }
    emit(i, resp);
    cJSON_Delete(resp);
}

/**
 * @brief Truy vấn bảng xếp hạng theo Elo (`LEADERBOARD_DATA`, giới hạn 1..100 người chơi).
 *
 * @param i Chỉ số slot client gửi yêu cầu.
 * @param req Bản tin JSON `LEADERBOARD` có trường tùy chọn `limit` (mặc định 20).
 */
static void handle_leaderboard(int i, const cJSON *req) {
    const cJSON *lim_item = cJSON_GetObjectItemCaseSensitive(req, "limit");
    int limit = cJSON_IsNumber(lim_item) ? lim_item->valueint : 20;
    if (limit < 1) limit = 1;
    if (limit > 100) limit = 100;

    StorageUser *users = (StorageUser *)calloc((size_t)limit, sizeof(StorageUser));
    if (!users) {
        error(i, "STORAGE_ERROR", req);
        return;
    }

    int n = storage_leaderboard(&db, users, limit);
    if (n < 0) {
        free(users);
        error(i, "STORAGE_ERROR", req);
        return;
    }

    cJSON *resp = message("LEADERBOARD_DATA");
    cJSON_AddStringToObject(resp, "request_id", json_string(req, "request_id"));
    cJSON *arr = cJSON_AddArrayToObject(resp, "players");
    for (int k = 0; k < n; k++) {
        int tot = users[k].wins + users[k].losses + users[k].draws;
        int wr = tot > 0 ? (users[k].wins * 100) / tot : 0;
        cJSON *p = cJSON_CreateObject();
        cJSON_AddNumberToObject(p, "rank", k + 1);
        cJSON_AddNumberToObject(p, "user_id", users[k].id);
        cJSON_AddStringToObject(p, "username", users[k].username);
        cJSON_AddNumberToObject(p, "elo", users[k].elo);
        cJSON_AddStringToObject(p, "tier", rating_tier_name(users[k].elo));
        cJSON_AddNumberToObject(p, "wins", users[k].wins);
        cJSON_AddNumberToObject(p, "losses", users[k].losses);
        cJSON_AddNumberToObject(p, "draws", users[k].draws);
        cJSON_AddNumberToObject(p, "win_rate", wr);
        cJSON_AddItemToArray(arr, p);
    }
    emit(i, resp);
    cJSON_Delete(resp);
    free(users);
}

/**
 * @brief Truy vấn lịch sử các ván đấu đã chơi có phân trang (`HISTORY_DATA`).
 *
 * @param i Chỉ số slot client gửi yêu cầu.
 * @param req Bản tin JSON `HISTORY` chứa `username`, `page` và `limit` (1..50).
 */
static void handle_history(int i, const cJSON *req) {
    const char *req_uname = json_string(req, "username");
    int is_self = (!req_uname || !*req_uname || strcmp(req_uname, clients[i].name) == 0);
    const char *uname = is_self ? clients[i].name : req_uname;
    if (!*uname) {
        error(i, "BAD_TARGET", req);
        return;
    }

    const cJSON *page_item = cJSON_GetObjectItemCaseSensitive(req, "page");
    const cJSON *lim_item = cJSON_GetObjectItemCaseSensitive(req, "limit");
    int page = (cJSON_IsNumber(page_item) && page_item->valueint > 0) ? page_item->valueint : 1;
    int limit = cJSON_IsNumber(lim_item) ? lim_item->valueint : 20;
    if (limit < 1) limit = 1;
    if (limit > 50) limit = 50;

    StorageGame *games = (StorageGame *)calloc((size_t)limit, sizeof(StorageGame));
    if (!games) {
        error(i, "STORAGE_ERROR", req);
        return;
    }

    /* Tai khoan da dang ky loc lich su theo user_id bat bien de khong ke thua tran cua guest cung ten. */
    int n = -1;
    int filter_uid = 0;
    if (is_self && clients[i].user_id > 0) {
        filter_uid = clients[i].user_id;
    } else if (!is_self) {
        StorageUser target_user;
        if (storage_find_user(&db, uname, &target_user)) {
            filter_uid = target_user.id;
        }
    }
    if (filter_uid > 0) {
        n = storage_user_games_by_id_paged(&db, filter_uid, (page - 1) * limit, games, limit);
    } else {
        n = storage_user_games_paged(&db, uname, (page - 1) * limit, games, limit);
    }
    if (n < 0) {
        free(games);
        error(i, "STORAGE_ERROR", req);
        return;
    }

    cJSON *resp = message("HISTORY_DATA");
    cJSON_AddStringToObject(resp, "request_id", json_string(req, "request_id"));
    cJSON_AddStringToObject(resp, "username", uname);
    cJSON_AddNumberToObject(resp, "page", page);
    cJSON_AddNumberToObject(resp, "limit", limit);
    cJSON *arr = cJSON_AddArrayToObject(resp, "games");
    for (int k = 0; k < n; k++) {
        cJSON *g = cJSON_CreateObject();
        cJSON_AddNumberToObject(g, "game_id", games[k].id);
        cJSON_AddStringToObject(g, "white", games[k].white);
        cJSON_AddStringToObject(g, "black", games[k].black);
        cJSON_AddStringToObject(g, "mode", games[k].mode);
        cJSON_AddStringToObject(g, "time_control", games[k].time_control);
        cJSON_AddStringToObject(g, "result", games[k].result);
        cJSON_AddStringToObject(g, "reason", games[k].reason);
        cJSON_AddNumberToObject(g, "white_elo_before", games[k].white_elo_before);
        cJSON_AddNumberToObject(g, "white_elo_after", games[k].white_elo_after);
        cJSON_AddNumberToObject(g, "black_elo_before", games[k].black_elo_before);
        cJSON_AddNumberToObject(g, "black_elo_after", games[k].black_elo_after);
        cJSON_AddStringToObject(g, "started_at", games[k].started_at);
        cJSON_AddStringToObject(g, "ended_at", games[k].ended_at);
        cJSON_AddItemToArray(arr, g);
    }
    emit(i, resp);
    cJSON_Delete(resp);
    free(games);
}

/**
 * @brief Trả về dữ liệu phát lại (replay) đầy đủ của một ván đấu kèm từng bước FEN và `eval_cp`.
 *
 * @param i Chỉ số slot client gửi yêu cầu.
 * @param req Bản tin JSON `REPLAY` chứa `game_id`.
 */
static void handle_replay(int i, const cJSON *req) {
    const cJSON *gid = cJSON_GetObjectItemCaseSensitive(req, "game_id");
    if (!cJSON_IsNumber(gid) || gid->valueint <= 0) {
        error(i, "BAD_ROOM", req);
        return;
    }

    StorageGame game;
    if (!storage_get_game(&db, gid->valueint, &game)) {
        error(i, "BAD_ROOM", req);
        return;
    }

    StorageMove *moves = (StorageMove *)calloc(512, sizeof(StorageMove));
    if (!moves) {
        error(i, "STORAGE_ERROR", req);
        return;
    }
    int n = storage_game_moves(&db, gid->valueint, moves, 512);
    if (n < 0) {
        free(moves);
        error(i, "STORAGE_ERROR", req);
        return;
    }

    cJSON *resp = message("REPLAY_DATA");
    cJSON_AddStringToObject(resp, "request_id", json_string(req, "request_id"));
    cJSON_AddNumberToObject(resp, "game_id", game.id);
    cJSON_AddStringToObject(resp, "white", game.white);
    cJSON_AddStringToObject(resp, "black", game.black);
    cJSON_AddStringToObject(resp, "mode", game.mode);
    cJSON_AddStringToObject(resp, "time_control", game.time_control);
    cJSON_AddStringToObject(resp, "initial_fen", game.initial_fen);
    cJSON_AddStringToObject(resp, "current_fen", game.current_fen);
    cJSON_AddStringToObject(resp, "result", game.result);
    cJSON_AddStringToObject(resp, "reason", game.reason);

    cJSON *arr = cJSON_AddArrayToObject(resp, "moves");
    for (int k = 0; k < n; k++) {
        cJSON *m = cJSON_CreateObject();
        cJSON_AddNumberToObject(m, "ply", moves[k].ply);
        cJSON_AddStringToObject(m, "uci", moves[k].uci);
        cJSON_AddStringToObject(m, "san", moves[k].san);
        cJSON_AddStringToObject(m, "fen", moves[k].fen);
        cJSON_AddNumberToObject(m, "time_left_ms", moves[k].time_left_ms);
        cJSON_AddNumberToObject(m, "eval_cp", moves[k].eval_cp);
        cJSON_AddItemToArray(arr, m);
    }
    emit(i, resp);
    cJSON_Delete(resp);
    free(moves);
}

/**
 * @brief Thực thi, kiểm chứng và ghi DB một nước đi theo mẫu Copy-then-Commit (dùng chung cho người và AI).
 *
 * Luồng xử lý:
 *   - Bước 1: Kiểm tra đồng hồ; nếu phe đi đã hết giờ thì ghi kết quả `timeout`, phát `STATE` và kết thúc phòng.
 *   - Bước 2: Thử nước đi trên bản sao bàn cờ `next` và sinh ký hiệu SAN trước khi đụng vào `rooms[r]`.
 *   - Bước 3: Xác định kết quả kết thúc ván (chiếu hết, hòa bí nước, thiếu lực lượng,
 *     luật 50 nước, lặp thế 3 lần) và điểm đánh giá `eval_cp`.
 *   - Bước 4: Ghi transaction SQLite qua `storage_move_ex()` thành công rồi mới cập nhật
 *     `Room`, lưu `last_game_req_id` (phục vụ Idempotency), phát `STATE` và gọi `end_room()` nếu hết ván.
 *
 * @param r Chỉ số phòng đấu trong `rooms[]`.
 * @param side Phe đi quân (0 = trắng, 1 = đen).
 * @param actor_idx Slot client thực hiện nước đi (`-1` nếu là AI).
 * @param uci Chuỗi nước đi dạng UCI (vd `"e2e4"`).
 * @param req_id Mã `request_id` gốc của client (chuỗi rỗng nếu do AI đi).
 * @param req_for_err Bản tin yêu cầu gốc để trả lỗi nếu có (`NULL` nếu AI đi).
 * @param out_ended Con trỏ nhận cờ `1` nếu ván đấu kết thúc sau nước đi này (có thể NULL).
 * @return 1 nếu xử lý thành công (kể cả timeout đã chốt), 0 nếu nước đi bị từ chối hoặc lỗi DB.
 */
static int commit_room_move(int r, int side, int actor_idx, const char *uci,
                            const char *req_id, const cJSON *req_for_err, int *out_ended) {
    Room *room = &rooms[r];
    if (out_ended) *out_ended = 0;

    /* Bước 1: Kiểm tra và tính lại đồng hồ còn lại (cộng increment) trước khi thử nước đi. */
    int64_t now_ms = clock_now_ms();
    int64_t next_time_ms = 0;
    if (room->timed) {
        int64_t rem = room->time_left_ms[side] - (now_ms - room->last_turn_ms);
        if (rem <= 0) {
            room->time_left_ms[side] = 0;
            const char *t_res = NULL, *t_reason = NULL;
            adjudicate_timeout(room, side, &t_res, &t_reason);
            StorageSettlement settle;
            prepare_settlement(room, t_res, &settle);
            if (!storage_settle_game(&db, room->game, t_res, t_reason, &settle)) {
                if (req_for_err && actor_idx >= 0) error(actor_idx, "STORAGE_ERROR", req_for_err);
                return 0;
            }
            state(r, "", req_id);
            finish_room_after_commit(r, t_res, t_reason, &settle);
            if (out_ended) *out_ended = 1;
            return 1;
        }
        next_time_ms = rem + room->increment_ms;
    }

    /* Bước 2: Thử nước đi trên bản sao `next` và sinh SAN trước khi sửa `Room`. */
    char san[16] = "";
    Chess next = room->chess;
    char why[100];
    if (!chess_move(&next, uci, why, sizeof(why))) {
        log_write(LOG_WARN, "MOVE_REJECT room=%d game=%d side=%s uci=%s reason=%s",
                  r, room->game, side ? "black" : "white", uci ? uci : "", why);
        if (req_for_err && actor_idx >= 0) {
            cJSON *j = message("ERROR");
            cJSON_AddStringToObject(j, "code", "ILLEGAL_MOVE");
            cJSON_AddStringToObject(j, "detail", why);
            if (req_id && *req_id) cJSON_AddStringToObject(j, "request_id", req_id);
            emit(actor_idx, j);
            cJSON_Delete(j);
        }
        return 0;
    }
    chess_move_san(&room->chess, uci, san);

    /* Bước 3: Xác định kết quả kết thúc ván và điểm đánh giá thế cờ `eval_cp`. */
    const char *res = NULL;
    const char *reason = NULL;
    char pos_key[96];
    chess_position_key(&next, pos_key);

    if (!chess_has_moves(&next)) {
        int in_check = chess_in_check(&next, next.turn);
        res = in_check ? (next.turn ? "1-0" : "0-1") : "1/2-1/2";
        reason = in_check ? "checkmate" : "stalemate";
    } else if (chess_is_insufficient_material(&next)) {
        res = "1/2-1/2";
        reason = "insufficient_material";
    } else if (chess_is_fifty_move_draw(&next)) {
        res = "1/2-1/2";
        reason = "fifty_move";
    } else if (next.halfmove > 0 && count_position_repeats(room, pos_key) >= 2) {
        res = "1/2-1/2";
        reason = "threefold_repetition";
    }

    int eval_cp = 0;
    if (res) {
        if (strcmp(res, "1-0") == 0) eval_cp = 30000;
        else if (strcmp(res, "0-1") == 0) eval_cp = -30000;
        else eval_cp = 0;
    } else {
        eval_cp = ai_eval(&next);
    }

    /* Bước 4: Ghi DB trước (1 transaction gồm nước đi + kết quả + Elo cả 2 bên nếu ván kết thúc), thành công mới cập nhật `Room`. */
    char fen[128];
    chess_fen(&next, fen);
    StorageSettlement settle;
    if (res) prepare_settlement(room, res, &settle);
    if (!storage_move_and_settle(&db, room->game, room->ply + 1, uci, san, fen,
                                 (int)next_time_ms, eval_cp, res, reason,
                                 res ? &settle : NULL)) {
        if (req_for_err && actor_idx >= 0) error(actor_idx, "STORAGE_ERROR", req_for_err);
        return 0;
    }

    if (actor_idx >= 0 && req_id && *req_id) {
        snprintf(clients[actor_idx].last_game_req_id,
                 sizeof(clients[actor_idx].last_game_req_id), "%s", req_id);
        auth_record_receipt(actor_idx, room->game, req_id, "MOVE");
    }
    if (room->timed) {
        room->time_left_ms[side] = next_time_ms;
        room->last_turn_ms = now_ms;
    }
    room->chess = next;
    room->ply++;
    snprintf(room->last_move, sizeof(room->last_move), "%s", uci);
    room->last_eval_cp = eval_cp;
    room->draw_offer_side = -1;
    room->pause_offer_side = -1;
    if (next.halfmove == 0) {
        room->pos_count = 0;
    }
    if (room->pos_count < MAX_POS_HISTORY) {
        snprintf(room->pos_history[room->pos_count++], 96, "%s", pos_key);
    }

    log_write(LOG_INFO, "MOVE room=%d game=%d ply=%d side=%s uci=%s san=%s eval_cp=%d",
              r, room->game, room->ply, side ? "black" : "white", uci, san, eval_cp);

    state(r, uci, req_id);
    if (res) {
        finish_room_after_commit(r, res, reason, &settle);
        if (out_ended) *out_ended = 1;
    }
    return 1;
}

/**
 * @brief Kích hoạt AI tính và thực hiện nước đi (ưu tiên luồng nền `pthread` trên POSIX).
 *
 * Luồng xử lý:
 *   - Bước 1: Kiểm tra phòng đang mở, đến lượt AI, không tạm dừng và chưa có job AI đang chạy.
 *   - Bước 2: Trên POSIX, cấp phát `AiJob` chứa bản sao bàn cờ và tạo luồng detached
 *     `ai_worker_main()` để tránh chặn event loop `poll()`; nếu tạo luồng thành công thì
 *     bật `room->ai_thinking = 1` và quay lại ngay.
 *   - Bước 3: Fallback đồng bộ (Windows hoặc khi `malloc`/`pthread_create` thất bại):
 *     tính trực tiếp rồi gọi `commit_room_move()`.
 *
 * @param r Chỉ số phòng đấu trong `rooms[]`.
 */
static void perform_ai_turn(int r) {
    /* Bước 1: Kiểm tra điều kiện khởi chạy lượt AI. */
    Room *room = &rooms[r];
    if (!room->active || room->ai_side < 0) return;
    if (room->chess.turn != room->ai_side || room->paused || room->ai_thinking) return;

    int depth = (room->ai_difficulty > 0) ? room->ai_difficulty : 2;
#ifndef _WIN32
    /* Bước 2: Đẩy việc tính nước đi sang luồng nền `pthread` để event loop không bị đứng. */
    AiJob *job = (AiJob *)malloc(sizeof(AiJob));
    if (job) {
        job->room_idx = r;
        job->game_id = room->game;
        job->expected_ply = room->ply;
        job->ai_side = room->ai_side;
        job->depth = depth;
        job->board = room->chess;

        pthread_t tid;
        pthread_mutex_lock(&g_ai_mutex);
        g_ai_active_jobs++;
        pthread_mutex_unlock(&g_ai_mutex);

        if (pthread_create(&tid, NULL, ai_worker_main, job) == 0) {
            pthread_detach(tid);
            room->ai_thinking = 1;
            log_write(LOG_INFO, "AI_THREAD start room=%d game=%d depth=%d ply=%d",
                      r, room->game, depth, room->ply);
            return;
        }
        pthread_mutex_lock(&g_ai_mutex);
        if (g_ai_active_jobs > 0) g_ai_active_jobs--;
        pthread_mutex_unlock(&g_ai_mutex);
        free(job);
    }
#endif

    /* Bước 3: Nhánh dự phòng đồng bộ khi không dùng được pthread (hoặc trên Windows). */
    char ai_uci[6] = "";
    int eval_cp = 0;
    if (!ai_best_move(&room->chess, depth, ai_uci, &eval_cp)) return;

    int ended = 0;
    (void)eval_cp;
    commit_room_move(r, room->ai_side, -1, ai_uci, "", NULL, &ended);
}

/**
 * @brief Gắn cấu hình AI vào phòng đấu có sẵn và kích hoạt lượt AI nếu AI đi trước.
 *
 * @param r Chỉ số phòng đấu trong `rooms[]`.
 * @param ai_difficulty Độ sâu tìm kiếm AI (> 0, mặc định 2 nếu <= 0).
 * @param ai_side Phe AI cầm (0 = trắng, 1 = đen).
 */
void match_bind_ai(int r, int ai_difficulty, int ai_side) {
    if (r < 0 || r >= MAX_ROOMS || !rooms[r].active) return;
    rooms[r].ai_difficulty = (ai_difficulty > 0) ? ai_difficulty : 2;
    rooms[r].ai_side = ai_side;
    if (rooms[r].chess.turn == rooms[r].ai_side) {
        perform_ai_turn(r);
    }
}

/**
 * @brief Khởi tạo ván đấu với máy AI (`AI_START`), hỗ trợ chọn độ khó, màu quân, đồng hồ và Custom FEN.
 *
 * @param i Chỉ số slot client gửi yêu cầu.
 * @param req Bản tin JSON `AI_START`.
 */
static void handle_ai_start(int i, const cJSON *req) {
    Client *c = &clients[i];
    if (c->room >= 0 || lobby_has_invite(i) || matchmake_is_queued(i) || tournament_is_playing(i)) {
        error(i, "BUSY", req);
        return;
    }

    const char *diff_str = json_string(req, "difficulty");
    int diff = ai_parse_difficulty(diff_str);
    if (diff == 0) {
        error(i, "BAD_OPTION", req);
        return;
    }

    const char *color_str = json_string(req, "color");
    int player_side = 0;
    if (!color_str || !*color_str || strcmp(color_str, "white") == 0) {
        player_side = 0;
    } else if (strcmp(color_str, "black") == 0) {
        player_side = 1;
    } else if (strcmp(color_str, "random") == 0) {
        player_side = (int)(clock_now_ms() & 1);
    } else {
        error(i, "BAD_OPTION", req);
        return;
    }

    const char *raw_tc = json_string(req, "time_control");
    const char *tc = (raw_tc && *raw_tc) ? raw_tc : "untimed";
    const char *fen = json_string(req, "fen");

    int white_idx = (player_side == 0) ? i : -1;
    int black_idx = (player_side == 1) ? i : -1;
    int r = match_create_room(white_idx, black_idx, "vs_ai", tc, fen);
    if (r == -1) { error(i, "SERVER_FULL", req); return; }
    if (r == -3) { error(i, "INVALID_FEN", req); return; }
    if (r == -4) { error(i, "BAD_TIME_CONTROL", req); return; }
    if (r < 0)   { error(i, "STORAGE_ERROR", req); return; }

    rooms[r].ai_difficulty = diff;
    rooms[r].ai_side = 1 - player_side;

    reply(i, "OK", req, NULL);
    state(r, "", json_string(req, "request_id"));
    lobby();

    if (rooms[r].active && rooms[r].chess.turn == rooms[r].ai_side) {
        perform_ai_turn(r);
    }
}

/**
 * @brief Gợi ý nước đi tốt nhất (`HINT`) ở độ sâu 2 — chỉ cho phép trong chế độ `vs_ai` và `custom`.
 *
 * @param i Chỉ số slot client yêu cầu gợi ý.
 * @param req Bản tin JSON `HINT` chứa `room_id`.
 */
static void handle_hint(int i, const cJSON *req) {
    int r = -1, side = 0;
    if (!require_active_room(i, req, &r, &side)) return;
    Room *room = &rooms[r];
    (void)side;

    if (strcmp(room->mode, "vs_ai") != 0 && strcmp(room->mode, "custom") != 0) {
        error(i, "HINT_NOT_ALLOWED", req);
        return;
    }
    if (room->paused) {
        error(i, "GAME_PAUSED", req);
        return;
    }
    if (room->players[room->chess.turn] != i) {
        error(i, "NOT_YOUR_TURN", req);
        return;
    }

    char best_uci[6] = "";
    int eval_cp = 0;
    if (!ai_best_move(&room->chess, 2, best_uci, &eval_cp)) {
        error(i, "ILLEGAL_MOVE", req);
        return;
    }

    cJSON *resp = message("HINT_RESULT");
    cJSON_AddStringToObject(resp, "request_id", json_string(req, "request_id"));
    cJSON_AddNumberToObject(resp, "room_id", room->game);
    cJSON_AddStringToObject(resp, "best_uci", best_uci);
    cJSON_AddNumberToObject(resp, "eval_cp", eval_cp);
    emit(i, resp);
    cJSON_Delete(resp);
}

/**
 * @brief Bộ điều phối trung tâm cho mọi lệnh nghiệp vụ trong ván đấu, AI, hồ sơ và lịch sử.
 *
 * Riêng với hai lệnh thay đổi trạng thái ván đấu (`MOVE` và `RESIGN`), hàm áp dụng
 * cơ chế **Idempotency** dựa trên `clients[i].last_game_req_id`: nếu client gửi lại
 * cùng `request_id` của lệnh gần nhất vừa commit thành công (do rớt mạng/timeout trước
 * khi nhận phản hồi), server lập tức trả `OK` mà không thực thi hay ghi DB lần hai.
 *
 * @param i Chỉ số slot client gửi yêu cầu.
 * @param req Bản tin JSON yêu cầu.
 */
void handle_game(int i, cJSON *req) {
    Client *c = &clients[i];
    const char *type = json_string(req, "type");
    const char *id = json_string(req, "request_id");

    if (strcmp(type, "LEGAL_MOVES") == 0) {
        handle_legal_moves(i, req);
        return;
    }
    if (strcmp(type, "DRAW_OFFER") == 0 || strcmp(type, "DRAW_ACCEPT") == 0 ||
        strcmp(type, "DRAW_DECLINE") == 0) {
        handle_draw(i, type, req);
        return;
    }
    if (strcmp(type, "PAUSE_REQ") == 0 || strcmp(type, "PAUSE_RES") == 0 ||
        strcmp(type, "RESUME_GAME") == 0) {
        handle_pause(i, type, req);
        return;
    }
    if (strcmp(type, "REMATCH_REQ") == 0 || strcmp(type, "REMATCH_RES") == 0) {
        handle_rematch(i, type, req);
        return;
    }
    if (strcmp(type, "CHAT") == 0) {
        handle_chat(i, req);
        return;
    }
    if (strcmp(type, "EXPORT_PGN") == 0) {
        handle_export_pgn(i, req);
        return;
    }
    if (strcmp(type, "PROFILE") == 0) {
        handle_profile(i, req);
        return;
    }
    if (strcmp(type, "LEADERBOARD") == 0) {
        handle_leaderboard(i, req);
        return;
    }
    if (strcmp(type, "HISTORY") == 0) {
        handle_history(i, req);
        return;
    }
    if (strcmp(type, "REPLAY") == 0) {
        handle_replay(i, req);
        return;
    }
    if (strcmp(type, "AI_START") == 0) {
        handle_ai_start(i, req);
        return;
    }
    if (strcmp(type, "HINT") == 0) {
        handle_hint(i, req);
        return;
    }
    if (strcmp(type, "MOVE") != 0 && strcmp(type, "RESIGN") != 0) {
        error(i, "NOT_IMPLEMENTED", req);
        return;
    }

    /* Kiem tra bien nhan idempotency theo phien + game_id + req_id TRUOC khi kiem tra phong/luot. */
    const cJSON *rid_pre = cJSON_GetObjectItemCaseSensitive(req, "room_id");
    int req_gid = cJSON_IsNumber(rid_pre) ? rid_pre->valueint : 0;
    if (*id && req_gid > 0 && auth_has_receipt(i, req_gid, id, type)) {
        reply(i, "OK", req, NULL);
        return;
    }

    int r = -1, side = 0;
    if (!require_active_room(i, req, &r, &side)) return;
    Room *room = &rooms[r];

    /*
     * Idempotency: nếu request_id trùng với lệnh MOVE/RESIGN cuối cùng đã commit thành công
     * của chính client này trong ván hiện tại (vd client retry do mất gói OK), trả OK ngay
     * để tránh đi quân hai lần hoặc ghi trùng vào SQLite.
     */
    if (*id && strcmp(c->last_game_req_id, id) == 0) {
        reply(i, "OK", req, NULL);
        return;
    }

    if (strcmp(type, "RESIGN") == 0) {
        const char *res = (side == 0) ? "0-1" : "1-0";
        int gid = room->game;
        StorageSettlement settle;
        prepare_settlement(room, res, &settle);
        if (!storage_settle_game(&db, gid, res, "resign", &settle)) {
            error(i, "STORAGE_ERROR", req);
            return;
        }
        snprintf(c->last_game_req_id, sizeof(c->last_game_req_id), "%s", id);
        auth_record_receipt(i, gid, id, "RESIGN");
        reply(i, "OK", req, NULL);
        finish_room_after_commit(r, res, "resign", &settle);
        return;
    }

    if (room->paused) {
        error(i, "GAME_PAUSED", req);
        return;
    }

    if (room->players[room->chess.turn] != i) {
        error(i, "NOT_YOUR_TURN", req);
        return;
    }

    const char *uci = json_string(req, "uci");
    int ended = 0;
    if (!commit_room_move(r, side, i, uci, id, req, &ended)) return;

    if (!ended && rooms[r].active && rooms[r].ai_side >= 0 &&
        rooms[r].chess.turn == rooms[r].ai_side) {
        perform_ai_turn(r);
    }
}
