/*
 * client/ui_tournament.c - Giao diện Khách xem UDP (Spectator) & Giải đấu Knockout
 *
 * Người phụ trách: Nguyễn Sĩ Lộc
 * Mục đích: cung cấp tab theo dõi các ván đang diễn ra qua luồng UDP và quản lý giải đấu loại trực tiếp.
 * Chức năng & Luồng xử lý chính:
 *   - Bước 1 (LIST_ROOMS / WATCH_JOIN / WATCH_LEAVE / UDP_STATE): duyệt phòng, nhận trạng thái bàn cờ
 *            phát trực tiếp qua UDP và trao đổi trên kênh chat khán giả (CHAT spectator).
 *   - Bước 2 (TOURNAMENT_LIST / CREATE / JOIN / LEAVE / START / TOURNAMENT_STATE): tạo/tham gia giải
 *            4 hoặc 8 người (tùy chọn điền AI) và hiển thị sơ đồ nhánh đấu Knockout.
 */

#include "app.h"
#include <stdio.h>
#include <string.h>

/* Trạng thái toàn bộ tab Khách xem UDP và Giải đấu Knockout. */
static struct {
    GtkWidget *lbl_spec, *lbl_tourney;
    GtkWidget *rooms_refresh, *watch_leave, *rooms_list, *watch_info;
    GtkWidget *spec_squares[64], *spec_chat_view, *spec_chat_scroll, *spec_chat_row;
    GtkWidget *spec_chat_entry, *spec_chat_send;
    GtkWidget *t_name, *t_size, *t_tc, *t_fill_ai, *t_create_btn;
    GtkWidget *t_refresh_btn, *t_join_btn, *t_leave_btn, *t_start_btn;
    GtkWidget *t_list, *t_summary, *t_bracket_view;
    int watched_room_id;               /* Mã phòng đang theo dõi qua UDP, 0 nếu chưa xem */
    gboolean watch_ended;              /* TRUE khi ván đang xem đã có kết quả kết thúc */
    int selected_tid;                  /* Mã giải đấu đang được chọn trong danh sách */
    char watch_white[25], watch_black[25];
    /* Bộ đệm JSON giữ dữ liệu gần nhất để dựng lại giao diện ngay khi người dùng đổi ngôn ngữ. */
    cJSON *cached_rooms, *cached_tourneys, *cached_t_state, *cached_watch_state;
} ut;

/**
 * @brief Cập nhật ký hiệu quân cờ lên bàn cờ xem trực tiếp (64 nút không tương tác).
 *
 * @param board Chuỗi bố cục bàn cờ dài đúng 64 ký tự.
 */
static void render_spectator_board(const char *board) {
    if (!board || strlen(board) != 64) return;
    for (int sq = 0; sq < 64; sq++) {
        gtk_button_set_label(GTK_BUTTON(ut.spec_squares[sq]), ui_piece_symbol(board[sq]));
    }
}

/**
 * @brief Callback gửi lệnh LIST_ROOMS để làm mới danh sách phòng đang thi đấu.
 *
 * @param btn Nút Làm mới phòng.
 * @param data Dữ liệu người dùng (không dùng).
 */
static void on_refresh_rooms(GtkButton *btn, gpointer data) {
    (void)btn;
    (void)data;
    client_send_command(client_command("LIST_ROOMS"));
}

static void set_tourney_buttons_enabled(gboolean online);

/**
 * @brief Callback rời khỏi phòng đang xem (WATCH_LEAVE) và xóa bộ đệm trạng thái xem.
 *
 * @param btn Nút Rời xem.
 * @param data Dữ liệu người dùng (không dùng).
 */
