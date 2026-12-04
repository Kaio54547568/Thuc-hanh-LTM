/*
 * client/ui_board.c - Giao dien ban co 8x8, dong ho, eval bar, lich su nuoc di, chat & dieu khien
 *
 * Nguyen tac: client khong tu phan quyet nuoc di hop le; chi gui MOVE va cap nhat giao dien
 *             hoan toan theo STATE / LEGAL_MOVES_LIST / HINT_RESULT xac nhan tu server.
 */

#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static gboolean board_check_active = FALSE;
static GString *move_log_buf = NULL;

const char *ui_piece_symbol(char p) {
    switch (p) {
    case 'K': return "♔";
    case 'Q': return "♕";
    case 'R': return "♖";
    case 'B': return "♗";
    case 'N': return "♘";
    case 'P': return "♙";
    case 'k': return "♚";
    case 'q': return "♛";
    case 'r': return "♜";
    case 'b': return "♝";
    case 'n': return "♞";
    case 'p': return "♟";
    default:  return "";
    }
}

void ui_fen_to_board(const char *fen, char out[64]) {
    memset(out, '.', 64);
    if (!fen || !*fen) return;
    int sq = 0;
    for (const char *p = fen; *p && *p != ' ' && sq < 64; p++) {
        if (*p == '/') continue;
        if (*p >= '1' && *p <= '8') {
            sq += *p - '0';
        } else {
            out[sq++] = *p;
        }
    }
}

void ui_append_text_view(GtkWidget *tv, const char *line) {
    if (!tv) return;
    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(buf, &end);
    gtk_text_buffer_insert(buf, &end, line, -1);
}

static void format_clock_ms(gint64 ms, gboolean timed, char *out, size_t cap) {
    if (!timed) {
        g_snprintf(out, cap, "Untimed");
        return;
    }
    if (ms < 0) ms = 0;
    if (ms < 10000) {
        g_snprintf(out, cap, "0:%02d.%d", (int)(ms / 1000), (int)((ms % 1000) / 100));
        return;
    }
    gint64 total_sec = (ms + 999) / 1000;
    g_snprintf(out, cap, "%02d:%02d", (int)(total_sec / 60), (int)(total_sec % 60));
}

void ui_board_update_clocks(void) {
    if (!app.clock_top || !app.clock_bottom) return;

    gint64 w_ms = app.white_time_ms;
    gint64 b_ms = app.black_time_ms;
    if (app.playing && app.timed_game && !app.game_paused && app.state_synced_us > 0) {
        gint64 elapsed = (g_get_monotonic_time() - app.state_synced_us) / 1000;
        if (elapsed > 0) {
            if (!strcmp(app.turn, "white")) w_ms = (w_ms > elapsed) ? (w_ms - elapsed) : 0;
            else if (!strcmp(app.turn, "black")) b_ms = (b_ms > elapsed) ? (b_ms - elapsed) : 0;
        }
    }

    char w_str[32], b_str[32], top_txt[64], bot_txt[64];
    format_clock_ms(w_ms, app.timed_game, w_str, sizeof(w_str));
    format_clock_ms(b_ms, app.timed_game, b_str, sizeof(b_str));

    if (app.my_side == 1) {
        g_snprintf(top_txt, sizeof(top_txt), "White  ·  %s", w_str);
        g_snprintf(bot_txt, sizeof(bot_txt), "Black (You)  ·  %s", b_str);
    } else {
        g_snprintf(top_txt, sizeof(top_txt), "Black  ·  %s", b_str);
        g_snprintf(bot_txt, sizeof(bot_txt), "White (You)  ·  %s", w_str);
    }
    gtk_label_set_text(GTK_LABEL(app.clock_top), top_txt);
    gtk_label_set_text(GTK_LABEL(app.clock_bottom), bot_txt);

    gboolean top_turn = app.playing && !app.game_paused && app.timed_game &&
                        ((app.my_side == 1 && !strcmp(app.turn, "white")) ||
                         (app.my_side == 0 && !strcmp(app.turn, "black")));
    gboolean bot_turn = app.playing && !app.game_paused && app.timed_game &&
                        ((app.my_side == 0 && !strcmp(app.turn, "white")) ||
                         (app.my_side == 1 && !strcmp(app.turn, "black")));

    if (top_turn) gtk_widget_add_css_class(app.clock_top, "clock-active");
    else gtk_widget_remove_css_class(app.clock_top, "clock-active");
    if (bot_turn) gtk_widget_add_css_class(app.clock_bottom, "clock-active");
    else gtk_widget_remove_css_class(app.clock_bottom, "clock-active");
}

