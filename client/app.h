/*
 * client/app.h - Cấu trúc trạng thái và giao diện dùng chung cho client GTK 4
 *
 * Người phụ trách: Nguyễn Sĩ Lộc
 * Mục đích:
 *   - Khai báo trạng thái toàn cục (App), cấu hình kết nối (Connection) và
 *     danh sách lời mời (ClientInvite) dùng chung giữa các module client.
 *   - Quy định giao diện hàm giữa luồng mạng nền và các thành phần giao diện.
 * Luồng xử lý chính:
 *   - net_worker.c    : sở hữu socket TCP/UDP và 2 GAsyncQueue (incoming, outgoing).
 *   - ui_board.c      : bàn cờ 8x8, đồng hồ, thanh đánh giá, lịch sử nước đi, chat và điều khiển ván.
 *   - ui_lobby.c      : thanh tài khoản/kết nối, sảnh chờ, hàng đợi lời mời, AI và ghép trận.
 *   - ui_replay.c     : màn hình hồ sơ, BXH và phát lại ván đấu (Chặng 8).
 *   - ui_tournament.c : màn hình giải đấu và khách xem UDP (Chặng 8).
 *   - main.c          : cửa sổ chính, CSS, GtkStack, timer 30ms/100ms/5s và GtkApplication.
 */

#ifndef CHESS_CLIENT_APP_H
#define CHESS_CLIENT_APP_H

#include <gtk/gtk.h>
#include "protocol.h"
#include "i18n.h"

#define CLIENT_MAX_INVITES 8 /* Số lời mời đến tối đa giữ trong hàng đợi UI */

/* Thông tin một lời mời đến lưu trong hàng đợi giao diện client. */
typedef struct {
    int active;                /* 1 nếu ô đang chứa lời mời còn hiệu lực */
    int invite_id;             /* Mã định danh lời mời do server cấp */
    int from_elo;              /* Elo hiện tại của người gửi lời mời */
    int queue_pos;             /* Vị trí hiển thị trong hàng đợi lời mời */
    char from[25];             /* Tên tài khoản/khách gửi lời mời */
    char time_control[24];     /* Chế độ thời gian (vd "10+0" hoặc "untimed") */
    char fen[128];             /* Chuỗi FEN tùy chọn nếu thách đấu thế cờ */
} ClientInvite;

/* Trạng thái toàn cục của giao diện và kết nối phía client. */
typedef struct {
    /* Widget cốt lõi giữ nguyên tên để tests/test_gui.c tương thích 100%. */
    GtkWidget *window, *host, *port, *name, *connect, *status, *players, *target, *challenge;
    GtkWidget *invite, *accept, *decline, *info, *result, *resign, *promotion, *squares[64];

    /* Widget mở rộng Chặng 7: Xác thực, Stack, Đồng hồ, Eval, Điều khiển, Chat, Hàng đợi lời mời & AI. */
    GtkWidget *stack, *password, *login_btn, *register_btn, *resume_btn, *disconnect_btn;
    GtkWidget *self_badge, *rtt_label, *lang_btn;
    GtkWidget *clock_top, *clock_bottom, *eval_bar, *eval_label, *move_log;
    GtkWidget *draw_btn, *pause_btn, *resume_game_btn, *rematch_btn, *hint_btn, *pgn_btn;
    GtkWidget *chat_view, *chat_entry, *chat_send;
    GtkWidget *tc_dropdown, *fen_entry, *invites_list;
    GtkWidget *ai_diff, *ai_color, *ai_start_btn, *matchmake_btn;
    GtkWidget *offer_banner, *offer_label, *offer_yes, *offer_no;

    GAsyncQueue *incoming, *outgoing;   /* Hàng đợi JSON giữa network_worker và luồng GTK */
    GThread *worker;                    /* Luồng nền xử lý mạng */
    gint stop;                          /* Cờ dừng worker an toàn (atomic) khi ngắt/thoát */
    gboolean closing, connected, playing, matching;
    int room, selected, my_side;        /* my_side: 0 = Trắng, 1 = Đen (tự động xoay bàn 180 độ) */
    int user_id, my_elo, last_rtt_ms;
    int ply, last_eval_cp, rematch_room_id, pending_invite_id, active_invite_count;
    int last_from_sq, last_to_sq, hint_from_sq, hint_to_sq;
    gint64 white_time_ms, black_time_ms, state_synced_us, ping_sent_ms;
    gboolean timed_game, game_paused, in_check;
    gboolean legal_targets[64];
    int offer_kind;                     /* 0=không có, 1=cầu hòa, 2=xin tạm dừng, 3=mời đấu lại */
    int offer_room_id;
    int queued_offer_kind;              /* Hang doi 1 de nghi thu 2 de khong ghi de banner dang cho */
    int queued_offer_room_id;
    char queued_offer_text[96];

    unsigned request;                   /* Bộ đếm sinh request_id duy nhất cho mỗi lệnh */
    char username[25], session_token[65], board[65], turn[8];
    char white_player[25], black_player[25];
    char mode[16], time_control[24];
    ClientInvite invites[CLIENT_MAX_INVITES];
} App;

