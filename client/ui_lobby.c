/*
 * client/ui_lobby.c - Thanh ket noi/Auth, danh sach nguoi choi, hang doi loi moi, AI & Matchmaking
 */

#include "app.h"
#include <stdlib.h>
#include <string.h>

static GtkWidget *lbl_ipv4 = NULL, *lbl_port = NULL, *lbl_user = NULL;
static GtkWidget *lbl_online = NULL, *lbl_clock = NULL, *lbl_ai = NULL;
static cJSON *cached_lobby_players = NULL;

static int parse_port_text(unsigned short *out_port) {
    const char *port = gtk_editable_get_text(GTK_EDITABLE(app.port));
    char *end = NULL;
    long value = strtol(port, &end, 10);
    if (!*port || value < 1 || value > 65535 || *end) return 0;
    *out_port = (unsigned short)value;
    return 1;
}

typedef struct {
    GtkWidget *dialog;
    GtkWidget *user_entry;
    GtkWidget *pass_entry;
    GtkWidget *confirm_entry;
    GtkWidget *err_lbl;
    int auth_mode;
} AuthDialogCtx;

static void on_auth_dialog_cancel(GtkButton *btn, gpointer dialog) {
    (void)btn;
    gtk_window_destroy(GTK_WINDOW(dialog));
}

static void on_auth_dialog_submit(GtkWidget *widget, gpointer data) {
    (void)widget;
    AuthDialogCtx *ctx = (AuthDialogCtx *)data;
    if (app.worker) {
        gtk_window_destroy(GTK_WINDOW(ctx->dialog));
        return;
    }

    unsigned short port = 5555;
    if (!parse_port_text(&port)) {
        gtk_label_set_text(GTK_LABEL(ctx->err_lbl), tr(T_ERR_PORT));
        return;
    }

    const char *host = gtk_editable_get_text(GTK_EDITABLE(app.host));
    const char *uname = gtk_editable_get_text(GTK_EDITABLE(ctx->user_entry));
    const char *pass = gtk_editable_get_text(GTK_EDITABLE(ctx->pass_entry));

    if (!*uname || strlen(uname) > 24) {
        gtk_label_set_text(GTK_LABEL(ctx->err_lbl), tr(T_ERR_NAME));
        return;
    }
    if (ctx->auth_mode == 2) {
        if (strlen(pass) < 6 || strlen(pass) > 128) {
            gtk_label_set_text(GTK_LABEL(ctx->err_lbl), tr(T_ERR_PW_SHORT));
            return;
        }
        const char *confirm = gtk_editable_get_text(GTK_EDITABLE(ctx->confirm_entry));
        if (strcmp(pass, confirm) != 0) {
            gtk_label_set_text(GTK_LABEL(ctx->err_lbl), tr(T_ERR_PW_MISMATCH));
            return;
        }
    } else if (strlen(pass) < 1) {
        gtk_label_set_text(GTK_LABEL(ctx->err_lbl), tr(T_ERR_PASSWORD));
        return;
    }

    gtk_editable_set_text(GTK_EDITABLE(app.name), uname);
    client_start_auth_worker(host, port, uname, pass, ctx->auth_mode, "");
    gtk_window_destroy(GTK_WINDOW(ctx->dialog));
}