void ui_board_update_controls(void) {
    gboolean in_game = app.connected && app.playing;
    if (app.resign) gtk_widget_set_sensitive(app.resign, in_game);
    if (app.draw_btn) {
        gboolean pvp_like = in_game && strcmp(app.mode, "vs_ai") != 0;
        gtk_widget_set_sensitive(app.draw_btn, pvp_like && !app.game_paused);
    }
    if (app.pause_btn) gtk_widget_set_sensitive(app.pause_btn, in_game && !app.game_paused);
    if (app.resume_game_btn) gtk_widget_set_sensitive(app.resume_game_btn, in_game && app.game_paused);
    if (app.hint_btn) {
        gboolean allow_hint = in_game && !app.game_paused &&
                              (!strcmp(app.mode, "vs_ai") || !strcmp(app.mode, "custom")) &&
                              !strcmp(app.turn, app.my_side ? "black" : "white");
        gtk_widget_set_sensitive(app.hint_btn, allow_hint);
    }
    if (app.rematch_btn) {
        gtk_widget_set_sensitive(app.rematch_btn,
                                 app.connected && !app.playing && app.rematch_room_id > 0 &&
                                 strcmp(app.mode, "vs_ai") != 0);
    }
    if (app.pgn_btn) {
        gtk_widget_set_sensitive(app.pgn_btn,
                                 app.connected && (app.room > 0 || app.rematch_room_id > 0));
    }
    if (app.chat_send) gtk_widget_set_sensitive(app.chat_send, in_game);
    if (app.chat_entry) gtk_widget_set_sensitive(app.chat_entry, in_game);

    if (app.eval_bar && app.eval_label) {
        double frac = 0.5 + (double)app.last_eval_cp / 1600.0;
        if (frac < 0.04) frac = 0.04;
        if (frac > 0.96) frac = 0.96;
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(app.eval_bar), frac);

        char eval_txt[24];
        if (abs(app.last_eval_cp) > 20000) {
            g_snprintf(eval_txt, sizeof(eval_txt), "Eval: %sM", app.last_eval_cp > 0 ? "+" : "-");
        } else {
            g_snprintf(eval_txt, sizeof(eval_txt), "Eval: %+.2f", (double)app.last_eval_cp / 100.0);
        }
        gtk_label_set_text(GTK_LABEL(app.eval_label), eval_txt);
    }
}

void ui_board_reset_moves(void) {
    if (!move_log_buf) move_log_buf = g_string_new("");
    g_string_truncate(move_log_buf, 0);
    if (app.move_log) {
        gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(app.move_log)), "", -1);
    }
}

void ui_board_append_move(int ply, const char *uci) {
    if (!uci || !*uci || ply <= 0) return;
    if (!move_log_buf) move_log_buf = g_string_new("");
    if (ply % 2 == 1) {
        g_string_append_printf(move_log_buf, "%d. %s ", (ply + 1) / 2, uci);
    } else {
        g_string_append_printf(move_log_buf, "%s\n", uci);
    }
    if (app.move_log) {
        gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(app.move_log)),
                                 move_log_buf->str, -1);
    }
}

void ui_board_append_chat(const char *from, const char *text) {
    char line[600];
    g_snprintf(line, sizeof(line), "[%s]: %s\n", from, text);
    ui_append_text_view(app.chat_view, line);
}

static void on_copy_pgn(GtkButton *button, gpointer data) {
    (void)button;
    const char *pgn = (const char *)data;
    GdkClipboard *cb = gtk_widget_get_clipboard(app.window);
    if (cb && pgn) gdk_clipboard_set_text(cb, pgn);
    client_set_status("PGN copied to clipboard.");
}

static void on_close_dialog(GtkButton *button, gpointer dialog) {
    (void)button;
    gtk_window_destroy(GTK_WINDOW(dialog));
}