extern App app;

/* Cấu hình kết nối truyền vào luồng network_worker. */
typedef struct {
    char host[64];             /* Địa chỉ IPv4 hoặc tên miền server */
    char name[25];             /* Tên hiển thị hoặc tên tài khoản */
    char password[129];        /* Mật khẩu phục vụ LOGIN/REGISTER */
    char session_token[65];    /* Token phiên cũ phục vụ RESUME */
    unsigned short port;       /* Cổng TCP server */
    int auth_mode;             /* 0 = khách (HELLO), 1 = LOGIN, 2 = REGISTER, 3 = RESUME */
} Connection;

/* Tiện ích tạo widget và cập nhật trạng thái giao diện. */

/**
 * @brief Tạo nhãn GTK canh trái và tự động xuống dòng.
 * @param s Chuỗi UTF-8 cần hiển thị trên nhãn.
 * @return Con trỏ widget GtkLabel mới tạo.
 */
GtkWidget *ui_label(const char *s);

/**
 * @brief Tạo ô nhập liệu GTK với nội dung và chiều rộng tối thiểu cho trước.
 * @param text Chuỗi mặc định trong ô nhập liệu.
 * @param width Chiều rộng tối thiểu (pixel).
 * @return Con trỏ widget GtkEntry mới tạo.
 */
GtkWidget *ui_entry(const char *text, int width);

/**
 * @brief Cập nhật chuỗi thông báo trên thanh trạng thái phía dưới cửa sổ.
 * @param s Chuỗi thông báo UTF-8.
 */
void client_set_status(const char *s);

/**
 * @brief Chuyển ký hiệu quân cờ ASCII sang ký tự Unicode tương ứng để hiển thị.
 * @param p Ký tự quân cờ ('P','N','B','R','Q','K', chữ thường cho Đen, '.' cho ô trống).
 * @return Chuỗi UTF-8 biểu diễn quân cờ.
 */
const char *ui_piece_symbol(char p);

/**
 * @brief Chuyển phần vị trí bàn cờ trong chuỗi FEN sang mảng 64 ô tuyến tính.
 * @param fen Chuỗi FEN nguồn.
 * @param out Mảng đích gồm 64 phần tử theo thứ tự từ hàng 8 xuống hàng 1.
 */
void ui_fen_to_board(const char *fen, char out[64]);

/**
 * @brief Nối thêm một dòng văn bản vào cuối widget GtkTextView.
 * @param tv Widget GtkTextView đích.
 * @param line Nội dung dòng cần thêm.
 */
void ui_append_text_view(GtkWidget *tv, const char *line);

/* Giao tiếp với luồng mạng (client/net_worker.c). */

/**
 * @brief Tạo bản tin JSON lệnh kèm mã request_id tự tăng duy nhất.
 * @param type Tên loại bản tin giao thức (vd "PING", "MOVE").
 * @return Đối tượng cJSON mới cấp phát; người gọi phải gửi hoặc giải phóng.
 */
cJSON *client_command(const char *type);

