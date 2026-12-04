/*
 * tournament.c - Quan ly giai dau mini Knockout 4/8 nguoi (Khanh phu trach)
 *
 * Luong xu ly:
 *   - TOURNAMENT_CREATE / LIST / JOIN / LEAVE / START: quan ly phong cho va khoi tao nhanh dau.
 *   - fill_ai: dien bot AI vao cac o con thieu neu can va tao van dau qua match_create_room().
 *   - tournament_on_game_finish(): cap nhat ket qua va tu dong mo vong ban ket / chung ket.
 */

#include "tournament.h"
#include "app.h"
#include "matchmake.h"
#include "rating.h"
#include <stdio.h>
#include <string.h>

#define MAX_TOURNAMENTS 4
#define MAX_T_PLAYERS   8
#define MAX_T_MATCHES   7

typedef struct {
    int active;
    int is_ai;
    int client_slot;    /* -1 neu la AI hoac da thoat */
    int user_id;
    char name[25];
    int elo;
} TPlayer;

typedef struct {
    int round_num;      /* 1 = Tu ket (hoac Ban ket voi 4 nguoi), 2/3... */
    int slot_num;       /* Thu tu cap dau trong vong (0..) */
    int p_idx[2];       /* Chi so nguoi choi trong t->players[] (-1 neu TBD) */
    int game_id;
    int winner_p_idx;   /* -1 neu chua xong */
    char status[16];    /* "pending", "playing", "done" */
} TMatch;

typedef struct {
    int active;
    int id;             /* tournaments.id trong SQLite */
    int host_slot;
    char name[48];
    int max_players;    /* 4 hoac 8 */
    int total_rounds;   /* 2 (voi 4 nguoi) hoac 3 (voi 8 nguoi) */
    char time_control[24];
    int fill_ai;
    char status[16];    /* "waiting", "running", "finished" */
    int round;
    int player_count;
    TPlayer players[MAX_T_PLAYERS];
    int match_count;
    TMatch matches[MAX_T_MATCHES];
    int winner_p_idx;
} Tournament;

static Tournament tournaments[MAX_TOURNAMENTS];

static Tournament *find_tournament(int id) {
    if (id <= 0) return NULL;
    for (int k = 0; k < MAX_TOURNAMENTS; k++) {
        if (tournaments[k].active && tournaments[k].id == id) return &tournaments[k];
    }
    return NULL;
}

static int find_player_in_tournament(const Tournament *t, int client_slot) {
    for (int p = 0; p < t->player_count; p++) {
        if (t->players[p].active && !t->players[p].is_ai &&
            t->players[p].client_slot == client_slot) {
            return p;
        }
    }
    return -1;
}

static cJSON *build_tournament_json(const Tournament *t, const char *type, const char *request_id) {
    cJSON *j = message(type);
    if (request_id && *request_id) cJSON_AddStringToObject(j, "request_id", request_id);
    cJSON_AddNumberToObject(j, "tournament_id", t->id);
    cJSON_AddStringToObject(j, "name", t->name);
    cJSON_AddNumberToObject(j, "max_players", t->max_players);
    cJSON_AddStringToObject(j, "time_control", t->time_control);
    cJSON_AddBoolToObject(j, "fill_ai", t->fill_ai != 0);
    cJSON_AddStringToObject(j, "status", t->status);
    cJSON_AddNumberToObject(j, "round", t->round);
    cJSON_AddStringToObject(j, "winner",
                            (t->winner_p_idx >= 0) ? t->players[t->winner_p_idx].name : "");

    cJSON *parr = cJSON_AddArrayToObject(j, "players");
    for (int p = 0; p < t->player_count; p++) {
        cJSON *pj = cJSON_CreateObject();
        cJSON_AddStringToObject(pj, "name", t->players[p].name);
        cJSON_AddNumberToObject(pj, "elo", t->players[p].elo);
        cJSON_AddBoolToObject(pj, "is_ai", t->players[p].is_ai != 0);
        cJSON_AddItemToArray(parr, pj);
    }

    cJSON *marr = cJSON_AddArrayToObject(j, "matches");
    for (int m = 0; m < t->match_count; m++) {
        const TMatch *tm = &t->matches[m];
        cJSON *mj = cJSON_CreateObject();
        cJSON_AddNumberToObject(mj, "round", tm->round_num);
        cJSON_AddNumberToObject(mj, "slot", tm->slot_num);
        cJSON_AddStringToObject(mj, "white", (tm->p_idx[0] >= 0) ? t->players[tm->p_idx[0]].name : "");
        cJSON_AddStringToObject(mj, "black", (tm->p_idx[1] >= 0) ? t->players[tm->p_idx[1]].name : "");
        cJSON_AddNumberToObject(mj, "game_id", tm->game_id);
        cJSON_AddStringToObject(mj, "winner",
                                (tm->winner_p_idx >= 0) ? t->players[tm->winner_p_idx].name : "");
        cJSON_AddStringToObject(mj, "status", tm->status);
        cJSON_AddItemToArray(marr, mj);
    }
    return j;
}