static void open_auth_dialog(int auth_mode) {
    if (app.worker || app.connected) return;

    AuthDialogCtx *ctx = g_new0(AuthDialogCtx, 1);
    ctx->auth_mode = auth_mode;
    ctx->dialog = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(ctx->dialog),
                         tr(auth_mode == 2 ? T_DLG_REGISTER_TITLE : T_DLG_LOGIN_TITLE));
    gtk_window_set_default_size(GTK_WINDOW(ctx->dialog), 360, -1);
    gtk_window_set_transient_for(GTK_WINDOW(ctx->dialog), GTK_WINDOW(app.window));
    gtk_window_set_modal(GTK_WINDOW(ctx->dialog), TRUE);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(ctx->dialog), TRUE);
    g_object_set_data_full(G_OBJECT(ctx->dialog), "auth-ctx", ctx, g_free);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_top(box, 18);
    gtk_widget_set_margin_bottom(box, 18);
    gtk_widget_set_margin_start(box, 20);
    gtk_widget_set_margin_end(box, 20);
    gtk_window_set_child(GTK_WINDOW(ctx->dialog), box);

    gtk_box_append(GTK_BOX(box), ui_label(tr(T_LBL_USERNAME)));
    ctx->user_entry = ui_entry(gtk_editable_get_text(GTK_EDITABLE(app.name)), 260);
    gtk_box_append(GTK_BOX(box), ctx->user_entry);

    gtk_box_append(GTK_BOX(box), ui_label(tr(T_LBL_PASSWORD)));
    ctx->pass_entry = ui_entry("", 260);
    gtk_entry_set_visibility(GTK_ENTRY(ctx->pass_entry), FALSE);
    gtk_entry_set_placeholder_text(GTK_ENTRY(ctx->pass_entry), tr(T_PH_PASSWORD));
    gtk_box_append(GTK_BOX(box), ctx->pass_entry);

    if (auth_mode == 2) {
        gtk_box_append(GTK_BOX(box), ui_label(tr(T_LBL_CONFIRM_PW)));
        ctx->confirm_entry = ui_entry("", 260);
        gtk_entry_set_visibility(GTK_ENTRY(ctx->confirm_entry), FALSE);
        gtk_box_append(GTK_BOX(box), ctx->confirm_entry);
        g_signal_connect(ctx->confirm_entry, "activate", G_CALLBACK(on_auth_dialog_submit), ctx);
    } else {
        g_signal_connect(ctx->pass_entry, "activate", G_CALLBACK(on_auth_dialog_submit), ctx);
    }

    ctx->err_lbl = ui_label("");
    gtk_box_append(GTK_BOX(box), ctx->err_lbl);

    GtkWidget *btns = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *submit = gtk_button_new_with_label(
        tr(auth_mode == 2 ? T_BTN_CREATE_ACC : T_BTN_LOGIN));
    GtkWidget *cancel = gtk_button_new_with_label(tr(T_BTN_CANCEL));
    gtk_widget_add_css_class(submit, "primary");
    gtk_widget_set_hexpand(submit, TRUE);
    g_signal_connect(submit, "clicked", G_CALLBACK(on_auth_dialog_submit), ctx);
    g_signal_connect(cancel, "clicked", G_CALLBACK(on_auth_dialog_cancel), ctx->dialog);
    gtk_box_append(GTK_BOX(btns), cancel);
    gtk_box_append(GTK_BOX(btns), submit);
    gtk_box_append(GTK_BOX(box), btns);

    gtk_window_present(GTK_WINDOW(ctx->dialog));
    const char *cur_name = gtk_editable_get_text(GTK_EDITABLE(ctx->user_entry));
    gtk_widget_grab_focus((cur_name && *cur_name) ? ctx->pass_entry : ctx->user_entry);
}

static void start_connection(int auth_mode) {
    if (app.worker) return;
    unsigned short port = 5555;
    if (!parse_port_text(&port)) {
        client_set_status(tr(T_ERR_PORT));
        return;
    }

    const char *host = gtk_editable_get_text(GTK_EDITABLE(app.host));
    const char *name = gtk_editable_get_text(GTK_EDITABLE(app.name));
    const char *pass = app.password ? gtk_editable_get_text(GTK_EDITABLE(app.password)) : "";

    if (auth_mode == 3) {
        if (!app.session_token[0]) {
            client_set_status(tr(T_ERR_NO_TOKEN));
            return;
        }
        client_start_auth_worker(host, port, name, "", 3, app.session_token);
        return;
    }

    if ((auth_mode == 1 || auth_mode == 2) && strlen(pass) < 1) {
        open_auth_dialog(auth_mode);
        return;
    }

    if (!*name || strlen(name) > 24) {
        client_set_status(tr(T_ERR_NAME));
        return;
    }
    client_start_auth_worker(host, port, name, pass, auth_mode, "");
}