static void on_watch_leave(GtkButton *btn, gpointer data) {
    (void)btn;
    (void)data;
    if (ut.watched_room_id <= 0) return;
    cJSON *req = client_command("WATCH_LEAVE");
    cJSON_AddNumberToObject(req, "room_id", ut.watched_room_id);
    client_send_command(req);
    ut.watched_room_id = 0;
    ut.watch_ended = FALSE;
    if (ut.cached_watch_state) {
        cJSON_Delete(ut.cached_watch_state);
        ut.cached_watch_state = NULL;
    }
    gtk_label_set_text(GTK_LABEL(ut.watch_info), tr(T_WATCH_LEFT));
    set_tourney_buttons_enabled(app.connected);
}

/**
 * @brief Callback gửi lệnh WATCH_JOIN khi người dùng chọn một phòng từ danh sách.
 *
 * @param box GtkListBox danh sách phòng đang chơi.
 * @param row Dòng phòng vừa được chọn.
 * @param data Dữ liệu người dùng (không dùng).
 */
static void on_room_selected(GtkListBox *box, GtkListBoxRow *row, gpointer data) {
    (void)box;
    (void)data;
    if (!row) return;
    int rid = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "watch-room-id"));
    if (rid <= 0) return;
    cJSON *req = client_command("WATCH_JOIN");
    cJSON_AddNumberToObject(req, "room_id", rid);
    client_send_command(req);
}

/**
 * @brief Callback gửi tin nhắn lên kênh chat khán giả ("spectator") của phòng đang xem.
 *
 * @param w Nút Gửi hoặc ô nhập liệu (sự kiện activate khi nhấn Enter).
 * @param data Dữ liệu người dùng (không dùng).
 */
static void on_send_spec_chat(GtkWidget *w, gpointer data) {
    (void)w;
    (void)data;
    if (ut.watched_room_id <= 0) return;
    const char *txt = gtk_editable_get_text(GTK_EDITABLE(ut.spec_chat_entry));
    if (!txt || !*txt) return;
    cJSON *req = client_command("CHAT");
    cJSON_AddNumberToObject(req, "room_id", ut.watched_room_id);
    cJSON_AddStringToObject(req, "channel", "spectator");
    cJSON_AddStringToObject(req, "text", txt);
    client_send_command(req);
    gtk_editable_set_text(GTK_EDITABLE(ut.spec_chat_entry), "");
}

/**
 * @brief Callback gửi lệnh TOURNAMENT_CREATE với tên, quy mô (4/8), thể thức và cờ điền AI.
 *
 * @param btn Nút Tạo giải.
 * @param data Dữ liệu người dùng (không dùng).
 */
static void on_t_create(GtkButton *btn, gpointer data) {
    (void)btn;
    (void)data;
    const char *name = gtk_editable_get_text(GTK_EDITABLE(ut.t_name));
    if (!name || !*name) name = "Mini Cup";
    guint si = gtk_drop_down_get_selected(GTK_DROP_DOWN(ut.t_size));

    cJSON *req = client_command("TOURNAMENT_CREATE");
    cJSON_AddStringToObject(req, "name", name);
    cJSON_AddNumberToObject(req, "max_players", (si == 1) ? 8 : 4);
    cJSON_AddStringToObject(req, "time_control", i18n_time_control_selected(ut.t_tc));
    cJSON_AddBoolToObject(req, "fill_ai",
                          gtk_check_button_get_active(GTK_CHECK_BUTTON(ut.t_fill_ai)));
    client_send_command(req);
}

/**
 * @brief Callback gửi lệnh TOURNAMENT_LIST để tải lại danh sách giải đấu.
 *
 * @param btn Nút Danh sách giải.
 * @param data Dữ liệu người dùng (không dùng).
 */
static void on_t_refresh(GtkButton *btn, gpointer data) {
    (void)btn;
    (void)data;
    client_send_command(client_command("TOURNAMENT_LIST"));
}

/**
 * @brief Callback dùng chung gửi lệnh Tham gia / Rời / Bắt đầu cho giải đấu đang chọn.
 *
 * @param btn Nút thao tác giải đấu.
 * @param data Chuỗi tên lệnh giao thức ("TOURNAMENT_JOIN", "TOURNAMENT_LEAVE", "TOURNAMENT_START").
 */
