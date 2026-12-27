/*
 * client/ui_board.c - Giao diện bàn cờ 8x8, đồng hồ, thanh đánh giá, lịch sử nước đi, chat & điều khiển
 *
 * Người phụ trách: Nguyễn Sĩ Lộc
 * Mục đích: dựng khu vực chơi cờ chính trên GTK 4 và hiển thị phản hồi trực quan từ server.
 * Nguyên tắc: client không tự phán quyết nước đi hợp lệ; chỉ gửi lệnh MOVE và cập nhật giao diện
 *             hoàn toàn theo STATE / LEGAL_MOVES_LIST / HINT_RESULT đã được server xác nhận.
 * Luồng xử lý chính:
 *   - Bước 1: Tạo lưới 64 ô cờ, lớp phủ animation Cairo/Pango, đồng hồ, thanh eval và cột chat/lịch sử.
 *   - Bước 2: Người dùng chọn quân -> gửi LEGAL_MOVES -> chọn ô đích -> gửi MOVE (kèm ký tự phong cấp).
 *   - Bước 3: Server phản hồi STATE -> xếp hàng animation trượt quân, vẽ lại bàn cờ và đồng bộ đồng hồ.
 */

#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ANIM_QUEUE_CAP 8      /* Số bước hoạt ảnh trượt quân tối đa giữ trong hàng đợi vòng */
#define ANIM_SLIDE_US  220000 /* Thời lượng trượt một quân cờ tính bằng micro-giây (220 ms) */

/* Một bước hoạt ảnh trượt quân cờ từ ô nguồn tới ô đích. */
typedef struct {
    char prev_board[65]; /* Thế cờ trước nước đi (64 ô + '\0') */
    char next_board[65]; /* Thế cờ sau nước đi (64 ô + '\0') */
    int from_sq;         /* Chỉ số ô xuất phát (0..63, a8 = 0) */
    int to_sq;           /* Chỉ số ô đích (0..63) */
    char piece;          /* Ký tự quân cờ đang di chuyển theo chuẩn FEN */
    gint64 delay_us;     /* Độ trễ trước khi bắt đầu trượt (micro-giây) */
    gint64 duration_us;  /* Thời lượng thực hiện bước trượt (micro-giây) */
} AnimStep;

/* Trạng thái hàng đợi hoạt ảnh và timer vẽ lớp phủ Cairo. */
static struct {
    GtkWidget *layer;        /* GtkDrawingArea trong suốt phủ lên lưới bàn cờ */
    AnimStep q[ANIM_QUEUE_CAP]; /* Hàng đợi vòng các bước hoạt ảnh chờ phát */
    int head;                /* Vị trí bước đang phát ở đầu hàng đợi */
    int count;               /* Số bước hiện có trong hàng đợi */
    gboolean active;         /* TRUE khi có chuỗi hoạt ảnh đang chạy */
    gboolean in_slide;       /* TRUE khi đã qua delay và quân đang trượt */
    gint64 step_start_us;    /* Mốc thời gian monotonic lúc bắt đầu bước hiện tại */
    guint timer_id;          /* ID timer GLib 16 ms (~60 FPS), 0 nếu đã dừng */
} anim;

/* Cờ và tham chiếu widget nội bộ phục vụ cập nhật nhanh và đổi ngôn ngữ. */
static gboolean board_check_active = FALSE;
static GString *move_log_buf = NULL;
static GtkWidget *lbl_promote = NULL, *lbl_moves = NULL, *lbl_chat = NULL;
static GtkWidget *chat_scroll = NULL, *chat_row = NULL;

/**
 * @brief Chuyển ký tự quân cờ theo chuẩn FEN sang ký hiệu Unicode để hiển thị trên bàn cờ.
 *
 * @param p Ký tự quân cờ (chữ hoa là Trắng, chữ thường là Đen).
 * @return Chuỗi ký hiệu Unicode tương ứng, hoặc chuỗi rỗng nếu ô trống/không hợp lệ.
 */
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

/**
 * @brief Giải mã phần bố cục quân cờ của chuỗi FEN thành mảng 64 ô phẳng.
 *
 * @param fen Chuỗi FEN đầy đủ hoặc chỉ phần bố cục bàn cờ.
 * @param out Mảng đầu ra 64 byte (a8 ở chỉ số 0, ô trống ký hiệu '.').
 */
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

/**
 * @brief Nối thêm một dòng văn bản vào cuối GtkTextView.
 *
 * @param tv Con trỏ widget GtkTextView cần ghi (bỏ qua nếu NULL).
 * @param line Chuỗi văn bản cần chèn vào cuối bộ đệm.
 */
void ui_append_text_view(GtkWidget *tv, const char *line) {
    if (!tv) return;
    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(buf, &end);
    gtk_text_buffer_insert(buf, &end, line, -1);
}

/**
 * @brief Định dạng thời gian còn lại (mili-giây) thành chuỗi đồng hồ dễ đọc.
 *
 * Khi còn dưới 10 giây sẽ hiển thị thêm phần thập phân giây để người chơi dễ căn nước cờ.
 *
 * @param ms Thời gian còn lại tính bằng mili-giây.
 * @param timed TRUE nếu ván cờ có giới hạn thời gian.
 * @param out Bộ đệm chuỗi đầu ra.
 * @param cap Kích thước bộ đệm đầu ra.
 */