static void on_connect(GtkButton *button, gpointer data) {
    (void)button;
    start_connection(GPOINTER_TO_INT(data));
}

static void on_disconnect_click(GtkButton *button, gpointer data) {
    (void)button;
    (void)data;
    client_request_disconnect();
}

static void on_player_selected(GtkListBox *box, GtkListBoxRow *row, gpointer data) {
    (void)box;
    (void)data;
    if (!row) return;
    const char *name = g_object_get_data(G_OBJECT(row), "player-name");
    if (name && *name && strcmp(name, app.username) != 0) {
        gtk_editable_set_text(GTK_EDITABLE(app.target), name);
    }
}

static void on_invite_selected(GtkListBox *box, GtkListBoxRow *row, gpointer data) {
    (void)box;
    (void)data;
    if (!row) return;
    app.pending_invite_id = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "invite-id"));
}

static void on_challenge(GtkButton *button, gpointer data) {
    (void)button;
    (void)data;
    cJSON *j = client_command("CHALLENGE");
    cJSON_AddStringToObject(j, "target", gtk_editable_get_text(GTK_EDITABLE(app.target)));

    const char *tcs[] = {"untimed", "1+0", "3+2", "5+0", "10+0"};
    guint tc_idx = app.tc_dropdown ? gtk_drop_down_get_selected(GTK_DROP_DOWN(app.tc_dropdown)) : 0;
    cJSON_AddStringToObject(j, "time_control", tcs[tc_idx < 5 ? tc_idx : 0]);

    const char *fen = app.fen_entry ? gtk_editable_get_text(GTK_EDITABLE(app.fen_entry)) : "";
    if (fen && *fen) cJSON_AddStringToObject(j, "fen", fen);
    client_send_command(j);
}

static void on_invite(GtkButton *button, gpointer data) {
    (void)button;
    const char *cmd = (const char *)data;
    cJSON *j = client_command(cmd);
    if (app.pending_invite_id > 0) {
        cJSON_AddNumberToObject(j, "invite_id", app.pending_invite_id);
    }
    client_send_command(j);
}

static void on_ai_start(GtkButton *button, gpointer data) {
    (void)button;
    (void)data;
    const char *diffs[] = {"easy", "medium", "hard"};
    const char *colors[] = {"white", "black", "random"};
    const char *tcs[] = {"untimed", "1+0", "3+2", "5+0", "10+0"};

    guint di = gtk_drop_down_get_selected(GTK_DROP_DOWN(app.ai_diff));
    guint ci = gtk_drop_down_get_selected(GTK_DROP_DOWN(app.ai_color));
    guint ti = gtk_drop_down_get_selected(GTK_DROP_DOWN(app.tc_dropdown));

    cJSON *j = client_command("AI_START");
    cJSON_AddStringToObject(j, "difficulty", diffs[di < 3 ? di : 1]);
    cJSON_AddStringToObject(j, "color", colors[ci < 3 ? ci : 0]);
    cJSON_AddStringToObject(j, "time_control", tcs[ti < 5 ? ti : 0]);
    const char *fen = app.fen_entry ? gtk_editable_get_text(GTK_EDITABLE(app.fen_entry)) : "";
    if (fen && *fen) cJSON_AddStringToObject(j, "fen", fen);
    client_send_command(j);
}

static void on_matchmake_toggle(GtkButton *button, gpointer data) {
    (void)button;
    (void)data;
    if (app.matching) {
        client_send_command(client_command("MATCHMAKE_CANCEL"));
        return;
    }
    const char *tcs[] = {"untimed", "1+0", "3+2", "5+0", "10+0"};
    guint ti = gtk_drop_down_get_selected(GTK_DROP_DOWN(app.tc_dropdown));
    cJSON *j = client_command("MATCHMAKE_JOIN");
    cJSON_AddStringToObject(j, "time_control", tcs[ti < 5 ? ti : 0]);
    client_send_command(j);
}

