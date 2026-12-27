/*
 * match.c - Dieu phoi van dau giua mang, luat co vua, dong ho va luu tru SQLite
 *
 * Nguyen tac an toan: luon kiem tra nuoc di tren ban sao (copy) va ghi DB thanh cong
 * truoc khi cap nhat Room va phat STATE/GAME_OVER toi hai client.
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

#define STD_INITIAL_FEN "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"

static int commit_room_move(int r, int side, int actor_idx, const char *uci,
                            const char *req_id, const cJSON *req_for_err, int *out_ended);
static void perform_ai_turn(int r);

#ifndef _WIN32
/* Tac vu tinh nuoc di AI chay song song tren luong nen pthread (khong chan event loop poll). */
typedef struct {
    int room_idx;
    int game_id;
    int expected_ply;
    int ai_side;
    int depth;
    Chess board;
} AiJob;

typedef struct {
    int valid;
    int room_idx;
    int game_id;
    int expected_ply;
    int ai_side;
    int ok;
    int eval_cp;
    char uci[6];
} AiResult;

static pthread_mutex_t g_ai_mutex = PTHREAD_MUTEX_INITIALIZER;
static AiResult g_ai_results[MAX_ROOMS];
static int g_ai_active_jobs = 0;

static void *ai_worker_main(void *arg) {
    AiJob *job = (AiJob *)arg;
    char best_uci[6] = "";
    int eval_cp = 0;
    int ok = ai_best_move(&job->board, job->depth, best_uci, &eval_cp);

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

    free(job);
    return NULL;
}

