/*
 * client/main.c - Khoi tao cua so GTK 4 chinh, CSS, GtkStack va vong su kien 30ms/100ms/5s
 *
 * Luu y tich hop: giu nguyen cau truc App app va activate() de tests/test_gui.c
 *                 co the goi truc tiep widget/callback that qua virtual display.
 */

#include "app.h"
#include <string.h>

App app;

void ui_board_set_check_flag(gboolean in_check);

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

static int uci_sq(const char *s) {
    if (!s || s[0] < 'a' || s[0] > 'h' || s[1] < '1' || s[1] > '8') return -1;
    return ('8' - s[1]) * 8 + (s[0] - 'a');
}

static void handle_state_event(const cJSON *j) {
    const char *board = json_string(j, "board");
    const cJSON *rid = cJSON_GetObjectItemCaseSensitive(j, "room_id");
    if (strlen(board) != 64 || !cJSON_IsNumber(rid)) return;

    gboolean is_new_game = (!app.playing || app.room != rid->valueint);
    if (is_new_game) {
        ui_board_reset_moves();
        app.ply = -1;
        app.offer_kind = 0;
        if (app.offer_banner) gtk_widget_set_visible(app.offer_banner, FALSE);
        if (app.chat_view) {
            gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(app.chat_view)), "", -1);
        }
    }

    app.room = rid->valueint;
    app.playing = TRUE;
    app.matching = FALSE;
    app.my_side = !strcmp(app.username, json_string(j, "black")) ? 1 : 0;
    memcpy(app.board, board, 65);
    g_strlcpy(app.turn, json_string(j, "turn"), sizeof(app.turn));
    g_strlcpy(app.mode, json_string(j, "mode"), sizeof(app.mode));
    g_strlcpy(app.time_control, json_string(j, "time_control"), sizeof(app.time_control));
    app.selected = -1;
    app.hint_from_sq = app.hint_to_sq = -1;
    memset(app.legal_targets, 0, sizeof(app.legal_targets));

    const char *last = json_string(j, "last_move");
    app.last_from_sq = (strlen(last) >= 4) ? uci_sq(last) : -1;
    app.last_to_sq = (strlen(last) >= 4) ? uci_sq(last + 2) : -1;

    const cJSON *ply_j = cJSON_GetObjectItemCaseSensitive(j, "ply");
    int new_ply = cJSON_IsNumber(ply_j) ? ply_j->valueint : 0;
    if (new_ply > app.ply && *last) {
        ui_board_append_move(new_ply, last);
    }
    app.ply = new_ply;

    const cJSON *w_j = cJSON_GetObjectItemCaseSensitive(j, "white_time_ms");
    const cJSON *b_j = cJSON_GetObjectItemCaseSensitive(j, "black_time_ms");
    const cJSON *eval_j = cJSON_GetObjectItemCaseSensitive(j, "eval_cp");
    app.white_time_ms = cJSON_IsNumber(w_j) ? (gint64)w_j->valuedouble : 0;
    app.black_time_ms = cJSON_IsNumber(b_j) ? (gint64)b_j->valuedouble : 0;
    app.timed_game = strcmp(app.time_control, "untimed") != 0 && app.time_control[0] != '\0';
    app.game_paused = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j, "paused"));
    app.state_synced_us = g_get_monotonic_time();
    app.last_eval_cp = cJSON_IsNumber(eval_j) ? eval_j->valueint : 0;

    gboolean in_check = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j, "check"));
    ui_board_set_check_flag(in_check);

    char info[256];
    g_snprintf(info, sizeof(info), "%s vs %s  [%s · %s]\nYou: %s · Turn: %s%s%s",
               json_string(j, "white"), json_string(j, "black"),
               app.mode[0] ? app.mode : "pvp",
               app.time_control[0] ? app.time_control : "untimed",
               app.my_side ? "Black" : "White", app.turn,
               in_check ? " · CHECK" : "",
               app.game_paused ? " · PAUSED" : "");
    gtk_label_set_text(GTK_LABEL(app.info), info);
    gtk_label_set_text(GTK_LABEL(app.result), "");
    ui_lobby_clear_invites();
    ui_lobby_on_auth_state();
    ui_board_update_controls();
    ui_render_board();
    client_set_status("Board confirmed by server.");
}

static void show_offer_banner(int kind, int room_id, const char *text) {
    app.offer_kind = kind;
    app.offer_room_id = room_id;
    gtk_label_set_text(GTK_LABEL(app.offer_label), text);
    gtk_widget_set_visible(app.offer_banner, TRUE);
}

/**
 * @brief Rut va xu ly su kien JSON tu hang doi incoming tren luong GTK chinh (30ms).
 */