static void on_t_action(GtkButton *btn, gpointer data) {
    (void)btn;
    if (ut.selected_tid <= 0) {
        client_set_status(tr(T_ST_SELECT_TOURNEY));
        return;
    }
    cJSON *req = client_command((const char *)data);
    cJSON_AddNumberToObject(req, "tournament_id", ut.selected_tid);
    client_send_command(req);
}

/**
 * @brief Callback lưu mã giải đấu (selected_tid) khi chọn một dòng trong danh sách giải.
 *
 * @param box GtkListBox danh sách giải đấu.
 * @param row Dòng giải đấu vừa được chọn.
 * @param data Dữ liệu người dùng (không dùng).
 */
static void on_t_row_selected(GtkListBox *box, GtkListBoxRow *row, gpointer data) {
    (void)box;
    (void)data;
    if (!row) return;
    ut.selected_tid = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "tid"));
}

/**
 * @brief Đồng bộ trạng thái hiển thị/tương tác của các nút xem UDP, chat khán giả và giải đấu.
 *
 * Ẩn khung nhập chat khán giả khi ván đã kết thúc để tránh gửi tin vào phòng đã đóng.
 *
 * @param online TRUE khi client đang kết nối tới server.
 */
static void set_tourney_buttons_enabled(gboolean online) {
    gboolean watching = online && ut.watched_room_id > 0;
    gboolean can_spec_chat = watching && !ut.watch_ended;

    if (ut.rooms_refresh) gtk_widget_set_sensitive(ut.rooms_refresh, online);
    if (ut.watch_leave) {
        gtk_widget_set_visible(ut.watch_leave, watching);
        gtk_widget_set_sensitive(ut.watch_leave, watching);
    }
    if (ut.spec_chat_scroll) gtk_widget_set_visible(ut.spec_chat_scroll, watching);
    if (ut.spec_chat_row) gtk_widget_set_visible(ut.spec_chat_row, can_spec_chat);
    if (ut.spec_chat_entry) gtk_widget_set_sensitive(ut.spec_chat_entry, can_spec_chat);
    if (ut.spec_chat_send) gtk_widget_set_sensitive(ut.spec_chat_send, can_spec_chat);
    if (ut.t_create_btn) gtk_widget_set_sensitive(ut.t_create_btn, online);
    if (ut.t_refresh_btn) gtk_widget_set_sensitive(ut.t_refresh_btn, online);
    if (ut.t_join_btn) gtk_widget_set_sensitive(ut.t_join_btn, online);
    if (ut.t_leave_btn) gtk_widget_set_sensitive(ut.t_leave_btn, online);
    if (ut.t_start_btn) gtk_widget_set_sensitive(ut.t_start_btn, online);
}

/**
 * @brief Kết xuất tóm tắt giải đấu, danh sách người tham gia và sơ đồ nhánh đấu Knockout.
 *
 * @param t Đối tượng JSON trạng thái giải đấu (TOURNAMENT_STATE), có thể NULL.
 */
