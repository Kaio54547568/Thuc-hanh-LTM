/*
 * client/net_worker.c - Luong mang nen TCP + UDP va hang doi JSON khong chan cua client
 *
 * Chuc nang:
 *   - So huu socket TCP chinh va socket UDP non-blocking cho che do khach xem (Spectator).
 *   - Chay net_poll() trong luong rieng, gui UDP_HELLO moi 5 giay khi dang xem tran.
 *   - Trao doi ban tin JSON voi luong GTK chinh qua GAsyncQueue (incoming/outgoing).
 */

#ifdef CHESS_HEADLESS
#include "bridge.h"
#else
#include "app.h"
#endif
#include <string.h>

/* Day mot ban tin JSON vao hang doi incoming cho luong GTK xu ly. */
static void enqueue_event(cJSON *j) {
    if (g_async_queue_length(app.incoming) < 128) {
        g_async_queue_push(app.incoming, j);
    } else if (!strcmp(json_string(j, "type"), "DISCONNECTED")) {
        cJSON *old = g_async_queue_try_pop(app.incoming);
        cJSON_Delete(old);
        g_async_queue_push(app.incoming, j);
    } else {
        cJSON_Delete(j);
        g_atomic_int_set(&app.stop, 1);
    }
}

static void local_event(const char *type, const char *detail) {
    cJSON *j = message(type);
    cJSON_AddStringToObject(j, "detail", detail);
    enqueue_event(j);
}

static cJSON *build_handshake_message(const Connection *config) {
    cJSON *msg = NULL;
    if (config->auth_mode == 1) {
        msg = message("LOGIN");
        cJSON_AddStringToObject(msg, "request_id", "auth");
        cJSON_AddStringToObject(msg, "username", config->name);
        cJSON_AddStringToObject(msg, "password", config->password);
    } else if (config->auth_mode == 2) {
        msg = message("REGISTER");
        cJSON_AddStringToObject(msg, "request_id", "auth");
        cJSON_AddStringToObject(msg, "username", config->name);
        cJSON_AddStringToObject(msg, "password", config->password);
    } else if (config->auth_mode == 3) {
        msg = message("RESUME");
        cJSON_AddStringToObject(msg, "request_id", "auth");
        cJSON_AddStringToObject(msg, "session_token", config->session_token);
    } else {
        msg = message("HELLO");
        cJSON_AddStringToObject(msg, "request_id", "hello");
        cJSON_AddStringToObject(msg, "name", config->name);
    }
    return msg;
}

static void send_udp_hello(socket_t udp_fd, const struct sockaddr_in *addr,
                           int room_id, const char *token) {
    if (udp_fd == NET_INVALID || room_id <= 0 || !*token) return;
    cJSON *h = cJSON_CreateObject();
    cJSON_AddStringToObject(h, "magic", "CHESSUDP");
    cJSON_AddStringToObject(h, "type", "UDP_HELLO");
    cJSON_AddNumberToObject(h, "room_id", room_id);
    cJSON_AddStringToObject(h, "token", token);
    char *txt = cJSON_PrintUnformatted(h);
    if (txt) {
        net_udp_sendto(udp_fd, txt, strlen(txt), addr);
        cJSON_free(txt);
    }
    cJSON_Delete(h);
}

/**
 * @brief Luong nen so huu socket TCP/UDP va thuc hien vong lap doc/ghi khong chan.
 */