static void refresh_invite_widgets(void) {
    if (!app.invites_list) return;
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(app.invites_list))) {
        gtk_list_box_remove(GTK_LIST_BOX(app.invites_list), child);
    }

    int count = 0;
    int first_id = 0;
    int selected_still_exists = 0;
    for (int k = 0; k < CLIENT_MAX_INVITES; k++) {
        if (!app.invites[k].active) continue;
        count++;
        if (first_id == 0) first_id = app.invites[k].invite_id;
        if (app.invites[k].invite_id == app.pending_invite_id) selected_still_exists = 1;

        char line[128];
        g_snprintf(line, sizeof(line), "#%d %s (%d) · %s",
                   app.invites[k].queue_pos, app.invites[k].from,
                   app.invites[k].from_elo, app.invites[k].time_control);
        GtkWidget *row = gtk_list_box_row_new();
        GtkWidget *lbl = ui_label(line);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), lbl);
        g_object_set_data(G_OBJECT(row), "invite-id", GINT_TO_POINTER(app.invites[k].invite_id));
        gtk_list_box_append(GTK_LIST_BOX(app.invites_list), row);
    }

    if (!selected_still_exists) app.pending_invite_id = first_id;
    app.active_invite_count = count;
    if (count == 0) {
        gtk_label_set_text(GTK_LABEL(app.invite), tr(T_NO_INVITE));
    } else {
        char head[96];
        g_snprintf(head, sizeof(head), tr(T_PENDING_INVITES_FMT), count);
        gtk_label_set_text(GTK_LABEL(app.invite), head);
    }
    gtk_widget_set_sensitive(app.accept, app.connected && count > 0);
    gtk_widget_set_sensitive(app.decline, app.connected && count > 0);
}

void ui_lobby_add_invite(const cJSON *msg) {
    int iid = (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(msg, "invite_id"));
    int slot = -1;
    for (int k = 0; k < CLIENT_MAX_INVITES; k++) {
        if (app.invites[k].active && app.invites[k].invite_id == iid && iid > 0) {
            slot = k;
            break;
        }
        if (slot < 0 && !app.invites[k].active) slot = k;
    }
    if (slot < 0) slot = 0;

    ClientInvite *it = &app.invites[slot];
    memset(it, 0, sizeof(*it));
    it->active = 1;
    it->invite_id = iid;
    const cJSON *elo_item = cJSON_GetObjectItemCaseSensitive(msg, "from_elo");
    const cJSON *qpos_item = cJSON_GetObjectItemCaseSensitive(msg, "queue_pos");
    it->from_elo = cJSON_IsNumber(elo_item) ? elo_item->valueint : 1200;
    it->queue_pos = cJSON_IsNumber(qpos_item) ? qpos_item->valueint : (slot + 1);
    g_strlcpy(it->from, json_string(msg, "from"), sizeof(it->from));
    g_strlcpy(it->time_control, json_string(msg, "time_control"), sizeof(it->time_control));
    g_strlcpy(it->fen, json_string(msg, "fen"), sizeof(it->fen));
    if (app.pending_invite_id == 0) app.pending_invite_id = iid;
    refresh_invite_widgets();
}

void ui_lobby_close_invite(int invite_id, const char *reason) {
    for (int k = 0; k < CLIENT_MAX_INVITES; k++) {
        if (!app.invites[k].active) continue;
        if (invite_id <= 0 || app.invites[k].invite_id == invite_id) {
            memset(&app.invites[k], 0, sizeof(app.invites[k]));
        }
    }
    refresh_invite_widgets();
    if (app.active_invite_count == 0 && reason && *reason) {
        gtk_label_set_text(GTK_LABEL(app.invite), i18n_invite_close_reason(reason));
    }
}

