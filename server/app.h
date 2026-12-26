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
#include "clock.h"
#include <time.h>

#define MAX_CLIENTS 128        /* So ket noi TCP dong thoi toi da trong event loop */
#define MAX_ROOMS 64           /* So phong dau 1-1 hoat dong dong thoi toi da */
#define MAX_POS_HISTORY 104    /* Lich su vi tri tu nuoc bat thuan nghich gan nhat (luat lap 3 lan) */
#define MAX_PENDING_INVITES 8  /* So loi moi thach dau toi da nam trong hang doi cua mot client */

/* Mot loi moi thach dau dang cho phan hoi trong hang doi cua nguoi nhan. */
typedef struct {
    int active;             /* 1 neu slot loi moi dang hieu luc, 0 neu trong */
    int invite_id;          /* ID duy nhat cua loi moi de ACCEPT/DECLINE chon dich danh */
    int from_slot;          /* Chi so slot client nguoi gui loi moi */
    char time_control[24];  /* Cau hinh dong ho di kem loi moi */
    char fen[128];          /* Chuoi FEN tuy bien di kem loi moi (neu co) */
    time_t created_at;      /* Moc thoi gian nhan loi moi de kiem tra het han (30s) */
} InviteItem;

/* Trang thai mot client dang ket noi TCP toi server. */
typedef struct {
    socket_t fd;                /* Socket TCP cua client (NET_INVALID neu slot trong) */
    Stream in;                  /* Bo dem doc va tach frame JSON den */
    Stream out;                 /* Bo dem hang doi frame JSON cho gui non-blocking */
    char name[25];              /* Ten hien thi sau khi HELLO/LOGIN (rong neu chua dinh danh) */
    int user_id;                /* ID trong bang users (>0 neu da dang nhap, 0 neu guest) */
    int elo;                    /* Diem Elo hien tai (mac dinh 1200) */
    int wins;                   /* Tong so van thang */
    int losses;                 /* Tong so van thua */
    int draws;                  /* Tong so van hoa */
    int latency_ms;             /* Do tre RTT gan nhat client bao cao qua PING (ms) */
    char session_token[65];     /* Token phien 64-hex de RESUME khi mat ket noi */
    int room;                   /* Chi so phong dang choi (0..MAX_ROOMS-1), -1 neu o lobby */
    int watching_room;          /* game_id phong dang xem qua kenh spectator (0 neu khong xem) */
    InviteItem invites[MAX_PENDING_INVITES]; /* Hang doi cac loi moi thach dau den client nay */
    int closing;                /* Co danh dau ngat ket noi an toan cuoi vong lap */
    time_t connected;           /* Moc thoi gian accept() de kiem tra timeout HELLO (15s) */
    time_t last_activity;       /* Moc nhan du lieu/lenh gan nhat de kich hoat server PING tham do */
    time_t ping_sent_at;        /* Moc server chu dong gui PING tham do (0 neu chua gui) */
    int64_t ping_sent_ms;       /* Moc monotonic (ms) de tinh RTT khi client phan hoi PONG */
    int awaiting_pong;          /* 1 neu dang cho client phan hoi PONG sau khi server ping lai */
    char last_game_req_id[65];  /* request_id gan nhat da commit MOVE/RESIGN (chong gui dup) */
    int last_game_id;           /* ID van dau gan nhat (games.id) de phuc vu REMATCH */
    int last_opponent;          /* Slot doi thu gan nhat (-1 neu khong co) */
    int last_side;              /* Mau quan o van gan nhat: 0 = Trang, 1 = Den */
    char last_time_control[24]; /* Cau hinh dong ho cua van gan nhat de dung khi REMATCH */
    int rematch_from;           /* Slot doi thu dang moi dau lai (-1 neu khong co) */
    int rematch_game;           /* game_id gan voi loi moi dau lai */
} Client;