static void render_tournament_bracket(const cJSON *t) {
    if (!t) {
        if (ut.t_summary) gtk_label_set_text(GTK_LABEL(ut.t_summary), tr(T_T_NONE_SELECTED));
        return;
    }
    int tid = (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(t, "tournament_id"));
    ut.selected_tid = tid;

    char sum[192];
    const char *winner = json_string(t, "winner");
    g_snprintf(sum, sizeof(sum), tr(T_T_CUP_FMT),
               tid, json_string(t, "name"), i18n_tourney_status(json_string(t, "status")),
               (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(t, "round")),
               *winner ? tr(T_T_WINNER_PREFIX) : "", winner);
    gtk_label_set_text(GTK_LABEL(ut.t_summary), sum);

    GString *txt = g_string_new(tr(T_T_PARTICIPANTS));
    const cJSON *players = cJSON_GetObjectItemCaseSensitive(t, "players");
    const cJSON *p;
    cJSON_ArrayForEach(p, players) {
        g_string_append_printf(txt, " - %s (%d)%s\n",
                               json_string(p, "name"),
                               (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(p, "elo")),
                               cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(p, "is_ai")) ? " [AI]" : "");
    }
    g_string_append(txt, tr(T_T_BRACKET));
    const cJSON *matches = cJSON_GetObjectItemCaseSensitive(t, "matches");
    const cJSON *m;
    cJSON_ArrayForEach(m, matches) {
        const char *mw = json_string(m, "winner");
        g_string_append_printf(txt, "R%d #%d: %s vs %s [%s]%s%s\n",
                               (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(m, "round")),
                               (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(m, "slot")) + 1,
                               json_string(m, "white"), json_string(m, "black"),
                               i18n_tourney_status(json_string(m, "status")),
                               *mw ? " -> " : "", mw);
    }
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(ut.t_bracket_view)),
                             txt->str, -1);
    g_string_free(txt, TRUE);
}

/**
 * @brief Xây dựng giao diện tab Khách xem UDP (nửa trái) và Giải đấu Knockout (nửa phải).
 *
 * @return Widget gốc của tab Tournament/Spectator.
 */