void ui_lobby_clear_invites(void) {
    memset(app.invites, 0, sizeof(app.invites));
    app.pending_invite_id = 0;
    refresh_invite_widgets();
}

void ui_lobby_on_auth_state(void) {
    gboolean idle = !app.connected && !app.worker;
    gtk_widget_set_sensitive(app.connect, idle);
    gtk_widget_set_sensitive(app.name, idle);
    if (app.password) gtk_widget_set_sensitive(app.password, idle);
    if (app.login_btn) gtk_widget_set_sensitive(app.login_btn, idle);
    if (app.register_btn) gtk_widget_set_sensitive(app.register_btn, idle);
    if (app.resume_btn) gtk_widget_set_sensitive(app.resume_btn, idle && app.session_token[0] != '\0');
    if (app.disconnect_btn) gtk_widget_set_sensitive(app.disconnect_btn, app.connected);

    gboolean can_queue = app.connected && !app.playing;
    gtk_widget_set_sensitive(app.challenge, can_queue && !app.matching);
    if (app.ai_start_btn) gtk_widget_set_sensitive(app.ai_start_btn, can_queue && !app.matching);
    if (app.matchmake_btn) {
        gtk_widget_set_sensitive(app.matchmake_btn, can_queue);
        gtk_button_set_label(GTK_BUTTON(app.matchmake_btn),
                             app.matching ? tr(T_BTN_CANCEL_MATCH) : tr(T_BTN_FIND_MATCH));
    }
    if (app.self_badge) {
        char btxt[64];
        if (app.connected) {
            g_snprintf(btxt, sizeof(btxt), "%s (%s · Elo %d)",
                       app.username, app.user_id > 0 ? tr(T_ACCOUNT_TAG) : tr(T_GUEST_TAG),
                       app.my_elo > 0 ? app.my_elo : 1200);
        } else {
            g_snprintf(btxt, sizeof(btxt), "%s", tr(T_OFFLINE));
        }
        gtk_label_set_text(GTK_LABEL(app.self_badge), btxt);
    }
}

GtkWidget *ui_build_connection_bar(void) {
    GtkWidget *wrap = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);

    GtkWidget *connection = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    app.host = ui_entry("127.0.0.1", 120);
    app.port = ui_entry("5555", 64);
    app.name = ui_entry("Loc", 96);
    app.password = ui_entry("", 96);
    gtk_entry_set_visibility(GTK_ENTRY(app.password), FALSE);
    gtk_entry_set_placeholder_text(GTK_ENTRY(app.password), tr(T_PH_PASSWORD));

    app.login_btn = gtk_button_new_with_label(tr(T_BTN_LOGIN));
    app.register_btn = gtk_button_new_with_label(tr(T_BTN_REGISTER));
    app.connect = gtk_button_new_with_label(tr(T_BTN_GUEST));
    app.resume_btn = gtk_button_new_with_label(tr(T_BTN_RESUME));
    app.disconnect_btn = gtk_button_new_with_label(tr(T_BTN_DISCONNECT));

    gtk_widget_add_css_class(app.connect, "primary");
    gtk_widget_set_sensitive(app.resume_btn, FALSE);
    gtk_widget_set_sensitive(app.disconnect_btn, FALSE);

    lbl_ipv4 = gtk_label_new(tr(T_LBL_IPV4));
    lbl_port = gtk_label_new(tr(T_LBL_PORT));
    lbl_user = gtk_label_new(tr(T_LBL_USER));

    gtk_box_append(GTK_BOX(connection), lbl_ipv4);
    gtk_box_append(GTK_BOX(connection), app.host);
    gtk_box_append(GTK_BOX(connection), lbl_port);
    gtk_box_append(GTK_BOX(connection), app.port);
    gtk_box_append(GTK_BOX(connection), lbl_user);
    gtk_box_append(GTK_BOX(connection), app.name);
    gtk_box_append(GTK_BOX(connection), app.password);
    gtk_box_append(GTK_BOX(connection), app.login_btn);
    gtk_box_append(GTK_BOX(connection), app.register_btn);
    gtk_box_append(GTK_BOX(connection), app.connect);
    gtk_box_append(GTK_BOX(connection), app.resume_btn);
    gtk_box_append(GTK_BOX(connection), app.disconnect_btn);

    g_signal_connect(app.connect, "clicked", G_CALLBACK(on_connect), GINT_TO_POINTER(0));
    g_signal_connect(app.login_btn, "clicked", G_CALLBACK(on_connect), GINT_TO_POINTER(1));
    g_signal_connect(app.register_btn, "clicked", G_CALLBACK(on_connect), GINT_TO_POINTER(2));
    g_signal_connect(app.resume_btn, "clicked", G_CALLBACK(on_connect), GINT_TO_POINTER(3));
    g_signal_connect(app.disconnect_btn, "clicked", G_CALLBACK(on_disconnect_click), NULL);

    gtk_box_append(GTK_BOX(wrap), connection);
    return wrap;
}

