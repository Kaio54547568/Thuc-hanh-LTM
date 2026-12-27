/*
 * client/ui_replay.c - Giao diện Hồ sơ, Biểu đồ Elo, BXH, Lịch sử & Phát lại ván cờ
 *
 * Người phụ trách: Nguyễn Sĩ Lộc
 * Mục đích: cung cấp tab tra cứu thống kê người chơi, xếp hạng và xem lại biên bản từng nước đi.
 * Chức năng & Luồng xử lý chính:
 *   - Bước 1 (PROFILE / PROFILE_DATA): hiển thị Elo, W/L/D và vẽ biểu đồ biến động Elo bằng Cairo.
 *   - Bước 2 (LEADERBOARD / LEADERBOARD_DATA): bảng xếp hạng Top người chơi theo Elo; click để tra nhanh.
 *   - Bước 3 (HISTORY / HISTORY_DATA): danh sách ván đấu phân trang theo page/limit; click để tải Replay.
 *   - Bước 4 (REPLAY / REPLAY_DATA): phát lại từng nước đi (|<, <, Auto-play, >, >|) & xuất PGN.
 */

#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REPLAY_MAX_FRAMES 513 /* Số khung hình tối đa (1 thế cờ đầu + tối đa 512 nửa nước) */

/* Một khung hình bàn cờ tại một nửa nước đi (ply) trong trình phát lại Replay. */
typedef struct {
    char board[64]; /* Bố cục 64 ô cờ sau nước đi (không kèm '\0') */
    char san[16];   /* Ký hiệu nước đi dạng SAN (ví dụ "Nf3") */
    char uci[8];    /* Ký hiệu nước đi dạng UCI dự phòng khi thiếu SAN */
    int eval_cp;    /* Điểm đánh giá vị trí tính bằng centipawn */
} ReplayFrame;

/* Trạng thái toàn bộ tab Hồ sơ / BXH / Lịch sử / Replay. */
static struct {
    GtkWidget *lbl_profile, *lbl_lb, *lbl_history;
    GtkWidget *prof_entry, *prof_btn, *prof_summary, *elo_chart;
    GtkWidget *lb_btn, *lb_list;
    GtkWidget *hist_user, *hist_load_btn, *hist_prev_btn, *hist_next_btn, *hist_page_lbl, *hist_list;
    GtkWidget *rep_squares[64], *rep_info, *rep_first, *rep_prev, *rep_play, *rep_next, *rep_last, *rep_pgn;
    int elo_values[32];                /* Chuỗi tối đa 32 mốc Elo để vẽ biểu đồ đường */
    int elo_count;                     /* Số điểm Elo hợp lệ hiện có */
    int hist_page;                     /* Trang lịch sử đang xem (bắt đầu từ 1) */
    int game_id;                       /* Mã ván đang tải trong trình Replay */
    int total_frames;                  /* Tổng số khung hình của ván hiện tại */
    int cursor;                        /* Chỉ số khung hình đang hiển thị (0..total_frames-1) */
    gboolean auto_playing, has_prof;   /* Cờ tự động phát & cờ đã có dữ liệu hồ sơ */
    guint auto_timer_id;               /* ID timer GLib tự chuyển nước đi (750 ms) */
    ReplayFrame frames[REPLAY_MAX_FRAMES]; /* Bộ đệm toàn bộ khung hình ván cờ */
    char white[25], black[25], result[16], reason[32];
    char prof_name[25];
    int prof_elo, prof_wins, prof_losses, prof_draws;
    cJSON *cached_history;             /* Bản sao JSON danh sách lịch sử để dịch lại khi đổi ngôn ngữ */
} rp;

/**
 * @brief Hiển thị khung hình Replay hiện tại (rp.cursor) lên bàn cờ nhỏ và nhãn thông tin.
 */