GtkWidget *ui_build_tournament_panel(void) {
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);

    /* Nửa trái: Khách xem UDP (Spectator). */
    GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_hexpand(left, TRUE);
    gtk_widget_add_css_class(left, "panel");
    gtk_box_append(GTK_BOX(root), left);

    GtkWidget *lhdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    ut.lbl_spec = ui_label(tr(T_HDR_SPECTATOR));
    gtk_widget_set_hexpand(ut.lbl_spec, TRUE);
    ut.rooms_refresh = gtk_button_new_with_label(tr(T_BTN_REFRESH_ROOMS));
    ut.watch_leave = gtk_button_new_with_label(tr(T_BTN_LEAVE_WATCH));
    g_signal_connect(ut.rooms_refresh, "clicked", G_CALLBACK(on_refresh_rooms), NULL);
    g_signal_connect(ut.watch_leave, "clicked", G_CALLBACK(on_watch_leave), NULL);
    gtk_box_append(GTK_BOX(lhdr), ut.lbl_spec);
    gtk_box_append(GTK_BOX(lhdr), ut.rooms_refresh);
    gtk_box_append(GTK_BOX(lhdr), ut.watch_leave);
    gtk_box_append(GTK_BOX(left), lhdr);

    ut.rooms_list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(ut.rooms_list), GTK_SELECTION_SINGLE);
    g_signal_connect(ut.rooms_list, "row-selected", G_CALLBACK(on_room_selected), NULL);
    GtkWidget *rscroll = gtk_scrolled_window_new();
    gtk_widget_set_size_request(rscroll, -1, 95);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(rscroll), ut.rooms_list);
    gtk_box_append(GTK_BOX(left), rscroll);

    ut.watch_info = ui_label(tr(T_WATCH_SELECT));
    gtk_box_append(GTK_BOX(left), ut.watch_info);

    GtkWidget *aspect = gtk_aspect_frame_new(0.5f, 0.5f, 1.0f, FALSE);
    gtk_widget_set_vexpand(aspect, TRUE);
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
    gtk_aspect_frame_set_child(GTK_ASPECT_FRAME(aspect), grid);
    for (int k = 0; k < 64; k++) {
        GtkWidget *b = gtk_button_new();
        ut.spec_squares[k] = b;
        gtk_widget_add_css_class(b, "mini-square");
        gtk_widget_add_css_class(b, (k / 8 + k % 8) % 2 ? "dark" : "light");
        gtk_widget_set_sensitive(b, FALSE);
        gtk_grid_attach(GTK_GRID(grid), b, k % 8, k / 8, 1, 1);
    }
    gtk_box_append(GTK_BOX(left), aspect);
    render_spectator_board("rnbqkbnrpppppppp................................PPPPPPPPRNBQKBNR");

    ut.spec_chat_view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(ut.spec_chat_view), FALSE);
    GtkWidget *cscroll = gtk_scrolled_window_new();
    ut.spec_chat_scroll = cscroll;
    gtk_widget_set_size_request(cscroll, -1, 85);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(cscroll), ut.spec_chat_view);
    gtk_box_append(GTK_BOX(left), cscroll);

    GtkWidget *crow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    ut.spec_chat_row = crow;
    ut.spec_chat_entry = ui_entry("", 160);
    gtk_entry_set_placeholder_text(GTK_ENTRY(ut.spec_chat_entry), tr(T_PH_SPEC_CHAT));
    gtk_widget_set_hexpand(ut.spec_chat_entry, TRUE);
    ut.spec_chat_send = gtk_button_new_with_label(tr(T_BTN_SEND));
    g_signal_connect(ut.spec_chat_send, "clicked", G_CALLBACK(on_send_spec_chat), NULL);
    g_signal_connect(ut.spec_chat_entry, "activate", G_CALLBACK(on_send_spec_chat), NULL);
    gtk_box_append(GTK_BOX(crow), ut.spec_chat_entry);
    gtk_box_append(GTK_BOX(crow), ut.spec_chat_send);
    gtk_box_append(GTK_BOX(left), crow);

    /* Nửa phải: Giải đấu Knockout 4/8 người. */
    GtkWidget *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_size_request(right, 470, -1);
    gtk_widget_add_css_class(right, "panel");
    gtk_box_append(GTK_BOX(root), right);

    ut.lbl_tourney = ui_label(tr(T_HDR_TOURNEY));
    gtk_box_append(GTK_BOX(right), ut.lbl_tourney);
    GtkWidget *form = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    ut.t_name = ui_entry("Mini Cup", 110);
    gtk_widget_set_hexpand(ut.t_name, TRUE);
    const char *sizes[] = {tr(T_T_SIZE_4), tr(T_T_SIZE_8), NULL};
    ut.t_size = gtk_drop_down_new_from_strings(sizes);
    ut.t_tc = i18n_time_control_dropdown();
    ut.t_fill_ai = gtk_check_button_new_with_label(tr(T_BTN_FILL_AI));
    gtk_check_button_set_active(GTK_CHECK_BUTTON(ut.t_fill_ai), TRUE);
    ut.t_create_btn = gtk_button_new_with_label(tr(T_BTN_CREATE));
    gtk_widget_add_css_class(ut.t_create_btn, "primary");
    g_signal_connect(ut.t_create_btn, "clicked", G_CALLBACK(on_t_create), NULL);
    gtk_box_append(GTK_BOX(form), ut.t_name);
    gtk_box_append(GTK_BOX(form), ut.t_size);
    gtk_box_append(GTK_BOX(form), ut.t_tc);
    gtk_box_append(GTK_BOX(form), ut.t_fill_ai);
    gtk_box_append(GTK_BOX(form), ut.t_create_btn);
    gtk_box_append(GTK_BOX(right), form);

    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    ut.t_refresh_btn = gtk_button_new_with_label(tr(T_BTN_LIST));
    ut.t_join_btn = gtk_button_new_with_label(tr(T_BTN_JOIN));
    ut.t_leave_btn = gtk_button_new_with_label(tr(T_BTN_LEAVE));
    ut.t_start_btn = gtk_button_new_with_label(tr(T_BTN_START));
    g_signal_connect(ut.t_refresh_btn, "clicked", G_CALLBACK(on_t_refresh), NULL);
    g_signal_connect(ut.t_join_btn, "clicked", G_CALLBACK(on_t_action), "TOURNAMENT_JOIN");
    g_signal_connect(ut.t_leave_btn, "clicked", G_CALLBACK(on_t_action), "TOURNAMENT_LEAVE");
    g_signal_connect(ut.t_start_btn, "clicked", G_CALLBACK(on_t_action), "TOURNAMENT_START");
    gtk_box_append(GTK_BOX(actions), ut.t_refresh_btn);
    gtk_box_append(GTK_BOX(actions), ut.t_join_btn);
    gtk_box_append(GTK_BOX(actions), ut.t_leave_btn);
    gtk_box_append(GTK_BOX(actions), ut.t_start_btn);
    gtk_box_append(GTK_BOX(right), actions);

    ut.t_list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(ut.t_list), GTK_SELECTION_SINGLE);
    g_signal_connect(ut.t_list, "row-selected", G_CALLBACK(on_t_row_selected), NULL);
    GtkWidget *tl_scroll = gtk_scrolled_window_new();
    gtk_widget_set_size_request(tl_scroll, -1, 105);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(tl_scroll), ut.t_list);
    gtk_box_append(GTK_BOX(right), tl_scroll);

    ut.t_summary = ui_label(tr(T_T_NONE_SELECTED));
    gtk_box_append(GTK_BOX(right), ut.t_summary);

    ut.t_bracket_view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(ut.t_bracket_view), FALSE);
    GtkWidget *bscroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(bscroll, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(bscroll), ut.t_bracket_view);
    gtk_box_append(GTK_BOX(right), bscroll);

    set_tourney_buttons_enabled(FALSE);
    return root;
}

