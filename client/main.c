/*
 * client/main.c - Khoi tao cua so GTK 4 chinh va vong xu ly su kien JSON 30ms
 *
 * Luu y tich hop: giu nguyen cau truc App app va activate() de tests/test_gui.c
 *                 co the goi truc tiep widget/callback that qua virtual display.
 */

#include "app.h"
#include <string.h>

App app;

void client_set_status(const char *s) {
    gtk_label_set_text(GTK_LABEL(app.status), s);
}

GtkWidget *ui_label(const char *s) {
    GtkWidget *w = gtk_label_new(s);
    gtk_label_set_xalign(GTK_LABEL(w), 0);
    gtk_label_set_wrap(GTK_LABEL(w), TRUE);
    return w;
}

GtkWidget *ui_entry(const char *text, int width) {
    GtkWidget *e = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(e), text);
    gtk_widget_set_size_request(e, width, -1);
    return e;
}

/**
 * @brief Rut va xu ly su kien JSON tu hang doi incoming tren luong GTK chinh.
 * Gioi han toi da 32 su kien moi lan tick (30ms) de khong lam treo giao dien.
 */
static gboolean process_events(gpointer data) {
    (void)data;
    if (app.closing) return G_SOURCE_REMOVE;

    cJSON *j;
    for (int batch = 0; batch < 32 && (j = g_async_queue_try_pop(app.incoming)) != NULL; batch++) {
        const char *type = json_string(j, "type");
        if (!strcmp(type, "WELCOME")) {
            app.connected = TRUE;
            client_set_status("Joined as guest. Challenge an available player.");
            gtk_widget_set_sensitive(app.challenge, TRUE);
        } else if (!strcmp(type, "LOBBY")) {
            ui_update_lobby(cJSON_GetObjectItemCaseSensitive(j, "players"));
        } else if (!strcmp(type, "INVITE")) {
            char text[128];
            g_snprintf(text, sizeof(text), "%s challenges you (30s)", json_string(j, "from"));
            gtk_label_set_text(GTK_LABEL(app.invite), text);
            gtk_widget_set_sensitive(app.accept, TRUE);
            gtk_widget_set_sensitive(app.decline, TRUE);
        } else if (!strcmp(type, "INVITE_CLOSED")) {
            gtk_label_set_text(GTK_LABEL(app.invite), json_string(j, "reason"));
            gtk_widget_set_sensitive(app.accept, FALSE);
            gtk_widget_set_sensitive(app.decline, FALSE);
        } else if (!strcmp(type, "STATE")) {
            const char *board = json_string(j, "board");
            const cJSON *rid = cJSON_GetObjectItemCaseSensitive(j, "room_id");
            if (strlen(board) == 64 && cJSON_IsNumber(rid)) {
                app.room = rid->valueint;
                app.playing = TRUE;
                app.my_side = !strcmp(app.username, json_string(j, "white")) ? 0 : 1;
                memcpy(app.board, board, 65);
                g_strlcpy(app.turn, json_string(j, "turn"), sizeof(app.turn));
                app.selected = -1;

                char info[256];
                const cJSON *check = cJSON_GetObjectItemCaseSensitive(j, "check");
                g_snprintf(info, sizeof(info), "%s vs %s\nYou: %s · Turn: %s%s\nLast move: %s",
                           json_string(j, "white"), json_string(j, "black"),
                           app.my_side ? "Black" : "White", app.turn,
                           cJSON_IsTrue(check) ? " · CHECK" : "", json_string(j, "last_move"));
                gtk_label_set_text(GTK_LABEL(app.info), info);
                gtk_label_set_text(GTK_LABEL(app.result), "");
                gtk_label_set_text(GTK_LABEL(app.invite), "Game started");
                gtk_widget_set_sensitive(app.accept, FALSE);
                gtk_widget_set_sensitive(app.decline, FALSE);
                gtk_widget_set_sensitive(app.challenge, FALSE);
                gtk_widget_set_sensitive(app.resign, TRUE);
                ui_render_board();
                client_set_status("Board confirmed by server.");
            }
        } else if (!strcmp(type, "GAME_OVER")) {
            char text[128];
            g_snprintf(text, sizeof(text), "Result %s · %s",
                       json_string(j, "result"), json_string(j, "reason"));
            gtk_label_set_text(GTK_LABEL(app.result), text);
            app.playing = FALSE;
            app.selected = -1;
            gtk_label_set_text(GTK_LABEL(app.invite), "Game finished");
            gtk_widget_set_sensitive(app.resign, FALSE);
            gtk_widget_set_sensitive(app.challenge, TRUE);
            ui_render_board();
            client_set_status("Game finished. You can challenge again.");
        } else if (!strcmp(type, "ERROR")) {
            char text[256];
            g_snprintf(text, sizeof(text), "%s %s",
                       json_string(j, "code"), json_string(j, "detail"));
            client_set_status(text);
            if (!app.connected) g_atomic_int_set(&app.stop, 1);
        } else if (!strcmp(type, "CHALLENGE_SENT")) {
            client_set_status("Challenge sent. Waiting for acceptance (30s).");
        } else if (!strcmp(type, "DISCONNECTED")) {
            client_on_disconnected(json_string(j, "detail"));
        } else {
            ui_replay_handle_event(type, j);
            ui_tournament_handle_event(type, j);
        }
        cJSON_Delete(j);
    }
    return G_SOURCE_CONTINUE;
}