GtkWidget *ui_build_lobby_panel(void) {
    GtkWidget *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_size_request(right, 295, -1);
    gtk_widget_add_css_class(right, "panel");
    lbl_online = ui_label(tr(T_HDR_ONLINE));
    gtk_box_append(GTK_BOX(right), lbl_online);

    app.players = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(app.players), GTK_SELECTION_SINGLE);
    g_signal_connect(app.players, "row-selected", G_CALLBACK(on_player_selected), NULL);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), app.players);
    gtk_box_append(GTK_BOX(right), scroll);

    app.target = ui_entry("", 180);
    gtk_entry_set_placeholder_text(GTK_ENTRY(app.target), tr(T_PH_TARGET));
    gtk_box_append(GTK_BOX(right), app.target);

    GtkWidget *tc_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    lbl_clock = gtk_label_new(tr(T_LBL_CLOCK));
    gtk_box_append(GTK_BOX(tc_row), lbl_clock);
    const char *tcs[] = {tr(T_TC_UNTIMED), tr(T_TC_1_0), tr(T_TC_3_2), tr(T_TC_5_0), tr(T_TC_10_0), NULL};
    app.tc_dropdown = gtk_drop_down_new_from_strings(tcs);
    gtk_widget_set_hexpand(app.tc_dropdown, TRUE);
    gtk_box_append(GTK_BOX(tc_row), app.tc_dropdown);
    gtk_box_append(GTK_BOX(right), tc_row);

    app.fen_entry = ui_entry("", 180);
    gtk_entry_set_placeholder_text(GTK_ENTRY(app.fen_entry), tr(T_PH_FEN));
    gtk_box_append(GTK_BOX(right), app.fen_entry);

    GtkWidget *ch_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    app.challenge = gtk_button_new_with_label(tr(T_BTN_CHALLENGE));
    app.matchmake_btn = gtk_button_new_with_label(tr(T_BTN_FIND_MATCH));
    gtk_widget_add_css_class(app.challenge, "primary");
    gtk_widget_set_hexpand(app.challenge, TRUE);
    gtk_widget_set_sensitive(app.challenge, FALSE);
    gtk_widget_set_sensitive(app.matchmake_btn, FALSE);
    g_signal_connect(app.challenge, "clicked", G_CALLBACK(on_challenge), NULL);
    g_signal_connect(app.matchmake_btn, "clicked", G_CALLBACK(on_matchmake_toggle), NULL);
    gtk_box_append(GTK_BOX(ch_row), app.challenge);
    gtk_box_append(GTK_BOX(ch_row), app.matchmake_btn);
    gtk_box_append(GTK_BOX(right), ch_row);

    /* Hang doi loi moi den. */
    app.invite = ui_label(tr(T_NO_INVITE));
    gtk_box_append(GTK_BOX(right), app.invite);
    app.invites_list = gtk_list_box_new();
    gtk_widget_set_size_request(app.invites_list, -1, 68);
    g_signal_connect(app.invites_list, "row-selected", G_CALLBACK(on_invite_selected), NULL);
    GtkWidget *iscroll = gtk_scrolled_window_new();
    gtk_widget_set_size_request(iscroll, -1, 72);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(iscroll), app.invites_list);
    gtk_box_append(GTK_BOX(right), iscroll);

    GtkWidget *inv_btns = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    app.accept = gtk_button_new_with_label(tr(T_BTN_ACCEPT));
    app.decline = gtk_button_new_with_label(tr(T_BTN_DECLINE));
    gtk_widget_set_hexpand(app.accept, TRUE);
    gtk_widget_set_hexpand(app.decline, TRUE);
    gtk_widget_set_sensitive(app.accept, FALSE);
    gtk_widget_set_sensitive(app.decline, FALSE);
    g_signal_connect(app.accept, "clicked", G_CALLBACK(on_invite), "ACCEPT");
    g_signal_connect(app.decline, "clicked", G_CALLBACK(on_invite), "DECLINE");
    gtk_box_append(GTK_BOX(inv_btns), app.accept);
    gtk_box_append(GTK_BOX(inv_btns), app.decline);
    gtk_box_append(GTK_BOX(right), inv_btns);

    /* Dau voi may AI. */
    lbl_ai = ui_label(tr(T_HDR_AI));
    gtk_box_append(GTK_BOX(right), lbl_ai);
    GtkWidget *ai_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    const char *diffs[] = {tr(T_AI_EASY), tr(T_AI_MEDIUM), tr(T_AI_HARD), NULL};
    const char *cols[] = {tr(T_AI_WHITE), tr(T_AI_BLACK), tr(T_AI_RANDOM), NULL};
    app.ai_diff = gtk_drop_down_new_from_strings(diffs);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(app.ai_diff), 1);
    app.ai_color = gtk_drop_down_new_from_strings(cols);
    app.ai_start_btn = gtk_button_new_with_label(tr(T_BTN_PLAY_AI));
    gtk_widget_set_sensitive(app.ai_start_btn, FALSE);
    g_signal_connect(app.ai_start_btn, "clicked", G_CALLBACK(on_ai_start), NULL);
    gtk_box_append(GTK_BOX(ai_row), app.ai_diff);
    gtk_box_append(GTK_BOX(ai_row), app.ai_color);
    gtk_box_append(GTK_BOX(ai_row), app.ai_start_btn);
    gtk_box_append(GTK_BOX(right), ai_row);

    return right;
}

