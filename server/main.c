/*
 * main.c - Vong lap su kien TCP server don luong va dieu phoi lobby/thach dau
 *
 * Luong xu ly chinh:
 *   net_listen() -> poll() -> accept() -> recv()/stream_next() -> handle() -> stream_flush()
 * Nho non-blocking I/O va poll(), 1 luong duy nhat phuc vu dong thoi nhieu client
 * ma khong bi chan boi bat ky ket noi cham nao va khong can khoa mutex giua cac phong.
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

static volatile sig_atomic_t running = 1;

static void stop_server(int signum) {
    (void)signum;
    running = 0;
}

void emit(int i, const cJSON *j) {
    /* Neu slow client lam tran hang doi gui -> danh dau dong ket noi de bao ve server. */
    if (stream_queue(&clients[i].out, j) != 0) {
        clients[i].closing = 1;
    }
}

void reply(int i, const char *type, const cJSON *req, const char *code) {
    cJSON *j = message(type);
    const char *id = json_string(req, "request_id");
    if (*id) cJSON_AddStringToObject(j, "request_id", id);
    if (code) cJSON_AddStringToObject(j, "code", code);
    emit(i, j);
    cJSON_Delete(j);
}

void error(int i, const char *code, const cJSON *req) {
    reply(i, "ERROR", req, code);
}

void lobby(void) {
    cJSON *j = message("LOBBY");
    cJSON *list = cJSON_AddArrayToObject(j, "players");

    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].fd != NET_INVALID && clients[i].name[0] && !clients[i].closing) {
            cJSON *p = cJSON_CreateObject();
            cJSON_AddStringToObject(p, "name", clients[i].name);
            cJSON_AddStringToObject(p, "status",
                clients[i].room >= 0 ? "playing" :
                (matchmake_is_queued(i) ? "matching" : "ready"));
            cJSON_AddItemToArray(list, p);
        }
    }

    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].fd != NET_INVALID && clients[i].name[0]) {
            emit(i, j);
        }
    }
    cJSON_Delete(j);
}

/* Huy cac loi moi lien quan toi client i va thong bao INVITE_CLOSED cho hai ben. */
static void clear_invites(int i, const char *reason) {
    for (int k = 0; k < MAX_CLIENTS; k++) {
        if (clients[k].fd == NET_INVALID || clients[k].invite < 0) continue;
        if (k != i && clients[k].invite != i) continue;

        int other = clients[k].invite;
        cJSON *j = message("INVITE_CLOSED");
        cJSON_AddStringToObject(j, "reason", reason);
        emit(k, j);
        if (clients[other].fd != NET_INVALID) emit(other, j);
        cJSON_Delete(j);
        clients[k].invite = -1;
        clients[k].invite_tc[0] = '\0';
        clients[k].invite_fen[0] = '\0';
    }
}

/* Don dep ket noi client i: xu thua neu dang trong tran, huy loi moi va cap nhat lobby. */
static void disconnect_client(int i) {
    int r = clients[i].room;
    if (r >= 0 && rooms[r].active) {
        const char *res = (rooms[r].players[0] == i) ? "0-1" : "1-0";
        if (!storage_finish(&db, rooms[r].game, res, "disconnect")) {
            log_write(LOG_ERROR, "Failed to persist disconnect result for game %d", rooms[r].game);
        }
        end_room(r, res, "disconnect");
    }

    clear_invites(i, "disconnect");
    matchmake_remove_client(i);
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
    clients[i].invite = -1;
    clients[i].last_opponent = -1;
    clients[i].rematch_from = -1;
    lobby();
}