static void format_clock_ms(gint64 ms, gboolean timed, char *out, size_t cap) {
    if (!timed) {
        g_snprintf(out, cap, "%s", tr(T_UNTIMED));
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

/**
 * @brief Cập nhật nội dung và trạng thái nổi bật (clock-active) của hai đồng hồ trên/dưới.
 *
 * Đồng hồ bên đang tới lượt được trừ nội suy theo thời gian monotonic kể từ lần đồng bộ
 * STATE gần nhất để hiển thị mượt mà giữa các gói tin mạng.
 */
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
        g_snprintf(top_txt, sizeof(top_txt), "%s  ·  %s", tr(T_SIDE_WHITE), w_str);
        g_snprintf(bot_txt, sizeof(bot_txt), "%s (%s)  ·  %s", tr(T_SIDE_BLACK), tr(T_YOU), b_str);
    } else {
        g_snprintf(top_txt, sizeof(top_txt), "%s  ·  %s", tr(T_SIDE_BLACK), b_str);
        g_snprintf(bot_txt, sizeof(bot_txt), "%s (%s)  ·  %s", tr(T_SIDE_WHITE), tr(T_YOU), w_str);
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

/**
 * @brief Cập nhật trạng thái hiển thị (visible) và tương tác (sensitive) của các nút
 *        và khu vực chat theo chế độ chơi (PvP / AI / sau ván).
 *
 * Chỉ hiển thị các nút hợp lệ với ngữ cảnh:
 *   - Gợi ý (Hint): chỉ xuất hiện khi đang chơi chế độ vs_ai.
 *   - Hòa / Chat: ẩn trong chế độ vs_ai.
 *   - Đấu lại (Rematch): chỉ xuất hiện sau khi ván PvP kết thúc.
 */
void ui_board_update_controls(void) {
    gboolean in_game = app.connected && app.playing;
    gboolean is_ai = (strcmp(app.mode, "vs_ai") == 0);
    gboolean is_pvp_like = !is_ai;
    gboolean finished_pvp = app.connected && !app.playing && app.rematch_room_id > 0 && is_pvp_like;
    gboolean has_game = app.connected && (app.room > 0 || app.rematch_room_id > 0);
    gboolean my_turn = !strcmp(app.turn, app.my_side ? "black" : "white");

    if (lbl_promote) {
        gtk_widget_set_visible(lbl_promote, in_game);
        gtk_widget_set_sensitive(lbl_promote, in_game);
    }
    if (app.promotion) {
        gtk_widget_set_visible(app.promotion, in_game);
        gtk_widget_set_sensitive(app.promotion, in_game);
    }
    if (app.resign) {
        gtk_widget_set_visible(app.resign, in_game);
        gtk_widget_set_sensitive(app.resign, in_game);
    }
    if (app.draw_btn) {
        gboolean show_draw = in_game && is_pvp_like;
        gtk_widget_set_visible(app.draw_btn, show_draw);
        gtk_widget_set_sensitive(app.draw_btn, show_draw && !app.game_paused);
    }
    if (app.pause_btn) {
        gboolean show_pause = in_game && !app.game_paused;
        gtk_widget_set_visible(app.pause_btn, show_pause);
        gtk_widget_set_sensitive(app.pause_btn, show_pause);
    }
    if (app.resume_game_btn) {
        gboolean show_resume = in_game && app.game_paused;
        gtk_widget_set_visible(app.resume_game_btn, show_resume);
        gtk_widget_set_sensitive(app.resume_game_btn, show_resume);
    }
    if (app.hint_btn) {
        gboolean show_hint = in_game && is_ai;
        gtk_widget_set_visible(app.hint_btn, show_hint);
        gtk_widget_set_sensitive(app.hint_btn, show_hint && !app.game_paused && my_turn);
    }
    if (app.rematch_btn) {
        gtk_widget_set_visible(app.rematch_btn, finished_pvp);
        gtk_widget_set_sensitive(app.rematch_btn, finished_pvp);
    }
    if (app.pgn_btn) {
        gtk_widget_set_visible(app.pgn_btn, has_game);
        gtk_widget_set_sensitive(app.pgn_btn, has_game);
    }

    gboolean show_chat_log = (in_game && is_pvp_like) || finished_pvp;
    gboolean show_chat_input = in_game && is_pvp_like;
    if (lbl_chat) gtk_widget_set_visible(lbl_chat, show_chat_log);
    if (chat_scroll) gtk_widget_set_visible(chat_scroll, show_chat_log);
    if (chat_row) gtk_widget_set_visible(chat_row, show_chat_input);
    if (app.chat_send) gtk_widget_set_sensitive(app.chat_send, show_chat_input);
    if (app.chat_entry) gtk_widget_set_sensitive(app.chat_entry, show_chat_input);

    /* Quy đổi điểm centipawn về [0.04, 0.96] để thanh đánh giá không bao giờ biến mất hẳn. */
    if (app.eval_bar && app.eval_label) {
        double frac = 0.5 + (double)app.last_eval_cp / 1600.0;
        if (frac < 0.04) frac = 0.04;
        if (frac > 0.96) frac = 0.96;
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(app.eval_bar), frac);

        char eval_txt[32];
        if (abs(app.last_eval_cp) > 20000) {
            g_snprintf(eval_txt, sizeof(eval_txt), tr(T_EVAL_MATE_FMT), app.last_eval_cp > 0 ? "+" : "-");
        } else {
            g_snprintf(eval_txt, sizeof(eval_txt), tr(T_EVAL_NUM_FMT), (double)app.last_eval_cp / 100.0);
        }
        gtk_label_set_text(GTK_LABEL(app.eval_label), eval_txt);
    }
}

/**
 * @brief Xóa trắng bộ đệm nội bộ và khung hiển thị lịch sử nước đi khi bắt đầu ván mới.
 */
void ui_board_reset_moves(void) {
    if (!move_log_buf) move_log_buf = g_string_new("");
    g_string_truncate(move_log_buf, 0);
    if (app.move_log) {
        gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(app.move_log)), "", -1);
    }
}