static void broadcast_tournament_state(const Tournament *t, int extra_slot) {
    cJSON *ev = build_tournament_json(t, "TOURNAMENT_STATE", NULL);
    int sent[MAX_CLIENTS] = {0};

    for (int p = 0; p < t->player_count; p++) {
        int s = t->players[p].client_slot;
        if (s >= 0 && s < MAX_CLIENTS && clients[s].fd != NET_INVALID && !clients[s].closing) {
            emit(s, ev);
            sent[s] = 1;
        }
    }
    if (extra_slot >= 0 && extra_slot < MAX_CLIENTS &&
        clients[extra_slot].fd != NET_INVALID && !sent[extra_slot]) {
        emit(extra_slot, ev);
    }
    cJSON_Delete(ev);
}

/* Khoi chay mot cap dau trong giai (xu ly ca Human vs Human, Human vs AI, AI vs AI, va walkover). */
static void launch_match(Tournament *t, TMatch *m) {
    TPlayer *p0 = &t->players[m->p_idx[0]];
    TPlayer *p1 = &t->players[m->p_idx[1]];

    int s0 = (!p0->is_ai && p0->client_slot >= 0 && clients[p0->client_slot].fd != NET_INVALID &&
              clients[p0->client_slot].room < 0) ? p0->client_slot : -1;
    int s1 = (!p1->is_ai && p1->client_slot >= 0 && clients[p1->client_slot].fd != NET_INVALID &&
              clients[p1->client_slot].room < 0) ? p1->client_slot : -1;

    /* Ca hai deu la AI hoac ca hai deu thoat -> chon nguoi thang ngay de khong ket nhanh. */
    if ((p0->is_ai && p1->is_ai) || (s0 < 0 && s1 < 0)) {
        m->winner_p_idx = m->p_idx[0];
        snprintf(m->status, sizeof(m->status), "done");
        storage_tournament_save_match(&db, t->id, m->round_num, m->slot_num,
                                      p0->user_id, p1->user_id, 0,
                                      t->players[m->winner_p_idx].user_id, "done");
        return;
    }

    /* Mot nguoi thoat truoc khi mo vong -> xu thang walkover cho ben con online. */
    if (!p0->is_ai && s0 < 0) {
        m->winner_p_idx = m->p_idx[1];
        snprintf(m->status, sizeof(m->status), "done");
        storage_tournament_save_match(&db, t->id, m->round_num, m->slot_num,
                                      p0->user_id, p1->user_id, 0,
                                      t->players[m->winner_p_idx].user_id, "done");
        return;
    }
    if (!p1->is_ai && s1 < 0) {
        m->winner_p_idx = m->p_idx[0];
        snprintf(m->status, sizeof(m->status), "done");
        storage_tournament_save_match(&db, t->id, m->round_num, m->slot_num,
                                      p0->user_id, p1->user_id, 0,
                                      t->players[m->winner_p_idx].user_id, "done");
        return;
    }

    int r = match_create_room(p0->is_ai ? -1 : s0, p1->is_ai ? -1 : s1,
                              "tournament", t->time_control, "");
    if (r < 0) {
        m->winner_p_idx = m->p_idx[0];
        snprintf(m->status, sizeof(m->status), "done");
        return;
    }

    m->game_id = rooms[r].game;
    snprintf(m->status, sizeof(m->status), "playing");
    storage_game_set_tournament(&db, m->game_id, t->id);
    storage_tournament_save_match(&db, t->id, m->round_num, m->slot_num,
                                  p0->user_id, p1->user_id, m->game_id, 0, "playing");

    state(r, "", "");
    if (p0->is_ai || p1->is_ai) {
        match_bind_ai(r, 2, p0->is_ai ? 0 : 1);
    }
}