void ui_board_show_pgn_dialog(const char *pgn) {
    GtkWidget *dialog = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(dialog), "Exported PGN");
    gtk_window_set_default_size(GTK_WINDOW(dialog), 520, 360);
    gtk_window_set_transient_for(GTK_WINDOW(dialog), GTK_WINDOW(app.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog), TRUE);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_top(box, 16);
    gtk_widget_set_margin_bottom(box, 16);
    gtk_widget_set_margin_start(box, 16);
    gtk_widget_set_margin_end(box, 16);
    gtk_window_set_child(GTK_WINDOW(dialog), box);

    GtkWidget *tv = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv)), pgn, -1);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), tv);
    gtk_box_append(GTK_BOX(box), scroll);

    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *copy_btn = gtk_button_new_with_label("Copy PGN");
    GtkWidget *close_btn = gtk_button_new_with_label("Close");
    gtk_widget_add_css_class(copy_btn, "primary");
    gtk_box_append(GTK_BOX(actions), copy_btn);
    gtk_box_append(GTK_BOX(actions), close_btn);
    gtk_box_append(GTK_BOX(box), actions);

    g_object_set_data_full(G_OBJECT(dialog), "pgn-copy", g_strdup(pgn), g_free);
    g_signal_connect(copy_btn, "clicked", G_CALLBACK(on_copy_pgn),
                     g_object_get_data(G_OBJECT(dialog), "pgn-copy"));
    g_signal_connect(close_btn, "clicked", G_CALLBACK(on_close_dialog), dialog);
    gtk_window_present(GTK_WINDOW(dialog));
}

void ui_board_set_check_flag(gboolean in_check) {
    board_check_active = in_check;
}

void ui_render_board(void) {
    char check_king = (!strcmp(app.turn, "black")) ? 'k' : 'K';

    for (int view = 0; view < 64; view++) {
        int square = (app.my_side == 1) ? (63 - view) : view;
        GtkWidget *button = app.squares[view];
        gtk_button_set_label(GTK_BUTTON(button), ui_piece_symbol(app.board[square]));

        char tooltip[16];
        g_snprintf(tooltip, sizeof(tooltip), "%c%c", 'a' + square % 8, '8' - square / 8);
        gtk_widget_set_tooltip_text(button, tooltip);

        if (square == app.selected) gtk_widget_add_css_class(button, "selected");
        else gtk_widget_remove_css_class(button, "selected");

        if (app.playing && (square == app.last_from_sq || square == app.last_to_sq)) {
            gtk_widget_add_css_class(button, "last-move");
        } else {
            gtk_widget_remove_css_class(button, "last-move");
        }

        if (app.playing && board_check_active && app.board[square] == check_king) {
            gtk_widget_add_css_class(button, "in-check");
        } else {
            gtk_widget_remove_css_class(button, "in-check");
        }

        if (app.playing && app.legal_targets[square]) {
            gtk_widget_add_css_class(button, "legal-hint");
        } else {
            gtk_widget_remove_css_class(button, "legal-hint");
        }

        if (app.playing && (square == app.hint_from_sq || square == app.hint_to_sq)) {
            gtk_widget_add_css_class(button, "hint-move");
        } else {
            gtk_widget_remove_css_class(button, "hint-move");
        }

        gtk_widget_set_sensitive(button, app.connected && app.playing);
    }
    ui_board_update_clocks();
}

