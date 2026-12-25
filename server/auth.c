/*
 * auth.c - Quan ly tai khoan, xac thuc mat khau OpenSSL va phien RESUME (Khanh phu trach)
 *
 * Chuc nang:
 *   - REGISTER / LOGIN / RESUME: tao tai khoan, xac thuc PBKDF2-HMAC-SHA256,
 *     cap session_token 64-hex va khoi phuc phien / van dang choi trong thoi gian grace.
 *   - Ho tro cap session_token cho ca guest (HELLO) de phuc hoi khi rot mang 15s.
 */

#include "auth.h"
#include "app.h"
#include "crypto.h"
#include "rating.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#define MAX_SESSIONS    (MAX_CLIENTS * 2)
#define SESSION_TTL_SEC (24 * 3600)

typedef struct {
    int active;
    char token[65];
    char username[25];
    int user_id;            /* > 0 cho tai khoan, 0 cho guest */
    int elo;
    int wins, losses, draws;
    int room_idx;           /* >= 0 neu dang cho reconnect vao phong */
    int game_id;            /* games.id cua phong dang cho reconnect */
    int side;               /* 0 = Trang, 1 = Den */
    time_t disconnected_at; /* Moc rot mang (0 neu dang online) */
    time_t expires_at;
} SessionEntry;

static SessionEntry sessions[MAX_SESSIONS];

int auth_is_command(const char *type) {
    return strcmp(type, "REGISTER") == 0 ||
           strcmp(type, "LOGIN") == 0 ||
           strcmp(type, "RESUME") == 0;
}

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

static int find_online_slot_by_name(const char *name) {
    for (int k = 0; k < MAX_CLIENTS; k++) {
        if (clients[k].fd != NET_INVALID && !clients[k].closing &&
            strcmp(clients[k].name, name) == 0) {
            return k;
        }
    }
    return -1;
}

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

static SessionEntry *alloc_session_for_user(const char *username, int user_id,
                                            int elo, int wins, int losses, int draws) {
    time_t now = time(NULL);
    int slot = -1;
    for (int k = 0; k < MAX_SESSIONS; k++) {
        if (sessions[k].active && strcmp(sessions[k].username, username) == 0) {
            /* Tai su dung slot cu neu trung username de tranh nhieu token rac. */
            slot = k;
            break;
        }
        if (slot < 0 && (!sessions[k].active || now > sessions[k].expires_at)) {
            slot = k;
        }
    }
    if (slot < 0) slot = 0;

    SessionEntry preserved = sessions[slot];
    int keep_room = (preserved.active && strcmp(preserved.username, username) == 0 &&
                     preserved.room_idx >= 0 && rooms[preserved.room_idx].active &&
                     rooms[preserved.room_idx].game == preserved.game_id);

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
    se->expires_at = now + SESSION_TTL_SEC;
    return se;
}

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

/* Gan phien cua nguoi choi vao Client slot i va khoi phuc phong dang cho neu con grace. */
static int attach_session_to_client(int i, SessionEntry *se, const cJSON *req) {
    Client *c = &clients[i];
    snprintf(c->name, sizeof(c->name), "%s", se->username);
    c->user_id = se->user_id;
    c->elo = (se->elo > 0) ? se->elo : ELO_DEFAULT;
    c->wins = se->wins;
    c->losses = se->losses;
    c->draws = se->draws;
    snprintf(c->session_token, sizeof(c->session_token), "%s", se->token);

    int resumed_room = -1;
    int active_room_id = -1;
    if (se->room_idx >= 0 && se->room_idx < MAX_ROOMS) {
        int r = se->room_idx;
        Room *room = &rooms[r];
        if (room->active && room->game == se->game_id &&
            (se->side == 0 || se->side == 1) && room->players[se->side] < 0) {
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
            active_room_id = room->game;
        }
    }

    se->room_idx = -1;
    se->game_id = 0;
    se->side = -1;
    se->disconnected_at = 0;
    se->expires_at = time(NULL) + SESSION_TTL_SEC;

    send_auth_ok(i, req, active_room_id);
    lobby();
    if (resumed_room >= 0) {
        state(resumed_room, rooms[resumed_room].last_move, json_string(req, "request_id"));
    }
    return 1;
}

void auth_issue_guest_token(int i, char out_token[65]) {
    out_token[0] = '\0';
    SessionEntry *se = alloc_session_for_user(clients[i].name, 0, ELO_DEFAULT, 0, 0, 0);
    if (!se) return;
    snprintf(clients[i].session_token, sizeof(clients[i].session_token), "%s", se->token);
    snprintf(out_token, 65, "%s", se->token);
}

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

int auth_name_in_grace(const char *name) {
    return find_grace_session_by_name(name) != NULL;
}

void auth_handle(int i, const cJSON *req) {
    Client *c = &clients[i];
    const char *type = json_string(req, "type");

    if (c->name[0]) {
        error(i, "ALREADY_JOINED", req);
        return;
    }

    if (strcmp(type, "RESUME") == 0) {
        const char *tok = json_string(req, "session_token");
        SessionEntry *se = find_session_by_token(tok);
        if (!se) {
            error(i, "SESSION_EXPIRED", req);
            return;
        }
        if (find_online_slot_by_name(se->username) >= 0) {
            error(i, "ALREADY_JOINED", req);
            return;
        }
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

    if (strcmp(type, "REGISTER") == 0) {
        if (strlen(password) < 6 || strlen(password) > 128) {
            error(i, "BAD_PASSWORD", req);
            return;
        }
        StorageUser existing;
        if (find_online_slot_by_name(username) >= 0 ||
            auth_name_in_grace(username) ||
            storage_find_user(&db, username, &existing)) {
            error(i, "NAME_TAKEN", req);
            return;
        }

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
        SessionEntry *se = alloc_session_for_user(username, uid, ELO_DEFAULT, 0, 0, 0);
        if (!se) {
            error(i, "STORAGE_ERROR", req);
            return;
        }
        attach_session_to_client(i, se, req);
        log_write(LOG_INFO, "Registered user '%s' id=%d slot=%d", c->name, uid, i);
        return;
    }

    /* LOGIN: xac thuc DB va cap nhat last_login_at. */
    StorageUser user;
    if (!storage_find_user(&db, username, &user) ||
        !crypto_verify_password(password, user.password_hash)) {
        error(i, "AUTH_FAILED", req);
        return;
    }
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