static gpointer network_worker(gpointer data) {
    Connection *config = data;
    char server_host[64];
    g_strlcpy(server_host, config->host, sizeof(server_host));

    socket_t fd = net_connect(config->host, config->port, 3000);
    if (fd == NET_INVALID) {
        local_event("DISCONNECTED", "conn_failed");
        g_free(config);
        return NULL;
    }

    socket_t udp_fd = net_udp_open();
    struct sockaddr_in udp_addr;
    memset(&udp_addr, 0, sizeof(udp_addr));
    gboolean udp_watching = FALSE;
    int watch_room_id = 0;
    char watch_token[33] = "";
    unsigned last_udp_seq = 0;
    gint64 last_hello_us = 0;

    /* Cap phat Stream tren heap de tranh tran stack cua worker thread (512 KB tren macOS). */
    Stream *in = g_new0(Stream, 1);
    Stream *out = g_new0(Stream, 1);
    cJSON *handshake = build_handshake_message(config);
    stream_queue(out, handshake);
    cJSON_Delete(handshake);
    g_free(config);

    while (!g_atomic_int_get(&app.stop)) {
        cJSON *j;
        while ((j = g_async_queue_try_pop(app.outgoing)) != NULL) {
            if (!strcmp(json_string(j, "type"), "WATCH_LEAVE")) {
                udp_watching = FALSE;
                watch_room_id = 0;
                watch_token[0] = '\0';
            }
            int rc = stream_queue(out, j);
            cJSON_Delete(j);
            if (rc) goto done;
        }

        if (udp_watching && udp_fd != NET_INVALID) {
            gint64 now_us = g_get_monotonic_time();
            if (now_us - last_hello_us >= 5000000) {
                send_udp_hello(udp_fd, &udp_addr, watch_room_id, watch_token);
                last_hello_us = now_us;
            }
        }

        net_pollfd p[2];
        memset(p, 0, sizeof(p));
        p[0].fd = fd;
        p[0].events = POLLIN | (out->size ? POLLOUT : 0);
        unsigned nfds = 1;
        if (udp_watching && udp_fd != NET_INVALID) {
            p[1].fd = udp_fd;
            p[1].events = POLLIN;
            nfds = 2;
        }

        if (net_poll(p, nfds, 30) < 0) {
            if (net_would_block()) continue;
            break;
        }
        if (p[0].revents & (POLLERR | POLLHUP | POLLNVAL)) break;

        if (p[0].revents & POLLIN) {
            unsigned char bytes[4096];
            int n = net_recv(fd, bytes, sizeof(bytes));
            if (n == 0 || (n < 0 && !net_would_block())) break;
            if (n > 0) {
                if (stream_feed(in, bytes, (size_t)n)) break;
                int rc;
                while ((rc = stream_next(in, &j)) == 1) {
                    /* Tu dong phan hoi PONG ngay tai luong mang C khi server chu dong PING tham do. */
                    if (!strcmp(json_string(j, "type"), "PING")) {
                        cJSON *pong = message("PONG");
                        const char *rid = json_string(j, "request_id");
                        if (*rid) cJSON_AddStringToObject(pong, "request_id", rid);
                        const cJSON *ts = cJSON_GetObjectItemCaseSensitive(j, "ts");
                        if (cJSON_IsNumber(ts)) cJSON_AddNumberToObject(pong, "ts", ts->valuedouble);
                        if (stream_queue(out, pong) != 0) {
                            cJSON_Delete(pong);
                            cJSON_Delete(j);
                            goto done;
                        }
                        cJSON_Delete(pong);
                        cJSON_Delete(j);
                        continue;
                    }
                    if (!strcmp(json_string(j, "type"), "WATCH_OK")) {
                        const cJSON *rid_j = cJSON_GetObjectItemCaseSensitive(j, "room_id");
                        const cJSON *port_j = cJSON_GetObjectItemCaseSensitive(j, "udp_port");
                        const char *tok = json_string(j, "token");
                        int uport = cJSON_IsNumber(port_j) ? port_j->valueint : 0;
                        if (udp_fd != NET_INVALID && uport > 0 && cJSON_IsNumber(rid_j) && *tok &&
                            net_resolve_ipv4(&udp_addr, server_host, (unsigned short)uport) == 0) {
                            udp_watching = TRUE;
                            watch_room_id = rid_j->valueint;
                            g_strlcpy(watch_token, tok, sizeof(watch_token));
                            last_udp_seq = 0;
                            send_udp_hello(udp_fd, &udp_addr, watch_room_id, watch_token);
                            last_hello_us = g_get_monotonic_time();
                        }
                    }
                    enqueue_event(j);
                }
                if (rc < 0) break;
            }
        }

        if (nfds == 2 && (p[1].revents & POLLIN)) {
            char ubuf[1408];
            for (;;) {
                int un = net_udp_recvfrom(udp_fd, ubuf, sizeof(ubuf) - 1, NULL);
                if (un <= 0) break;
                ubuf[un] = '\0';
                cJSON *uj = cJSON_Parse(ubuf);
                if (!uj) continue;
                const cJSON *rid_j = cJSON_GetObjectItemCaseSensitive(uj, "room_id");
                const cJSON *seq_j = cJSON_GetObjectItemCaseSensitive(uj, "seq");
                unsigned seq = cJSON_IsNumber(seq_j) ? (unsigned)seq_j->valuedouble : 0;
                if (!strcmp(json_string(uj, "magic"), "CHESSUDP") &&
                    !strcmp(json_string(uj, "type"), "UDP_STATE") &&
                    cJSON_IsNumber(rid_j) && rid_j->valueint == watch_room_id &&
                    seq > last_udp_seq) {
                    last_udp_seq = seq;
                    enqueue_event(uj);
                } else {
                    cJSON_Delete(uj);
                }
            }
        }

        if (stream_flush(out, fd)) break;
    }

done:
    g_free(in);
    g_free(out);
    net_close(udp_fd);
    net_close(fd);
    local_event("DISCONNECTED", "closed");
    return NULL;
}

