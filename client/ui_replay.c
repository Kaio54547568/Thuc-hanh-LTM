/*
 * client/ui_replay.c - Giao dien Ho so, Bieu do Elo, BXH, Lich su & Phat lai van (Loc phu trach)
 *
 * Chuc nang:
 *   - PROFILE / PROFILE_DATA: xem Elo, W/L/D va ve bieu do bien dong Elo bang Cairo.
 *   - LEADERBOARD / LEADERBOARD_DATA: bang xep hang Top nguoi choi theo Elo.
 *   - HISTORY / HISTORY_DATA: danh sach van dau phan trang theo page/limit.
 *   - REPLAY / REPLAY_DATA: phat lai tung nuoc di (|<, <, Auto-play, >, >|) & Export PGN.
 */

#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REPLAY_MAX_FRAMES 513

typedef struct {
    char board[64];
    char san[16];
    char uci[8];
    int eval_cp;
} ReplayFrame;

static struct {
    GtkWidget *prof_entry, *prof_btn, *prof_summary, *elo_chart;
    GtkWidget *lb_btn, *lb_list;
    GtkWidget *hist_user, *hist_load_btn, *hist_prev_btn, *hist_next_btn, *hist_page_lbl, *hist_list;
    GtkWidget *rep_squares[64], *rep_info, *rep_first, *rep_prev, *rep_play, *rep_next, *rep_last, *rep_pgn;
    int elo_values[32];
    int elo_count;
    int hist_page;
    int game_id;
    int total_frames;
    int cursor;
    gboolean auto_playing;
    guint auto_timer_id;
    ReplayFrame frames[REPLAY_MAX_FRAMES];
    char white[25], black[25], result[16], reason[32];
} rp;

static void render_replay_frame(void) {
    if (rp.total_frames <= 0) {
        char start_b[65];
        memcpy(start_b, "rnbqkbnrpppppppp................................PPPPPPPPRNBQKBNR", 65);
        for (int sq = 0; sq < 64; sq++) {
            gtk_button_set_label(GTK_BUTTON(rp.rep_squares[sq]), ui_piece_symbol(start_b[sq]));
        }
        gtk_label_set_text(GTK_LABEL(rp.rep_info), "Select a match from History to replay.");
        return;
    }

    if (rp.cursor < 0) rp.cursor = 0;
    if (rp.cursor >= rp.total_frames) rp.cursor = rp.total_frames - 1;
    const ReplayFrame *f = &rp.frames[rp.cursor];

    for (int sq = 0; sq < 64; sq++) {
        gtk_button_set_label(GTK_BUTTON(rp.rep_squares[sq]), ui_piece_symbol(f->board[sq]));
    }

    char info[192];
    if (rp.cursor == 0) {
        g_snprintf(info, sizeof(info), "#%d: %s vs %s (%s %s) · Start position (0/%d)",
                   rp.game_id, rp.white, rp.black, rp.result, rp.reason, rp.total_frames - 1);
    } else {
        const char *lbl = f->san[0] ? f->san : f->uci;
        g_snprintf(info, sizeof(info), "#%d: %s vs %s · Ply %d/%d: %s (Eval %+d cp)",
                   rp.game_id, rp.white, rp.black, rp.cursor,
                   rp.total_frames - 1, lbl, f->eval_cp);
    }
    gtk_label_set_text(GTK_LABEL(rp.rep_info), info);
}

static void stop_autoplay(void) {
    rp.auto_playing = FALSE;
    if (rp.auto_timer_id) {
        g_source_remove(rp.auto_timer_id);
        rp.auto_timer_id = 0;
    }
    if (rp.rep_play) gtk_button_set_label(GTK_BUTTON(rp.rep_play), "Play");
}

static gboolean on_autoplay_tick(gpointer data) {
    (void)data;
    if (app.closing || !rp.auto_playing || rp.total_frames <= 1) {
        rp.auto_timer_id = 0;
        rp.auto_playing = FALSE;
        if (rp.rep_play) gtk_button_set_label(GTK_BUTTON(rp.rep_play), "Play");
        return G_SOURCE_REMOVE;
    }
    if (rp.cursor + 1 < rp.total_frames) {
        rp.cursor++;
        render_replay_frame();
        return G_SOURCE_CONTINUE;
    }
    stop_autoplay();
    return G_SOURCE_REMOVE;
}