/**
 * @brief Đẩy một bản tin lệnh vào hàng đợi outgoing cho luồng mạng gửi đi.
 * @param j Đối tượng cJSON cần gửi (hàm tiếp nhận quyền sở hữu bộ nhớ).
 */
void client_send_command(cJSON *j);

/**
 * @brief Khởi chạy luồng mạng ở chế độ khách (gửi bắt tay HELLO).
 * @param host Địa chỉ IPv4/hostname của server.
 * @param port Cổng TCP của server.
 * @param name Tên hiển thị của người chơi khách.
 */
void client_start_worker(const char *host, unsigned short port, const char *name);

/**
 * @brief Khởi chạy luồng mạng với chế độ xác thực chỉ định.
 * @param host Địa chỉ IPv4/hostname của server.
 * @param port Cổng TCP của server.
 * @param name Tên tài khoản hoặc tên khách.
 * @param password Mật khẩu (dùng cho LOGIN/REGISTER).
 * @param auth_mode Chế độ bắt tay (0=HELLO, 1=LOGIN, 2=REGISTER, 3=RESUME).
 * @param session_token Token phiên cũ (dùng cho RESUME).
 */
void client_start_auth_worker(const char *host, unsigned short port,
                              const char *name, const char *password,
                              int auth_mode, const char *session_token);

/**
 * @brief Đặt cờ yêu cầu dừng luồng mạng nền một cách an toàn.
 */
void client_request_disconnect(void);

/**
 * @brief Dọn trạng thái phiên và đồng bộ giao diện sau khi mất kết nối.
 * @param detail Mã chi tiết ngắt kết nối (vd "conn_failed", "closed").
 */
void client_on_disconnected(const char *detail);

/* Thành phần bàn cờ (client/ui_board.c). */

/**
 * @brief Dựng khung bàn cờ 8x8, đồng hồ, thanh đánh giá, điều khiển và chat trận.
 * @return Con trỏ widget khung bàn cờ.
 */
GtkWidget *ui_build_board_panel(void);

/**
 * @brief Vẽ lại toàn bộ 64 ô bàn cờ theo trạng thái hiện tại trong app.
 */
void ui_render_board(void);

/**
 * @brief Cập nhật đồng hồ đếm ngược của hai bên dựa trên thời gian đơn điệu.
 */
void ui_board_update_clocks(void);

/**
 * @brief Ghi thêm một nước đi vừa xác nhận vào khung lịch sử nước đi.
 * @param ply Số thứ tự nửa nước đi (bắt đầu từ 1).
 * @param uci Chuỗi nước đi dạng UCI (vd "e2e4", "a7a8q").
 */
void ui_board_append_move(int ply, const char *uci);

/**
 * @brief Xóa toàn bộ danh sách nước đi khi bắt đầu ván mới.
 */
void ui_board_reset_moves(void);

/**
 * @brief Hiển thị một tin nhắn chat trận đấu mới lên khung chat.
 * @param from Tên người gửi.
 * @param text Nội dung tin nhắn.
 */
void ui_board_append_chat(const char *from, const char *text);

/**
 * @brief Mở hộp thoại hiển thị biên bản PGN và cho phép sao chép.
 * @param pgn Chuỗi PGN nhận từ server.
 */
void ui_board_show_pgn_dialog(const char *pgn);

/**
 * @brief Bật/tắt các nút điều khiển ván cờ theo trạng thái chơi hiện tại.
 */
void ui_board_update_controls(void);

/**
 * @brief Xếp hàng hiệu ứng di chuyển quân cờ từ ô nguồn sang ô đích.
 * @param prev_board Trạng thái bàn cờ 64 ô trước nước đi.
 * @param next_board Trạng thái bàn cờ 64 ô sau nước đi.
 * @param from_sq Chỉ số ô nguồn (0..63).
 * @param to_sq Chỉ số ô đích (0..63).
 * @param delay_ms Độ trễ trước khi chạy hiệu ứng (ms).
 */
void ui_board_queue_move_anim(const char *prev_board, const char *next_board,
                              int from_sq, int to_sq, int delay_ms);

