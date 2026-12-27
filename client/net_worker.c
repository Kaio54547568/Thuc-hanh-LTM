/*
 * client/net_worker.c - Luồng mạng nền TCP + UDP và hàng đợi JSON không chặn của client
 *
 * Người phụ trách: Nguyễn Sĩ Lộc
 * Chức năng:
 *   - Sở hữu socket TCP chính và socket UDP non-blocking cho chế độ khách xem (Spectator).
 *   - Chạy net_poll() tối đa 2 fd (TCP + UDP) trong luồng riêng, tự động phản hồi PONG
 *     và gửi keep-alive UDP_HELLO mỗi 5 giây khi đang xem trận trực tiếp.
 *   - Lọc các gói UDP cũ/sai thứ tự theo số thứ tự seq trước khi đẩy sang luồng giao diện.
 *   - Trao đổi bản tin JSON với luồng GTK chính (hoặc bridge IPC) qua GAsyncQueue.
 */

#ifdef CHESS_HEADLESS
#include "bridge.h"
#else
#include "app.h"
#endif
#include <string.h>

/**
 * @brief Đẩy một bản tin JSON vào hàng đợi incoming để luồng UI/bridge xử lý.
 *
 * Khi hàng đợi đầy (128 phần tử), riêng bản tin DISCONNECTED vẫn được ưu tiên
 * chèn bằng cách loại bỏ một bản tin cũ nhằm đảm bảo UI không bỏ lỡ sự kiện ngắt kết nối.
 *
 * @param j Đối tượng cJSON cần chuyển giao (hàm tiếp nhận quyền sở hữu bộ nhớ).
 */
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

/**
 * @brief Sinh một sự kiện nội bộ (không đến từ server) và đẩy vào hàng đợi incoming.
 * @param type Loại sự kiện nội bộ (vd "DISCONNECTED").
 * @param detail Chuỗi mã chi tiết (vd "conn_failed", "closed").
 */
static void local_event(const char *type, const char *detail) {
    cJSON *j = message(type);
    cJSON_AddStringToObject(j, "detail", detail);
    enqueue_event(j);
}

/**
 * @brief Đóng gói bản tin bắt tay ban đầu tương ứng với chế độ xác thực đã chọn.
 * @param config Cấu hình kết nối chứa chế độ auth_mode và thông tin người dùng.
 * @return Đối tượng cJSON bản tin LOGIN, REGISTER, RESUME hoặc HELLO.
 */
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

/**
 * @brief Gửi gói UDP_HELLO tới server để đăng ký hoặc gia hạn phiên khán giả (keep-alive).
 * @param udp_fd Socket UDP non-blocking phía client.
 * @param addr Địa chỉ IPv4 và cổng UDP của server.
 * @param room_id Mã phòng đang theo dõi.
 * @param token Token khán giả được cấp trong bản tin WATCH_OK.
 */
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
 * @brief Luồng nền sở hữu socket TCP/UDP và thực hiện vòng lặp đọc/ghi không chặn.
 *
 * Luồng xử lý:
 *   - Bước 1: Mở kết nối TCP có timeout 3000ms tới server và tạo socket UDP non-blocking.
 *   - Bước 2: Cấp phát 2 bộ đệm Stream trên heap (tránh tràn stack mặc định 512KB của thread
 *             trên macOS) và xếp hàng bản tin bắt tay ban đầu rồi giải phóng config.
 *   - Bước 3: Mỗi vòng lặp, rút hết lệnh từ app.outgoing để đóng gói vào bộ đệm out;
 *             nếu gặp WATCH_LEAVE thì tắt chế độ theo dõi UDP ngay lập tức.
 *   - Bước 4: Nếu đang xem trực tiếp, gửi keep-alive UDP_HELLO định kỳ mỗi 5 giây
 *             (5.000.000 us) để NAT và server không đóng phiên khán giả.
 *   - Bước 5: Gọi net_poll() tối đa 2 fd (p[0] = TCP luôn theo dõi, bật POLLOUT khi out còn
 *             dữ liệu; p[1] = UDP chỉ gắn vào poll khi đang xem phòng) với timeout 30ms.
 *   - Bước 6: Đọc dòng byte TCP vào Stream, tách từng frame JSON; tự động phản hồi PONG ngay
 *             trong luồng mạng khi server gửi PING (không chờ luồng GTK bị bận làm lệch RTT)
 *             và kích hoạt phiên UDP ngay khi nhận WATCH_OK.
 *   - Bước 7: Rút toàn bộ datagram UDP đang sẵn sàng, kiểm tra magic/type/room_id và chỉ nhận
 *             gói có seq > last_udp_seq để loại bỏ gói trùng hoặc đến trễ.
 *   - Bước 8: Đẩy dữ liệu còn tồn trong out ra socket TCP qua stream_flush().
 *   - Bước 9: Dọn heap, đóng cả hai socket và phát sự kiện DISCONNECTED cho UI.
 *
 * @param data Con trỏ Connection cấp phát trên heap (luồng chịu trách nhiệm giải phóng).
 * @return Luôn trả về NULL khi luồng mạng kết thúc.
 */