/**
 * @brief Ghi nối một nước đi UCI vào danh sách theo định dạng cặp nước (1. e2e4 e7e5).
 *
 * @param ply Số thứ tự nửa nước đi (bắt đầu từ 1; lẻ là Trắng, chẵn là Đen).
 * @param uci Chuỗi nước đi theo chuẩn UCI.
 */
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

/**
 * @brief Nối một tin nhắn chat trong trận vào khung chat bàn cờ.
 *
 * @param from Tên người gửi.
 * @param text Nội dung tin nhắn.
 */
void ui_board_append_chat(const char *from, const char *text) {
    char line[600];
    g_snprintf(line, sizeof(line), "[%s]: %s\n", from, text);
    ui_append_text_view(app.chat_view, line);
}

/**
 * @brief Callback sao chép nội dung PGN vào clipboard của hệ thống.
 *
 * @param button Nút bấm kích hoạt sự kiện.
 * @param data Chuỗi PGN được đính kèm vòng đời theo cửa sổ hộp thoại.
 */
static void on_copy_pgn(GtkButton *button, gpointer data) {
    (void)button;
    const char *pgn = (const char *)data;
    GdkClipboard *cb = gtk_widget_get_clipboard(app.window);
    if (cb && pgn) gdk_clipboard_set_text(cb, pgn);
    client_set_status(tr(T_ST_PGN_COPIED));
}

/**
 * @brief Callback đóng cửa sổ hộp thoại phụ (PGN, xác nhận xin thua).
 *
 * @param button Nút đóng/hủy được nhấn.
 * @param dialog Con trỏ GtkWindow cần hủy.
 */
static void on_close_dialog(GtkButton *button, gpointer dialog) {
    (void)button;
    gtk_window_destroy(GTK_WINDOW(dialog));
}

/**
 * @brief Mở hộp thoại hiển thị biên bản PGN kèm nút sao chép vào clipboard.
 *
 * @param pgn Chuỗi PGN đầy đủ nhận từ server.
 */
void ui_board_show_pgn_dialog(const char *pgn) {
    GtkWidget *dialog = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(dialog), tr(T_DLG_PGN_TITLE));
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
    GtkWidget *copy_btn = gtk_button_new_with_label(tr(T_BTN_COPY_PGN));
    GtkWidget *close_btn = gtk_button_new_with_label(tr(T_BTN_CLOSE));
    gtk_widget_add_css_class(copy_btn, "primary");
    gtk_box_append(GTK_BOX(actions), copy_btn);
    gtk_box_append(GTK_BOX(actions), close_btn);
    gtk_box_append(GTK_BOX(box), actions);

    /* Gắn bản sao PGN vào đối tượng dialog để GLib tự giải phóng khi cửa sổ bị đóng. */
    g_object_set_data_full(G_OBJECT(dialog), "pgn-copy", g_strdup(pgn), g_free);
    g_signal_connect(copy_btn, "clicked", G_CALLBACK(on_copy_pgn),
                     g_object_get_data(G_OBJECT(dialog), "pgn-copy"));
    g_signal_connect(close_btn, "clicked", G_CALLBACK(on_close_dialog), dialog);
    gtk_window_present(GTK_WINDOW(dialog));
}

/**
 * @brief Đặt cờ báo hiệu Vua đang bị chiếu để tô viền cảnh báo khi vẽ bàn cờ.
 *
 * @param in_check TRUE nếu bên tới lượt đang bị chiếu.
 */
void ui_board_set_check_flag(gboolean in_check) {
    board_check_active = in_check;
}

/**
 * @brief Hàm vẽ lớp phủ hoạt ảnh bằng Cairo + Pango cho quân cờ đang trượt trên bàn cờ.
 *
 * @param area Vùng vẽ lớp phủ hoạt ảnh.
 * @param cr Ngữ cảnh vẽ Cairo.
 * @param width Chiều rộng vùng vẽ (pixel).
 * @param height Chiều cao vùng vẽ (pixel).
 * @param data Dữ liệu người dùng (không dùng).
 */