/* Trang thai mot phong dau 1-1 tren server. */
typedef struct {
    int active;                             /* 1 neu phong dang hoat dong, 0 neu trong */
    int players[2];                         /* Chi so client: players[0] = Trang, players[1] = Den */
    char player_names[2][25];               /* Ten co dinh cua Trang/Den (giu nguyen khi tam rot mang) */
    int player_user_ids[2];                 /* ID tai khoan cua Trang/Den (0 neu guest/AI) */
    int player_elos[2];                     /* Elo luc bat dau van cua Trang/Den */
    time_t disconnect_at[2];                /* Moc rot mang cua tung phe (0 neu dang online) */
    int game;                               /* ID van dau trong SQLite (games.id) */
    int ply;                                /* So nua nuoc da di (bat dau tu 0) */
    char last_move[8];                      /* Nuoc di UCI gan nhat (de gui lai khi RESUME) */
    Chess chess;                            /* Trang thai ban co chinh thuc cua server */
    char mode[16];                          /* Che do: pvp, vs_ai, custom, tournament */
    char time_control[24];                  /* Cau hinh dong ho (mac dinh "untimed") */
    char initial_fen[128];                  /* FEN khoi tao cua phong */
    int timed;                              /* 1 neu tran co gioi han thoi gian, 0 neu untimed */
    int64_t time_left_ms[2];                /* Thoi gian con lai cua Trang [0] va Den [1] (ms) */
    int64_t increment_ms;                   /* So ms cong them sau moi nuoc hop le */
    int64_t last_turn_ms;                   /* Moc monotonic luc bat dau luot hien tai */
    int paused;                             /* 1 neu tran dang tam dung, 0 neu dang chay */
    int pause_offer_side;                   /* Phe dang xin tam dung (-1 neu khong co, 0/1) */
    int draw_offer_side;                    /* Phe dang moi hoa (-1 neu khong co, 0/1) */
    int pos_count;                          /* So vi tri da luu ke tu nuoc di tot/an quan cuoi */
    char pos_history[MAX_POS_HISTORY][96];  /* Khoa vi tri de phat hien hoa lap lai 3 lan */
    int ai_difficulty;                      /* Do sau AI (1=easy, 2=medium, 3=hard), 0 neu PvP */
    int ai_side;                            /* Phe cua AI (-1 neu khong co AI, 0=Trang, 1=Den) */
    int ai_thinking;                        /* 1 neu worker pthread AI dang tinh nuoc di cho phong */
    int last_eval_cp;                       /* Diem danh gia the co moi nhat (centipawn cho Trang) */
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
 * @brief Kiem tra ten co hop le (1..24 ky tu ASCII [A-Za-z0-9_]) hay khong.
 */
int valid_name(const char *s);

/**
 * @brief Kiem tra client i co loi moi thach dau dang cho (gui hoac nhan) hay khong.
 */
int lobby_has_invite(int i);

/**
 * @brief Lay so giay giu phong cho reconnect (CHESS_RECONNECT_GRACE_SEC, mac dinh 15).
 */
int match_reconnect_grace_sec(void);

/**
 * @brief Tinh thoi gian con lai hien tai (ms) cua phe side trong phong room.
 */
int64_t match_room_time_left_ms(const Room *room, int side, int64_t now_ms);

/**
 * @brief Gan cau hinh AI (do sau va phe cua AI) cho mot phong da tao (vd tran giai dau fill_ai).
 */
void match_bind_ai(int r, int ai_difficulty, int ai_side);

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
 * @brief Tao phong dau moi giua white_idx va black_idx, khoi tao DB va tra chi so phong (>= 0).
 * @return Chi so phong (0..MAX_ROOMS-1), -1 neu SERVER_FULL, -2 neu STORAGE_ERROR, -3 neu INVALID_FEN, -4 neu BAD_TIME_CONTROL.
 */
int match_create_room(int white_idx, int black_idx, const char *mode,
                      const char *time_control, const char *custom_fen);

/**
 * @brief Kiem tra dong ho cua tat ca phong dang chay, thu ket qua AI pthread va xu timeout.
 */
void match_tick(void);

/**
 * @brief Cho cac luong nen AI (neu co) ket thuc an toan truoc khi tat server.
 */
void match_wait_ai_jobs(void);

/**
 * @brief Kiem tra ten lenh JSON co thuoc nhom tran dau / AI / ho so / lich su (Viet phu trach) khong.
 */
int match_is_command(const char *type);

/**
 * @brief Xu ly cac lenh trong tran dau, AI, goi y va ho so tu client i.
 */
void handle_game(int i, cJSON *req);

#endif
