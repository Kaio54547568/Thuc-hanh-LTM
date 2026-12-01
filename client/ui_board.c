/*
 * client/ui_board.c - Giao dien ban co 8x8, chon quan, phong cap va dieu khien van dau
 *
 * Nguyen tac: client khong tu xac nhan nuoc di hop le; chi gui MOVE va ve lai
 *             theo STATE xac nhan tu server.
 */

#include "app.h"
#include <string.h>

static const char *piece_symbol(char p) {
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

void ui_render_board(void) {
    for (int view = 0; view < 64; view++) {
        int square = (app.my_side == 1) ? (63 - view) : view;
        GtkWidget *button = app.squares[view];
        gtk_button_set_label(GTK_BUTTON(button), piece_symbol(app.board[square]));

        char tooltip[16];
        g_snprintf(tooltip, sizeof(tooltip), "%c%c", 'a' + square % 8, '8' - square / 8);
        gtk_widget_set_tooltip_text(button, tooltip);

        if (square == app.selected) gtk_widget_add_css_class(button, "selected");
        else gtk_widget_remove_css_class(button, "selected");

        gtk_widget_set_sensitive(button, app.connected && app.playing);
    }
}

static void on_square(GtkButton *button, gpointer user) {
    (void)button;
    int view = GPOINTER_TO_INT(user);
    int square = (app.my_side == 1) ? (63 - view) : view;
    if (!app.playing || !app.connected) return;
    if (strcmp(app.turn, app.my_side ? "black" : "white")) {
        client_set_status("Wait for your opponent.");
        return;
    }

    char p = app.board[square];
    int own = app.my_side ? (p >= 'a' && p <= 'z') : (p >= 'A' && p <= 'Z');
    if (own) {
        app.selected = square;
        ui_render_board();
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

static void resign_cancel(GtkButton *button, gpointer dialog) {
    (void)button;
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
    g_signal_connect(no, "clicked", G_CALLBACK(resign_cancel), dialog);
    gtk_window_present(GTK_WINDOW(dialog));
}

GtkWidget *ui_build_board_panel(void) {
    GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_hexpand(left, TRUE);

    app.info = ui_label("Connect two clients with different names.\nClick a piece, then its destination. Hover for coordinates.");
    gtk_box_append(GTK_BOX(left), app.info);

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

    GtkWidget *controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append(GTK_BOX(left), controls);
    gtk_box_append(GTK_BOX(controls), gtk_label_new("Promote to:"));
    const char *choices[] = {"Queen", "Rook", "Bishop", "Knight", NULL};
    app.promotion = gtk_drop_down_new_from_strings(choices);
    gtk_box_append(GTK_BOX(controls), app.promotion);

    app.resign = gtk_button_new_with_label("Resign");
    gtk_widget_set_sensitive(app.resign, FALSE);
    gtk_box_append(GTK_BOX(controls), app.resign);
    g_signal_connect(app.resign, "clicked", G_CALLBACK(on_resign), NULL);

    app.result = ui_label("");
    gtk_box_append(GTK_BOX(left), app.result);
    return left;
}