static void draw_anim_layer(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer data) {
    (void)data;
    if (!anim.active || !anim.in_slide || anim.count <= 0 || width <= 0 || height <= 0) return;

    const AnimStep *st = &anim.q[anim.head];
    gint64 elapsed = g_get_monotonic_time() - anim.step_start_us;
    if (elapsed < st->delay_us) return;

    double t = (st->duration_us > 0)
                   ? (double)(elapsed - st->delay_us) / (double)st->duration_us
                   : 1.0;
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;

    /* Đường cong ease-out bậc 3 giúp quân cờ khởi hành nhanh và hạ cánh êm ái. */
    double inv = 1.0 - t;
    double ease = 1.0 - inv * inv * inv;

    int view_from = (app.my_side == 1) ? (63 - st->from_sq) : st->from_sq;
    int view_to = (app.my_side == 1) ? (63 - st->to_sq) : st->to_sq;
    double cell_w = (double)width / 8.0;
    double cell_h = (double)height / 8.0;
    double x0 = (double)(view_from % 8) * cell_w;
    double y0 = (double)(view_from / 8) * cell_h;
    double x1 = (double)(view_to % 8) * cell_w;
    double y1 = (double)(view_to / 8) * cell_h;
    double x = x0 + (x1 - x0) * ease;
    double y = y0 + (y1 - y0) * ease;

    const char *sym = ui_piece_symbol(st->piece);
    if (!*sym) return;

    PangoLayout *layout = gtk_widget_create_pango_layout(GTK_WIDGET(area), sym);
    PangoFontDescription *desc = pango_font_description_new();
    pango_font_description_set_family(desc, "sans-serif");
    double font_px = cell_h * 0.56;
    if (font_px < 18.0) font_px = 18.0;
    pango_font_description_set_absolute_size(desc, font_px * PANGO_SCALE);
    pango_layout_set_font_description(layout, desc);
    pango_font_description_free(desc);

    int lw = 0, lh = 0;
    pango_layout_get_pixel_size(layout, &lw, &lh);
    double px = x + (cell_w - (double)lw) * 0.5;
    double py = y + (cell_h - (double)lh) * 0.5;

    /* Đổ bóng nhẹ phía dưới để quân đang bay tách biệt rõ khỏi mặt bàn cờ. */
    cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.28);
    cairo_move_to(cr, px + 2.0, py + 3.0);
    pango_cairo_show_layout(cr, layout);

    cairo_set_source_rgb(cr, 0.09, 0.11, 0.15);
    cairo_move_to(cr, px, py);
    pango_cairo_show_layout(cr, layout);
    g_object_unref(layout);
}

/**
 * @brief Timer cập nhật từng khung hình hoạt ảnh trượt quân (~60 FPS).
 *
 * Tự động chuyển sang bước kế tiếp trong hàng đợi khi bước hiện tại hoàn tất, và hủy
 * timer ngay khi hàng đợi rỗng hoặc cửa sổ đang đóng.
 *
 * @param data Dữ liệu người dùng (không dùng).
 * @return G_SOURCE_CONTINUE để giữ timer chạy, G_SOURCE_REMOVE để dừng.
 */
static gboolean on_anim_tick(gpointer data) {
    (void)data;
    if (app.closing || !anim.active || anim.count <= 0) {
        anim.timer_id = 0;
        anim.active = FALSE;
        anim.in_slide = FALSE;
        return G_SOURCE_REMOVE;
    }

    const AnimStep *st = &anim.q[anim.head];
    gint64 elapsed = g_get_monotonic_time() - anim.step_start_us;
    if (!anim.in_slide && elapsed >= st->delay_us) {
        anim.in_slide = TRUE;
        ui_render_board();
    }

    if (elapsed >= st->delay_us + st->duration_us) {
        anim.head = (anim.head + 1) % ANIM_QUEUE_CAP;
        anim.count--;
        if (anim.count > 0) {
            anim.step_start_us = g_get_monotonic_time();
            anim.in_slide = (anim.q[anim.head].delay_us <= 0);
            ui_render_board();
            if (anim.layer) gtk_widget_queue_draw(anim.layer);
            return G_SOURCE_CONTINUE;
        }
        anim.active = FALSE;
        anim.in_slide = FALSE;
        anim.timer_id = 0;
        ui_render_board();
        if (anim.layer) gtk_widget_queue_draw(anim.layer);
        return G_SOURCE_REMOVE;
    }

    if (anim.in_slide && anim.layer) gtk_widget_queue_draw(anim.layer);
    return G_SOURCE_CONTINUE;
}

/**
 * @brief Hủy timer và làm sạch toàn bộ hàng đợi hoạt ảnh hiện tại.
 */
void ui_board_clear_anim(void) {
    if (anim.timer_id) {
        g_source_remove(anim.timer_id);
        anim.timer_id = 0;
    }
    anim.head = 0;
    anim.count = 0;
    anim.active = FALSE;
    anim.in_slide = FALSE;
    if (anim.layer) gtk_widget_queue_draw(anim.layer);
}

