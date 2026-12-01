/*
 * app.h - Cau truc tich hop dung chung giua main.c va match.c phia server
 *
 * Quy uoc kien truc: toan bo trang thai mutable (clients, rooms, db) thuoc so huu
 * cua event loop don luong tai server/main.c de tranh tranh chap da luong.
 */

#ifndef CHESS_APP_H
#define CHESS_APP_H

#include "protocol.h"
#include "chess.h"
#include "storage.h"
#include "log.h"
#include "udp.h"
#include <time.h>

#define MAX_CLIENTS 32      /* So ket noi TCP dong thoi toi da trong event loop */
#define MAX_ROOMS 16        /* So phong dau 1-1 hoat dong dong thoi toi da */
#define MAX_POS_HISTORY 104 /* Lich su vi tri tu nuoc bat thuan nghich gan nhat (luat lap 3 lan) */

/* Trang thai mot client dang ket noi TCP toi server. */
typedef struct {
    socket_t fd;            /* Socket TCP cua client (NET_INVALID neu slot trong) */
    Stream in;              /* Bo dem doc va tach frame JSON den */
    Stream out;             /* Bo dem hang doi frame JSON cho gui non-blocking */
    char name[25];          /* Ten hien thi sau khi HELLO/LOGIN (rong neu chua dinh danh) */
    int room;               /* Chi so phong dang choi (0..MAX_ROOMS-1), -1 neu o lobby */
    int invite;             /* Chi so client da gui loi moi cho client nay, -1 neu khong co */
    int closing;            /* Co danh dau ngat ket noi an toan cuoi vong lap */
    time_t connected;       /* Moc thoi gian accept() de kiem tra timeout HELLO (15s) */
    time_t invited;         /* Moc thoi gian nhan loi moi de kiem tra het han (30s) */
} Client;

/* Trang thai mot phong dau 1-1 tren server. */
typedef struct {
    int active;                             /* 1 neu phong dang hoat dong, 0 neu trong */
    int players[2];                         /* Chi so client: players[0] = Trang, players[1] = Den */
    int game;                               /* ID van dau trong SQLite (games.id) */
    int ply;                                /* So nua nuoc da di (bat dau tu 0) */
    Chess chess;                            /* Trang thai ban co chinh thuc cua server */
    int pos_count;                          /* So vi tri da luu ke tu nuoc di tot/an quan cuoi */
    char pos_history[MAX_POS_HISTORY][96];  /* Khoa vi tri de phat hien hoa lap lai 3 lan */
} Room;

extern Client clients[MAX_CLIENTS];
extern Room rooms[MAX_ROOMS];
extern Storage db;
extern UdpHub udp_hub;

/**
 * @brief Xep mot ban tin JSON vao hang doi gui cua client i (ngat neu tran buffer).
 */
void emit(int i, const cJSON *j);

/**
 * @brief Gui ban tin phan hoi truc tiep (kem request_id va ma code tuy chon) cho client i.
 */
void reply(int i, const char *type, const cJSON *req, const char *code);

/**
 * @brief Gui ban tin ERROR kem ma loi va request_id cho client i.
 */
void error(int i, const char *code, const cJSON *req);

/**
 * @brief Phat danh sach nguoi choi online (LOBBY) toi tat ca client da dinh danh.
 */
void lobby(void);

/**
 * @brief Phat trang thai ban co chinh thuc (STATE) toi ca hai nguoi choi trong phong r.
 */
void state(int r, const char *last, const char *request_id);

/**
 * @brief Dong phong dau r, gui GAME_OVER cho hai ben va cap nhat lai LOBBY.
 * Luu y: Ket qua phai duoc luu vao CSDL thanh cong truoc khi goi ham nay.
 */
void end_room(int r, const char *result, const char *reason);

/**
 * @brief Kiem tra ten lenh JSON co thuoc nhom tran dau / AI / ho so / lich su (Viet phu trach) khong.
 */
int match_is_command(const char *type);

/**
 * @brief Xu ly cac lenh trong tran dau, AI, goi y va ho so tu client i.
 */
void handle_game(int i, cJSON *req);

#endif