static void draw_elo_chart(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer data) {
    (void)area;
    (void)data;
    cairo_set_source_rgb(cr, 0.086, 0.11, 0.16);
    cairo_paint(cr);

    if (rp.elo_count <= 0) {
        cairo_set_source_rgb(cr, 0.65, 0.70, 0.78);
        cairo_move_to(cr, 12.0, (double)height / 2.0);
        cairo_show_text(cr, "No Elo history yet (play ranked account matches).");
        return;
    }

    int min_e = rp.elo_values[0], max_e = rp.elo_values[0];
    for (int k = 1; k < rp.elo_count; k++) {
        if (rp.elo_values[k] < min_e) min_e = rp.elo_values[k];
        if (rp.elo_values[k] > max_e) max_e = rp.elo_values[k];
    }
    if (max_e == min_e) { min_e -= 25; max_e += 25; }

    double pad_x = 18.0, pad_y = 16.0;
    double w = (width > 40) ? (double)width - pad_x * 2.0 : 20.0;
    double h = (height > 40) ? (double)height - pad_y * 2.0 : 20.0;

    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.12);
    cairo_set_line_width(cr, 1.0);
    cairo_move_to(cr, pad_x, pad_y + h * 0.5);
    cairo_line_to(cr, pad_x + w, pad_y + h * 0.5);
    cairo_stroke(cr);

    cairo_set_source_rgb(cr, 0.424, 0.361, 0.906);
    cairo_set_line_width(cr, 2.5);
    for (int k = 0; k < rp.elo_count; k++) {
        double x = (rp.elo_count == 1) ? (pad_x + w * 0.5)
                                       : (pad_x + w * ((double)k / (double)(rp.elo_count - 1)));
        double norm = (double)(rp.elo_values[k] - min_e) / (double)(max_e - min_e);
        double y = pad_y + h * (1.0 - norm);
        if (k == 0) cairo_move_to(cr, x, y);
        else cairo_line_to(cr, x, y);
    }
    cairo_stroke(cr);

    cairo_set_source_rgb(cr, 0.96, 0.90, 0.55);
    for (int k = 0; k < rp.elo_count; k++) {
        double x = (rp.elo_count == 1) ? (pad_x + w * 0.5)
                                       : (pad_x + w * ((double)k / (double)(rp.elo_count - 1)));
        double norm = (double)(rp.elo_values[k] - min_e) / (double)(max_e - min_e);
        double y = pad_y + h * (1.0 - norm);
        cairo_arc(cr, x, y, 3.5, 0, 6.28318);
        cairo_fill(cr);
    }
}

static void on_lookup_profile(GtkButton *btn, gpointer data) {
    (void)btn;
    (void)data;
    const char *u = gtk_editable_get_text(GTK_EDITABLE(rp.prof_entry));
    cJSON *req = client_command("PROFILE");
    cJSON_AddStringToObject(req, "username", (u && *u) ? u : app.username);
    client_send_command(req);
}

static void on_refresh_leaderboard(GtkButton *btn, gpointer data) {
    (void)btn;
    (void)data;
    cJSON *req = client_command("LEADERBOARD");
    cJSON_AddNumberToObject(req, "limit", 20);
    client_send_command(req);
}

static void request_history_page(int page) {
    if (page < 1) page = 1;
    rp.hist_page = page;
    const char *u = gtk_editable_get_text(GTK_EDITABLE(rp.hist_user));
    cJSON *req = client_command("HISTORY");
    cJSON_AddStringToObject(req, "username", (u && *u) ? u : app.username);
    cJSON_AddNumberToObject(req, "page", rp.hist_page);
    cJSON_AddNumberToObject(req, "limit", 10);
    client_send_command(req);

    char ptxt[32];
    g_snprintf(ptxt, sizeof(ptxt), "Page %d", rp.hist_page);
    gtk_label_set_text(GTK_LABEL(rp.hist_page_lbl), ptxt);
}