/* Kiem tra vong hien tai da xong het chua de mo vong tiep theo hoac cong bo vo dich. */
static void advance_tournament_if_ready(Tournament *t) {
    while (strcmp(t->status, "running") == 0) {
        int all_done = 1;
        int cur_winners[4] = {-1, -1, -1, -1};
        int cur_count = 0;

        for (int m = 0; m < t->match_count; m++) {
            if (t->matches[m].round_num != t->round) continue;
            if (strcmp(t->matches[m].status, "done") != 0 || t->matches[m].winner_p_idx < 0) {
                all_done = 0;
                break;
            }
            if (cur_count < 4) cur_winners[cur_count++] = t->matches[m].winner_p_idx;
        }
        if (!all_done) break;

        if (t->round >= t->total_rounds || cur_count <= 1) {
            t->winner_p_idx = (cur_count >= 1) ? cur_winners[0] : -1;
            snprintf(t->status, sizeof(t->status), "finished");
            int win_uid = (t->winner_p_idx >= 0) ? t->players[t->winner_p_idx].user_id : 0;
            storage_tournament_finish(&db, t->id, win_uid, "finished");
            break;
        }

        int next_round = t->round + 1;
        int pairs = cur_count / 2;
        int first_new_idx = t->match_count;
        t->round = next_round;

        for (int s = 0; s < pairs && t->match_count < MAX_T_MATCHES; s++) {
            TMatch *nm = &t->matches[t->match_count++];
            memset(nm, 0, sizeof(*nm));
            nm->round_num = next_round;
            nm->slot_num = s;
            nm->p_idx[0] = cur_winners[s * 2];
            nm->p_idx[1] = cur_winners[s * 2 + 1];
            nm->winner_p_idx = -1;
            snprintf(nm->status, sizeof(nm->status), "pending");
        }
        for (int idx = first_new_idx; idx < t->match_count; idx++) {
            launch_match(t, &t->matches[idx]);
        }
    }
}

int tournament_is_command(const char *type) {
    return strncmp(type, "TOURNAMENT_", 11) == 0;
}

int tournament_is_playing(int client_idx) {
    for (int k = 0; k < MAX_TOURNAMENTS; k++) {
        if (!tournaments[k].active || strcmp(tournaments[k].status, "finished") == 0) continue;
        if (find_player_in_tournament(&tournaments[k], client_idx) >= 0) return 1;
    }
    return 0;
}

void tournament_remove_client(int client_idx) {
    for (int k = 0; k < MAX_TOURNAMENTS; k++) {
        Tournament *t = &tournaments[k];
        if (!t->active) continue;
        int p = find_player_in_tournament(t, client_idx);
        if (p < 0) continue;

        if (strcmp(t->status, "waiting") == 0) {
            for (int m = p; m < t->player_count - 1; m++) {
                t->players[m] = t->players[m + 1];
            }
            t->player_count--;
            if (t->host_slot == client_idx) t->host_slot = -1;
            broadcast_tournament_state(t, -1);
        } else {
            t->players[p].client_slot = -1;
        }
    }
}