static void on_square(GtkButton *button, gpointer user) {
    (void)button;
    int view = GPOINTER_TO_INT(user);
    int square = (app.my_side == 1) ? (63 - view) : view;
    if (!app.playing || !app.connected) return;
    if (app.game_paused) {
        client_set_status("Game is paused. Click Resume first.");
        return;
    }
    if (strcmp(app.turn, app.my_side ? "black" : "white")) {
        client_set_status("Wait for your opponent.");
        return;
    }

    app.hint_from_sq = app.hint_to_sq = -1;
    char p = app.board[square];
    int own = app.my_side ? (p >= 'a' && p <= 'z') : (p >= 'A' && p <= 'Z');
    if (own) {
        app.selected = square;
        memset(app.legal_targets, 0, sizeof(app.legal_targets));
        ui_render_board();
        cJSON *lm = client_command("LEGAL_MOVES");
        cJSON_AddNumberToObject(lm, "room_id", app.room);
        client_send_command(lm);
        return;
    }
    if (app.selected < 0) {
        client_set_status("Select one of your pieces first.");
        return;
    }

    char uci[6] = {
        (char)('a' + app.selected % 8),
        (char)('8' - app.selected / 8),
        (char)('a' + square % 8),
        (char)('8' - square / 8),
        0,
        0
    };
    char moving = app.board[app.selected];
    if ((moving == 'P' || moving == 'p') && (square / 8 == 0 || square / 8 == 7)) {
        guint choice = gtk_drop_down_get_selected(GTK_DROP_DOWN(app.promotion));
        uci[4] = "qrbn"[choice < 4 ? choice : 0];
    }

    cJSON *j = client_command("MOVE");
    cJSON_AddNumberToObject(j, "room_id", app.room);
    cJSON_AddStringToObject(j, "uci", uci);
    client_send_command(j);

    app.selected = -1;
    memset(app.legal_targets, 0, sizeof(app.legal_targets));
    ui_render_board();
    client_set_status("Move sent; waiting for server validation.");
}

static void resign_confirm(GtkButton *button, gpointer dialog) {
    (void)button;
    if (app.playing) {
        cJSON *j = client_command("RESIGN");
        cJSON_AddNumberToObject(j, "room_id", app.room);
        client_send_command(j);
    }
    gtk_window_destroy(GTK_WINDOW(dialog));
}

static void on_resign(GtkButton *button, gpointer data) {
    (void)button;
    (void)data;
    GtkWidget *dialog = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(dialog), "Confirm resignation");
    gtk_window_set_transient_for(GTK_WINDOW(dialog), GTK_WINDOW(app.window));
    gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog), TRUE);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_margin_top(box, 24);
    gtk_widget_set_margin_bottom(box, 24);
    gtk_widget_set_margin_start(box, 24);
    gtk_widget_set_margin_end(box, 24);
    gtk_window_set_child(GTK_WINDOW(dialog), box);
    gtk_box_append(GTK_BOX(box), gtk_label_new("Resign this game?"));

    GtkWidget *yes = gtk_button_new_with_label("Resign");
    GtkWidget *no = gtk_button_new_with_label("Cancel");
    gtk_box_append(GTK_BOX(box), no);
    gtk_box_append(GTK_BOX(box), yes);
    g_signal_connect(yes, "clicked", G_CALLBACK(resign_confirm), dialog);
    g_signal_connect(no, "clicked", G_CALLBACK(on_close_dialog), dialog);
    gtk_window_present(GTK_WINDOW(dialog));
}

static void on_room_simple_cmd(GtkButton *button, gpointer data) {
    (void)button;
    const char *cmd = (const char *)data;
    int target_room = (!strcmp(cmd, "REMATCH_REQ")) ? app.rematch_room_id : app.room;
    if (target_room <= 0) return;
    cJSON *j = client_command(cmd);
    cJSON_AddNumberToObject(j, "room_id", target_room);
    client_send_command(j);
}

static void on_export_pgn(GtkButton *button, gpointer data) {
    (void)button;
    (void)data;
    int gid = (app.room > 0) ? app.room : app.rematch_room_id;
    if (gid <= 0) return;
    cJSON *j = client_command("EXPORT_PGN");
    cJSON_AddNumberToObject(j, "game_id", gid);
    client_send_command(j);
}

static void on_offer_reply(GtkButton *button, gpointer data) {
    (void)button;
    gboolean accept = GPOINTER_TO_INT(data) != 0;
    if (app.offer_kind == 1) {
        cJSON *j = client_command(accept ? "DRAW_ACCEPT" : "DRAW_DECLINE");
        cJSON_AddNumberToObject(j, "room_id", app.offer_room_id);
        client_send_command(j);
    } else if (app.offer_kind == 2) {
        cJSON *j = client_command("PAUSE_RES");
        cJSON_AddNumberToObject(j, "room_id", app.offer_room_id);
        cJSON_AddBoolToObject(j, "accept", accept);
        client_send_command(j);
    } else if (app.offer_kind == 3) {
        cJSON *j = client_command("REMATCH_RES");
        cJSON_AddNumberToObject(j, "room_id", app.offer_room_id);
        cJSON_AddBoolToObject(j, "accept", accept);
        client_send_command(j);
    }
    app.offer_kind = 0;
    gtk_widget_set_visible(app.offer_banner, FALSE);
}

