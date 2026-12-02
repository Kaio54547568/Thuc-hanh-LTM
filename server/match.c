/*
 * match.c - Dieu phoi van dau giua mang, luat co vua va luu tru SQLite
 *
 * Nguyen tac an toan: luon kiem tra nuoc di tren ban sao (copy) va ghi DB thanh cong
 * truoc khi cap nhat Room va phat STATE/GAME_OVER toi hai client.
 */

#include "app.h"
#include "tournament.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STD_INITIAL_FEN "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"

/* Dem so lan vi tri 'key' da xuat hien truoc do trong lich su phong. */
static int count_position_repeats(const Room *room, const char *key) {
    int count = 0;
    for (int i = 0; i < room->pos_count; i++) {
        if (strcmp(room->pos_history[i], key) == 0) count++;
    }
    return count;
}

/* Tra ve chuoi ten phe hien tai cho draw_offer_from. */
static const char *offer_side_str(int side) {
    if (side == 0) return "white";
    if (side == 1) return "black";
    return "";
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
    snprintf(room.mode, sizeof(room.mode), "%s", (mode && *mode) ? mode : "pvp");
    snprintf(room.time_control, sizeof(room.time_control), "%s",
             (time_control && *time_control) ? time_control : "untimed");

    if (custom_fen && *custom_fen) {
        if (!chess_from_fen(&room.chess, custom_fen, NULL, 0)) return -3;
    } else {
        chess_init(&room.chess);
    }
    chess_fen(&room.chess, room.initial_fen);
    chess_position_key(&room.chess, room.pos_history[0]);
    room.pos_count = 1;

    int w_id = (white_idx >= 0) ? clients[white_idx].user_id : 0;
    int b_id = (black_idx >= 0) ? clients[black_idx].user_id : 0;
    int w_elo = (white_idx >= 0 && clients[white_idx].elo > 0) ? clients[white_idx].elo : 1200;
    int b_elo = (black_idx >= 0 && clients[black_idx].elo > 0) ? clients[black_idx].elo : 1200;
    const char *w_name = (white_idx >= 0) ? clients[white_idx].name : "AI";
    const char *b_name = (black_idx >= 0) ? clients[black_idx].name : "AI";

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
        clients[white_idx].rematch_from = -1;
        clients[white_idx].last_game_req_id[0] = '\0';
    }
    if (black_idx >= 0) {
        clients[black_idx].room = r;
        clients[black_idx].last_game_id = room.game;
        clients[black_idx].last_opponent = white_idx;
        clients[black_idx].last_side = 1;
        clients[black_idx].rematch_from = -1;
        clients[black_idx].last_game_req_id[0] = '\0';
    }

    log_write(LOG_INFO, "Match started room=%d game=%d mode=%s (%s vs %s)",
              r, room.game, room.mode, w_name, b_name);
    return r;
}

void state(int r, const char *last, const char *request_id) {
    Room *room = &rooms[r];
    Chess *g = &room->chess;

    char board[65], fen[128];
    memcpy(board, g->board, 64);
    board[64] = '\0';
    chess_fen(g, fen);

    cJSON *j = message("STATE");
    cJSON_AddNumberToObject(j, "room_id", room->game);
    cJSON_AddNumberToObject(j, "ply", room->ply);
    cJSON_AddStringToObject(j, "white", clients[room->players[0]].name);
    cJSON_AddStringToObject(j, "black", clients[room->players[1]].name);
    cJSON_AddStringToObject(j, "board", board);
    cJSON_AddStringToObject(j, "fen", fen);
    cJSON_AddStringToObject(j, "turn", g->turn ? "black" : "white");
    cJSON_AddBoolToObject(j, "check", chess_in_check(g, g->turn));
    cJSON_AddStringToObject(j, "last_move", last);
    cJSON_AddStringToObject(j, "mode", room->mode[0] ? room->mode : "pvp");
    cJSON_AddStringToObject(j, "time_control", room->time_control[0] ? room->time_control : "untimed");
    cJSON_AddNumberToObject(j, "white_time_ms", 0);
    cJSON_AddNumberToObject(j, "black_time_ms", 0);
    cJSON_AddBoolToObject(j, "paused", room->paused != 0);
    cJSON_AddStringToObject(j, "draw_offer_from", offer_side_str(room->draw_offer_side));
    if (request_id && *request_id) {
        cJSON_AddStringToObject(j, "request_id", request_id);
    }

    for (int side = 0; side < 2; side++) {
        emit(room->players[side], j);
    }
    cJSON_Delete(j);
    udp_hub_broadcast_room(&udp_hub, r, last, "", "");
}