/**
 * @brief Đưa một bước hoạt ảnh trượt quân vào hàng đợi vòng và khởi động timer nếu chưa chạy.
 *
 * @param prev_board Thế cờ trước nước đi (65 byte).
 * @param next_board Thế cờ sau nước đi (65 byte).
 * @param from_sq Chỉ số ô nguồn (0..63).
 * @param to_sq Chỉ số ô đích (0..63).
 * @param delay_ms Độ trễ trước khi bắt đầu trượt (mili-giây, hữu ích cho nước đi liên tiếp).
 */
void ui_board_queue_move_anim(const char *prev_board, const char *next_board,
                              int from_sq, int to_sq, int delay_ms) {
    if (!anim.layer || !prev_board || !next_board) return;
    if (from_sq < 0 || from_sq >= 64 || to_sq < 0 || to_sq >= 64) return;

    char piece = (prev_board[from_sq] != '.') ? prev_board[from_sq] : next_board[to_sq];
    if (piece == '.') return;

    if (anim.count >= ANIM_QUEUE_CAP) ui_board_clear_anim();
    int tail = (anim.head + anim.count) % ANIM_QUEUE_CAP;
    AnimStep *st = &anim.q[tail];
    memcpy(st->prev_board, prev_board, 65);
    memcpy(st->next_board, next_board, 65);
    st->from_sq = from_sq;
    st->to_sq = to_sq;
    st->piece = piece;
    st->delay_us = (delay_ms > 0) ? (gint64)delay_ms * 1000 : 0;
    st->duration_us = ANIM_SLIDE_US;
    anim.count++;

    if (!anim.active) {
        anim.active = TRUE;
        anim.step_start_us = g_get_monotonic_time();
        anim.in_slide = (st->delay_us <= 0);
        if (!anim.timer_id) anim.timer_id = g_timeout_add(16, on_anim_tick, NULL);
    }
}

/**
 * @brief Vẽ lại toàn bộ 64 nút ô cờ kèm các lớp CSS trạng thái (chọn, nước vừa đi, chiếu, gợi ý).
 *
 * Khi hoạt ảnh đang trượt, ẩn quân tại ô đích trên lưới nút để tránh hiện tượng vẽ đè
 * hai bản quân cờ cùng lúc (một bản tĩnh, một bản đang trượt trên lớp phủ Cairo).
 */