static void render_replay_frame(void) {
    if (rp.total_frames <= 0) {
        char start_b[65];
        memcpy(start_b, "rnbqkbnrpppppppp................................PPPPPPPPRNBQKBNR", 65);
        for (int sq = 0; sq < 64; sq++) {
            gtk_button_set_label(GTK_BUTTON(rp.rep_squares[sq]), ui_piece_symbol(start_b[sq]));
        }
        gtk_label_set_text(GTK_LABEL(rp.rep_info), tr(T_REP_EMPTY));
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
        g_snprintf(info, sizeof(info), tr(T_REP_START_FMT),
                   rp.game_id, rp.white, rp.black, rp.result,
                   i18n_reason(rp.reason), rp.total_frames - 1);
    } else {
        const char *lbl = f->san[0] ? f->san : f->uci;
        g_snprintf(info, sizeof(info), tr(T_REP_PLY_FMT),
                   rp.game_id, rp.white, rp.black, rp.cursor,
                   rp.total_frames - 1, lbl, f->eval_cp);
    }
    gtk_label_set_text(GTK_LABEL(rp.rep_info), info);
}

/**
 * @brief Dừng chế độ tự động phát Replay, hủy timer GLib và cập nhật lại nhãn nút Play.
 */
static void stop_autoplay(void) {
    rp.auto_playing = FALSE;
    if (rp.auto_timer_id) {
        g_source_remove(rp.auto_timer_id);
        rp.auto_timer_id = 0;
    }
    if (rp.rep_play) gtk_button_set_label(GTK_BUTTON(rp.rep_play), tr(T_BTN_PLAY));
}

/**
 * @brief Timer tự động tiến thêm một nước đi mỗi 750 ms khi đang bật Auto-play.
 *
 * @param data Dữ liệu người dùng (không dùng).
 * @return G_SOURCE_CONTINUE nếu còn nước kế tiếp, G_SOURCE_REMOVE khi hết ván hoặc đóng app.
 */