/**
 * @brief Dựng lại danh sách phòng đang thi đấu có thể xem trực tiếp từ mảng JSON.
 *
 * @param arr Mảng JSON danh sách phòng từ bản tin ROOMS_LIST (có thể NULL).
 */
static void render_rooms_rows(const cJSON *arr) {
    if (!ut.rooms_list) return;
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(ut.rooms_list))) {
        gtk_list_box_remove(GTK_LIST_BOX(ut.rooms_list), child);
    }
    if (!arr) return;
    const cJSON *rm;
    cJSON_ArrayForEach(rm, arr) {
        int rid = (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(rm, "room_id"));
        char line[160];
        g_snprintf(line, sizeof(line), tr(T_ROOM_LINE_FMT),
                   rid, json_string(rm, "white"), json_string(rm, "black"),
                   i18n_mode(json_string(rm, "mode")), json_string(rm, "time_control"),
                   (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(rm, "ply")),
                   (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(rm, "spectators_count")));
        GtkWidget *row = gtk_list_box_row_new();
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), ui_label(line));
        g_object_set_data(G_OBJECT(row), "watch-room-id", GINT_TO_POINTER(rid));
        gtk_list_box_append(GTK_LIST_BOX(ut.rooms_list), row);
    }
}

/**
 * @brief Dựng lại danh sách các giải đấu hiện có từ mảng JSON.
 *
 * @param arr Mảng JSON từ bản tin TOURNAMENT_LIST_DATA (có thể NULL).
 */
static void render_tourney_rows(const cJSON *arr) {
    if (!ut.t_list) return;
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(ut.t_list))) {
        gtk_list_box_remove(GTK_LIST_BOX(ut.t_list), child);
    }
    if (!arr) return;
    const cJSON *t;
    cJSON_ArrayForEach(t, arr) {
        int tid = (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(t, "tournament_id"));
        const cJSON *pl = cJSON_GetObjectItemCaseSensitive(t, "players");
        char line[160];
        g_snprintf(line, sizeof(line), "#%d %s · %s · %d/%d · %s",
                   tid, json_string(t, "name"), i18n_tourney_status(json_string(t, "status")),
                   cJSON_GetArraySize(pl),
                   (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(t, "max_players")),
                   json_string(t, "time_control"));
        GtkWidget *row = gtk_list_box_row_new();
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), ui_label(line));
        g_object_set_data(G_OBJECT(row), "tid", GINT_TO_POINTER(tid));
        gtk_list_box_append(GTK_LIST_BOX(ut.t_list), row);
    }
}