void tournament_on_game_finish(int game_id, const char *result) {
    if (game_id <= 0 || !result) return;

    for (int k = 0; k < MAX_TOURNAMENTS; k++) {
        Tournament *t = &tournaments[k];
        if (!t->active || strcmp(t->status, "running") != 0) continue;

        for (int m = 0; m < t->match_count; m++) {
            TMatch *tm = &t->matches[m];
            if (tm->game_id != game_id || strcmp(tm->status, "playing") != 0) continue;

            int winner = tm->p_idx[0];
            if (strcmp(result, "0-1") == 0) {
                winner = tm->p_idx[1];
            } else if (strcmp(result, "1/2-1/2") == 0 || strcmp(result, "aborted") == 0) {
                /* Hoa/aborted trong Knockout: uu tien nguoi khong phai AI hoac Elo cao hon. */
                const TPlayer *p0 = &t->players[tm->p_idx[0]];
                const TPlayer *p1 = &t->players[tm->p_idx[1]];
                if (p0->is_ai && !p1->is_ai) winner = tm->p_idx[1];
                else if (p1->elo > p0->elo && !p1->is_ai) winner = tm->p_idx[1];
            }
            tm->winner_p_idx = winner;
            snprintf(tm->status, sizeof(tm->status), "done");
            storage_tournament_save_match(&db, t->id, tm->round_num, tm->slot_num,
                                          t->players[tm->p_idx[0]].user_id,
                                          t->players[tm->p_idx[1]].user_id,
                                          game_id, t->players[winner].user_id, "done");

            advance_tournament_if_ready(t);
            broadcast_tournament_state(t, -1);
            lobby();
            return;
        }
    }
}

