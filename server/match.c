/*
 * match.c - Dieu phoi van dau giua mang, luat co vua va luu tru SQLite
 *
 * Nguyen tac an toan: luon kiem tra nuoc di tren ban sao (copy) va ghi DB thanh cong
 * truoc khi cap nhat Room va phat STATE/GAME_OVER toi hai client.
 */

#include "app.h"
#include "tournament.h"
#include <stdio.h>
#include <string.h>

/* Dem so lan vi tri 'key' da xuat hien truoc do trong lich su phong. */
static int count_position_repeats(const Room *room, const char *key) {
    int count = 0;
    for (int i = 0; i < room->pos_count; i++) {
        if (strcmp(room->pos_history[i], key) == 0) count++;
    }
    return count;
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
           strcmp(type, "AI_START") == 0 ||
           strcmp(type, "HINT") == 0 ||
           strcmp(type, "EXPORT_PGN") == 0 ||
           strcmp(type, "CHAT") == 0 ||
           strcmp(type, "PROFILE") == 0 ||
           strcmp(type, "LEADERBOARD") == 0 ||
           strcmp(type, "HISTORY") == 0 ||
           strcmp(type, "REPLAY") == 0;
}

void handle_game(int i, cJSON *req) {
    Client *c = &clients[i];
    const char *type = json_string(req, "type");
    const char *id = json_string(req, "request_id");

    if (strcmp(type, "MOVE") != 0 && strcmp(type, "RESIGN") != 0) {
        /* TODO(Viet): Trien khai cac lenh v1.0 (DRAW/PAUSE/REMATCH/AI/HINT/HISTORY/REPLAY). */
        error(i, "NOT_IMPLEMENTED", req);
        return;
    }

    int r = c->room;
    if (r < 0) {
        error(i, "NOT_IN_GAME", req);
        return;
    }

    Room *room = &rooms[r];
    const cJSON *rid = cJSON_GetObjectItemCaseSensitive(req, "room_id");
    if (!cJSON_IsNumber(rid) || rid->valuedouble != room->game) {
        error(i, "BAD_ROOM", req);
        return;
    }

    /* Xu ly lenh chiu thua (RESIGN). */
    if (strcmp(type, "RESIGN") == 0) {
        const char *res = (room->players[0] == i) ? "0-1" : "1-0";
        if (!storage_finish(&db, room->game, res, "resign")) {
            error(i, "STORAGE_ERROR", req);
            return;
        }
        reply(i, "OK", req, NULL);
        end_room(r, res, "resign");
        return;
    }

    /* Buoc 1: Kiem tra dung luot di cua socket hien tai. */
    if (room->players[room->chess.turn] != i) {
        error(i, "NOT_YOUR_TURN", req);
        return;
    }

    /* Buoc 2: Thu nuoc di tren ban sao 'next' de khong lam hong trang thai phong neu sai luat. */
    const char *uci = json_string(req, "uci");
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

    /* Buoc 4: Ghi DB truoc (transaction); chi khi commit OK moi cap nhat Room va phat STATE. */
    char fen[128];
    chess_fen(&next, fen);
    if (!storage_move(&db, room->game, room->ply + 1, uci, fen, res, reason)) {
        error(i, "STORAGE_ERROR", req);
        return;
    }

    room->chess = next;
    room->ply++;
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