/**
 * @brief Cập nhật nhãn trạng thái xem UDP (mới vào xem, đang phát trực tiếp hoặc đã kết thúc) từ cache.
 */
static void render_watch_info_from_cache(void) {
    if (!ut.watch_info) return;
    if (ut.watched_room_id <= 0 || !ut.cached_watch_state) {
        gtk_label_set_text(GTK_LABEL(ut.watch_info), tr(T_WATCH_SELECT));
        return;
    }
    const cJSON *msg = ut.cached_watch_state;
    char info[192];
    if (!strcmp(json_string(msg, "type"), "WATCH_OK")) {
        const cJSON *st = cJSON_GetObjectItemCaseSensitive(msg, "state");
        g_snprintf(info, sizeof(info), tr(T_WATCH_START_FMT),
                   ut.watched_room_id, ut.watch_white, ut.watch_black,
                   (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(msg, "udp_port")),
                   i18n_side(json_string(st, "turn")));
    } else {
        const char *res = json_string(msg, "result");
        if (*res) {
            g_snprintf(info, sizeof(info), tr(T_WATCH_END_FMT),
                       ut.watched_room_id, ut.watch_white, ut.watch_black,
                       res, i18n_reason(json_string(msg, "reason")));
        } else {
            g_snprintf(info, sizeof(info), tr(T_WATCH_LIVE_FMT),
                       ut.watched_room_id,
                       (unsigned)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(msg, "seq")),
                       ut.watch_white, ut.watch_black, i18n_side(json_string(msg, "turn")),
                       (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(msg, "spectators_count")),
                       (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(msg, "eval_cp")));
        }
    }
    gtk_label_set_text(GTK_LABEL(ut.watch_info), info);
}

/**
 * @brief Cập nhật lại toàn bộ nhãn, dropdown và danh sách đã lưu đệm khi người dùng đổi ngôn ngữ.
 */
void ui_tournament_apply_lang(void) {
    if (ut.lbl_spec) gtk_label_set_text(GTK_LABEL(ut.lbl_spec), tr(T_HDR_SPECTATOR));
    if (ut.rooms_refresh) gtk_button_set_label(GTK_BUTTON(ut.rooms_refresh), tr(T_BTN_REFRESH_ROOMS));
    if (ut.watch_leave) gtk_button_set_label(GTK_BUTTON(ut.watch_leave), tr(T_BTN_LEAVE_WATCH));
    if (ut.spec_chat_entry) gtk_entry_set_placeholder_text(GTK_ENTRY(ut.spec_chat_entry), tr(T_PH_SPEC_CHAT));
    if (ut.spec_chat_send) gtk_button_set_label(GTK_BUTTON(ut.spec_chat_send), tr(T_BTN_SEND));

    if (ut.lbl_tourney) gtk_label_set_text(GTK_LABEL(ut.lbl_tourney), tr(T_HDR_TOURNEY));
    const char *sizes[] = {tr(T_T_SIZE_4), tr(T_T_SIZE_8), NULL};
    i18n_dropdown_set_strings(ut.t_size, sizes);
    i18n_time_control_apply_lang(ut.t_tc);
    if (ut.t_fill_ai) gtk_check_button_set_label(GTK_CHECK_BUTTON(ut.t_fill_ai), tr(T_BTN_FILL_AI));
    if (ut.t_create_btn) gtk_button_set_label(GTK_BUTTON(ut.t_create_btn), tr(T_BTN_CREATE));
    if (ut.t_refresh_btn) gtk_button_set_label(GTK_BUTTON(ut.t_refresh_btn), tr(T_BTN_LIST));
    if (ut.t_join_btn) gtk_button_set_label(GTK_BUTTON(ut.t_join_btn), tr(T_BTN_JOIN));
    if (ut.t_leave_btn) gtk_button_set_label(GTK_BUTTON(ut.t_leave_btn), tr(T_BTN_LEAVE));
    if (ut.t_start_btn) gtk_button_set_label(GTK_BUTTON(ut.t_start_btn), tr(T_BTN_START));

    render_watch_info_from_cache();
    render_rooms_rows(ut.cached_rooms);
    render_tourney_rows(ut.cached_tourneys);
    render_tournament_bracket(ut.cached_t_state);
}