void tournament_handle(int i, const cJSON *req) {
    const char *type = json_string(req, "type");
    const char *id = json_string(req, "request_id");

    if (strcmp(type, "TOURNAMENT_LIST") == 0) {
        cJSON *resp = message("TOURNAMENT_LIST_DATA");
        if (*id) cJSON_AddStringToObject(resp, "request_id", id);
        cJSON *arr = cJSON_AddArrayToObject(resp, "tournaments");
        for (int k = 0; k < MAX_TOURNAMENTS; k++) {
            if (!tournaments[k].active) continue;
            cJSON *item = build_tournament_json(&tournaments[k], "TOURNAMENT_ITEM", NULL);
            cJSON_DeleteItemFromObject(item, "type");
            cJSON_AddItemToArray(arr, item);
        }
        emit(i, resp);
        cJSON_Delete(resp);
        return;
    }

    if (strcmp(type, "TOURNAMENT_CREATE") == 0) {
        if (clients[i].room >= 0 || matchmake_is_queued(i) || tournament_is_playing(i)) {
            error(i, "BUSY", req);
            return;
        }
        const char *name = json_string(req, "name");
        if (!*name || strlen(name) > 47) {
            error(i, "BAD_NAME", req);
            return;
        }
        const cJSON *mp = cJSON_GetObjectItemCaseSensitive(req, "max_players");
        int max_players = cJSON_IsNumber(mp) ? mp->valueint : 4;
        if (max_players != 4 && max_players != 8) {
            error(i, "BAD_OPTION", req);
            return;
        }
        const char *raw_tc = json_string(req, "time_control");
        const char *tc = (raw_tc && *raw_tc) ? raw_tc : "untimed";
        if (!clock_parse_control(tc, NULL, NULL, NULL)) {
            error(i, "BAD_TIME_CONTROL", req);
            return;
        }

        int slot = -1;
        for (int k = 0; k < MAX_TOURNAMENTS; k++) {
            if (!tournaments[k].active || strcmp(tournaments[k].status, "finished") == 0) {
                slot = k;
                break;
            }
        }
        if (slot < 0) {
            error(i, "SERVER_FULL", req);
            return;
        }

        int tid = storage_tournament_create(&db, name, max_players, tc);
        if (tid <= 0) {
            error(i, "STORAGE_ERROR", req);
            return;
        }

        Tournament *t = &tournaments[slot];
        memset(t, 0, sizeof(*t));
        t->active = 1;
        t->id = tid;
        t->host_slot = i;
        snprintf(t->name, sizeof(t->name), "%s", name);
        t->max_players = max_players;
        t->total_rounds = (max_players == 8) ? 3 : 2;
        snprintf(t->time_control, sizeof(t->time_control), "%s", tc);
        t->fill_ai = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "fill_ai")) ? 1 : 0;
        snprintf(t->status, sizeof(t->status), "waiting");
        t->winner_p_idx = -1;

        cJSON *resp = build_tournament_json(t, "TOURNAMENT_STATE", id);
        emit(i, resp);
        cJSON_Delete(resp);
        return;
    }

    const cJSON *tid_item = cJSON_GetObjectItemCaseSensitive(req, "tournament_id");
    Tournament *t = find_tournament(cJSON_IsNumber(tid_item) ? tid_item->valueint : 0);
    if (!t) {
        error(i, "BAD_TOURNAMENT", req);
        return;
    }

    if (strcmp(type, "TOURNAMENT_JOIN") == 0) {
        if (strcmp(t->status, "waiting") != 0) {
            error(i, "TOURNAMENT_STARTED", req);
            return;
        }
        if (clients[i].room >= 0 || matchmake_is_queued(i) || tournament_is_playing(i)) {
            error(i, "BUSY", req);
            return;
        }
        if (t->player_count >= t->max_players) {
            error(i, "TOURNAMENT_FULL", req);
            return;
        }

        TPlayer *p = &t->players[t->player_count++];
        memset(p, 0, sizeof(*p));
        p->active = 1;
        p->is_ai = 0;
        p->client_slot = i;
        p->user_id = clients[i].user_id;
        snprintf(p->name, sizeof(p->name), "%s", clients[i].name);
        p->elo = (clients[i].elo > 0) ? clients[i].elo : ELO_DEFAULT;

        reply(i, "OK", req, NULL);
        broadcast_tournament_state(t, -1);
        lobby();
        return;
    }

    if (strcmp(type, "TOURNAMENT_LEAVE") == 0) {
        if (strcmp(t->status, "waiting") != 0) {
            error(i, "TOURNAMENT_STARTED", req);
            return;
        }
        int p = find_player_in_tournament(t, i);
        if (p < 0) {
            error(i, "BAD_TOURNAMENT", req);
            return;
        }
        for (int m = p; m < t->player_count - 1; m++) {
            t->players[m] = t->players[m + 1];
        }
        t->player_count--;
        reply(i, "OK", req, NULL);
        broadcast_tournament_state(t, i);
        lobby();
        return;
    }

    if (strcmp(type, "TOURNAMENT_START") == 0) {
        if (strcmp(t->status, "waiting") != 0) {
            error(i, "TOURNAMENT_STARTED", req);
            return;
        }
        if (t->player_count < 1 || (!t->fill_ai && t->player_count < t->max_players)) {
            error(i, "BAD_TOURNAMENT", req);
            return;
        }

        /* Neu bat fill_ai, dien them AI vao cac vi tri con trong cho du 4 hoac 8 suat. */
        int ai_num = 1;
        while (t->player_count < t->max_players) {
            TPlayer *ai_p = &t->players[t->player_count++];
            memset(ai_p, 0, sizeof(*ai_p));
            ai_p->active = 1;
            ai_p->is_ai = 1;
            ai_p->client_slot = -1;
            ai_p->elo = ELO_DEFAULT;
            snprintf(ai_p->name, sizeof(ai_p->name), "AI_%d", ai_num++);
        }

        snprintf(t->status, sizeof(t->status), "running");
        t->round = 1;
        int pairs = t->max_players / 2;
        for (int s = 0; s < pairs; s++) {
            TMatch *tm = &t->matches[t->match_count++];
            memset(tm, 0, sizeof(*tm));
            tm->round_num = 1;
            tm->slot_num = s;
            tm->p_idx[0] = s;
            tm->p_idx[1] = t->max_players - 1 - s;
            tm->winner_p_idx = -1;
            snprintf(tm->status, sizeof(tm->status), "pending");
        }

        reply(i, "OK", req, NULL);
        for (int m = 0; m < pairs; m++) {
            launch_match(t, &t->matches[m]);
        }
        advance_tournament_if_ready(t);
        broadcast_tournament_state(t, i);
        lobby();
        return;
    }

    error(i, "UNKNOWN_COMMAND", req);
}
