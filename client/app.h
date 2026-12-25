/*
 * client/app.h - Cau truc trang thai va giao dien dung chung cho client GTK 4 (Loc phu trach)
 *
 * Kien truc:
 *   - net_worker.c   : so huu socket TCP/UDP va 2 GAsyncQueue (incoming, outgoing).
 *   - ui_board.c     : ban co 8x8, dong ho, eval bar, lich su nuoc di, chat & dieu khien van.
 *   - ui_lobby.c     : thanh tai khoan/ket noi, lobby, hang doi loi moi, AI & ghep tran.
 *   - ui_replay.c    : man hinh ho so, BXH va phat lai van dau (Chặng 8).
 *   - ui_tournament.c: man hinh giai dau va khach xem UDP (Chặng 8).
 *   - main.c         : cua so chinh, CSS, GtkStack, timer 30ms/100ms/5s va GtkApplication.
 */

#ifndef CHESS_CLIENT_APP_H
#define CHESS_CLIENT_APP_H

#include <gtk/gtk.h>
#include "protocol.h"
#include "i18n.h"

#define CLIENT_MAX_INVITES 8

/* Thong tin mot loi moi den luu trong hang doi giao dien client. */
typedef struct {
    int active;
    int invite_id;
    int from_elo;
    int queue_pos;
    char from[25];
    char time_control[24];
    char fen[128];
} ClientInvite;

/* Trang thai toan cuc cua giao dien va ket noi phia client. */
typedef struct {
    /* Widget cot loi giu nguyen ten de tests/test_gui.c tuong thich 100%. */
    GtkWidget *window, *host, *port, *name, *connect, *status, *players, *target, *challenge;
    GtkWidget *invite, *accept, *decline, *info, *result, *resign, *promotion, *squares[64];

    /* Widget mo rong Chặng 7: Auth, Stack, Clock, Eval, Controls, Chat, Lobby queue & AI. */
    GtkWidget *stack, *password, *login_btn, *register_btn, *resume_btn, *disconnect_btn;
    GtkWidget *self_badge, *rtt_label, *lang_btn;
    GtkWidget *clock_top, *clock_bottom, *eval_bar, *eval_label, *move_log;
    GtkWidget *draw_btn, *pause_btn, *resume_game_btn, *rematch_btn, *hint_btn, *pgn_btn;
    GtkWidget *chat_view, *chat_entry, *chat_send;
    GtkWidget *tc_dropdown, *fen_entry, *invites_list;
    GtkWidget *ai_diff, *ai_color, *ai_start_btn, *matchmake_btn;
    GtkWidget *offer_banner, *offer_label, *offer_yes, *offer_no;

    GAsyncQueue *incoming, *outgoing;   /* Hang doi JSON giua network_worker va luong GTK */
    GThread *worker;                    /* Luong nen xu ly mang */
    gint stop;                          /* Co dung worker an toan khi ngat/thoat */
    gboolean closing, connected, playing, matching;
    int room, selected, my_side;        /* my_side: 0 = Trang, 1 = Den (tu dong xoay ban 180 do) */
    int user_id, my_elo, last_rtt_ms;
    int ply, last_eval_cp, rematch_room_id, pending_invite_id, active_invite_count;
    int last_from_sq, last_to_sq, hint_from_sq, hint_to_sq;
    gint64 white_time_ms, black_time_ms, state_synced_us, ping_sent_ms;
    gboolean timed_game, game_paused, in_check;
    gboolean legal_targets[64];
    int offer_kind;                     /* 0=none, 1=draw_offer, 2=pause_offer, 3=rematch_offer */
    int offer_room_id;

    unsigned request;                   /* Bo dem sinh request_id duy nhat cho moi lenh */
    char username[25], session_token[65], board[65], turn[8];
    char white_player[25], black_player[25];
    char mode[16], time_control[24];
    ClientInvite invites[CLIENT_MAX_INVITES];
} App;

extern App app;

/* Cau hinh ket noi truyen vao luong network_worker. */
typedef struct {
    char host[64];
    char name[25];
    char password[129];
    char session_token[65];
    unsigned short port;
    int auth_mode; /* 0 = guest (HELLO), 1 = LOGIN, 2 = REGISTER, 3 = RESUME */
} Connection;

/* Tien ich tao widget va cap nhat trang thai. */
GtkWidget *ui_label(const char *s);
GtkWidget *ui_entry(const char *text, int width);
void client_set_status(const char *s);
const char *ui_piece_symbol(char p);
void ui_fen_to_board(const char *fen, char out[64]);
void ui_append_text_view(GtkWidget *tv, const char *line);

/* Giao tiep voi luong mang (client/net_worker.c). */
cJSON *client_command(const char *type);
void client_send_command(cJSON *j);
void client_start_worker(const char *host, unsigned short port, const char *name);
void client_start_auth_worker(const char *host, unsigned short port,
                              const char *name, const char *password,
                              int auth_mode, const char *session_token);
void client_request_disconnect(void);
void client_on_disconnected(const char *detail);

/* Thanh phan ban co (client/ui_board.c). */
GtkWidget *ui_build_board_panel(void);
void ui_render_board(void);
void ui_board_update_clocks(void);
void ui_board_append_move(int ply, const char *uci);
void ui_board_reset_moves(void);
void ui_board_append_chat(const char *from, const char *text);
void ui_board_show_pgn_dialog(const char *pgn);
void ui_board_update_controls(void);
void ui_board_queue_move_anim(const char *prev_board, const char *next_board,
                              int from_sq, int to_sq, int delay_ms);
void ui_board_clear_anim(void);

/* Thanh phan ket noi & lobby (client/ui_lobby.c). */
GtkWidget *ui_build_connection_bar(void);
GtkWidget *ui_build_lobby_panel(void);
void ui_update_lobby(const cJSON *players);
void ui_lobby_on_auth_state(void);
void ui_lobby_add_invite(const cJSON *msg);
void ui_lobby_close_invite(int invite_id, const char *reason);
void ui_lobby_clear_invites(void);

/* Man hinh mo rong (client/ui_replay.c, client/ui_tournament.c). */
GtkWidget *ui_build_replay_panel(void);
GtkWidget *ui_build_tournament_panel(void);
void ui_replay_handle_event(const char *type, const cJSON *msg);
void ui_tournament_handle_event(const char *type, const cJSON *msg);

/* Cap nhat chuoi khi doi ngon ngu truc tiep (client/i18n.c). */
void ui_apply_language(void);
void ui_board_apply_lang(void);
void ui_lobby_apply_lang(void);
void ui_replay_apply_lang(void);
void ui_tournament_apply_lang(void);

#endif