static void render_lobby_rows(const cJSON *players) {
    if (!app.players) return;
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(app.players))) {
        gtk_list_box_remove(GTK_LIST_BOX(app.players), child);
    }
    if (!players) return;
    const cJSON *p;
    cJSON_ArrayForEach(p, players) {
        const char *name = json_string(p, "name");
        const char *status = i18n_lobby_status(json_string(p, "status"));
        const cJSON *elo_j = cJSON_GetObjectItemCaseSensitive(p, "elo");
        const cJSON *rtt_j = cJSON_GetObjectItemCaseSensitive(p, "latency_ms");
        int elo = cJSON_IsNumber(elo_j) ? elo_j->valueint : 1200;
        int rtt = cJSON_IsNumber(rtt_j) ? rtt_j->valueint : 0;

        char line[128];
        if (rtt > 0) {
            g_snprintf(line, sizeof(line), "%s (%d) · %s · %dms", name, elo, status, rtt);
        } else {
            g_snprintf(line, sizeof(line), "%s (%d) · %s", name, elo, status);
        }

        GtkWidget *row = gtk_list_box_row_new();
        GtkWidget *lbl = gtk_label_new(line);
        gtk_label_set_xalign(GTK_LABEL(lbl), 0);
        gtk_widget_set_margin_top(lbl, 6);
        gtk_widget_set_margin_bottom(lbl, 6);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), lbl);
        g_object_set_data_full(G_OBJECT(row), "player-name", g_strdup(name), g_free);
        gtk_list_box_append(GTK_LIST_BOX(app.players), row);
    }
}