/**
 * @brief Phân phối và xử lý các bản tin sự kiện mạng của tab Khách xem UDP và Giải đấu.
 *
 * @param type Chuỗi loại bản tin (ví dụ "ROOMS_LIST", "WATCH_OK", "UDP_STATE", "TOURNAMENT_STATE").
 * @param msg Đối tượng JSON bản tin nhận từ server.
 */
void ui_tournament_handle_event(const char *type, const cJSON *msg) {
    if (!strcmp(type, "WELCOME") || !strcmp(type, "AUTH_OK")) {
        set_tourney_buttons_enabled(TRUE);
        return;
    }
    if (!strcmp(type, "DISCONNECTED")) {
        ut.watched_room_id = 0;
        ut.watch_ended = FALSE;
        set_tourney_buttons_enabled(FALSE);
        return;
    }
    if (!strcmp(type, "ROOMS_LIST")) {
        if (ut.cached_rooms) cJSON_Delete(ut.cached_rooms);
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(msg, "rooms");
        ut.cached_rooms = arr ? cJSON_Duplicate(arr, 1) : NULL;
        render_rooms_rows(ut.cached_rooms);
        return;
    }
    if (!strcmp(type, "WATCH_OK")) {
        ut.watched_room_id = (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(msg, "room_id"));
        ut.watch_ended = FALSE;
        const cJSON *st = cJSON_GetObjectItemCaseSensitive(msg, "state");
        g_strlcpy(ut.watch_white, json_string(st, "white"), sizeof(ut.watch_white));
        g_strlcpy(ut.watch_black, json_string(st, "black"), sizeof(ut.watch_black));
        render_spectator_board(json_string(st, "board"));
        if (ut.cached_watch_state) cJSON_Delete(ut.cached_watch_state);
        ut.cached_watch_state = cJSON_Duplicate(msg, 1);
        render_watch_info_from_cache();
        gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(ut.spec_chat_view)), "", -1);
        set_tourney_buttons_enabled(app.connected);
        return;
    }
    if (!strcmp(type, "UDP_STATE")) {
        render_spectator_board(json_string(msg, "board"));
        if (ut.cached_watch_state) cJSON_Delete(ut.cached_watch_state);
        ut.cached_watch_state = cJSON_Duplicate(msg, 1);
        render_watch_info_from_cache();
        if (json_string(msg, "result")[0] != '\0') {
            ut.watch_ended = TRUE;
            set_tourney_buttons_enabled(app.connected);
        }
        return;
    }
    if (!strcmp(type, "CHAT_MSG") && !strcmp(json_string(msg, "channel"), "spectator")) {
        char line[600];
        g_snprintf(line, sizeof(line), "[%s]: %s\n",
                   json_string(msg, "from"), json_string(msg, "text"));
        ui_append_text_view(ut.spec_chat_view, line);
        return;
    }
    if (!strcmp(type, "TOURNAMENT_LIST_DATA")) {
        if (ut.cached_tourneys) cJSON_Delete(ut.cached_tourneys);
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(msg, "tournaments");
        ut.cached_tourneys = arr ? cJSON_Duplicate(arr, 1) : NULL;
        render_tourney_rows(ut.cached_tourneys);
        return;
    }
    if (!strcmp(type, "TOURNAMENT_STATE")) {
        if (ut.cached_t_state) cJSON_Delete(ut.cached_t_state);
        ut.cached_t_state = cJSON_Duplicate(msg, 1);
        render_tournament_bracket(ut.cached_t_state);
    }
}
