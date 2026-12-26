/*
 * udp.c - Kenh UDP cho khach vang lai xem tran dau va dieu khien WATCH/LIST_ROOMS (Khanh phu trach)
 *
 * Luong xu ly:
 *   - TCP: LIST_ROOMS liet ke phong dang chay; WATCH_JOIN cap token + state ban dau;
 *          WATCH_LEAVE huy theo doi.
 *   - UDP: udp_hub_poll_recv() nhan UDP_HELLO keep-alive va gan dia chi IP:port UDP;
 *          udp_hub_broadcast_room() phat UDP_STATE (<= 1400 byte) moi khi ban co thay doi.
 */

#include "udp.h"
#include "app.h"
#include "crypto.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define UDP_PACKET_LIMIT 1400

static int find_room_by_game_id(int game_id) {
    if (game_id <= 0) return -1;
    for (int r = 0; r < MAX_ROOMS; r++) {
        if (rooms[r].active && rooms[r].game == game_id) return r;
    }
    return -1;
}

static cJSON *build_room_snapshot(int r, const char *type, int include_udp_meta,
                                  unsigned seq, const char *last_move,
                                  const char *result, const char *reason) {
    const Room *room = &rooms[r];
    const Chess *g = &room->chess;

    char board[65], fen[128];
    memcpy(board, g->board, 64);
    board[64] = '\0';
    chess_fen(g, fen);

    int64_t now_ms = clock_now_ms();
    int64_t w_ms = match_room_time_left_ms(room, 0, now_ms);
    int64_t b_ms = match_room_time_left_ms(room, 1, now_ms);

    cJSON *j = cJSON_CreateObject();
    if (include_udp_meta) {
        cJSON_AddStringToObject(j, "magic", "CHESSUDP");
        cJSON_AddStringToObject(j, "type", type);
        cJSON_AddNumberToObject(j, "room_id", room->game);
        cJSON_AddNumberToObject(j, "seq", (double)seq);
    }
    cJSON_AddNumberToObject(j, "ply", room->ply);
    if (!include_udp_meta) {
        cJSON_AddStringToObject(j, "white", room->player_names[0]);
        cJSON_AddStringToObject(j, "black", room->player_names[1]);
        cJSON_AddStringToObject(j, "fen", fen);
        cJSON_AddStringToObject(j, "mode", room->mode[0] ? room->mode : "pvp");
        cJSON_AddStringToObject(j, "time_control",
                                room->time_control[0] ? room->time_control : "untimed");
    }
    cJSON_AddStringToObject(j, "board", board);
    cJSON_AddStringToObject(j, "turn", g->turn ? "black" : "white");
    cJSON_AddBoolToObject(j, "check", chess_in_check(g, g->turn));
    cJSON_AddStringToObject(j, "last_move", last_move ? last_move : "");
    cJSON_AddNumberToObject(j, "white_time_ms", (double)w_ms);
    cJSON_AddNumberToObject(j, "black_time_ms", (double)b_ms);
    cJSON_AddNumberToObject(j, "spectators_count", udp_hub_count_room(&udp_hub, room->game));
    cJSON_AddNumberToObject(j, "eval_cp", room->last_eval_cp);
    if (include_udp_meta) {
        cJSON_AddStringToObject(j, "result", result ? result : "");
        cJSON_AddStringToObject(j, "reason", reason ? reason : "");
    }
    return j;
}

static void send_udp_packet_to(UdpHub *hub, const UdpSpectator *sp, const char *payload, size_t len) {
    if (!hub || hub->fd == NET_INVALID || !sp->active || !sp->bound) return;
    if (len == 0 || len > UDP_PACKET_LIMIT) return;
    net_udp_sendto(hub->fd, payload, len, &sp->addr);
}

int udp_hub_init(UdpHub *hub, const char *host, unsigned short port) {
    memset(hub, 0, sizeof(*hub));
    hub->fd = net_udp_bind(host, port);
    hub->port = port;
    for (int i = 0; i < UDP_MAX_SPECTATORS; i++) {
        hub->spectators[i].client_slot = -1;
    }
    return (hub->fd == NET_INVALID) ? -1 : 0;
}

void udp_hub_close(UdpHub *hub) {
    if (!hub) return;
    net_close(hub->fd);
    hub->fd = NET_INVALID;
}