static void on_hist_load(GtkButton *btn, gpointer data) {
    (void)btn;
    request_history_page(GPOINTER_TO_INT(data) == 0 ? 1 : (rp.hist_page + GPOINTER_TO_INT(data)));
}

static void on_lb_row_selected(GtkListBox *box, GtkListBoxRow *row, gpointer data) {
    (void)box;
    (void)data;
    if (!row) return;
    const char *uname = g_object_get_data(G_OBJECT(row), "lb-user");
    if (!uname || !*uname) return;
    gtk_editable_set_text(GTK_EDITABLE(rp.prof_entry), uname);
    gtk_editable_set_text(GTK_EDITABLE(rp.hist_user), uname);
    cJSON *req = client_command("PROFILE");
    cJSON_AddStringToObject(req, "username", uname);
    client_send_command(req);
    request_history_page(1);
}

static void on_hist_row_selected(GtkListBox *box, GtkListBoxRow *row, gpointer data) {
    (void)box;
    (void)data;
    if (!row) return;
    int gid = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "game-id"));
    if (gid <= 0) return;
    cJSON *req = client_command("REPLAY");
    cJSON_AddNumberToObject(req, "game_id", gid);
    client_send_command(req);
}

static void on_replay_step(GtkButton *btn, gpointer data) {
    (void)btn;
    if (rp.total_frames <= 0) return;
    stop_autoplay();
    int op = GPOINTER_TO_INT(data);
    if (op == -2) rp.cursor = 0;
    else if (op == -1 && rp.cursor > 0) rp.cursor--;
    else if (op == 1 && rp.cursor + 1 < rp.total_frames) rp.cursor++;
    else if (op == 2) rp.cursor = rp.total_frames - 1;
    render_replay_frame();
}

static void on_replay_play_toggle(GtkButton *btn, gpointer data) {
    (void)btn;
    (void)data;
    if (rp.total_frames <= 1) return;
    if (rp.auto_playing) {
        stop_autoplay();
        return;
    }
    if (rp.cursor >= rp.total_frames - 1) rp.cursor = 0;
    rp.auto_playing = TRUE;
    gtk_button_set_label(GTK_BUTTON(rp.rep_play), "Pause");
    rp.auto_timer_id = g_timeout_add(750, on_autoplay_tick, NULL);
}

static void on_replay_export_pgn(GtkButton *btn, gpointer data) {
    (void)btn;
    (void)data;
    if (rp.game_id <= 0) return;
    cJSON *req = client_command("EXPORT_PGN");
    cJSON_AddNumberToObject(req, "game_id", rp.game_id);
    client_send_command(req);
}

static void set_replay_buttons_enabled(gboolean online) {
    if (rp.prof_btn) gtk_widget_set_sensitive(rp.prof_btn, online);
    if (rp.lb_btn) gtk_widget_set_sensitive(rp.lb_btn, online);
    if (rp.hist_load_btn) gtk_widget_set_sensitive(rp.hist_load_btn, online);
    if (rp.hist_prev_btn) gtk_widget_set_sensitive(rp.hist_prev_btn, online);
    if (rp.hist_next_btn) gtk_widget_set_sensitive(rp.hist_next_btn, online);

    gboolean has_rep = online && rp.total_frames > 0;
    if (rp.rep_first) gtk_widget_set_sensitive(rp.rep_first, has_rep);
    if (rp.rep_prev) gtk_widget_set_sensitive(rp.rep_prev, has_rep);
    if (rp.rep_play) gtk_widget_set_sensitive(rp.rep_play, has_rep && rp.total_frames > 1);
    if (rp.rep_next) gtk_widget_set_sensitive(rp.rep_next, has_rep);
    if (rp.rep_last) gtk_widget_set_sensitive(rp.rep_last, has_rep);
    if (rp.rep_pgn) gtk_widget_set_sensitive(rp.rep_pgn, online && rp.game_id > 0);
}