static gboolean on_autoplay_tick(gpointer data) {
    (void)data;
    if (app.closing || !rp.auto_playing || rp.total_frames <= 1) {
        rp.auto_timer_id = 0;
        rp.auto_playing = FALSE;
        if (rp.rep_play) gtk_button_set_label(GTK_BUTTON(rp.rep_play), tr(T_BTN_PLAY));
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

/**
 * @brief Vẽ biểu đồ đường biến động Elo bằng Cairo (đường tham chiếu giữa, đường nối và điểm mốc).
 *
 * @param area Vùng vẽ biểu đồ Elo.
 * @param cr Ngữ cảnh vẽ Cairo.
 * @param width Chiều rộng vùng vẽ (pixel).
 * @param height Chiều cao vùng vẽ (pixel).
 * @param data Dữ liệu người dùng (không dùng).
 */
static void draw_elo_chart(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer data) {
    (void)area;
    (void)data;
    cairo_set_source_rgb(cr, 0.086, 0.11, 0.16);
    cairo_paint(cr);

    if (rp.elo_count <= 0) {
        cairo_set_source_rgb(cr, 0.65, 0.70, 0.78);
        cairo_move_to(cr, 12.0, (double)height / 2.0);
        cairo_show_text(cr, tr(T_CHART_EMPTY));
        return;
    }

    int min_e = rp.elo_values[0], max_e = rp.elo_values[0];
    for (int k = 1; k < rp.elo_count; k++) {
        if (rp.elo_values[k] < min_e) min_e = rp.elo_values[k];
        if (rp.elo_values[k] > max_e) max_e = rp.elo_values[k];
    }
    /* Mở rộng biên khi mọi mốc bằng nhau để tránh phép chia cho 0 khi chuẩn hóa trục Y. */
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

/**
 * @brief Callback gửi lệnh PROFILE để tra cứu hồ sơ người chơi nhập trong ô hoặc chính mình.
 *
 * @param btn Nút Tra cứu.
 * @param data Dữ liệu người dùng (không dùng).
 */
static void on_lookup_profile(GtkButton *btn, gpointer data) {
    (void)btn;
    (void)data;
    const char *u = gtk_editable_get_text(GTK_EDITABLE(rp.prof_entry));
    cJSON *req = client_command("PROFILE");
    cJSON_AddStringToObject(req, "username", (u && *u) ? u : app.username);
    client_send_command(req);
}

/**
 * @brief Callback gửi lệnh LEADERBOARD lấy Top 20 người chơi có Elo cao nhất.
 *
 * @param btn Nút Làm mới BXH.
 * @param data Dữ liệu người dùng (không dùng).
 */
static void on_refresh_leaderboard(GtkButton *btn, gpointer data) {
    (void)btn;
    (void)data;
    cJSON *req = client_command("LEADERBOARD");
    cJSON_AddNumberToObject(req, "limit", 20);
    client_send_command(req);
}

/**
 * @brief Gửi lệnh HISTORY để tải một trang danh sách ván đấu (10 ván/trang).
 *
 * @param page Số trang cần tải (tự ép về tối thiểu 1).
 */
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
    g_snprintf(ptxt, sizeof(ptxt), tr(T_PAGE_FMT), rp.hist_page);
    gtk_label_set_text(GTK_LABEL(rp.hist_page_lbl), ptxt);
}

/**
 * @brief Callback cho các nút Tải lại lịch sử (0), Trang trước (-1) và Trang sau (+1).
 *
 * @param btn Nút phân trang được nhấn.
 * @param data Độ dịch trang đóng gói qua GINT_TO_POINTER (0 để quay về trang 1).
 */
static void on_hist_load(GtkButton *btn, gpointer data) {
    (void)btn;
    request_history_page(GPOINTER_TO_INT(data) == 0 ? 1 : (rp.hist_page + GPOINTER_TO_INT(data)));
}

/**
 * @brief Callback tải nhanh hồ sơ và trang 1 lịch sử khi chọn một người chơi trên BXH.
 *
 * @param box GtkListBox bảng xếp hạng.
 * @param row Dòng người chơi vừa được chọn.
 * @param data Dữ liệu người dùng (không dùng).
 */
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

/**
 * @brief Callback gửi lệnh REPLAY để tải toàn bộ nước đi của ván vừa chọn trong lịch sử.
 *
 * @param box GtkListBox danh sách lịch sử ván đấu.
 * @param row Dòng ván đấu vừa được chọn.
 * @param data Dữ liệu người dùng (không dùng).
 */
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

/**
 * @brief Callback điều hướng khung hình Replay thủ công (về đầu, lùi 1, tiến 1, tới cuối).
 *
 * @param btn Nút điều khiển (|<, <, >, >|).
 * @param data Mã thao tác: -2 (đầu), -1 (lùi), 1 (tiến), 2 (cuối).
 */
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

/**
 * @brief Callback bật/tắt tự động phát từng nước đi trong trình Replay.
 *
 * @param btn Nút Phát / Tạm dừng.
 * @param data Dữ liệu người dùng (không dùng).
 */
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
    gtk_button_set_label(GTK_BUTTON(rp.rep_play), tr(T_BTN_PAUSE_REP));
    rp.auto_timer_id = g_timeout_add(750, on_autoplay_tick, NULL);
}

/**
 * @brief Callback yêu cầu server xuất biên bản PGN của ván đang mở trong Replay.
 *
 * @param btn Nút Xuất PGN.
 * @param data Dữ liệu người dùng (không dùng).
 */
static void on_replay_export_pgn(GtkButton *btn, gpointer data) {
    (void)btn;
    (void)data;
    if (rp.game_id <= 0) return;
    cJSON *req = client_command("EXPORT_PGN");
    cJSON_AddNumberToObject(req, "game_id", rp.game_id);
    client_send_command(req);
}

/**
 * @brief Bật/tắt các nút trong tab Hồ sơ/BXH/Replay theo trạng thái kết nối và dữ liệu đang tải.
 *
 * @param online TRUE khi client đang kết nối tới server.
 */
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

/**
 * @brief Xây dựng toàn bộ giao diện tab Hồ sơ, Biểu đồ Elo, BXH, Lịch sử và trình phát lại Replay.
 *
 * @return Widget gốc của tab Replay.
 */
GtkWidget *ui_build_replay_panel(void) {
    rp.hist_page = 1;
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);

    /* Nửa trái: Hồ sơ, biểu đồ Elo & Bảng xếp hạng. */
    GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_size_request(left, 440, -1);
    gtk_widget_add_css_class(left, "panel");
    gtk_box_append(GTK_BOX(root), left);

    rp.lbl_profile = ui_label(tr(T_HDR_PROFILE));
    gtk_box_append(GTK_BOX(left), rp.lbl_profile);
    GtkWidget *prow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    rp.prof_entry = ui_entry("", 160);
    gtk_entry_set_placeholder_text(GTK_ENTRY(rp.prof_entry), tr(T_PH_PROF_USER));
    gtk_widget_set_hexpand(rp.prof_entry, TRUE);
    rp.prof_btn = gtk_button_new_with_label(tr(T_BTN_LOOKUP));
    gtk_widget_add_css_class(rp.prof_btn, "primary");
    g_signal_connect(rp.prof_btn, "clicked", G_CALLBACK(on_lookup_profile), NULL);
    gtk_box_append(GTK_BOX(prow), rp.prof_entry);
    gtk_box_append(GTK_BOX(prow), rp.prof_btn);
    gtk_box_append(GTK_BOX(left), prow);

    rp.prof_summary = ui_label(tr(T_PROF_EMPTY));
    gtk_box_append(GTK_BOX(left), rp.prof_summary);

    rp.elo_chart = gtk_drawing_area_new();
    gtk_widget_set_size_request(rp.elo_chart, -1, 130);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(rp.elo_chart), draw_elo_chart, NULL, NULL);
    gtk_box_append(GTK_BOX(left), rp.elo_chart);

    GtkWidget *lb_hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    rp.lbl_lb = ui_label(tr(T_HDR_LEADERBOARD));
    gtk_widget_set_hexpand(rp.lbl_lb, TRUE);
    rp.lb_btn = gtk_button_new_with_label(tr(T_BTN_REFRESH_TOP));
    g_signal_connect(rp.lb_btn, "clicked", G_CALLBACK(on_refresh_leaderboard), NULL);
    gtk_box_append(GTK_BOX(lb_hdr), rp.lbl_lb);
    gtk_box_append(GTK_BOX(lb_hdr), rp.lb_btn);
    gtk_box_append(GTK_BOX(left), lb_hdr);

    rp.lb_list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(rp.lb_list), GTK_SELECTION_SINGLE);
    g_signal_connect(rp.lb_list, "row-selected", G_CALLBACK(on_lb_row_selected), NULL);
    GtkWidget *lb_scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(lb_scroll, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(lb_scroll), rp.lb_list);
    gtk_box_append(GTK_BOX(left), lb_scroll);

    /* Nửa phải: Lịch sử ván đấu & Trình phát lại Replay. */
    GtkWidget *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_hexpand(right, TRUE);
    gtk_widget_add_css_class(right, "panel");
    rp.lbl_history = ui_label(tr(T_HDR_HISTORY));
    gtk_box_append(GTK_BOX(right), rp.lbl_history);

    GtkWidget *hrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    rp.hist_user = ui_entry("", 140);
    gtk_entry_set_placeholder_text(GTK_ENTRY(rp.hist_user), tr(T_PH_HIST_USER));
    gtk_widget_set_hexpand(rp.hist_user, TRUE);
    rp.hist_load_btn = gtk_button_new_with_label(tr(T_BTN_LOAD_HIST));
    rp.hist_prev_btn = gtk_button_new_with_label("<");
    char pinit[32];
    g_snprintf(pinit, sizeof(pinit), tr(T_PAGE_FMT), 1);
    rp.hist_page_lbl = gtk_label_new(pinit);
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

    rp.rep_info = ui_label(tr(T_REP_EMPTY));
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
    rp.rep_play = gtk_button_new_with_label(tr(T_BTN_PLAY));
    rp.rep_next = gtk_button_new_with_label(">");
    rp.rep_last = gtk_button_new_with_label(">|");
    rp.rep_pgn = gtk_button_new_with_label(tr(T_BTN_EXPORT_PGN));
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