void udp_hub_poll_recv(UdpHub *hub) {
    if (!hub || hub->fd == NET_INVALID) return;
    char buf[1408];
    struct sockaddr_in from;

    for (;;) {
        int n = net_udp_recvfrom(hub->fd, buf, sizeof(buf) - 1, &from);
        if (n <= 0) break;
        buf[n] = '\0';

        cJSON *msg = cJSON_Parse(buf);
        if (!msg) continue;

        const char *magic = json_string(msg, "magic");
        const char *type = json_string(msg, "type");
        const char *token = json_string(msg, "token");
        const cJSON *rid = cJSON_GetObjectItemCaseSensitive(msg, "room_id");

        if (strcmp(magic, "CHESSUDP") == 0 && strcmp(type, "UDP_HELLO") == 0 &&
            cJSON_IsNumber(rid) && rid->valueint > 0 && *token) {
            int room_id = rid->valueint;
            int r = find_room_by_game_id(room_id);
            if (r >= 0) {
                for (int k = 0; k < UDP_MAX_SPECTATORS; k++) {
                    UdpSpectator *sp = &hub->spectators[k];
                    if (sp->active && sp->room_id == room_id &&
                        strcmp(sp->token, token) == 0) {
                        int first_bind = !sp->bound;
                        sp->addr = from;
                        sp->bound = 1;
                        sp->last_seen = time(NULL);

                        /* Gui ngay trang thai ban co hien tai khi khan gia bat tay UDP lan dau. */
                        if (first_bind) {
                            log_write(LOG_NET, "UDP_HELLO bound room=%d spectators=%d",
                                      room_id, udp_hub_count_room(hub, room_id));
                            cJSON *pkt = build_room_snapshot(r, "UDP_STATE", 1, ++hub->seq,
                                                             rooms[r].last_move, "", "");
                            char *txt = cJSON_PrintUnformatted(pkt);
                            if (txt) {
                                size_t plen = strlen(txt);
                                send_udp_packet_to(hub, sp, txt, plen);
                                log_write(LOG_NET, "UDP_STATE init room=%d seq=%u bytes=%zu",
                                          room_id, hub->seq, plen);
                                cJSON_free(txt);
                            }
                            cJSON_Delete(pkt);
                        }
                        break;
                    }
                }
            }
        }
        cJSON_Delete(msg);
    }
}

void udp_hub_prune_stale(UdpHub *hub, time_t now) {
    if (!hub) return;
    for (int i = 0; i < UDP_MAX_SPECTATORS; i++) {
        if (hub->spectators[i].active &&
            now - hub->spectators[i].last_seen >= UDP_KEEPALIVE_SEC) {
            int cslot = hub->spectators[i].client_slot;
            if (cslot >= 0 && cslot < MAX_CLIENTS &&
                clients[cslot].watching_room == hub->spectators[i].room_id) {
                clients[cslot].watching_room = 0;
            }
            memset(&hub->spectators[i], 0, sizeof(hub->spectators[i]));
            hub->spectators[i].client_slot = -1;
        }
    }
}

int udp_hub_count_room(const UdpHub *hub, int room_id) {
    if (!hub || room_id <= 0) return 0;
    int count = 0;
    for (int i = 0; i < UDP_MAX_SPECTATORS; i++) {
        if (hub->spectators[i].active && hub->spectators[i].room_id == room_id) count++;
    }
    return count;
}

void udp_hub_broadcast_room(UdpHub *hub, int r, const char *last_move,
                            const char *result, const char *reason) {
    if (!hub || hub->fd == NET_INVALID || r < 0 || r >= MAX_ROOMS || !rooms[r].active) return;

    int room_id = rooms[r].game;
    int has_bound = 0;
    for (int i = 0; i < UDP_MAX_SPECTATORS; i++) {
        if (hub->spectators[i].active && hub->spectators[i].bound &&
            hub->spectators[i].room_id == room_id) {
            has_bound = 1;
            break;
        }
    }
    if (!has_bound) return;

    const char *lm = (last_move && *last_move) ? last_move : rooms[r].last_move;
    cJSON *pkt = build_room_snapshot(r, "UDP_STATE", 1, ++hub->seq, lm, result, reason);
    char *txt = cJSON_PrintUnformatted(pkt);
    cJSON_Delete(pkt);
    if (!txt) return;

    size_t len = strlen(txt);
    if (len <= UDP_PACKET_LIMIT) {
        int sent_cnt = 0;
        for (int i = 0; i < UDP_MAX_SPECTATORS; i++) {
            if (hub->spectators[i].active && hub->spectators[i].bound &&
                hub->spectators[i].room_id == room_id) {
                send_udp_packet_to(hub, &hub->spectators[i], txt, len);
                sent_cnt++;
            }
        }
        log_write(LOG_NET, "UDP_STATE broadcast room=%d seq=%u bytes=%zu spectators=%d",
                  room_id, hub->seq, len, sent_cnt);
    }
    cJSON_free(txt);
}