/* Kiem tra ten hop le: 1..24 ky tu ASCII [A-Za-z0-9_]. */
static int valid_name(const char *s) {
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

static int has_invite(int i) {
    if (clients[i].invite >= 0) return 1;
    for (int k = 0; k < MAX_CLIENTS; k++) {
        if (clients[k].fd != NET_INVALID && clients[k].invite == i) return 1;
    }
    return 0;
}

/* Dinh tuyen mot ban tin JSON hop le tu client i toi ham xu ly tuong ung. */
static void handle_request(int i, cJSON *req) {
    Client *c = &clients[i];
    const char *type = json_string(req, "type");
    const char *id = json_string(req, "request_id");

    if (!*id || strlen(id) > 64) {
        error(i, "BAD_REQUEST_ID", req);
        return;
    }

    /* Buoc 0: Cac lenh xac thuc tai khoan/phien (REGISTER, LOGIN, RESUME). */
    if (auth_is_command(type)) {
        auth_handle(i, req);
        return;
    }

    /* Buoc 1: Yeu cau dinh danh HELLO truoc moi lenh khac. */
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
        for (int k = 0; k < MAX_CLIENTS; k++) {
            if (clients[k].fd != NET_INVALID && strcmp(name, clients[k].name) == 0) {
                error(i, "NAME_TAKEN", req);
                return;
            }
        }
        snprintf(c->name, sizeof(c->name), "%s", name);
        c->user_id = 0;
        c->elo = 1200;
        log_write(LOG_INFO, "Client slot=%d joined as '%s'", i, c->name);
        reply(i, "WELCOME", req, NULL);
        lobby();
        return;
    }

    if (!c->name[0]) {
        error(i, "HELLO_REQUIRED", req);
        return;
    }

    /* Buoc 2: Cac lenh tien ich & lobby (PING, LIST). */
    if (strcmp(type, "PING") == 0) {
        reply(i, "PONG", req, NULL);
        return;
    }
    if (strcmp(type, "LIST") == 0) {
        lobby();
        return;
    }

    /* Buoc 3: Thach dau nguoi choi khac dang san sang. */
    if (strcmp(type, "CHALLENGE") == 0) {
        if (c->room >= 0 || has_invite(i) || matchmake_is_queued(i)) {
            error(i, "BUSY", req);
            return;
        }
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
        if (clients[target].room >= 0 || has_invite(target) || matchmake_is_queued(target)) {
            error(i, "TARGET_BUSY", req);
            return;
        }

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
        }

        clients[target].invite = i;
        clients[target].invited = time(NULL);
        snprintf(clients[target].invite_tc, sizeof(clients[target].invite_tc), "%s",
                 *tc ? tc : "untimed");
        snprintf(clients[target].invite_fen, sizeof(clients[target].invite_fen), "%s", fen);

        cJSON *j = message("INVITE");
        cJSON_AddStringToObject(j, "from", c->name);
        cJSON_AddStringToObject(j, "time_control", clients[target].invite_tc);
        if (*fen) cJSON_AddStringToObject(j, "fen", fen);
        cJSON_AddNumberToObject(j, "expires_in", 30);
        emit(target, j);
        cJSON_Delete(j);

        reply(i, "CHALLENGE_SENT", req, NULL);
        return;
    }

    /* Buoc 4: Phan hoi loi moi (ACCEPT / DECLINE) va tao phong 1-1 khi dong y. */
    if (strcmp(type, "ACCEPT") == 0 || strcmp(type, "DECLINE") == 0) {
        int other = c->invite;
        if (other < 0 || clients[other].fd == NET_INVALID) {
            error(i, "NO_INVITE", req);
            return;
        }
        if (time(NULL) - c->invited >= 30) {
            clear_invites(i, "expired");
            error(i, "NO_INVITE", req);
            return;
        }
        if (strcmp(type, "DECLINE") == 0) {
            clear_invites(i, "declined");
            reply(i, "OK", req, NULL);
            return;
        }

        const char *mode = c->invite_fen[0] ? "custom" : "pvp";
        int r = match_create_room(other, i, mode, c->invite_tc, c->invite_fen);
        if (r == -1) {
            error(i, "SERVER_FULL", req);
            return;
        }
        if (r == -3) {
            error(i, "INVALID_FEN", req);
            return;
        }
        if (r == -4) {
            error(i, "BAD_TIME_CONTROL", req);
            return;
        }
        if (r < 0) {
            error(i, "STORAGE_ERROR", req);
            return;
        }

        c->invite = -1;
        c->invite_tc[0] = '\0';
        c->invite_fen[0] = '\0';
        reply(i, "OK", req, NULL);
        state(r, "", id);
        lobby();
        return;
    }

    /* Buoc 5: Cac lenh trong van dau, AI, goi y, ho so/lich su uy quyen cho match.c. */
    if (match_is_command(type)) {
        handle_game(i, req);
        return;
    }

    /* Buoc 6: Dinh tuyen cac nhom lenh mo rong v1.0 sang module rieng cua Khanh & Viet. */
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