static void poll_ai_results(void) {
    AiResult ready[MAX_ROOMS];
    int count = 0;

    pthread_mutex_lock(&g_ai_mutex);
    for (int k = 0; k < MAX_ROOMS; k++) {
        if (g_ai_results[k].valid) {
            ready[count++] = g_ai_results[k];
            g_ai_results[k].valid = 0;
        }
    }
    pthread_mutex_unlock(&g_ai_mutex);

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
static void poll_ai_results(void) {}
void match_wait_ai_jobs(void) {}
#endif

/* Dem so lan vi tri 'key' da xuat hien truoc do trong lich su phong. */
static int count_position_repeats(const Room *room, const char *key) {
    int count = 0;
    for (int i = 0; i < room->pos_count; i++) {
        if (strcmp(room->pos_history[i], key) == 0) count++;
    }
    return count;
}

static const char *offer_side_str(int side) {
    if (side == 0) return "white";
    if (side == 1) return "black";
    return "";
}

/* Tinh thoi gian con lai theo thoi gian thuc (khong am) cho phe 'side'. */
int64_t match_room_time_left_ms(const Room *room, int side, int64_t now_ms) {
    if (!room->timed) return 0;
    int64_t rem = room->time_left_ms[side];
    if (!room->paused && room->chess.turn == side) {
        rem -= (now_ms - room->last_turn_ms);
    }
    return rem > 0 ? rem : 0;
}

static int64_t live_time_left_ms(const Room *room, int side, int64_t now_ms) {
    return match_room_time_left_ms(room, side, now_ms);
}

/* Kiem tra phong va room_id khop voi socket hien tai. */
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

int match_create_room(int white_idx, int black_idx, const char *mode,
                      const char *time_control, const char *custom_fen) {
    int timed = 0;
    int64_t base_ms = 0, inc_ms = 0;
    const char *tc = (time_control && *time_control) ? time_control : "untimed";
    if (!clock_parse_control(tc, &timed, &base_ms, &inc_ms)) return -4;

    int r = -1;
    for (int k = 0; k < MAX_ROOMS; k++) {
        if (!rooms[k].active) {
            r = k;
            break;
        }
    }
    if (r < 0) return -1;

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

    room.game = storage_start_ex(&db, w_id, b_id, w_name, b_name,
                                 room.mode, room.time_control, w_elo, b_elo,
                                 room.initial_fen);
    if (room.game == 0) return -2;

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
    cJSON_AddStringToObject(j, "draw_offer_from", offer_side_str(room->draw_offer_side));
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

/* Cap nhat Elo sau tran neu che do xep hang (pvp/tournament) va ca hai ben co tai khoan. */
static void apply_match_rating(int r, const char *result,
                               int *w_before, int *w_after,
                               int *b_before, int *b_after) {
    Room *room = &rooms[r];
    int w_idx = room->players[0];
    int b_idx = room->players[1];

    int w_elo = (room->player_elos[0] > 0) ? room->player_elos[0] : ELO_DEFAULT;
    int b_elo = (room->player_elos[1] > 0) ? room->player_elos[1] : ELO_DEFAULT;
    *w_before = *w_after = w_elo;
    *b_before = *b_after = b_elo;

    int ranked_mode = (strcmp(room->mode, "pvp") == 0 || strcmp(room->mode, "tournament") == 0);
    if (!ranked_mode || room->player_user_ids[0] <= 0 || room->player_user_ids[1] <= 0) return;

    double w_score = -1.0;
    int w_win = 0, w_loss = 0, w_draw = 0;
    int b_win = 0, b_loss = 0, b_draw = 0;
    if (strcmp(result, "1-0") == 0) {
        w_score = 1.0; w_win = 1; b_loss = 1;
    } else if (strcmp(result, "0-1") == 0) {
        w_score = 0.0; w_loss = 1; b_win = 1;
    } else if (strcmp(result, "1/2-1/2") == 0) {
        w_score = 0.5; w_draw = 1; b_draw = 1;
    } else {
        return;
    }

    StorageUser wu, bu;
    if (storage_find_user(&db, room->player_names[0], &wu)) w_elo = wu.elo;
    if (storage_find_user(&db, room->player_names[1], &bu)) b_elo = bu.elo;

    int next_w = w_elo, next_b = b_elo;
    rating_calc_elo_dynamic(w_elo, b_elo, w_score, &next_w, &next_b);

    if (storage_record_elo(&db, room->game, room->player_user_ids[0], next_w, w_win, w_loss, w_draw) &&
        storage_record_elo(&db, room->game, room->player_user_ids[1], next_b, b_win, b_loss, b_draw)) {
        if (w_idx >= 0) {
            clients[w_idx].elo = next_w;
            clients[w_idx].wins += w_win;
            clients[w_idx].losses += w_loss;
            clients[w_idx].draws += w_draw;
        }
        if (b_idx >= 0) {
            clients[b_idx].elo = next_b;
            clients[b_idx].wins += b_win;
            clients[b_idx].losses += b_loss;
            clients[b_idx].draws += b_draw;
        }
        *w_before = w_elo;
        *w_after = next_w;
        *b_before = b_elo;
        *b_after = next_b;
    }
}

void end_room(int r, const char *result, const char *reason) {
    Room *room = &rooms[r];
    int w_before = ELO_DEFAULT, w_after = ELO_DEFAULT;
    int b_before = ELO_DEFAULT, b_after = ELO_DEFAULT;
    apply_match_rating(r, result, &w_before, &w_after, &b_before, &b_after);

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
    cJSON_Delete(j);

    auth_clear_room_sessions(room->game);
    udp_hub_broadcast_room(&udp_hub, r, "", result, reason);
    tournament_on_game_finish(room->game, result);
    log_write(LOG_INFO, "Match ended room=%d game=%d result=%s reason=%s",
              r, room->game, result, reason);
    room->active = 0;
    lobby();
}

int match_reconnect_grace_sec(void) {
    const char *env = getenv("CHESS_RECONNECT_GRACE_SEC");
    if (!env || !*env) return 15;
    char *end = NULL;
    long v = strtol(env, &end, 10);
    if (end == env || *end != '\0' || v < 0 || v > 300) return 15;
    return (int)v;
}

void match_tick(void) {
    poll_ai_results();
    int64_t now_ms = clock_now_ms();
    time_t now_t = time(NULL);
    int grace = match_reconnect_grace_sec();

    for (int r = 0; r < MAX_ROOMS; r++) {
        Room *room = &rooms[r];
        if (!room->active) continue;

        /* Buoc 1: Kiem tra het han grace period reconnect neu co nguoi choi dang mat ket noi. */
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
            if (storage_finish(&db, room->game, res, "disconnect")) {
                end_room(r, res, "disconnect");
            }
            continue;
        }

        /* Buoc 2: Kiem tra het gio dong ho neu van co dong ho va khong tam dung. */
        if (!room->timed || room->paused) continue;

        int turn = room->chess.turn;
        int64_t rem = room->time_left_ms[turn] - (now_ms - room->last_turn_ms);
        if (rem <= 0) {
            room->time_left_ms[turn] = 0;
            const char *res = (turn == 0) ? "0-1" : "1-0";
            if (storage_finish(&db, room->game, res, "timeout")) {
                state(r, "", "");
                end_room(r, res, "timeout");
            }
        }
    }
}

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

    if (!storage_finish(&db, room->game, "1/2-1/2", "draw_agreed")) {
        error(i, "STORAGE_ERROR", req);
        return;
    }
    reply(i, "OK", req, NULL);
    end_room(r, "1/2-1/2", "draw_agreed");
}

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
            /* Dong bang thoi gian con lai cua nguoi dang den luot truoc khi tam dung. */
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

    /* RESUME_GAME: dat lai moc bat dau luot de thoi gian tam dung khong bi tinh. */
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