void udp_remove_client(int i, UdpHub *hub) {
    if (i >= 0 && i < MAX_CLIENTS) {
        clients[i].watching_room = 0;
    }
    if (!hub) return;
    for (int k = 0; k < UDP_MAX_SPECTATORS; k++) {
        if (hub->spectators[k].active && hub->spectators[k].client_slot == i) {
            memset(&hub->spectators[k], 0, sizeof(hub->spectators[k]));
            hub->spectators[k].client_slot = -1;
        }
    }
}

int udp_is_tcp_command(const char *type) {
    return strcmp(type, "WATCH_JOIN") == 0 ||
           strcmp(type, "WATCH_LEAVE") == 0 ||
           strcmp(type, "LIST_ROOMS") == 0;
}

void udp_handle_tcp(int i, UdpHub *hub, const cJSON *req) {
    const char *type = json_string(req, "type");
    const char *id = json_string(req, "request_id");

    if (strcmp(type, "LIST_ROOMS") == 0) {
        cJSON *resp = message("ROOMS_LIST");
        if (*id) cJSON_AddStringToObject(resp, "request_id", id);
        cJSON *arr = cJSON_AddArrayToObject(resp, "rooms");
        for (int r = 0; r < MAX_ROOMS; r++) {
            if (!rooms[r].active) continue;
            cJSON *item = cJSON_CreateObject();
            cJSON_AddNumberToObject(item, "room_id", rooms[r].game);
            cJSON_AddStringToObject(item, "white", rooms[r].player_names[0]);
            cJSON_AddStringToObject(item, "black", rooms[r].player_names[1]);
            cJSON_AddNumberToObject(item, "white_elo", rooms[r].player_elos[0]);
            cJSON_AddNumberToObject(item, "black_elo", rooms[r].player_elos[1]);
            cJSON_AddNumberToObject(item, "ply", rooms[r].ply);
            cJSON_AddStringToObject(item, "mode", rooms[r].mode[0] ? rooms[r].mode : "pvp");
            cJSON_AddStringToObject(item, "time_control",
                                    rooms[r].time_control[0] ? rooms[r].time_control : "untimed");
            cJSON_AddNumberToObject(item, "spectators_count",
                                    udp_hub_count_room(hub, rooms[r].game));
            cJSON_AddItemToArray(arr, item);
        }
        emit(i, resp);
        cJSON_Delete(resp);
        return;
    }

    if (strcmp(type, "WATCH_LEAVE") == 0) {
        udp_remove_client(i, hub);
        reply(i, "OK", req, NULL);
        lobby();
        return;
    }

    /* WATCH_JOIN */
    if (clients[i].room >= 0) {
        error(i, "BUSY", req);
        return;
    }
    const cJSON *rid = cJSON_GetObjectItemCaseSensitive(req, "room_id");
    int room_id = cJSON_IsNumber(rid) ? rid->valueint : 0;
    int r = find_room_by_game_id(room_id);
    if (r < 0) {
        error(i, "BAD_ROOM", req);
        return;
    }

    udp_remove_client(i, hub);
    int slot = -1;
    for (int k = 0; k < UDP_MAX_SPECTATORS; k++) {
        if (!hub->spectators[k].active) {
            slot = k;
            break;
        }
    }
    if (slot < 0) {
        error(i, "SERVER_FULL", req);
        return;
    }

    char tok[33];
    if (!crypto_random_hex(tok, 16)) {
        error(i, "STORAGE_ERROR", req);
        return;
    }

    UdpSpectator *sp = &hub->spectators[slot];
    memset(sp, 0, sizeof(*sp));
    sp->active = 1;
    sp->bound = 0;
    sp->client_slot = i;
    sp->room_id = room_id;
    snprintf(sp->token, sizeof(sp->token), "%s", tok);
    sp->last_seen = time(NULL);

    clients[i].watching_room = room_id;
    log_write(LOG_INFO, "WATCH_JOIN slot=%d user=%s room=%d udp_port=%u",
              i, clients[i].name, room_id, (unsigned)((hub->fd != NET_INVALID) ? hub->port : 0));

    cJSON *resp = message("WATCH_OK");
    if (*id) cJSON_AddStringToObject(resp, "request_id", id);
    cJSON_AddNumberToObject(resp, "room_id", room_id);
    cJSON_AddNumberToObject(resp, "udp_port", (hub->fd != NET_INVALID) ? (double)hub->port : 0.0);
    cJSON_AddStringToObject(resp, "token", tok);
    cJSON_AddItemToObject(resp, "state",
                          build_room_snapshot(r, "STATE", 0, 0, rooms[r].last_move, "", ""));
    emit(i, resp);
    cJSON_Delete(resp);
    lobby();
}