static gpointer network_worker(gpointer data) {
    Connection *config = data;
    char server_host[64];
    g_strlcpy(server_host, config->host, sizeof(server_host));

    /* Bước 1: Kết nối TCP có timeout 3s và chuẩn bị socket UDP dự phòng cho Spectator. */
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

    /* Bước 2: Cấp phát Stream trên heap để tránh tràn stack của worker thread (512 KB trên macOS). */
    Stream *in = g_new0(Stream, 1);
    Stream *out = g_new0(Stream, 1);
    cJSON *handshake = build_handshake_message(config);
    stream_queue(out, handshake);
    cJSON_Delete(handshake);
    g_free(config);

    while (!g_atomic_int_get(&app.stop)) {
        /* Bước 3: Rút lệnh từ luồng UI đưa vào hàng đợi gửi TCP. */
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

        /* Bước 4: Gửi keep-alive UDP_HELLO mỗi 5 giây để giữ ánh xạ NAT và trạng thái khán giả trên server. */
        if (udp_watching && udp_fd != NET_INVALID) {
            gint64 now_us = g_get_monotonic_time();
            if (now_us - last_hello_us >= 5000000) {
                send_udp_hello(udp_fd, &udp_addr, watch_room_id, watch_token);
                last_hello_us = now_us;
            }
        }

        /* Bước 5: Theo dõi tối đa 2 fd bằng net_poll() (p[0]: TCP, p[1]: UDP khi đang xem phòng). */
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

        /* Bước 6: Nhận dòng byte TCP, tách khung bản tin JSON và xử lý gói điều khiển tại chỗ. */
        if (p[0].revents & POLLIN) {
            unsigned char bytes[4096];
            int n = net_recv(fd, bytes, sizeof(bytes));
            if (n == 0 || (n < 0 && !net_would_block())) break;
            if (n > 0) {
                if (stream_feed(in, bytes, (size_t)n)) break;
                int rc;
                while ((rc = stream_next(in, &j)) == 1) {
                    /* Tự động phản hồi PONG ngay tại luồng mạng C khi server chủ động PING thăm dò,
                     * giúp tránh trễ nhân tạo do luồng giao diện GTK đang vẽ hoặc xử lý sự kiện nặng. */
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
                    if (!strcmp(json_string(j, "type"), "UDP_EXPIRED")) {
                        const cJSON *rid_j = cJSON_GetObjectItemCaseSensitive(j, "room_id");
                        if (udp_watching && cJSON_IsNumber(rid_j) &&
                            rid_j->valueint == watch_room_id && watch_room_id > 0) {
                            /* Tự động đăng ký lại WATCH_JOIN khi UDP gián đoạn >15s mà TCP vẫn online. */
                            cJSON *rejoin = message("WATCH_JOIN");
                            char reqid[48];
                            g_snprintf(reqid, sizeof(reqid), "udp-rejoin-%d-%" G_GINT64_FORMAT,
                                       watch_room_id, (gint64)(g_get_monotonic_time() / 1000));
                            cJSON_AddStringToObject(rejoin, "request_id", reqid);
                            cJSON_AddNumberToObject(rejoin, "room_id", watch_room_id);
                            if (stream_queue(out, rejoin) != 0) {
                                cJSON_Delete(rejoin);
                                cJSON_Delete(j);
                                goto done;
                            }
                            cJSON_Delete(rejoin);
                        }
                        cJSON_Delete(j);
                        continue;
                    }
                    if (!strcmp(json_string(j, "type"), "GAME_OVER")) {
                        const cJSON *rid_j = cJSON_GetObjectItemCaseSensitive(j, "room_id");
                        if (udp_watching && cJSON_IsNumber(rid_j) && rid_j->valueint == watch_room_id) {
                            udp_watching = FALSE;
                            watch_room_id = 0;
                            watch_token[0] = '\0';
                        }
                    }
                    /* Khi nhận WATCH_OK, phân giải địa chỉ UDP của server và gửi ngay UDP_HELLO đầu tiên. */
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

        /* Bước 7: Nhận toàn bộ datagram UDP hiện có và lọc bỏ gói cũ/trùng lặp theo số thứ tự seq. */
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
                /* UDP không bảo đảm thứ tự; chỉ chấp nhận gói đúng phòng và có seq lớn hơn gói đã hiển thị. */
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

        /* Bước 8: Xả dữ liệu còn lại trong bộ đệm gửi TCP (xử lý partial send không chặn). */
        if (stream_flush(out, fd)) break;
    }

done:
    /* Bước 9: Giải phóng tài nguyên mạng, bộ đệm heap và thông báo mất kết nối lên UI. */
    g_free(in);
    g_free(out);
    net_close(udp_fd);
    net_close(fd);
    local_event("DISCONNECTED", "closed");
    return NULL;
}

#ifndef CHESS_HEADLESS
/**
 * @brief Khởi tạo bản tin lệnh JSON kèm request_id tự tăng duy nhất phía GUI.
 * @param type Tên loại bản tin giao thức.
 * @return Đối tượng cJSON mới cấp phát.
 */
cJSON *client_command(const char *type) {
    cJSON *j = message(type);
    char id[32];
    g_snprintf(id, sizeof(id), "gui-%u", ++app.request);
    cJSON_AddStringToObject(j, "request_id", id);
    return j;
}

/**
 * @brief Kiểm tra trạng thái kết nối, giới hạn hàng đợi (128) và xếp lệnh gửi sang worker.
 * @param j Đối tượng cJSON cần gửi (hàm tiếp nhận quyền sở hữu bộ nhớ).
 */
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

/**
 * @brief Khởi chạy luồng mạng nền với chế độ xác thực chỉ định và khóa tạm các nút đăng nhập.
 * @param host Địa chỉ IPv4 hoặc hostname của server.
 * @param port Cổng TCP của server.
 * @param name Tên tài khoản hoặc tên khách.
 * @param password Mật khẩu (nếu auth_mode là LOGIN/REGISTER).
 * @param auth_mode Chế độ bắt tay (0=HELLO, 1=LOGIN, 2=REGISTER, 3=RESUME).
 * @param session_token Token phiên cũ (nếu auth_mode là RESUME).
 */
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

/**
 * @brief Khởi chạy luồng mạng ở chế độ khách (gửi HELLO không cần mật khẩu).
 * @param host Địa chỉ IPv4 hoặc hostname của server.
 * @param port Cổng TCP của server.
 * @param name Tên hiển thị của người chơi khách.
 */
void client_start_worker(const char *host, unsigned short port, const char *name) {
    client_start_auth_worker(host, port, name, "", 0, "");
}

/**
 * @brief Gửi tín hiệu dừng an toàn tới luồng mạng nền thông qua cờ atomic stop.
 */
void client_request_disconnect(void) {
    if (!app.worker) return;
    g_atomic_int_set(&app.stop, 1);
    client_set_status(tr(T_ST_DISCONNECTING));
}

/**
 * @brief Thu hồi luồng mạng, xóa lệnh tồn đọng và đặt lại toàn bộ giao diện khi mất kết nối.
 * @param detail Mã chi tiết ngắt kết nối (vd "conn_failed", "closed").
 */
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
    /* Giải phóng mọi lệnh chưa kịp gửi đi để tránh rò rỉ bộ nhớ hoặc gửi nhầm ở phiên sau. */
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