GtkWidget *ui_build_replay_panel(void) {
    rp.hist_page = 1;
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);

    /* Nua trai: Ho so, bieu do Elo & Bang xep hang. */
    GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_size_request(left, 440, -1);
    gtk_widget_add_css_class(left, "panel");
    gtk_box_append(GTK_BOX(root), left);

    gtk_box_append(GTK_BOX(left), ui_label("PLAYER PROFILE & ELO HISTORY"));
    GtkWidget *prow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    rp.prof_entry = ui_entry("", 160);
    gtk_entry_set_placeholder_text(GTK_ENTRY(rp.prof_entry), "Username (empty = self)");
    gtk_widget_set_hexpand(rp.prof_entry, TRUE);
    rp.prof_btn = gtk_button_new_with_label("Lookup Profile");
    gtk_widget_add_css_class(rp.prof_btn, "primary");
    g_signal_connect(rp.prof_btn, "clicked", G_CALLBACK(on_lookup_profile), NULL);
    gtk_box_append(GTK_BOX(prow), rp.prof_entry);
    gtk_box_append(GTK_BOX(prow), rp.prof_btn);
    gtk_box_append(GTK_BOX(left), prow);

    rp.prof_summary = ui_label("Account profile stats appear here.");
    gtk_box_append(GTK_BOX(left), rp.prof_summary);

    rp.elo_chart = gtk_drawing_area_new();
    gtk_widget_set_size_request(rp.elo_chart, -1, 130);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(rp.elo_chart), draw_elo_chart, NULL, NULL);
    gtk_box_append(GTK_BOX(left), rp.elo_chart);

    GtkWidget *lb_hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *lb_title = ui_label("ELO LEADERBOARD");
    gtk_widget_set_hexpand(lb_title, TRUE);
    rp.lb_btn = gtk_button_new_with_label("Refresh Top");
    g_signal_connect(rp.lb_btn, "clicked", G_CALLBACK(on_refresh_leaderboard), NULL);
    gtk_box_append(GTK_BOX(lb_hdr), lb_title);
    gtk_box_append(GTK_BOX(lb_hdr), rp.lb_btn);
    gtk_box_append(GTK_BOX(left), lb_hdr);

    rp.lb_list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(rp.lb_list), GTK_SELECTION_SINGLE);
    g_signal_connect(rp.lb_list, "row-selected", G_CALLBACK(on_lb_row_selected), NULL);
    GtkWidget *lb_scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(lb_scroll, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(lb_scroll), rp.lb_list);
    gtk_box_append(GTK_BOX(left), lb_scroll);

    /* Nua phai: Lich su van dau & Trinh phat lai Replay. */
    GtkWidget *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_hexpand(right, TRUE);
    gtk_widget_add_css_class(right, "panel");
    gtk_box_append(GTK_BOX(right), ui_label("MATCH HISTORY & REPLAY"));

    GtkWidget *hrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    rp.hist_user = ui_entry("", 140);
    gtk_entry_set_placeholder_text(GTK_ENTRY(rp.hist_user), "Player history");
    gtk_widget_set_hexpand(rp.hist_user, TRUE);
    rp.hist_load_btn = gtk_button_new_with_label("Load History");
    rp.hist_prev_btn = gtk_button_new_with_label("<");
    rp.hist_page_lbl = gtk_label_new("Page 1");
    rp.hist_next_btn = gtk_button_new_with_label(">");
    g_signal_connect(rp.hist_load_btn, "clicked", G_CALLBACK(on_hist_load), GINT_TO_POINTER(0));
    g_signal_connect(rp.hist_prev_btn, "clicked", G_CALLBACK(on_hist_load), GINT_TO_POINTER(-1));
    g_signal_connect(rp.hist_next_btn, "clicked", G_CALLBACK(on_hist_load), GINT_TO_POINTER(1));
    gtk_box_append(GTK_BOX(hrow), rp.hist_user);
    gtk_box_append(GTK_BOX(hrow), rp.hist_load_btn);
    gtk_box_append(GTK_BOX(hrow), rp.hist_prev_btn);
    gtk_box_append(GTK_BOX(hrow), rp.hist_page_lbl);
    gtk_box_append(GTK_BOX(hrow), rp.hist_next_btn);
    gtk_box_append(GTK_BOX(right), hrow);

    rp.hist_list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(rp.hist_list), GTK_SELECTION_SINGLE);
    g_signal_connect(rp.hist_list, "row-selected", G_CALLBACK(on_hist_row_selected), NULL);
    GtkWidget *hscroll = gtk_scrolled_window_new();
    gtk_widget_set_size_request(hscroll, -1, 130);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(hscroll), rp.hist_list);
    gtk_box_append(GTK_BOX(right), hscroll);

    rp.rep_info = ui_label("Select a match from History to replay.");
    gtk_box_append(GTK_BOX(right), rp.rep_info);

    GtkWidget *aspect = gtk_aspect_frame_new(0.5f, 0.5f, 1.0f, FALSE);
    gtk_widget_set_vexpand(aspect, TRUE);
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
    gtk_aspect_frame_set_child(GTK_ASPECT_FRAME(aspect), grid);
    for (int k = 0; k < 64; k++) {
        GtkWidget *b = gtk_button_new();
        rp.rep_squares[k] = b;
        gtk_widget_add_css_class(b, "mini-square");
        gtk_widget_add_css_class(b, (k / 8 + k % 8) % 2 ? "dark" : "light");
        gtk_widget_set_sensitive(b, FALSE);
        gtk_grid_attach(GTK_GRID(grid), b, k % 8, k / 8, 1, 1);
    }
    gtk_box_append(GTK_BOX(right), aspect);

    GtkWidget *ctrl = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    rp.rep_first = gtk_button_new_with_label("|<");
    rp.rep_prev = gtk_button_new_with_label("<");
    rp.rep_play = gtk_button_new_with_label("Play");
    rp.rep_next = gtk_button_new_with_label(">");
    rp.rep_last = gtk_button_new_with_label(">|");
    rp.rep_pgn = gtk_button_new_with_label("Export PGN");
    g_signal_connect(rp.rep_first, "clicked", G_CALLBACK(on_replay_step), GINT_TO_POINTER(-2));
    g_signal_connect(rp.rep_prev, "clicked", G_CALLBACK(on_replay_step), GINT_TO_POINTER(-1));
    g_signal_connect(rp.rep_play, "clicked", G_CALLBACK(on_replay_play_toggle), NULL);
    g_signal_connect(rp.rep_next, "clicked", G_CALLBACK(on_replay_step), GINT_TO_POINTER(1));
    g_signal_connect(rp.rep_last, "clicked", G_CALLBACK(on_replay_step), GINT_TO_POINTER(2));
    g_signal_connect(rp.rep_pgn, "clicked", G_CALLBACK(on_replay_export_pgn), NULL);
    gtk_box_append(GTK_BOX(ctrl), rp.rep_first);
    gtk_box_append(GTK_BOX(ctrl), rp.rep_prev);
    gtk_box_append(GTK_BOX(ctrl), rp.rep_play);
    gtk_box_append(GTK_BOX(ctrl), rp.rep_next);
    gtk_box_append(GTK_BOX(ctrl), rp.rep_last);
    gtk_box_append(GTK_BOX(ctrl), rp.rep_pgn);
    gtk_box_append(GTK_BOX(right), ctrl);

    render_replay_frame();
    set_replay_buttons_enabled(FALSE);
    return root;
}

