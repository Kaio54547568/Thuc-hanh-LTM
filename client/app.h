/*
 * client/app.h - Cau truc trang thai va giao dien dung chung cho client GTK 4 (Loc phu trach)
 *
 * Kien truc:
 *   - net_worker.c   : so huu socket TCP/UDP va 2 GAsyncQueue (incoming, outgoing).
 *   - ui_board.c     : ban co 8x8, phong cap, chiu thua va trang thai tran.
 *   - ui_lobby.c     : thanh ket noi, danh sach nguoi choi online, thach dau va loi moi.
 *   - ui_replay.c    : man hinh ho so, BXH va phat lai van dau (khung mo rong v1.0).
 *   - ui_tournament.c: man hinh giai dau va khach xem UDP (khung mo rong v1.0).
 *   - main.c         : cua so chinh, vong cap nhat su kien 30ms va khoi tao GtkApplication.
 */

#ifndef CHESS_CLIENT_APP_H
#define CHESS_CLIENT_APP_H

#include <gtk/gtk.h>
#include "protocol.h"

/* Trang thai toan cuc cua giao dien va ket noi phia client. */
typedef struct {
    GtkWidget *window, *host, *port, *name, *connect, *status, *players, *target, *challenge;
    GtkWidget *invite, *accept, *decline, *info, *result, *resign, *promotion, *squares[64];
    GAsyncQueue *incoming, *outgoing;   /* Hang doi JSON giua network_worker va luong GTK */
    GThread *worker;                    /* Luong nen xu ly mang */
    gint stop;                          /* Co dung worker an toan khi ngat/thoat */
    gboolean closing, connected, playing;
    int room, selected, my_side;        /* my_side: 0 = Trang, 1 = Den (tu dong xoay ban 180 do) */
    unsigned request;                   /* Bo dem sinh request_id duy nhat cho moi lenh */
    char username[25], board[65], turn[8];
} App;

extern App app;

/* Cau hinh ket noi truyen vao luong network_worker khi bam Connect. */
typedef struct {
    char host[64];
    char name[25];
    unsigned short port;
} Connection;

/* Tien ich tao widget va cap nhat trang thai. */
GtkWidget *ui_label(const char *s);
GtkWidget *ui_entry(const char *text, int width);
void client_set_status(const char *s);

/* Giao tiep voi luong mang (client/net_worker.c). */
cJSON *client_command(const char *type);
void client_send_command(cJSON *j);
void client_start_worker(const char *host, unsigned short port, const char *name);
void client_on_disconnected(const char *detail);

/* Thanh phan ban co (client/ui_board.c). */
GtkWidget *ui_build_board_panel(void);
void ui_render_board(void);

/* Thanh phan ket noi & lobby (client/ui_lobby.c). */
GtkWidget *ui_build_connection_bar(void);
GtkWidget *ui_build_lobby_panel(void);
void ui_update_lobby(const cJSON *players);

/* Khung mo rong man hinh v1.0 (client/ui_replay.c, client/ui_tournament.c). */
void ui_replay_handle_event(const char *type, const cJSON *msg);
void ui_tournament_handle_event(const char *type, const cJSON *msg);

#endif