/**
 * @brief Hủy hiệu ứng di chuyển đang chờ hoặc đang chạy trên bàn cờ.
 */
void ui_board_clear_anim(void);

/* Thành phần kết nối & sảnh chờ (client/ui_lobby.c). */

/**
 * @brief Dựng thanh nhập IP/cổng/tài khoản và các nút kết nối.
 * @return Con trỏ widget thanh kết nối.
 */
GtkWidget *ui_build_connection_bar(void);

/**
 * @brief Dựng khu vực sảnh chờ, danh sách người chơi, lời mời và mục đấu AI.
 * @return Con trỏ widget khung sảnh chờ.
 */
GtkWidget *ui_build_lobby_panel(void);

/**
 * @brief Cập nhật danh sách người chơi trực tuyến từ bản tin LOBBY.
 * @param players Mảng JSON chứa thông tin từng người chơi từ server.
 */
void ui_update_lobby(const cJSON *players);

/**
 * @brief Đồng bộ trạng thái bật/tắt nút ở thanh kết nối và sảnh theo trạng thái đăng nhập.
 */
void ui_lobby_on_auth_state(void);

/**
 * @brief Thêm một lời mời thách đấu mới vào hàng đợi lời mời trên UI.
 * @param msg Đối tượng JSON bản tin INVITE nhận từ server.
 */
void ui_lobby_add_invite(const cJSON *msg);

/**
 * @brief Gỡ lời mời đã đóng khỏi hàng đợi và cập nhật thông báo lý do.
 * @param invite_id Mã lời mời cần đóng.
 * @param reason Lý do đóng từ server (vd "declined", "expired").
 */
void ui_lobby_close_invite(int invite_id, const char *reason);

/**
 * @brief Xóa toàn bộ lời mời đang chờ khi vào ván mới hoặc mất kết nối.
 */
void ui_lobby_clear_invites(void);

/* Màn hình mở rộng (client/ui_replay.c, client/ui_tournament.c). */

/**
 * @brief Dựng tab hồ sơ kỳ thủ, bảng xếp hạng Elo và trình phát lại ván đấu.
 * @return Con trỏ widget khung hồ sơ và replay.
 */
GtkWidget *ui_build_replay_panel(void);

/**
 * @brief Dựng tab xem trực tiếp UDP và quản lý giải đấu mini knockout.
 * @return Con trỏ widget khung xem trực tiếp và giải đấu.
 */
GtkWidget *ui_build_tournament_panel(void);

/**
 * @brief Chuyển tiếp các sự kiện JSON liên quan đến hồ sơ, BXH và lịch sử ván.
 * @param type Tên loại bản tin giao thức.
 * @param msg Đối tượng JSON nội dung bản tin (có thể NULL khi DISCONNECTED).
 */
void ui_replay_handle_event(const char *type, const cJSON *msg);

/**
 * @brief Chuyển tiếp các sự kiện JSON liên quan đến khán giả UDP và giải đấu.
 * @param type Tên loại bản tin giao thức.
 * @param msg Đối tượng JSON nội dung bản tin (có thể NULL khi DISCONNECTED).
 */
void ui_tournament_handle_event(const char *type, const cJSON *msg);

/* Cập nhật chuỗi khi đổi ngôn ngữ trực tiếp (client/i18n.c). */

/**
 * @brief Áp dụng ngôn ngữ hiện tại lên toàn bộ cửa sổ và các tab con.
 */
void ui_apply_language(void);

/**
 * @brief Cập nhật nhãn đa ngôn ngữ cho khu vực bàn cờ.
 */
void ui_board_apply_lang(void);

/**
 * @brief Cập nhật nhãn đa ngôn ngữ cho thanh kết nối và sảnh chờ.
 */
void ui_lobby_apply_lang(void);

/**
 * @brief Cập nhật nhãn đa ngôn ngữ cho tab hồ sơ và phát lại.
 */
void ui_replay_apply_lang(void);

/**
 * @brief Cập nhật nhãn đa ngôn ngữ cho tab xem trực tiếp và giải đấu.
 */
void ui_tournament_apply_lang(void);

#endif