void end_room(int r, const char *result, const char *reason) {
    Room *room = &rooms[r];
    cJSON *j = message("GAME_OVER");
    cJSON_AddNumberToObject(j, "room_id", room->game);
    cJSON_AddStringToObject(j, "result", result);
    cJSON_AddStringToObject(j, "reason", reason);

    for (int side = 0; side < 2; side++) {
        int i = room->players[side];
        emit(i, j);
        clients[i].room = -1;
    }
    cJSON_Delete(j);

    udp_hub_broadcast_room(&udp_hub, r, "", result, reason);
    tournament_on_game_finish(room->game, result);
    log_write(LOG_INFO, "Match ended room=%d game=%d result=%s reason=%s",
              r, room->game, result, reason);
    room->active = 0;
    lobby();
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

/* Xu ly danh sach nuoc di hop le cho UI highlight. */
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

/* Xu ly nhom lenh moi hoa: DRAW_OFFER, DRAW_ACCEPT, DRAW_DECLINE. */
static void handle_draw(int i, const char *type, const cJSON *req) {
    int r = -1, side = 0;
    if (!require_active_room(i, req, &r, &side)) return;
    Room *room = &rooms[r];

    if (strcmp(type, "DRAW_OFFER") == 0) {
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

    /* DRAW_ACCEPT: ghi DB thanh cong truoc khi phat GAME_OVER. */
    if (!storage_finish(&db, room->game, "1/2-1/2", "draw_agreed")) {
        error(i, "STORAGE_ERROR", req);
        return;
    }
    reply(i, "OK", req, NULL);
    end_room(r, "1/2-1/2", "draw_agreed");
}

/* Xu ly tam dung va tiep tuc tran dau: PAUSE_REQ, PAUSE_RES, RESUME_GAME. */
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

    /* RESUME_GAME */
    if (!room->paused) {
        error(i, "BUSY", req);
        return;
    }
    room->paused = 0;
    reply(i, "OK", req, NULL);
    state(r, "", id);
}

/* Xu ly xin dau lai sau khi ket thuc van: REMATCH_REQ, REMATCH_RES. */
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

    /* REMATCH_RES */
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

    /* Dao mau quan cho van dau lai: ben cam Den cu cam Trang moi. */
    int new_white = (c->last_side == 1) ? i : other;
    int new_black = (new_white == i) ? other : i;
    int r = match_create_room(new_white, new_black, "pvp", "untimed", NULL);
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

/* Xu ly CHAT trong phong dau (kenh 'match' gui rieng cho hai ky thu). */
static void handle_chat(int i, const cJSON *req) {
    const char *channel = json_string(req, "channel");
    const char *text = json_string(req, "text");
    if (!*text || strlen(text) > 500) {
        error(i, "BAD_NAME", req);
        return;
    }
    if (*channel && strcmp(channel, "match") != 0) {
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
        emit(rooms[r].players[side], ev);
    }
    cJSON_Delete(ev);
    reply(i, "OK", req, NULL);
}

/* Xuat bien ban PGN chuan cho mot van dau da luu trong SQLite. */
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

void handle_game(int i, cJSON *req) {
    Client *c = &clients[i];
    const char *type = json_string(req, "type");
    const char *id = json_string(req, "request_id");

    /* Buoc 0: Dinh tuyen cac lenh Chang 1 (dieu khien van, LEGAL_MOVES, CHAT, PGN). */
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
    if (strcmp(type, "MOVE") != 0 && strcmp(type, "RESIGN") != 0) {
        /* Cac lenh Chang 2-4 (AI_START, HINT, PROFILE, LEADERBOARD, HISTORY, REPLAY). */
        error(i, "NOT_IMPLEMENTED", req);
        return;
    }

    int r = -1, side = 0;
    if (!require_active_room(i, req, &r, &side)) return;
    Room *room = &rooms[r];

    /* Chong gui dup (idempotency): neu request_id trung voi lenh vua thuc thi thanh cong -> tra OK. */
    if (*id && strcmp(c->last_game_req_id, id) == 0) {
        reply(i, "OK", req, NULL);
        return;
    }

    /* Xu ly lenh chiu thua (RESIGN). */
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

    /* Buoc 1: Kiem tra dung luot di cua socket hien tai. */
    if (room->players[room->chess.turn] != i) {
        error(i, "NOT_YOUR_TURN", req);
        return;
    }

    /* Buoc 2: Thu nuoc di tren ban sao 'next' va sinh SAN truoc khi thay doi Room. */
    const char *uci = json_string(req, "uci");
    char san[16] = "";
    Chess next = room->chess;
    char why[100];
    if (!chess_move(&next, uci, why, sizeof(why))) {
        cJSON *j = message("ERROR");
        cJSON_AddStringToObject(j, "code", "ILLEGAL_MOVE");
        cJSON_AddStringToObject(j, "detail", why);
        cJSON_AddStringToObject(j, "request_id", id);
        emit(i, j);
        cJSON_Delete(j);
        return;
    }
    chess_move_san(&room->chess, uci, san);

    /* Buoc 3: Xac dinh ket qua van dau (chieu het, stalemate, thieu luc luong, 50 nuoc, lap 3 lan). */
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

    /* Buoc 4: Ghi DB truoc (transaction, kem SAN); chi khi commit OK moi cap nhat Room va phat STATE. */
    char fen[128];
    chess_fen(&next, fen);
    if (!storage_move_ex(&db, room->game, room->ply + 1, uci, san, fen, 0, 0, res, reason)) {
        error(i, "STORAGE_ERROR", req);
        return;
    }

    snprintf(c->last_game_req_id, sizeof(c->last_game_req_id), "%s", id);
    room->chess = next;
    room->ply++;
    room->draw_offer_side = -1; /* Di nuoc moi tu dong huy loi moi hoa dang cho */
    if (next.halfmove == 0) {
        /* Nuoc di tot/an quan khong the lap lai cac the co truoc do -> reset mang dem. */
        room->pos_count = 0;
    }
    if (room->pos_count < MAX_POS_HISTORY) {
        snprintf(room->pos_history[room->pos_count++], 96, "%s", pos_key);
    }

    state(r, uci, id);
    if (res) {
        end_room(r, res, reason);
    }
}