int main(int argc, char **argv) {
    const char *host = (argc > 1) ? argv[1] : "127.0.0.1";
    const char *db_path = (argc > 3) ? argv[3] : "chess.db";
    char *end = NULL;
    long port = (argc > 2) ? strtol(argv[2], &end, 10) : 5555;

    if (port < 1 || port > 65535 || (end && *end)) {
        fprintf(stderr, "Usage: server [IPv4] [port] [database]\n");
        return 1;
    }

    log_init(NULL);
    if (net_init() != 0 || !storage_open(&db, db_path)) {
        log_write(LOG_ERROR, "Network or database initialization failed");
        log_close();
        return 1;
    }

    socket_t listener = net_listen(host, (unsigned short)port);
    if (listener == NET_INVALID) {
        log_write(LOG_ERROR, "Failed to listen on %s:%ld", host, port);
        storage_close(&db);
        log_close();
        return 1;
    }

    /* Mo kenh UDP cho khach vang lai tai cong (port + 1). */
    udp_hub.fd = NET_INVALID;
    if (port < 65535 && udp_hub_init(&udp_hub, host, (unsigned short)(port + 1)) == 0) {
        log_write(LOG_INFO, "UDP spectator channel listening on %s:%ld", host, port + 1);
    } else {
        log_write(LOG_WARN, "UDP spectator channel disabled (could not bind port %ld)", port + 1);
    }

    for (int i = 0; i < MAX_CLIENTS; i++) {
        clients[i].fd = NET_INVALID;
        clients[i].room = -1;
        clients[i].invite = -1;
        clients[i].last_opponent = -1;
        clients[i].rematch_from = -1;
    }
    signal(SIGINT, stop_server);
    signal(SIGTERM, stop_server);

    printf("Chess milestone server %s:%ld (guest mode, max %d clients)\n",
           host, port, MAX_CLIENTS);
    fflush(stdout);
    log_write(LOG_INFO, "Server listening on %s:%ld (db=%s)", host, port, db_path);

    /* Vong lap event loop chinh: theo doi listener + tat ca client + UDP socket bang poll(). */
    while (running) {
        net_pollfd fds[MAX_CLIENTS + 2];
        memset(fds, 0, sizeof(fds));
        fds[0].fd = listener;
        fds[0].events = POLLIN;
        for (int i = 0; i < MAX_CLIENTS; i++) {
            fds[i + 1].fd = clients[i].fd;
            fds[i + 1].events = POLLIN | (clients[i].out.size ? POLLOUT : 0);
        }
        unsigned nfds = MAX_CLIENTS + 1;
        if (udp_hub.fd != NET_INVALID) {
            fds[nfds].fd = udp_hub.fd;
            fds[nfds].events = POLLIN;
            nfds++;
        }

        if (net_poll(fds, nfds, 100) < 0) {
            if (net_would_block()) continue;
            break;
        }

        if (udp_hub.fd != NET_INVALID && (fds[MAX_CLIENTS + 1].revents & POLLIN)) {
            udp_hub_poll_recv(&udp_hub);
        }

        /* Chap nhan ket noi moi neu listener co su kien POLLIN. */
        if (fds[0].revents & POLLIN) {
            socket_t fd = accept(listener, NULL, NULL);
            if (fd != NET_INVALID) {
                int slot = -1;
                for (int i = 0; i < MAX_CLIENTS; i++) {
                    if (clients[i].fd == NET_INVALID) {
                        slot = i;
                        break;
                    }
                }
                if (slot < 0 || net_nonblock(fd) != 0) {
                    net_close(fd);
                } else {
                    clients[slot].fd = fd;
                    clients[slot].connected = time(NULL);
                    log_write(LOG_NET, "Accepted connection slot=%d", slot);
                }
            }
        }

        /* Doc/ghi du lieu va kiem tra timeout cho tung client dang hoat dong. */
        for (int i = 0; i < MAX_CLIENTS; i++) {
            Client *c = &clients[i];
            if (c->fd == NET_INVALID) continue;

            short ev = (fds[i + 1].fd == c->fd) ? fds[i + 1].revents : 0;
            if (ev & (POLLERR | POLLHUP | POLLNVAL)) c->closing = 1;

            if (!c->closing && (ev & POLLIN)) {
                unsigned char buf[4096];
                int n = net_recv(c->fd, buf, sizeof(buf));
                if (n == 0 || (n < 0 && !net_would_block())) {
                    c->closing = 1;
                } else if (n > 0) {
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

            if (!c->closing && stream_flush(&c->out, c->fd) != 0) c->closing = 1;
            if (!c->name[0] && time(NULL) - c->connected >= 15) c->closing = 1;
            if (c->invite >= 0 && time(NULL) - c->invited >= 30) clear_invites(i, "expired");
            if (c->closing) disconnect_client(i);
        }

        time_t now = time(NULL);
        match_tick();
        matchmake_tick(now);
        udp_hub_prune_stale(&udp_hub, now);
    }

    /* Tat server an toan: danh dau cac van dang do la 'aborted' thay vi tinh thua. */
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