static void handle_rematch(int i, const char *type, const cJSON *req) {
    Client *c = &clients[i];
    if (c->room >= 0) {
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
            clients[other].room >= 0 || clients[other].last_game_id != game_id) {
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
        clients[other].room >= 0) {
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

static void handle_export_pgn(int i, const cJSON *req) {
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
    char *pgn = (char *)malloc(16384);
    if (!moves || !pgn) {
        free(moves);
        free(pgn);
        error(i, "STORAGE_ERROR", req);
        return;
    }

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

    Chess sim;
    if (!chess_from_fen(&sim, game.initial_fen, NULL, 0)) chess_init(&sim);
    for (int k = 0; k < n && pos < 16000; k++) {
        char san[16];
        const char *label = moves[k].san[0] ? moves[k].san : moves[k].uci;
        if (!moves[k].san[0] && chess_move_san(&sim, moves[k].uci, san)) {
            label = san;
        }
        chess_move(&sim, moves[k].uci, NULL, 0);

        if (k % 2 == 0) {
            pos += snprintf(pgn + pos, (size_t)(16384 - pos), "%d. %s", (k / 2) + 1, label);
        } else {
            pos += snprintf(pgn + pos, (size_t)(16384 - pos), " %s ", label);
        }
    }
    snprintf(pgn + pos, (size_t)(16384 - pos), "%s%s\n", (n > 0 && n % 2 == 1) ? " " : "", game.result);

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

static void handle_history(int i, const cJSON *req) {
    const char *uname = json_string(req, "username");
    if (!uname || !*uname) uname = clients[i].name;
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

    int n = storage_user_games_paged(&db, uname, (page - 1) * limit, games, limit);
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

/* Thuc thi, kiem tra va ghi DB mot nuoc di (dung chung cho nguoi choi va may AI). */
static int commit_room_move(int r, int side, int actor_idx, const char *uci,
                            const char *req_id, const cJSON *req_for_err, int *out_ended) {
    Room *room = &rooms[r];
    if (out_ended) *out_ended = 0;

    /* Buoc 1: Kiem tra va cap nhat dong ho truoc khi thu nuoc di. */
    int64_t now_ms = clock_now_ms();
    int64_t next_time_ms = 0;
    if (room->timed) {
        int64_t rem = room->time_left_ms[side] - (now_ms - room->last_turn_ms);
        if (rem <= 0) {
            room->time_left_ms[side] = 0;
            const char *t_res = (side == 0) ? "0-1" : "1-0";
            if (!storage_finish(&db, room->game, t_res, "timeout")) {
                if (req_for_err && actor_idx >= 0) error(actor_idx, "STORAGE_ERROR", req_for_err);
                return 0;
            }
            state(r, "", req_id);
            end_room(r, t_res, "timeout");
            if (out_ended) *out_ended = 1;
            return 1;
        }
        next_time_ms = rem + room->increment_ms;
    }

    /* Buoc 2: Thu nuoc di tren ban sao 'next' va sinh SAN truoc khi doi Room. */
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

    /* Buoc 3: Xac dinh ket qua van dau va diem danh gia the co eval_cp. */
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

    /* Buoc 4: Ghi DB truoc (transaction kem SAN, dong ho va eval_cp), roi moi cap nhat Room. */
    char fen[128];
    chess_fen(&next, fen);
    if (!storage_move_ex(&db, room->game, room->ply + 1, uci, san, fen,
                         (int)next_time_ms, eval_cp, res, reason)) {
        if (req_for_err && actor_idx >= 0) error(actor_idx, "STORAGE_ERROR", req_for_err);
        return 0;
    }

    if (actor_idx >= 0 && req_id && *req_id) {
        snprintf(clients[actor_idx].last_game_req_id,
                 sizeof(clients[actor_idx].last_game_req_id), "%s", req_id);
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
        end_room(r, res, reason);
        if (out_ended) *out_ended = 1;
    }
    return 1;
}

/* Cho AI tinh va thuc hien nuoc di (song song tren pthread POSIX de khong chan poll). */
static void perform_ai_turn(int r) {
    Room *room = &rooms[r];
    if (!room->active || room->ai_side < 0) return;
    if (room->chess.turn != room->ai_side || room->paused || room->ai_thinking) return;

    int depth = (room->ai_difficulty > 0) ? room->ai_difficulty : 2;
#ifndef _WIN32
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

    char ai_uci[6] = "";
    int eval_cp = 0;
    if (!ai_best_move(&room->chess, depth, ai_uci, &eval_cp)) return;

    int ended = 0;
    (void)eval_cp;
    commit_room_move(r, room->ai_side, -1, ai_uci, "", NULL, &ended);
}

void match_bind_ai(int r, int ai_difficulty, int ai_side) {
    if (r < 0 || r >= MAX_ROOMS || !rooms[r].active) return;
    rooms[r].ai_difficulty = (ai_difficulty > 0) ? ai_difficulty : 2;
    rooms[r].ai_side = ai_side;
    if (rooms[r].chess.turn == rooms[r].ai_side) {
        perform_ai_turn(r);
    }
}

static void handle_ai_start(int i, const cJSON *req) {
    Client *c = &clients[i];
    if (c->room >= 0 || lobby_has_invite(i) || matchmake_is_queued(i)) {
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

    int r = -1, side = 0;
    if (!require_active_room(i, req, &r, &side)) return;
    Room *room = &rooms[r];

    if (*id && strcmp(c->last_game_req_id, id) == 0) {
        reply(i, "OK", req, NULL);
        return;
    }

    if (strcmp(type, "RESIGN") == 0) {
        const char *res = (side == 0) ? "0-1" : "1-0";
        if (!storage_finish(&db, room->game, res, "resign")) {
            error(i, "STORAGE_ERROR", req);
            return;
        }
        snprintf(c->last_game_req_id, sizeof(c->last_game_req_id), "%s", id);
        reply(i, "OK", req, NULL);
        end_room(r, res, "resign");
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
