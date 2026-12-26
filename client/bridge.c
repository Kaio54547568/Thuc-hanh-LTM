/* JSON-lines private IPC adapter. The unchanged C worker owns TCP/UDP sockets. */
#define CHESS_HEADLESS
#include "net_worker.c"
#include <stdio.h>
#include <stdlib.h>
BridgeApp app;

/** Read bounded IPC commands in a thread. EOF requests orderly shutdown. */
static gpointer read_commands(gpointer unused) {
    (void)unused;
    char line[FRAME_MAX + 2];
    while (fgets(line, sizeof(line), stdin)) {
        cJSON *j = cJSON_Parse(line);
        if (!j) continue;
        if (!strcmp(json_string(j, "type"), "BRIDGE_CLOSE")) {
            cJSON_Delete(j); break;
        }
        if (g_async_queue_length(app.outgoing) >= 128) {
            cJSON_Delete(j); break;
        }
        g_async_queue_push(app.outgoing, j);
    }
    g_atomic_int_set(&app.stop, 1);
    return NULL;
}

/** First stdin line supplies connection settings; credentials never enter argv. */
int main(void) {
    char line[4096];
    if (net_init() || !fgets(line, sizeof(line), stdin)) return 1;
    cJSON *j = cJSON_Parse(line);
    if (!j) return 1;
    Connection *c = g_new0(Connection, 1);
    g_strlcpy(c->host, json_string(j, "host"), sizeof(c->host));
    g_strlcpy(c->name, json_string(j, "name"), sizeof(c->name));
    g_strlcpy(c->password, json_string(j, "password"), sizeof(c->password));
    g_strlcpy(c->session_token, json_string(j, "session_token"), sizeof(c->session_token));
    c->port = (unsigned short)cJSON_GetNumberValue(cJSON_GetObjectItem(j, "port"));
    c->auth_mode = (int)cJSON_GetNumberValue(cJSON_GetObjectItem(j, "auth_mode"));
    cJSON_Delete(j);
    memset(line, 0, sizeof(line));
    app.incoming = g_async_queue_new(); app.outgoing = g_async_queue_new();
    GThread *worker = g_thread_new("tcp-udp", network_worker, c);
    GThread *reader = g_thread_new("ipc-input", read_commands, NULL);
    g_thread_unref(reader); /* Process exit closes a reader still blocked on stdin. */
    for (;;) {
        j = g_async_queue_timeout_pop(app.incoming, 100000);
        if (!j) { if (g_atomic_int_get(&app.stop)) break; else continue; }
        gboolean closed = !strcmp(json_string(j, "type"), "DISCONNECTED");
        char *text = cJSON_PrintUnformatted(j);
        if (text) { puts(text); fflush(stdout); cJSON_free(text); }
        cJSON_Delete(j);
        if (closed) break;
    }
    g_atomic_int_set(&app.stop, 1); g_thread_join(worker);
    return 0;
}