static gboolean process_events(gpointer data) {
    (void)data;
    if (app.closing) return G_SOURCE_REMOVE;

    cJSON *j;
    for (int batch = 0; batch < 32 && (j = g_async_queue_try_pop(app.incoming)) != NULL; batch++) {
        const char *type = json_string(j, "type");
        if (!strcmp(type, "WELCOME") || !strcmp(type, "AUTH_OK")) {
            app.connected = TRUE;
            if (!strcmp(type, "AUTH_OK")) {
                g_strlcpy(app.username, json_string(j, "username"), sizeof(app.username));
                gtk_editable_set_text(GTK_EDITABLE(app.name), app.username);
                app.user_id = (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j, "user_id"));
                app.my_elo = (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j, "elo"));
                client_set_status("Authenticated. Ready to play.");
            } else {
                app.user_id = 0;
                app.my_elo = 1200;
                client_set_status("Joined as guest. Challenge an available player.");
            }
            const char *tok = json_string(j, "session_token");
            if (*tok) g_strlcpy(app.session_token, tok, sizeof(app.session_token));
            ui_lobby_on_auth_state();
            ui_board_update_controls();
            ui_replay_handle_event(type, j);
            ui_tournament_handle_event(type, j);
        } else if (!strcmp(type, "PONG")) {
            if (app.ping_sent_ms > 0) {
                gint64 now_ms = g_get_monotonic_time() / 1000;
                app.last_rtt_ms = (int)(now_ms - app.ping_sent_ms);
                if (app.last_rtt_ms < 0) app.last_rtt_ms = 0;
                app.ping_sent_ms = 0;
                if (app.rtt_label) {
                    char rtxt[32];
                    g_snprintf(rtxt, sizeof(rtxt), "RTT: %d ms", app.last_rtt_ms);
                    gtk_label_set_text(GTK_LABEL(app.rtt_label), rtxt);
                }
            }
        } else if (!strcmp(type, "LOBBY")) {
            ui_update_lobby(cJSON_GetObjectItemCaseSensitive(j, "players"));
        } else if (!strcmp(type, "INVITE")) {
            ui_lobby_add_invite(j);
        } else if (!strcmp(type, "INVITE_CLOSED")) {
            const cJSON *iid = cJSON_GetObjectItemCaseSensitive(j, "invite_id");
            ui_lobby_close_invite(cJSON_IsNumber(iid) ? iid->valueint : 0, json_string(j, "reason"));
        } else if (!strcmp(type, "STATE")) {
            handle_state_event(j);
        } else if (!strcmp(type, "LEGAL_MOVES_LIST")) {
            memset(app.legal_targets, 0, sizeof(app.legal_targets));
            const cJSON *marr = cJSON_GetObjectItemCaseSensitive(j, "moves");
            const cJSON *m;
            cJSON_ArrayForEach(m, marr) {
                const char *uci = cJSON_GetStringValue(m);
                if (uci && strlen(uci) >= 4 && uci_sq(uci) == app.selected) {
                    int dst = uci_sq(uci + 2);
                    if (dst >= 0 && dst < 64) app.legal_targets[dst] = TRUE;
                }
            }
            ui_render_board();
        } else if (!strcmp(type, "HINT_RESULT")) {
            const char *best = json_string(j, "best_uci");
            app.hint_from_sq = (strlen(best) >= 4) ? uci_sq(best) : -1;
            app.hint_to_sq = (strlen(best) >= 4) ? uci_sq(best + 2) : -1;
            const cJSON *ecp = cJSON_GetObjectItemCaseSensitive(j, "eval_cp");
            char msg_buf[96];
            g_snprintf(msg_buf, sizeof(msg_buf), "Hint: %s (eval %+d cp)",
                       best, cJSON_IsNumber(ecp) ? ecp->valueint : 0);
            client_set_status(msg_buf);
            ui_render_board();
        } else if (!strcmp(type, "DRAW_OFFERED")) {
            char msg_buf[96];
            g_snprintf(msg_buf, sizeof(msg_buf), "%s offers a draw.", json_string(j, "from"));
            show_offer_banner(1, (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j, "room_id")), msg_buf);
        } else if (!strcmp(type, "PAUSE_OFFERED")) {
            char msg_buf[96];
            g_snprintf(msg_buf, sizeof(msg_buf), "%s requests a pause.", json_string(j, "from"));
            show_offer_banner(2, (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j, "room_id")), msg_buf);
        } else if (!strcmp(type, "REMATCH_OFFERED")) {
            char msg_buf[96];
            g_snprintf(msg_buf, sizeof(msg_buf), "%s invites you to a rematch!", json_string(j, "from"));
            show_offer_banner(3, (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j, "room_id")), msg_buf);
        } else if (!strcmp(type, "DRAW_DECLINED") || !strcmp(type, "PAUSE_DECLINED") ||
                   !strcmp(type, "REMATCH_CLOSED")) {
            client_set_status(type);
        } else if (!strcmp(type, "MATCHMAKE_STATUS")) {
            app.matching = !strcmp(json_string(j, "status"), "queued");
            ui_lobby_on_auth_state();
            client_set_status(app.matching ? "Searching for Elo match..." : "Matchmaking cancelled.");
        } else if (!strcmp(type, "PGN_DATA")) {
            ui_board_show_pgn_dialog(json_string(j, "pgn"));
        } else if (!strcmp(type, "CHAT_MSG")) {
            if (!strcmp(json_string(j, "channel"), "match")) {
                ui_board_append_chat(json_string(j, "from"), json_string(j, "text"));
            } else {
                ui_tournament_handle_event(type, j);
            }
        } else if (!strcmp(type, "GAME_OVER")) {
            const cJSON *rid = cJSON_GetObjectItemCaseSensitive(j, "room_id");
            const cJSON *wb = cJSON_GetObjectItemCaseSensitive(j, "white_elo_before");
            const cJSON *wa = cJSON_GetObjectItemCaseSensitive(j, "white_elo_after");
            const cJSON *bb = cJSON_GetObjectItemCaseSensitive(j, "black_elo_before");
            const cJSON *ba = cJSON_GetObjectItemCaseSensitive(j, "black_elo_after");

            int my_before = app.my_side ? (cJSON_IsNumber(bb) ? bb->valueint : 1200)
                                        : (cJSON_IsNumber(wb) ? wb->valueint : 1200);
            int my_after = app.my_side ? (cJSON_IsNumber(ba) ? ba->valueint : my_before)
                                       : (cJSON_IsNumber(wa) ? wa->valueint : my_before);
            if (app.user_id > 0) app.my_elo = my_after;

            char text[160];
            if (my_after != my_before) {
                g_snprintf(text, sizeof(text), "Result %s · %s · Elo %d -> %d (%+d)",
                           json_string(j, "result"), json_string(j, "reason"),
                           my_before, my_after, my_after - my_before);
            } else {
                g_snprintf(text, sizeof(text), "Result %s · %s",
                           json_string(j, "result"), json_string(j, "reason"));
            }
            gtk_label_set_text(GTK_LABEL(app.result), text);
            app.rematch_room_id = cJSON_IsNumber(rid) ? rid->valueint : app.room;
            app.playing = FALSE;
            app.game_paused = FALSE;
            app.selected = -1;
            app.offer_kind = 0;
            if (app.offer_banner) gtk_widget_set_visible(app.offer_banner, FALSE);
            memset(app.legal_targets, 0, sizeof(app.legal_targets));
            gtk_label_set_text(GTK_LABEL(app.invite), "Game finished");
            ui_lobby_on_auth_state();
            ui_board_update_controls();
            ui_render_board();
            client_set_status("Game finished. Rematch or challenge again.");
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

static gboolean tick_clocks(gpointer data) {
    (void)data;
    if (app.closing) return G_SOURCE_REMOVE;
    ui_board_update_clocks();
    return G_SOURCE_CONTINUE;
}

static gboolean tick_ping(gpointer data) {
    (void)data;
    if (app.closing) return G_SOURCE_REMOVE;
    if (app.connected && app.ping_sent_ms == 0) {
        app.ping_sent_ms = g_get_monotonic_time() / 1000;
        cJSON *p = client_command("PING");
        cJSON_AddNumberToObject(p, "ts", (double)app.ping_sent_ms);
        cJSON_AddNumberToObject(p, "last_rtt_ms", app.last_rtt_ms);
        client_send_command(p);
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

/* Khoi tao cua so chinh GTK 4, CSS theme, GtkStack va cac timer su kien. */
static void activate(GtkApplication *application, gpointer data) {
    (void)data;
    app.last_from_sq = app.last_to_sq = -1;
    app.hint_from_sq = app.hint_to_sq = -1;
    app.my_elo = 1200;

    app.window = gtk_application_window_new(application);
    gtk_window_set_title(GTK_WINDOW(app.window), "Chess Network Lab · v1.0");
    gtk_window_set_default_size(GTK_WINDOW(app.window), 1240, 820);
    g_signal_connect(app.window, "close-request", G_CALLBACK(on_close), NULL);

    GtkCssProvider *css = gtk_css_provider_new();
    const char *stylesheet =
        "window{background:#121722;color:#edf1f7;font-family:sans-serif;}"
        ".title{font-size:22px;font-weight:bold;letter-spacing:0.6px;color:#f5f7fb;}"
        "entry{border-radius:8px;background:#1b2232;color:#edf1f7;border:1px solid #303b52;padding:4px 8px;}"
        "button{border-radius:8px;padding:6px 10px;background:#2a3449;color:#edf1f7;border:1px solid #394661;}"
        "button:hover{background:#34415c;} button:disabled{opacity:0.48;} .square:disabled{opacity:1.0;}"
        ".primary{background:#6c5ce7;color:white;border-color:#7c6ef0;font-weight:bold;}"
        ".primary:hover{background:#7b6cf2;}"
        ".square{font-size:36px;border-radius:0;padding:0;min-width:48px;min-height:48px;border:0;color:#171c26;}"
        ".mini-square{font-size:22px;border-radius:0;padding:0;min-width:34px;min-height:34px;border:0;color:#171c26;}"
        ".light{background:#eeeed2;} .dark{background:#769656;}"
        ".last-move.light{background:#f7f769;} .last-move.dark{background:#baca44;}"
        ".selected{background:#f6e58d;box-shadow:inset 0 0 0 3px #e1b12c;}"
        ".in-check{background:#e55039;color:#ffffff;}"
        ".legal-hint{box-shadow:inset 0 0 0 4px rgba(108,92,231,0.82);}"
        ".hint-move{box-shadow:inset 0 0 0 4px #00cec9;}"
        ".panel{background:#1c2333;border-radius:12px;padding:12px;border:1px solid #2b354b;}"
        ".clock-pill{background:#1b2232;border-radius:8px;padding:6px 12px;font-weight:bold;border:1px solid #33405c;}"
        ".clock-active{background:#6c5ce7;color:#ffffff;border-color:#a29bfe;}"
        "list{background:transparent;color:#edf1f7;} textview{background:#161c28;color:#edf1f7;}"
        "progressbar trough{min-height:10px;background:#161c28;border-radius:5px;}"
        "progressbar progress{min-height:10px;background:#f5f6fa;border-radius:5px;}";
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_css_provider_load_from_string(css, stylesheet);
#else
    gtk_css_provider_load_from_data(css, stylesheet, -1);
#endif
    gtk_style_context_add_provider_for_display(gtk_widget_get_display(app.window),
                                               GTK_STYLE_PROVIDER(css),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(root, 16);
    gtk_widget_set_margin_end(root, 16);
    gtk_widget_set_margin_top(root, 12);
    gtk_widget_set_margin_bottom(root, 12);
    gtk_window_set_child(GTK_WINDOW(app.window), root);

    app.stack = gtk_stack_new();
    gtk_widget_set_vexpand(app.stack, TRUE);

    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *title = ui_label("CHESS / NETWORK LAB");
    gtk_widget_add_css_class(title, "title");
    GtkWidget *switcher = gtk_stack_switcher_new();
    gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(switcher), GTK_STACK(app.stack));

    app.self_badge = gtk_label_new("Offline");
    gtk_widget_add_css_class(app.self_badge, "clock-pill");
    app.rtt_label = gtk_label_new("RTT: -- ms");
    gtk_widget_add_css_class(app.rtt_label, "clock-pill");
    gtk_widget_set_hexpand(title, TRUE);
    gtk_box_append(GTK_BOX(header), title);
    gtk_box_append(GTK_BOX(header), switcher);
    gtk_box_append(GTK_BOX(header), app.self_badge);
    gtk_box_append(GTK_BOX(header), app.rtt_label);
    gtk_box_append(GTK_BOX(root), header);

    gtk_box_append(GTK_BOX(root), ui_build_connection_bar());

    GtkWidget *play_content = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
    gtk_widget_set_vexpand(play_content, TRUE);
    gtk_box_append(GTK_BOX(play_content), ui_build_board_panel());
    gtk_box_append(GTK_BOX(play_content), ui_build_lobby_panel());

    gtk_stack_add_titled(GTK_STACK(app.stack), play_content, "play", "Play Arena");
    gtk_stack_add_titled(GTK_STACK(app.stack), ui_build_replay_panel(), "replay", "Profile & Replay");
    gtk_stack_add_titled(GTK_STACK(app.stack), ui_build_tournament_panel(), "tourney", "Watch & Tourney");
    gtk_box_append(GTK_BOX(root), app.stack);

    app.status = ui_label("Not connected");
    gtk_box_append(GTK_BOX(root), app.status);

    memcpy(app.board, "rnbqkbnrpppppppp................................PPPPPPPPRNBQKBNR", 65);
    app.selected = -1;
    ui_render_board();
    ui_board_update_controls();
    g_timeout_add(30, process_events, NULL);
    g_timeout_add(100, tick_clocks, NULL);
    g_timeout_add(5000, tick_ping, NULL);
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
