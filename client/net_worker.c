/*
 * client/net_worker.c - Luong mang nen va hang doi JSON khong chan cua client
 *
 * Chuc nang: so huu socket TCP/UDP, chay net_poll() trong luong rieng va trao doi
 *            ban tin JSON voi luong GTK chinh qua GAsyncQueue (incoming/outgoing).
 */

#include "app.h"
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

/**
 * @brief Luong nen so huu socket TCP va thuc hien vong lap doc/ghi khong chan.
 *
 * Luong xu ly:
 *   - Buoc 1: Ket noi TCP toi server qua net_connect() voi timeout 3000ms.
 *   - Buoc 2: Xep san lenh HELLO vao Stream gui.
 *   - Buoc 3: Vong lap rut lenh tu outgoing -> net_poll() -> net_recv()/stream_next() -> stream_flush().
 *   - Buoc 4: Dong socket va bao su kien DISCONNECTED ve luong GTK khi mat ket noi.
 */
static gpointer network_worker(gpointer data) {
    Connection *config = data;
    socket_t fd = net_connect(config->host, config->port, 3000);
    if (fd == NET_INVALID) {
        local_event("DISCONNECTED", "Connection failed. Check host/IPv4, port and server.");
        g_free(config);
        return NULL;
    }

    /* Cap phat Stream tren heap de tranh tran stack cua worker thread (512 KB tren macOS). */
    Stream *in = g_new0(Stream, 1);
    Stream *out = g_new0(Stream, 1);
    cJSON *hello = message("HELLO");
    cJSON_AddStringToObject(hello, "request_id", "hello");
    cJSON_AddStringToObject(hello, "name", config->name);
    stream_queue(out, hello);
    cJSON_Delete(hello);
    g_free(config);

    while (!g_atomic_int_get(&app.stop)) {
        cJSON *j;
        while ((j = g_async_queue_try_pop(app.outgoing)) != NULL) {
            int rc = stream_queue(out, j);
            cJSON_Delete(j);
            if (rc) goto done;
        }

        net_pollfd p = {0};
        p.fd = fd;
        p.events = POLLIN | (out->size ? POLLOUT : 0);
        if (net_poll(&p, 1, 30) < 0) {
            if (net_would_block()) continue;
            break;
        }
        if (p.revents & (POLLERR | POLLHUP | POLLNVAL)) break;

        if (p.revents & POLLIN) {
            unsigned char bytes[4096];
            int n = net_recv(fd, bytes, sizeof(bytes));
            if (n == 0 || (n < 0 && !net_would_block())) break;
            if (n > 0) {
                if (stream_feed(in, bytes, (size_t)n)) break;
                int rc;
                while ((rc = stream_next(in, &j)) == 1) enqueue_event(j);
                if (rc < 0) break;
            }
        }

        if (stream_flush(out, fd)) break;
    }

done:
    g_free(in);
    g_free(out);
    net_close(fd);
    local_event("DISCONNECTED", "Disconnected. Active games cannot be resumed in this milestone.");
    return NULL;
}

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
        client_set_status("Connect and join first.");
        return;
    }
    if (g_async_queue_length(app.outgoing) >= 128) {
        cJSON_Delete(j);
        client_set_status("Too many pending commands.");
        return;
    }
    g_async_queue_push(app.outgoing, j);
}

void client_start_worker(const char *host, unsigned short port, const char *name) {
    Connection *c = g_new0(Connection, 1);
    g_strlcpy(c->host, host, sizeof(c->host));
    g_strlcpy(c->name, name, sizeof(c->name));
    c->port = port;
    g_strlcpy(app.username, name, sizeof(app.username));

    g_atomic_int_set(&app.stop, 0);
    gtk_widget_set_sensitive(app.connect, FALSE);
    gtk_widget_set_sensitive(app.name, FALSE);
    client_set_status("Connecting...");
    app.worker = g_thread_new("chess-network", network_worker, c);
}

void client_on_disconnected(const char *detail) {
    app.connected = app.playing = FALSE;
    app.selected = -1;
    client_set_status(detail);

    if (app.worker) {
        g_thread_join(app.worker);
        app.worker = NULL;
    }
    cJSON *pending;
    while ((pending = g_async_queue_try_pop(app.outgoing))) cJSON_Delete(pending);

    gtk_widget_set_sensitive(app.connect, TRUE);
    gtk_widget_set_sensitive(app.name, TRUE);
    gtk_widget_set_sensitive(app.challenge, FALSE);
    gtk_widget_set_sensitive(app.accept, FALSE);
    gtk_widget_set_sensitive(app.decline, FALSE);
    gtk_widget_set_sensitive(app.resign, FALSE);
    ui_render_board();
}