void ui_render_board(void) {
    char check_king = (!strcmp(app.turn, "black")) ? 'k' : 'K';
    const char *disp_board = app.board;
    int hide_sq = -1;
    int hl_from = app.last_from_sq;
    int hl_to = app.last_to_sq;
    gboolean show_check = board_check_active;

    if (anim.active && anim.count > 0) {
        const AnimStep *st = &anim.q[anim.head];
        disp_board = anim.in_slide ? st->next_board : st->prev_board;
        if (anim.in_slide) {
            hide_sq = st->to_sq;
            hl_from = st->from_sq;
            hl_to = st->to_sq;
        }
        /* Giữ chữ Vua không nhấp nháy đỏ quá sớm trước khi quân cuối cùng hạ cánh. */
        if (anim.count > 1) show_check = FALSE;
    }

    for (int view = 0; view < 64; view++) {
        int square = (app.my_side == 1) ? (63 - view) : view;
        GtkWidget *button = app.squares[view];
        const char *sym = (square == hide_sq) ? "" : ui_piece_symbol(disp_board[square]);
        gtk_button_set_label(GTK_BUTTON(button), sym);

        char tooltip[16];
        g_snprintf(tooltip, sizeof(tooltip), "%c%c", 'a' + square % 8, '8' - square / 8);
        gtk_widget_set_tooltip_text(button, tooltip);

        if (square == app.selected) gtk_widget_add_css_class(button, "selected");
        else gtk_widget_remove_css_class(button, "selected");

        if ((app.playing || anim.active) && (square == hl_from || square == hl_to)) {
            gtk_widget_add_css_class(button, "last-move");
        } else {
            gtk_widget_remove_css_class(button, "last-move");
        }

        if (app.playing && show_check && disp_board[square] == check_king) {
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

/**
 * @brief Callback xử lý thao tác nhấn một ô trên bàn cờ.
 *
 * Luồng xử lý:
 *   - Bước 1: Kiểm tra trạng thái ván (đã kết nối, không tạm dừng, đúng lượt của mình).
 *   - Bước 2: Nếu nhấn quân mình -> chọn ô và gửi LEGAL_MOVES để server trả danh sách ô đích.
 *   - Bước 3: Nếu nhấn ô đích sau khi đã chọn quân -> ghép chuỗi UCI (kèm ký tự phong cấp),
 *             gửi MOVE lên server và xóa trạng thái chọn cục bộ.
 *
 * @param button Nút ô cờ được nhấn.
 * @param user Chỉ số ô theo góc nhìn hiện tại (view 0..63).
 */
static void on_square(GtkButton *button, gpointer user) {
    (void)button;
    int view = GPOINTER_TO_INT(user);
    int square = (app.my_side == 1) ? (63 - view) : view;
    if (!app.playing || !app.connected) return;
    if (app.game_paused) {
        client_set_status(tr(T_ST_PAUSED_WAIT));
        return;
    }
    if (strcmp(app.turn, app.my_side ? "black" : "white")) {
        client_set_status(tr(T_ST_WAIT_OPP));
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
        client_set_status(tr(T_ST_PICK_PIECE));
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
    ui_board_clear_anim();
    ui_render_board();
    client_set_status(tr(T_ST_MOVE_SENT));
}

/**
 * @brief Callback xác nhận xin thua sau khi người chơi đồng ý trong hộp thoại.
 *
 * @param button Nút xác nhận xin thua.
 * @param dialog Hộp thoại xác nhận cần đóng sau khi gửi lệnh.
 */
static void resign_confirm(GtkButton *button, gpointer dialog) {
    (void)button;
    if (app.playing) {
        cJSON *j = client_command("RESIGN");
        cJSON_AddNumberToObject(j, "room_id", app.room);
        client_send_command(j);
    }
    gtk_window_destroy(GTK_WINDOW(dialog));
}

/**
 * @brief Mở hộp thoại modal xác nhận xin thua để tránh thao tác bấm nhầm.
 *
 * @param button Nút Xin thua trên thanh điều khiển.
 * @param data Dữ liệu người dùng (không dùng).
 */
static void on_resign(GtkButton *button, gpointer data) {
    (void)button;
    (void)data;
    GtkWidget *dialog = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(dialog), tr(T_DLG_RESIGN_TITLE));
    gtk_window_set_transient_for(GTK_WINDOW(dialog), GTK_WINDOW(app.window));
    gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog), TRUE);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_margin_top(box, 24);
    gtk_widget_set_margin_bottom(box, 24);
    gtk_widget_set_margin_start(box, 24);
    gtk_widget_set_margin_end(box, 24);
    gtk_window_set_child(GTK_WINDOW(dialog), box);
    gtk_box_append(GTK_BOX(box), gtk_label_new(tr(T_DLG_RESIGN_MSG)));

    GtkWidget *yes = gtk_button_new_with_label(tr(T_BTN_RESIGN));
    GtkWidget *no = gtk_button_new_with_label(tr(T_BTN_CANCEL));
    gtk_box_append(GTK_BOX(box), no);
    gtk_box_append(GTK_BOX(box), yes);
    g_signal_connect(yes, "clicked", G_CALLBACK(resign_confirm), dialog);
    g_signal_connect(no, "clicked", G_CALLBACK(on_close_dialog), dialog);
    gtk_window_present(GTK_WINDOW(dialog));
}

/**
 * @brief Callback gửi các lệnh phòng đơn giản (cầu hòa, tạm dừng, tiếp tục, đấu lại, gợi ý).
 *
 * @param button Nút điều khiển được nhấn.
 * @param data Tên lệnh giao thức (ví dụ "DRAW_OFFER", "REMATCH_REQ").
 */
static void on_room_simple_cmd(GtkButton *button, gpointer data) {
    (void)button;
    const char *cmd = (const char *)data;
    int target_room = (!strcmp(cmd, "REMATCH_REQ")) ? app.rematch_room_id : app.room;
    if (target_room <= 0) return;
    cJSON *j = client_command(cmd);
    cJSON_AddNumberToObject(j, "room_id", target_room);
    client_send_command(j);
}

/**
 * @brief Callback yêu cầu server xuất biên bản PGN cho ván đang chơi hoặc ván vừa kết thúc.
 *
 * @param button Nút xuất PGN.
 * @param data Dữ liệu người dùng (không dùng).
 */
static void on_export_pgn(GtkButton *button, gpointer data) {
    (void)button;
    (void)data;
    int gid = (app.room > 0) ? app.room : app.rematch_room_id;
    if (gid <= 0) return;
    cJSON *j = client_command("EXPORT_PGN");
    cJSON_AddNumberToObject(j, "game_id", gid);
    client_send_command(j);
}

/**
 * @brief Callback phản hồi (Đồng ý / Từ chối) banner lời mời Hòa, Tạm dừng hoặc Đấu lại.
 *
 * @param button Nút Đồng ý hoặc Từ chối trên banner.
 * @param data Giá trị nguyên khác 0 nếu đồng ý, 0 nếu từ chối.
 */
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
    if (app.queued_offer_kind != 0) {
        app.offer_kind = app.queued_offer_kind;
        app.offer_room_id = app.queued_offer_room_id;
        app.queued_offer_kind = 0;
        app.queued_offer_room_id = 0;
        gtk_label_set_text(GTK_LABEL(app.offer_label), app.queued_offer_text);
        app.queued_offer_text[0] = '\0';
        gtk_widget_set_visible(app.offer_banner, TRUE);
    } else {
        app.offer_kind = 0;
        gtk_widget_set_visible(app.offer_banner, FALSE);
    }
}

/**
 * @brief Callback gửi tin nhắn chat trong trận lên kênh "match".
 *
 * @param widget Nút Gửi hoặc ô nhập liệu (sự kiện activate khi nhấn Enter).
 * @param data Dữ liệu người dùng (không dùng).
 */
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