/**
 * @brief Dựng lại danh sách các dòng ván đấu trong lịch sử từ mảng JSON đã nhận.
 *
 * @param arr Mảng JSON các ván đấu (có thể NULL).
 */
static void render_history_rows(const cJSON *arr) {
    if (!rp.hist_list) return;
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(rp.hist_list))) {
        gtk_list_box_remove(GTK_LIST_BOX(rp.hist_list), child);
    }
    if (!arr) return;
    const cJSON *g;
    cJSON_ArrayForEach(g, arr) {
        int gid = (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(g, "game_id"));
        char line[160];
        g_snprintf(line, sizeof(line), "#%d · %s vs %s · %s (%s) · %s/%s",
                   gid, json_string(g, "white"), json_string(g, "black"),
                   json_string(g, "result"), i18n_reason(json_string(g, "reason")),
                   i18n_mode(json_string(g, "mode")), json_string(g, "time_control"));
        GtkWidget *row = gtk_list_box_row_new();
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), ui_label(line));
        g_object_set_data(G_OBJECT(row), "game-id", GINT_TO_POINTER(gid));
        gtk_list_box_append(GTK_LIST_BOX(rp.hist_list), row);
    }
}

/**
 * @brief Cập nhật nhãn tóm tắt hồ sơ (tên, Elo, thắng-thua-hòa) từ dữ liệu đã lưu trong rp.
 */