void ui_replay_handle_event(const char *type, const cJSON *msg) {
    if (!strcmp(type, "WELCOME") || !strcmp(type, "AUTH_OK")) {
        set_replay_buttons_enabled(TRUE);
        return;
    }
    if (!strcmp(type, "DISCONNECTED")) {
        stop_autoplay();
        set_replay_buttons_enabled(FALSE);
        return;
    }
    if (!strcmp(type, "PROFILE_DATA")) {
        char sum[160];
        g_snprintf(sum, sizeof(sum), "%s · Elo %d · W/L/D: %d / %d / %d",
                   json_string(msg, "username"),
                   (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(msg, "elo")),
                   (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(msg, "wins")),
                   (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(msg, "losses")),
                   (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(msg, "draws")));
        gtk_label_set_text(GTK_LABEL(rp.prof_summary), sum);

        rp.elo_count = 0;
        const cJSON *hist = cJSON_GetObjectItemCaseSensitive(msg, "elo_history");
        const cJSON *pt;
        cJSON_ArrayForEach(pt, hist) {
            if (rp.elo_count == 0) {
                const cJSON *old_j = cJSON_GetObjectItemCaseSensitive(pt, "old_elo");
                if (cJSON_IsNumber(old_j)) rp.elo_values[rp.elo_count++] = old_j->valueint;
            }
            if (rp.elo_count < 32) {
                const cJSON *new_j = cJSON_GetObjectItemCaseSensitive(pt, "new_elo");
                if (cJSON_IsNumber(new_j)) rp.elo_values[rp.elo_count++] = new_j->valueint;
            }
        }
        gtk_widget_queue_draw(rp.elo_chart);
        return;
    }
    if (!strcmp(type, "LEADERBOARD_DATA")) {
        GtkWidget *child;
        while ((child = gtk_widget_get_first_child(rp.lb_list))) {
            gtk_list_box_remove(GTK_LIST_BOX(rp.lb_list), child);
        }
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(msg, "players");
        const cJSON *p;
        cJSON_ArrayForEach(p, arr) {
            const char *uname = json_string(p, "username");
            char line[128];
            g_snprintf(line, sizeof(line), "#%d %s · Elo %d (%d-%d-%d)",
                       (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(p, "rank")),
                       uname,
                       (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(p, "elo")),
                       (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(p, "wins")),
                       (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(p, "losses")),
                       (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(p, "draws")));
            GtkWidget *row = gtk_list_box_row_new();
            gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), ui_label(line));
            g_object_set_data_full(G_OBJECT(row), "lb-user", g_strdup(uname), g_free);
            gtk_list_box_append(GTK_LIST_BOX(rp.lb_list), row);
        }
        return;
    }
    if (!strcmp(type, "HISTORY_DATA")) {
        GtkWidget *child;
        while ((child = gtk_widget_get_first_child(rp.hist_list))) {
            gtk_list_box_remove(GTK_LIST_BOX(rp.hist_list), child);
        }
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(msg, "games");
        const cJSON *g;
        cJSON_ArrayForEach(g, arr) {
            int gid = (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(g, "game_id"));
            char line[160];
            g_snprintf(line, sizeof(line), "#%d · %s vs %s · %s (%s) · %s/%s",
                       gid, json_string(g, "white"), json_string(g, "black"),
                       json_string(g, "result"), json_string(g, "reason"),
                       json_string(g, "mode"), json_string(g, "time_control"));
            GtkWidget *row = gtk_list_box_row_new();
            gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), ui_label(line));
            g_object_set_data(G_OBJECT(row), "game-id", GINT_TO_POINTER(gid));
            gtk_list_box_append(GTK_LIST_BOX(rp.hist_list), row);
        }
        return;
    }
    if (!strcmp(type, "REPLAY_DATA")) {
        stop_autoplay();
        rp.game_id = (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(msg, "game_id"));
        g_strlcpy(rp.white, json_string(msg, "white"), sizeof(rp.white));
        g_strlcpy(rp.black, json_string(msg, "black"), sizeof(rp.black));
        g_strlcpy(rp.result, json_string(msg, "result"), sizeof(rp.result));
        g_strlcpy(rp.reason, json_string(msg, "reason"), sizeof(rp.reason));

        memset(&rp.frames[0], 0, sizeof(rp.frames[0]));
        ui_fen_to_board(json_string(msg, "initial_fen"), rp.frames[0].board);
        rp.total_frames = 1;

        const cJSON *moves = cJSON_GetObjectItemCaseSensitive(msg, "moves");
        const cJSON *m;
        cJSON_ArrayForEach(m, moves) {
            if (rp.total_frames >= REPLAY_MAX_FRAMES) break;
            ReplayFrame *f = &rp.frames[rp.total_frames++];
            memset(f, 0, sizeof(*f));
            ui_fen_to_board(json_string(m, "fen"), f->board);
            g_strlcpy(f->uci, json_string(m, "uci"), sizeof(f->uci));
            g_strlcpy(f->san, json_string(m, "san"), sizeof(f->san));
            const cJSON *ev_j = cJSON_GetObjectItemCaseSensitive(m, "eval_cp");
            f->eval_cp = cJSON_IsNumber(ev_j) ? ev_j->valueint : 0;
        }
        rp.cursor = 0;
        render_replay_frame();
        set_replay_buttons_enabled(app.connected);
    }
}