/**
 * @brief Xây dựng toàn bộ panel chơi cờ gồm bàn cờ 8x8, lớp phủ animation, đồng hồ,
 *        thanh công cụ, banner lời mời, lịch sử nước đi và chat trong trận.
 *
 * @return Widget gốc của panel bàn cờ để gắn vào cửa sổ chính.
 */
GtkWidget *ui_build_board_panel(void) {
    GtkWidget *main_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    gtk_widget_set_hexpand(main_row, TRUE);

    /* Cột trái: Đồng hồ trên + Bàn cờ + Đồng hồ dưới + Điều khiển + Banner lời mời. */
    GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_hexpand(left, TRUE);
    gtk_box_append(GTK_BOX(main_row), left);

    GtkWidget *top_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    app.info = ui_label(tr(T_INFO_INITIAL));
    gtk_widget_set_hexpand(app.info, TRUE);
    app.clock_top = gtk_label_new(tr(T_CLOCK_OPP_UNTIMED));
    gtk_widget_add_css_class(app.clock_top, "clock-pill");
    gtk_box_append(GTK_BOX(top_bar), app.info);
    gtk_box_append(GTK_BOX(top_bar), app.clock_top);
    gtk_box_append(GTK_BOX(left), top_bar);

    GtkWidget *aspect = gtk_aspect_frame_new(0.5f, 0.5f, 1.0f, FALSE);
    gtk_widget_set_vexpand(aspect, TRUE);
    gtk_widget_set_hexpand(aspect, TRUE);
    gtk_box_append(GTK_BOX(left), aspect);

    GtkWidget *overlay = gtk_overlay_new();
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
    gtk_overlay_set_child(GTK_OVERLAY(overlay), grid);

    /* Tắt bắt sự kiện chuột trên lớp phủ hoạt ảnh để người chơi click xuyên xuống các ô cờ. */
    anim.layer = gtk_drawing_area_new();
    gtk_widget_set_can_target(anim.layer, FALSE);
    gtk_widget_set_hexpand(anim.layer, TRUE);
    gtk_widget_set_vexpand(anim.layer, TRUE);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(anim.layer), draw_anim_layer, NULL, NULL);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), anim.layer);
    gtk_aspect_frame_set_child(GTK_ASPECT_FRAME(aspect), overlay);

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
    app.clock_bottom = gtk_label_new(tr(T_CLOCK_YOU_UNTIMED));
    gtk_widget_add_css_class(app.clock_bottom, "clock-pill");
    app.eval_label = gtk_label_new("");
    app.eval_bar = gtk_progress_bar_new();
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(app.eval_bar), 0.5);
    gtk_widget_set_hexpand(app.eval_bar, TRUE);
    gtk_box_append(GTK_BOX(bot_bar), app.clock_bottom);
    gtk_box_append(GTK_BOX(bot_bar), app.eval_bar);
    gtk_box_append(GTK_BOX(bot_bar), app.eval_label);
    gtk_box_append(GTK_BOX(left), bot_bar);

    GtkWidget *controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(left), controls);
    lbl_promote = gtk_label_new(tr(T_LBL_PROMOTE));
    gtk_box_append(GTK_BOX(controls), lbl_promote);
    const char *choices[] = {tr(T_PROMO_Q), tr(T_PROMO_R), tr(T_PROMO_B), tr(T_PROMO_N), NULL};
    app.promotion = gtk_drop_down_new_from_strings(choices);
    gtk_box_append(GTK_BOX(controls), app.promotion);

    app.resign = gtk_button_new_with_label(tr(T_BTN_RESIGN));
    app.draw_btn = gtk_button_new_with_label(tr(T_BTN_DRAW));
    app.pause_btn = gtk_button_new_with_label(tr(T_BTN_PAUSE));
    app.resume_game_btn = gtk_button_new_with_label(tr(T_BTN_RESUME_GAME));
    app.rematch_btn = gtk_button_new_with_label(tr(T_BTN_REMATCH));
    app.hint_btn = gtk_button_new_with_label(tr(T_BTN_HINT));
    app.pgn_btn = gtk_button_new_with_label(tr(T_BTN_PGN));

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

    /* Banner xác nhận khi đối thủ mời Hòa / Tạm dừng / Đấu lại. */
    app.offer_banner = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(app.offer_banner, "panel");
    app.offer_label = ui_label("");
    gtk_widget_set_hexpand(app.offer_label, TRUE);
    app.offer_yes = gtk_button_new_with_label(tr(T_BTN_ACCEPT));
    app.offer_no = gtk_button_new_with_label(tr(T_BTN_DECLINE));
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

    /* Cột giữa hẹp: Lịch sử nước đi & Match Chat. */
    GtkWidget *mid = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_size_request(mid, 210, -1);
    gtk_widget_add_css_class(mid, "panel");
    gtk_box_append(GTK_BOX(main_row), mid);

    lbl_moves = ui_label(tr(T_HDR_MOVES));
    gtk_box_append(GTK_BOX(mid), lbl_moves);
    app.move_log = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(app.move_log), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(app.move_log), GTK_WRAP_WORD);
    GtkWidget *mscroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(mscroll, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(mscroll), app.move_log);
    gtk_box_append(GTK_BOX(mid), mscroll);

    lbl_chat = ui_label(tr(T_HDR_MATCH_CHAT));
    gtk_box_append(GTK_BOX(mid), lbl_chat);
    app.chat_view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(app.chat_view), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(app.chat_view), GTK_WRAP_WORD_CHAR);
    GtkWidget *cscroll = gtk_scrolled_window_new();
    chat_scroll = cscroll;
    gtk_widget_set_vexpand(cscroll, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(cscroll), app.chat_view);
    gtk_box_append(GTK_BOX(mid), cscroll);

    chat_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    app.chat_entry = ui_entry("", 120);
    gtk_entry_set_placeholder_text(GTK_ENTRY(app.chat_entry), tr(T_PH_CHAT));
    gtk_widget_set_hexpand(app.chat_entry, TRUE);
    app.chat_send = gtk_button_new_with_label(tr(T_BTN_SEND));
    gtk_widget_set_sensitive(app.chat_entry, FALSE);
    gtk_widget_set_sensitive(app.chat_send, FALSE);
    g_signal_connect(app.chat_send, "clicked", G_CALLBACK(on_send_chat), NULL);
    g_signal_connect(app.chat_entry, "activate", G_CALLBACK(on_send_chat), NULL);
    gtk_box_append(GTK_BOX(chat_row), app.chat_entry);
    gtk_box_append(GTK_BOX(chat_row), app.chat_send);
    gtk_box_append(GTK_BOX(mid), chat_row);

    ui_board_update_controls();
    return main_row;
}