static void render_profile_summary(void) {
    if (!rp.prof_summary) return;
    if (!rp.has_prof) {
        gtk_label_set_text(GTK_LABEL(rp.prof_summary), tr(T_PROF_EMPTY));
        return;
    }
    char sum[160];
    g_snprintf(sum, sizeof(sum), tr(T_PROF_SUM_FMT),
               rp.prof_name, rp.prof_elo, rp.prof_wins, rp.prof_losses, rp.prof_draws);
    gtk_label_set_text(GTK_LABEL(rp.prof_summary), sum);
}

/**
 * @brief Cập nhật lại toàn bộ nhãn, placeholder và nội dung đã cache của tab Replay khi đổi ngôn ngữ.
 */
void ui_replay_apply_lang(void) {
    if (rp.lbl_profile) gtk_label_set_text(GTK_LABEL(rp.lbl_profile), tr(T_HDR_PROFILE));
    if (rp.prof_entry) gtk_entry_set_placeholder_text(GTK_ENTRY(rp.prof_entry), tr(T_PH_PROF_USER));
    if (rp.prof_btn) gtk_button_set_label(GTK_BUTTON(rp.prof_btn), tr(T_BTN_LOOKUP));
    render_profile_summary();
    if (rp.elo_chart) gtk_widget_queue_draw(rp.elo_chart);

    if (rp.lbl_lb) gtk_label_set_text(GTK_LABEL(rp.lbl_lb), tr(T_HDR_LEADERBOARD));
    if (rp.lb_btn) gtk_button_set_label(GTK_BUTTON(rp.lb_btn), tr(T_BTN_REFRESH_TOP));

    if (rp.lbl_history) gtk_label_set_text(GTK_LABEL(rp.lbl_history), tr(T_HDR_HISTORY));
    if (rp.hist_user) gtk_entry_set_placeholder_text(GTK_ENTRY(rp.hist_user), tr(T_PH_HIST_USER));
    if (rp.hist_load_btn) gtk_button_set_label(GTK_BUTTON(rp.hist_load_btn), tr(T_BTN_LOAD_HIST));
    if (rp.hist_page_lbl) {
        char ptxt[32];
        g_snprintf(ptxt, sizeof(ptxt), tr(T_PAGE_FMT), rp.hist_page > 0 ? rp.hist_page : 1);
        gtk_label_set_text(GTK_LABEL(rp.hist_page_lbl), ptxt);
    }
    if (rp.rep_play) {
        gtk_button_set_label(GTK_BUTTON(rp.rep_play),
                             rp.auto_playing ? tr(T_BTN_PAUSE_REP) : tr(T_BTN_PLAY));
    }
    if (rp.rep_pgn) gtk_button_set_label(GTK_BUTTON(rp.rep_pgn), tr(T_BTN_EXPORT_PGN));
    render_history_rows(rp.cached_history);
    render_replay_frame();
}

/**
 * @brief Phân phối và xử lý các bản tin sự kiện mạng liên quan đến Hồ sơ, BXH, Lịch sử và Replay.
 *
 * @param type Chuỗi loại bản tin (ví dụ "PROFILE_DATA", "REPLAY_DATA").
 * @param msg Đối tượng JSON bản tin nhận từ server.
 */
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
        rp.has_prof = TRUE;
        g_strlcpy(rp.prof_name, json_string(msg, "username"), sizeof(rp.prof_name));
        rp.prof_elo = (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(msg, "elo"));
        rp.prof_wins = (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(msg, "wins"));
        rp.prof_losses = (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(msg, "losses"));
        rp.prof_draws = (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(msg, "draws"));
        render_profile_summary();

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
        if (rp.cached_history) cJSON_Delete(rp.cached_history);
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(msg, "games");
        rp.cached_history = arr ? cJSON_Duplicate(arr, 1) : NULL;
        render_history_rows(rp.cached_history);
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
