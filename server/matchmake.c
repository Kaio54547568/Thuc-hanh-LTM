/*
 * matchmake.c - Hang doi ghep tran tu dong theo diem Elo (Viet phu trach)
 *
 * Chuc nang: nhan yeu cau MATCHMAKE_JOIN / MATCHMAKE_CANCEL, giu hang doi toi da
 *            MAX_CLIENTS nguoi choi va tu dong ghep cap theo thoi gian kiem soat
 *            (time_control) cung bien do Elo mo rong dan theo thoi gian cho.
 */

#include "matchmake.h"
#include "app.h"
#include "rating.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int active;             /* 1 neu phan tu hang doi dang hoat dong */
    int client_idx;         /* Chi so client trong mang clients[] */
    char time_control[24];  /* Cau hinh dong ho yeu cau (vd "3+2", "5+0", "untimed") */
    time_t joined_at;       /* Moc thoi gian tham gia hang doi */
} MatchmakeEntry;

static MatchmakeEntry queue[MAX_CLIENTS];

/* Kiem tra client i co dang lien quan toi loi moi thach dau nao khong. */
static int client_has_invite(int i) {
    if (clients[i].invite >= 0) return 1;
    for (int k = 0; k < MAX_CLIENTS; k++) {
        if (clients[k].fd != NET_INVALID && clients[k].invite == i) return 1;
    }
    return 0;
}

static void send_matchmake_status(int i, const cJSON *req, const char *status, const char *tc) {
    cJSON *j = message("MATCHMAKE_STATUS");
    const char *id = json_string(req, "request_id");
    if (*id) cJSON_AddStringToObject(j, "request_id", id);
    cJSON_AddStringToObject(j, "status", status);
    if (tc && *tc) cJSON_AddStringToObject(j, "time_control", tc);
    emit(i, j);
    cJSON_Delete(j);
}

int matchmake_is_command(const char *type) {
    return strcmp(type, "MATCHMAKE_JOIN") == 0 ||
           strcmp(type, "MATCHMAKE_CANCEL") == 0;
}

int matchmake_is_queued(int client_idx) {
    for (int k = 0; k < MAX_CLIENTS; k++) {
        if (queue[k].active && queue[k].client_idx == client_idx) return 1;
    }
    return 0;
}

void matchmake_remove_client(int i) {
    for (int k = 0; k < MAX_CLIENTS; k++) {
        if (queue[k].active && queue[k].client_idx == i) {
            memset(&queue[k], 0, sizeof(queue[k]));
        }
    }
}

void matchmake_handle(int i, const cJSON *req) {
    const char *type = json_string(req, "type");
    Client *c = &clients[i];

    if (strcmp(type, "MATCHMAKE_CANCEL") == 0) {
        if (!matchmake_is_queued(i)) {
            error(i, "NO_INVITE", req);
            return;
        }
        matchmake_remove_client(i);
        send_matchmake_status(i, req, "cancelled", NULL);
        lobby();
        return;
    }

    /* Buoc 1: Kiem tra trang thai ranh va tinh hop le cua time_control. */
    if (c->room >= 0 || client_has_invite(i) || matchmake_is_queued(i)) {
        error(i, "BUSY", req);
        return;
    }

    const char *raw_tc = json_string(req, "time_control");
    const char *tc = (raw_tc && *raw_tc) ? raw_tc : "untimed";
    if (!clock_parse_control(tc, NULL, NULL, NULL)) {
        error(i, "BAD_TIME_CONTROL", req);
        return;
    }

    /* Buoc 2: Them vao vi tri trong trong hang doi, bao trang thai 'queued' va thu ghep ngay. */
    int slot = -1;
    for (int k = 0; k < MAX_CLIENTS; k++) {
        if (!queue[k].active) {
            slot = k;
            break;
        }
    }
    if (slot < 0) {
        error(i, "SERVER_FULL", req);
        return;
    }

    memset(&queue[slot], 0, sizeof(queue[slot]));
    queue[slot].active = 1;
    queue[slot].client_idx = i;
    snprintf(queue[slot].time_control, sizeof(queue[slot].time_control), "%s", tc);
    queue[slot].joined_at = time(NULL);

    send_matchmake_status(i, req, "queued", queue[slot].time_control);
    lobby();
    matchmake_tick(queue[slot].joined_at);
}

void matchmake_tick(time_t now) {
    /* Buoc 1: Don dep cac entry khong con hop le trong hang doi. */
    for (int k = 0; k < MAX_CLIENTS; k++) {
        if (!queue[k].active) continue;
        int idx = queue[k].client_idx;
        if (idx < 0 || idx >= MAX_CLIENTS || clients[idx].fd == NET_INVALID ||
            clients[idx].closing || !clients[idx].name[0] || clients[idx].room >= 0) {
            memset(&queue[k], 0, sizeof(queue[k]));
        }
    }

    /* Buoc 2: Duyet cac cap cung time_control va kiem tra bien do Elo theo thoi gian cho. */
    for (int a = 0; a < MAX_CLIENTS; a++) {
        if (!queue[a].active) continue;
        for (int b = a + 1; b < MAX_CLIENTS; b++) {
            if (!queue[b].active) continue;
            if (strcmp(queue[a].time_control, queue[b].time_control) != 0) continue;

            int idx_a = queue[a].client_idx;
            int idx_b = queue[b].client_idx;
            int elo_a = (clients[idx_a].elo > 0) ? clients[idx_a].elo : ELO_DEFAULT;
            int elo_b = (clients[idx_b].elo > 0) ? clients[idx_b].elo : ELO_DEFAULT;
            int diff = abs(elo_a - elo_b);

            int wait_a = (now > queue[a].joined_at) ? (int)(now - queue[a].joined_at) : 0;
            int wait_b = (now > queue[b].joined_at) ? (int)(now - queue[b].joined_at) : 0;
            int max_wait = (wait_a > wait_b) ? wait_a : wait_b;
            if (diff > rating_match_window(max_wait)) continue;

            /* Nguoi vao hang doi som hon cam quan Trang. */
            int white_idx = (queue[a].joined_at <= queue[b].joined_at) ? idx_a : idx_b;
            int black_idx = (white_idx == idx_a) ? idx_b : idx_a;

            int r = match_create_room(white_idx, black_idx, "pvp", queue[a].time_control, "");
            if (r == -1) return; /* SERVER_FULL: giu hang doi doi phong trong */
            if (r < 0) continue;

            memset(&queue[a], 0, sizeof(queue[a]));
            memset(&queue[b], 0, sizeof(queue[b]));
            state(r, "", "");
            lobby();
            break;
        }
    }
}