/**
 * @brief Cập nhật toàn bộ nhãn, placeholder và lựa chọn dropdown trên panel bàn cờ khi đổi ngôn ngữ.
 */
void ui_board_apply_lang(void) {
    if (lbl_promote) gtk_label_set_text(GTK_LABEL(lbl_promote), tr(T_LBL_PROMOTE));
    const char *choices[] = {tr(T_PROMO_Q), tr(T_PROMO_R), tr(T_PROMO_B), tr(T_PROMO_N), NULL};
    i18n_dropdown_set_strings(app.promotion, choices);

    if (app.resign) gtk_button_set_label(GTK_BUTTON(app.resign), tr(T_BTN_RESIGN));
    if (app.draw_btn) gtk_button_set_label(GTK_BUTTON(app.draw_btn), tr(T_BTN_DRAW));
    if (app.pause_btn) gtk_button_set_label(GTK_BUTTON(app.pause_btn), tr(T_BTN_PAUSE));
    if (app.resume_game_btn) gtk_button_set_label(GTK_BUTTON(app.resume_game_btn), tr(T_BTN_RESUME_GAME));
    if (app.rematch_btn) gtk_button_set_label(GTK_BUTTON(app.rematch_btn), tr(T_BTN_REMATCH));
    if (app.hint_btn) gtk_button_set_label(GTK_BUTTON(app.hint_btn), tr(T_BTN_HINT));
    if (app.pgn_btn) gtk_button_set_label(GTK_BUTTON(app.pgn_btn), tr(T_BTN_PGN));
    if (app.offer_yes) gtk_button_set_label(GTK_BUTTON(app.offer_yes), tr(T_BTN_ACCEPT));
    if (app.offer_no) gtk_button_set_label(GTK_BUTTON(app.offer_no), tr(T_BTN_DECLINE));
    if (lbl_moves) gtk_label_set_text(GTK_LABEL(lbl_moves), tr(T_HDR_MOVES));
    if (lbl_chat) gtk_label_set_text(GTK_LABEL(lbl_chat), tr(T_HDR_MATCH_CHAT));
    if (app.chat_entry) gtk_entry_set_placeholder_text(GTK_ENTRY(app.chat_entry), tr(T_PH_CHAT));
    if (app.chat_send) gtk_button_set_label(GTK_BUTTON(app.chat_send), tr(T_BTN_SEND));

    if (app.info) {
        if (app.playing && app.white_player[0]) {
            char info[256];
            g_snprintf(info, sizeof(info), tr(T_BOARD_INFO_FMT),
                       app.white_player, app.black_player,
                       i18n_mode(app.mode[0] ? app.mode : "pvp"),
                       (!app.time_control[0] || !strcmp(app.time_control, "untimed"))
                           ? tr(T_UNTIMED) : app.time_control,
                       app.my_side ? tr(T_SIDE_BLACK) : tr(T_SIDE_WHITE),
                       i18n_side(app.turn),
                       app.in_check ? tr(T_TAG_CHECK) : "",
                       app.game_paused ? tr(T_TAG_PAUSED) : "");
            gtk_label_set_text(GTK_LABEL(app.info), info);
        } else {
            gtk_label_set_text(GTK_LABEL(app.info), tr(T_INFO_INITIAL));
        }
    }
    ui_board_update_clocks();
    ui_board_update_controls();
}
