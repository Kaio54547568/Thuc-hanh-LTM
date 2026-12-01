/*
 * client/ui_lobby.c - Thanh ket noi, danh sach nguoi choi online va thach dau
 */

#include "app.h"
#include <stdlib.h>
#include <string.h>

static void on_connect(GtkButton *button, gpointer data) {
    (void)button;
    (void)data;
    if (app.worker) return;

    const char *name = gtk_editable_get_text(GTK_EDITABLE(app.name));
    const char *port = gtk_editable_get_text(GTK_EDITABLE(app.port));
    char *end = NULL;
    long value = strtol(port, &end, 10);
    if (!*name || strlen(name) > 24 || value < 1 || value > 65535 || *end) {
        client_set_status("Name: 1-24 ASCII letters/digits/_. Port: 1-65535.");
        return;
    }
    client_start_worker(gtk_editable_get_text(GTK_EDITABLE(app.host)),
                        (unsigned short)value, name);
}

static void on_challenge(GtkButton *button, gpointer data) {
    (void)button;
    (void)data;
    cJSON *j = client_command("CHALLENGE");
    cJSON_AddStringToObject(j, "target", gtk_editable_get_text(GTK_EDITABLE(app.target)));
    client_send_command(j);
}

static void on_invite(GtkButton *button, gpointer data) {
    (void)button;
    client_send_command(client_command((const char *)data));
    gtk_widget_set_sensitive(app.accept, FALSE);
    gtk_widget_set_sensitive(app.decline, FALSE);
}

GtkWidget *ui_build_connection_bar(void) {
    GtkWidget *connection = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    app.host = ui_entry("127.0.0.1", 140);
    app.port = ui_entry("5555", 70);
    app.name = ui_entry("Loc", 110);
    app.connect = gtk_button_new_with_label("Connect as guest");
    gtk_widget_add_css_class(app.connect, "primary");

    gtk_box_append(GTK_BOX(connection), ui_label("IPv4"));
    gtk_box_append(GTK_BOX(connection), app.host);
    gtk_box_append(GTK_BOX(connection), ui_label("Port"));
    gtk_box_append(GTK_BOX(connection), app.port);
    gtk_box_append(GTK_BOX(connection), ui_label("Name"));
    gtk_box_append(GTK_BOX(connection), app.name);
    gtk_box_append(GTK_BOX(connection), app.connect);
    g_signal_connect(app.connect, "clicked", G_CALLBACK(on_connect), NULL);
    return connection;
}

GtkWidget *ui_build_lobby_panel(void) {
    GtkWidget *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_size_request(right, 260, -1);
    gtk_widget_add_css_class(right, "panel");
    gtk_box_append(GTK_BOX(right), ui_label("ONLINE PLAYERS"));

    app.players = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(app.players), GTK_SELECTION_NONE);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), app.players);
    gtk_box_append(GTK_BOX(right), scroll);

    app.target = ui_entry("", 180);
    gtk_entry_set_placeholder_text(GTK_ENTRY(app.target), "Opponent's exact name");
    gtk_box_append(GTK_BOX(right), app.target);

    app.challenge = gtk_button_new_with_label("Challenge");
    gtk_widget_add_css_class(app.challenge, "primary");
    gtk_widget_set_sensitive(app.challenge, FALSE);
    gtk_box_append(GTK_BOX(right), app.challenge);
    g_signal_connect(app.challenge, "clicked", G_CALLBACK(on_challenge), NULL);

    app.invite = ui_label("No invitation");
    gtk_box_append(GTK_BOX(right), app.invite);
    app.accept = gtk_button_new_with_label("Accept");
    app.decline = gtk_button_new_with_label("Decline");
    gtk_widget_set_sensitive(app.accept, FALSE);
    gtk_widget_set_sensitive(app.decline, FALSE);
    gtk_box_append(GTK_BOX(right), app.accept);
    gtk_box_append(GTK_BOX(right), app.decline);
    g_signal_connect(app.accept, "clicked", G_CALLBACK(on_invite), "ACCEPT");
    g_signal_connect(app.decline, "clicked", G_CALLBACK(on_invite), "DECLINE");

    gtk_box_append(GTK_BOX(right),
                   ui_label("Milestone: guest play + legal moves + saved games.\n"
                            "Accounts, Elo and replay UI come next."));
    return right;
}

void ui_update_lobby(const cJSON *players) {
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(app.players))) {
        gtk_list_box_remove(GTK_LIST_BOX(app.players), child);
    }
    const cJSON *p;
    cJSON_ArrayForEach(p, players) {
        char line[96];
        g_snprintf(line, sizeof(line), "%s  ·  %s",
                   json_string(p, "name"), json_string(p, "status"));
        GtkWidget *lbl = gtk_label_new(line);
        gtk_label_set_xalign(GTK_LABEL(lbl), 0);
        gtk_widget_set_margin_top(lbl, 8);
        gtk_widget_set_margin_bottom(lbl, 8);
        gtk_list_box_append(GTK_LIST_BOX(app.players), lbl);
    }
}