static gboolean on_close(GtkWindow *window, gpointer data) {
    (void)window;
    (void)data;
    app.closing = TRUE;
    g_atomic_int_set(&app.stop, 1);
    return FALSE;
}

/* Khoi tao cua so chinh GTK 4, ghep cac panel tu ui_lobby.c va ui_board.c. */
static void activate(GtkApplication *application, gpointer data) {
    (void)data;
    app.window = gtk_application_window_new(application);
    gtk_window_set_title(GTK_WINDOW(app.window), "Chess Network · Modular");
    gtk_window_set_default_size(GTK_WINDOW(app.window), 1080, 800);
    g_signal_connect(app.window, "close-request", G_CALLBACK(on_close), NULL);

    GtkCssProvider *css = gtk_css_provider_new();
    const char *stylesheet =
        "window{background:#161b25;color:#edf1f7;} .title{font-size:26px;font-weight:bold;}"
        "entry{border-radius:8px;} button{border-radius:8px;padding:8px;} .primary{background:#6c5ce7;color:white;} .primary:disabled{background:#414252;color:#aeb6c4;}"
        ".square{font-size:40px;border-radius:0;padding:0;min-width:48px;min-height:48px;border:0;color:#171c26;}"
        ".light{background:#e4dfce;} .dark{background:#819786;} .selected{background:#e6bf58;}"
        ".panel{background:#232b3a;border-radius:12px;padding:16px;} list{background:transparent;color:#edf1f7;}";
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_css_provider_load_from_string(css, stylesheet);
#else
    gtk_css_provider_load_from_data(css, stylesheet, -1);
#endif
    gtk_style_context_add_provider_for_display(gtk_widget_get_display(app.window),
                                               GTK_STYLE_PROVIDER(css),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_margin_start(root, 24);
    gtk_widget_set_margin_end(root, 24);
    gtk_widget_set_margin_top(root, 20);
    gtk_widget_set_margin_bottom(root, 20);
    gtk_window_set_child(GTK_WINDOW(app.window), root);

    GtkWidget *title = ui_label("CHESS / NETWORK LAB");
    gtk_widget_add_css_class(title, "title");
    gtk_box_append(GTK_BOX(root), title);
    gtk_box_append(GTK_BOX(root), ui_build_connection_bar());

    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 24);
    gtk_widget_set_vexpand(content, TRUE);
    gtk_box_append(GTK_BOX(root), content);
    gtk_box_append(GTK_BOX(content), ui_build_board_panel());
    gtk_box_append(GTK_BOX(content), ui_build_lobby_panel());

    app.status = ui_label("Not connected");
    gtk_box_append(GTK_BOX(root), app.status);

    memcpy(app.board, "rnbqkbnrpppppppp................................PPPPPPPPRNBQKBNR", 65);
    app.selected = -1;
    ui_render_board();
    g_timeout_add(30, process_events, NULL);
    gtk_window_present(GTK_WINDOW(app.window));
}

int main(int argc, char **argv) {
    if (net_init()) return 1;
    app.incoming = g_async_queue_new();
    app.outgoing = g_async_queue_new();

    GtkApplication *application = gtk_application_new("vn.networklab.chess", G_APPLICATION_NON_UNIQUE);
    g_signal_connect(application, "activate", G_CALLBACK(activate), NULL);
    int status = g_application_run(G_APPLICATION(application), argc, argv);

    g_atomic_int_set(&app.stop, 1);
    if (app.worker) g_thread_join(app.worker);

    cJSON *j;
    while ((j = g_async_queue_try_pop(app.incoming))) cJSON_Delete(j);
    while ((j = g_async_queue_try_pop(app.outgoing))) cJSON_Delete(j);
    g_async_queue_unref(app.incoming);
    g_async_queue_unref(app.outgoing);
    g_object_unref(application);
    return status;
}