#ifndef CHESS_HEADLESS
cJSON *client_command(const char *type) {
    cJSON *j = message(type);
    char id[32];
    g_snprintf(id, sizeof(id), "gui-%u", ++app.request);
    cJSON_AddStringToObject(j, "request_id", id);
    return j;
}

void client_send_command(cJSON *j) {
    if (!app.connected) {
        cJSON_Delete(j);
        client_set_status(tr(T_ST_NEED_CONNECT));
        return;
    }
    if (g_async_queue_length(app.outgoing) >= 128) {
        cJSON_Delete(j);
        client_set_status(tr(T_ST_QUEUE_FULL));
        return;
    }
    g_async_queue_push(app.outgoing, j);
}

void client_start_auth_worker(const char *host, unsigned short port,
                              const char *name, const char *password,
                              int auth_mode, const char *session_token) {
    if (app.worker) return;
    Connection *c = g_new0(Connection, 1);
    g_strlcpy(c->host, host ? host : "127.0.0.1", sizeof(c->host));
    g_strlcpy(c->name, name ? name : "", sizeof(c->name));
    g_strlcpy(c->password, password ? password : "", sizeof(c->password));
    g_strlcpy(c->session_token, session_token ? session_token : "", sizeof(c->session_token));
    c->port = port;
    c->auth_mode = auth_mode;
    if (name && *name) g_strlcpy(app.username, name, sizeof(app.username));

    g_atomic_int_set(&app.stop, 0);
    ui_lobby_on_auth_state();
    gtk_widget_set_sensitive(app.connect, FALSE);
    if (app.login_btn) gtk_widget_set_sensitive(app.login_btn, FALSE);
    if (app.register_btn) gtk_widget_set_sensitive(app.register_btn, FALSE);
    if (app.resume_btn) gtk_widget_set_sensitive(app.resume_btn, FALSE);
    gtk_widget_set_sensitive(app.name, FALSE);
    client_set_status(tr(T_ST_CONNECTING));
    app.worker = g_thread_new("chess-network", network_worker, c);
}

void client_start_worker(const char *host, unsigned short port, const char *name) {
    client_start_auth_worker(host, port, name, "", 0, "");
}

void client_request_disconnect(void) {
    if (!app.worker) return;
    g_atomic_int_set(&app.stop, 1);
    client_set_status(tr(T_ST_DISCONNECTING));
}

void client_on_disconnected(const char *detail) {
    app.connected = app.playing = app.matching = FALSE;
    app.selected = -1;
    app.offer_kind = 0;
    app.ping_sent_ms = 0;
    memset(app.legal_targets, 0, sizeof(app.legal_targets));
    if (detail && !strcmp(detail, "conn_failed")) client_set_status(tr(T_ST_CONN_FAILED));
    else if (detail && !strcmp(detail, "closed")) client_set_status(tr(T_ST_DISCONNECTED));
    else client_set_status(detail);

    if (app.worker) {
        g_thread_join(app.worker);
        app.worker = NULL;
    }
    cJSON *pending;
    while ((pending = g_async_queue_try_pop(app.outgoing))) cJSON_Delete(pending);

    ui_lobby_clear_invites();
    ui_lobby_on_auth_state();
    ui_board_update_controls();
    ui_board_clear_anim();
    ui_render_board();
    ui_replay_handle_event("DISCONNECTED", NULL);
    ui_tournament_handle_event("DISCONNECTED", NULL);
}
#endif