static void on_send_chat(GtkWidget *widget, gpointer data) {
    (void)widget;
    (void)data;
    if (!app.playing || app.room <= 0) return;
    const char *txt = gtk_editable_get_text(GTK_EDITABLE(app.chat_entry));
    if (!txt || !*txt) return;
    cJSON *j = client_command("CHAT");
    cJSON_AddNumberToObject(j, "room_id", app.room);
    cJSON_AddStringToObject(j, "channel", "match");
    cJSON_AddStringToObject(j, "text", txt);
    client_send_command(j);
    gtk_editable_set_text(GTK_EDITABLE(app.chat_entry), "");
}

GtkWidget *ui_build_board_panel(void) {
    GtkWidget *main_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    gtk_widget_set_hexpand(main_row, TRUE);

    /* Cot trai: Dong ho tren + Ban co + Dong ho duoi + Dieu khien + Banner loi moi. */
    GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_hexpand(left, TRUE);
    gtk_box_append(GTK_BOX(main_row), left);

    GtkWidget *top_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    app.info = ui_label("Connect and challenge or play vs AI.");
    gtk_widget_set_hexpand(app.info, TRUE);
    app.clock_top = gtk_label_new("Opponent · Untimed");
    gtk_widget_add_css_class(app.clock_top, "clock-pill");
    gtk_box_append(GTK_BOX(top_bar), app.info);
    gtk_box_append(GTK_BOX(top_bar), app.clock_top);
    gtk_box_append(GTK_BOX(left), top_bar);

    GtkWidget *aspect = gtk_aspect_frame_new(0.5f, 0.5f, 1.0f, FALSE);
    gtk_widget_set_vexpand(aspect, TRUE);
    gtk_widget_set_hexpand(aspect, TRUE);
    gtk_box_append(GTK_BOX(left), aspect);

    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
    gtk_aspect_frame_set_child(GTK_ASPECT_FRAME(aspect), grid);

    for (int i = 0; i < 64; i++) {
        GtkWidget *b = gtk_button_new();
        app.squares[i] = b;
        gtk_widget_add_css_class(b, "square");
        gtk_widget_add_css_class(b, (i / 8 + i % 8) % 2 ? "dark" : "light");
        gtk_widget_set_hexpand(b, TRUE);
        gtk_widget_set_vexpand(b, TRUE);
        gtk_grid_attach(GTK_GRID(grid), b, i % 8, i / 8, 1, 1);
        g_signal_connect(b, "clicked", G_CALLBACK(on_square), GINT_TO_POINTER(i));
    }

    GtkWidget *bot_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    app.clock_bottom = gtk_label_new("You · Untimed");
    gtk_widget_add_css_class(app.clock_bottom, "clock-pill");
    app.eval_label = gtk_label_new("Eval: 0.00");
    app.eval_bar = gtk_progress_bar_new();
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(app.eval_bar), 0.5);
    gtk_widget_set_hexpand(app.eval_bar, TRUE);
    gtk_box_append(GTK_BOX(bot_bar), app.clock_bottom);
    gtk_box_append(GTK_BOX(bot_bar), app.eval_bar);
    gtk_box_append(GTK_BOX(bot_bar), app.eval_label);
    gtk_box_append(GTK_BOX(left), bot_bar);

    GtkWidget *controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(left), controls);
    gtk_box_append(GTK_BOX(controls), gtk_label_new("Promote:"));
    const char *choices[] = {"Queen", "Rook", "Bishop", "Knight", NULL};
    app.promotion = gtk_drop_down_new_from_strings(choices);
    gtk_box_append(GTK_BOX(controls), app.promotion);

    app.resign = gtk_button_new_with_label("Resign");
    app.draw_btn = gtk_button_new_with_label("Draw");
    app.pause_btn = gtk_button_new_with_label("Pause");
    app.resume_game_btn = gtk_button_new_with_label("Resume");
    app.rematch_btn = gtk_button_new_with_label("Rematch");
    app.hint_btn = gtk_button_new_with_label("Hint");
    app.pgn_btn = gtk_button_new_with_label("PGN");

    GtkWidget *btns[] = {
        app.resign, app.draw_btn, app.pause_btn,
        app.resume_game_btn, app.rematch_btn, app.hint_btn, app.pgn_btn
    };
    for (int k = 0; k < 7; k++) {
        gtk_widget_set_sensitive(btns[k], FALSE);
        gtk_box_append(GTK_BOX(controls), btns[k]);
    }
    g_signal_connect(app.resign, "clicked", G_CALLBACK(on_resign), NULL);
    g_signal_connect(app.draw_btn, "clicked", G_CALLBACK(on_room_simple_cmd), "DRAW_OFFER");
    g_signal_connect(app.pause_btn, "clicked", G_CALLBACK(on_room_simple_cmd), "PAUSE_REQ");
    g_signal_connect(app.resume_game_btn, "clicked", G_CALLBACK(on_room_simple_cmd), "RESUME_GAME");
    g_signal_connect(app.rematch_btn, "clicked", G_CALLBACK(on_room_simple_cmd), "REMATCH_REQ");
    g_signal_connect(app.hint_btn, "clicked", G_CALLBACK(on_room_simple_cmd), "HINT");
    g_signal_connect(app.pgn_btn, "clicked", G_CALLBACK(on_export_pgn), NULL);

    /* Banner xac nhan khi doi thu moi Hoa / Tam dung / Dau lai. */
    app.offer_banner = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(app.offer_banner, "panel");
    app.offer_label = ui_label("");
    gtk_widget_set_hexpand(app.offer_label, TRUE);
    app.offer_yes = gtk_button_new_with_label("Accept");
    app.offer_no = gtk_button_new_with_label("Decline");
    gtk_widget_add_css_class(app.offer_yes, "primary");
    gtk_box_append(GTK_BOX(app.offer_banner), app.offer_label);
    gtk_box_append(GTK_BOX(app.offer_banner), app.offer_yes);
    gtk_box_append(GTK_BOX(app.offer_banner), app.offer_no);
    gtk_widget_set_visible(app.offer_banner, FALSE);
    g_signal_connect(app.offer_yes, "clicked", G_CALLBACK(on_offer_reply), GINT_TO_POINTER(1));
    g_signal_connect(app.offer_no, "clicked", G_CALLBACK(on_offer_reply), GINT_TO_POINTER(0));
    gtk_box_append(GTK_BOX(left), app.offer_banner);

    app.result = ui_label("");
    gtk_box_append(GTK_BOX(left), app.result);

    /* Cot giua hep: Lich su nuoc di & Match Chat. */
    GtkWidget *mid = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_size_request(mid, 210, -1);
    gtk_widget_add_css_class(mid, "panel");
    gtk_box_append(GTK_BOX(main_row), mid);

    gtk_box_append(GTK_BOX(mid), ui_label("MOVES"));
    app.move_log = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(app.move_log), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(app.move_log), GTK_WRAP_WORD);
    GtkWidget *mscroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(mscroll, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(mscroll), app.move_log);
    gtk_box_append(GTK_BOX(mid), mscroll);

    gtk_box_append(GTK_BOX(mid), ui_label("MATCH CHAT"));
    app.chat_view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(app.chat_view), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(app.chat_view), GTK_WRAP_WORD_CHAR);
    GtkWidget *cscroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(cscroll, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(cscroll), app.chat_view);
    gtk_box_append(GTK_BOX(mid), cscroll);

    GtkWidget *chat_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    app.chat_entry = ui_entry("", 120);
    gtk_entry_set_placeholder_text(GTK_ENTRY(app.chat_entry), "Say glhf...");
    gtk_widget_set_hexpand(app.chat_entry, TRUE);
    app.chat_send = gtk_button_new_with_label("Send");
    gtk_widget_set_sensitive(app.chat_entry, FALSE);
    gtk_widget_set_sensitive(app.chat_send, FALSE);
    g_signal_connect(app.chat_send, "clicked", G_CALLBACK(on_send_chat), NULL);
    g_signal_connect(app.chat_entry, "activate", G_CALLBACK(on_send_chat), NULL);
    gtk_box_append(GTK_BOX(chat_row), app.chat_entry);
    gtk_box_append(GTK_BOX(chat_row), app.chat_send);
    gtk_box_append(GTK_BOX(mid), chat_row);

    return main_row;
}