void ui_update_lobby(const cJSON *players) {
    if (cached_lobby_players) cJSON_Delete(cached_lobby_players);
    cached_lobby_players = players ? cJSON_Duplicate(players, 1) : NULL;
    render_lobby_rows(cached_lobby_players);
}

void ui_lobby_apply_lang(void) {
    if (lbl_ipv4) gtk_label_set_text(GTK_LABEL(lbl_ipv4), tr(T_LBL_IPV4));
    if (lbl_port) gtk_label_set_text(GTK_LABEL(lbl_port), tr(T_LBL_PORT));
    if (lbl_user) gtk_label_set_text(GTK_LABEL(lbl_user), tr(T_LBL_USER));
    if (app.password) gtk_entry_set_placeholder_text(GTK_ENTRY(app.password), tr(T_PH_PASSWORD));
    if (app.login_btn) gtk_button_set_label(GTK_BUTTON(app.login_btn), tr(T_BTN_LOGIN));
    if (app.register_btn) gtk_button_set_label(GTK_BUTTON(app.register_btn), tr(T_BTN_REGISTER));
    if (app.connect) gtk_button_set_label(GTK_BUTTON(app.connect), tr(T_BTN_GUEST));
    if (app.resume_btn) gtk_button_set_label(GTK_BUTTON(app.resume_btn), tr(T_BTN_RESUME));
    if (app.disconnect_btn) gtk_button_set_label(GTK_BUTTON(app.disconnect_btn), tr(T_BTN_DISCONNECT));

    if (lbl_online) gtk_label_set_text(GTK_LABEL(lbl_online), tr(T_HDR_ONLINE));
    if (app.target) gtk_entry_set_placeholder_text(GTK_ENTRY(app.target), tr(T_PH_TARGET));
    if (lbl_clock) gtk_label_set_text(GTK_LABEL(lbl_clock), tr(T_LBL_CLOCK));
    const char *tcs[] = {tr(T_TC_UNTIMED), tr(T_TC_1_0), tr(T_TC_3_2), tr(T_TC_5_0), tr(T_TC_10_0), NULL};
    i18n_dropdown_set_strings(app.tc_dropdown, tcs);
    if (app.fen_entry) gtk_entry_set_placeholder_text(GTK_ENTRY(app.fen_entry), tr(T_PH_FEN));
    if (app.challenge) gtk_button_set_label(GTK_BUTTON(app.challenge), tr(T_BTN_CHALLENGE));
    if (app.accept) gtk_button_set_label(GTK_BUTTON(app.accept), tr(T_BTN_ACCEPT));
    if (app.decline) gtk_button_set_label(GTK_BUTTON(app.decline), tr(T_BTN_DECLINE));

    if (lbl_ai) gtk_label_set_text(GTK_LABEL(lbl_ai), tr(T_HDR_AI));
    const char *diffs[] = {tr(T_AI_EASY), tr(T_AI_MEDIUM), tr(T_AI_HARD), NULL};
    const char *cols[] = {tr(T_AI_WHITE), tr(T_AI_BLACK), tr(T_AI_RANDOM), NULL};
    i18n_dropdown_set_strings(app.ai_diff, diffs);
    i18n_dropdown_set_strings(app.ai_color, cols);
    if (app.ai_start_btn) gtk_button_set_label(GTK_BUTTON(app.ai_start_btn), tr(T_BTN_PLAY_AI));

    refresh_invite_widgets();
    ui_lobby_on_auth_state();
    render_lobby_rows(cached_lobby_players);
}
