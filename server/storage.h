/*
 * storage.h - Lop truy cap co so du lieu SQLite cho Chess Network Lab
 *
 * Chuc nang: quan ly ket noi SQLite, khoi tao/nang cap luoc do bang
 *            (users, games, moves, elo_history, tournaments, tournament_matches)
 *            va cung cap cac thao tac luu/truy van an toan qua prepared statement + transaction.
 */

#ifndef CHESS_STORAGE_H
#define CHESS_STORAGE_H

#include <sqlite3.h>

/* Quan ly ket noi SQLite chinh cua server. */
typedef struct {
    sqlite3 *db; /* Handle SQLite3 mo trong suot vong doi server */
} Storage;

/* Thong tin tai khoan nguoi choi va thong ke Elo. */
typedef struct {
    int id;                 /* Khoa chinh trong bang users */
    char username[32];      /* Ten dang nhap duy nhat */
    char password_hash[128];/* Chuoi bam mat khau (khong luu plain text) */
    int elo;                /* Diem Elo hien tai (mac dinh 1200) */
    int wins;               /* Tong so van thang */
    int losses;             /* Tong so van thua */
    int draws;              /* Tong so van hoa */
} StorageUser;

/* Thong tin tom tat mot van dau phuc vu lich su va thong ke. */
typedef struct {
    int id;                 /* ID van dau (room_id) */
    char white[32];         /* Ten nguoi cam Trang */
    char black[32];         /* Ten nguoi cam Den */
    char mode[16];          /* Che do: pvp, vs_ai, custom, tournament */
    char time_control[24];  /* Cau hinh dong ho (vd "untimed", "3+2") */
    char initial_fen[128];  /* FEN ban dau */
    char current_fen[128];  /* FEN hien tai / ket thuc */
    char result[16];        /* Ket qua: '*', '1-0', '0-1', '1/2-1/2', 'aborted' */
    char reason[32];        /* Ly do ket thuc: checkmate, stalemate, resign... */
    int white_elo_before;   /* Elo Trang truoc van */
    int white_elo_after;    /* Elo Trang sau van */
    int black_elo_before;   /* Elo Den truoc van */
    int black_elo_after;    /* Elo Den sau van */
    char started_at[32];    /* Thoi diem bat dau */
    char ended_at[32];      /* Thoi diem ket thuc */
} StorageGame;

/* Thong tin mot nuoc di luu trong bang moves phuc vu phat lai (replay). */
typedef struct {
    int ply;                /* Thu tu nua nuoc (1, 2, 3...) */
    char uci[8];            /* Ky hieu UCI (vd "e2e4") */
    char san[16];           /* Ky hieu dai so SAN (neu co) */
    char fen[128];          /* Trang thai FEN ngay sau nuoc di nay */
    int time_left_ms;       /* Thoi gian con lai cua ben vua di (ms) */
    int eval_cp;            /* Diem danh gia the co (centipawn) */
} StorageMove;

/* Mot moc bien dong diem Elo trong lich su nguoi choi (bang elo_history). */
typedef struct {
    int game_id;            /* ID van dau lien quan (0 neu khong gan van) */
    int old_elo;            /* Elo truoc khi cap nhat */
    int new_elo;            /* Elo sau khi cap nhat */
    int delta;              /* Muc thay doi (+/-) */
    char recorded_at[32];   /* Thoi diem ghi nhan */
} StorageEloPoint;

/**
 * @brief Mo file SQLite, bat foreign_keys va khoi tao/nang cap cac bang du lieu.
 * @param s Con tro doi tuong Storage.
 * @param path Duong dan file DB (hoac ":memory:" cho unit test).
 * @return 1 neu thanh cong, 0 neu that bai.
 */
int storage_open(Storage *s, const char *path);

/**
 * @brief Dong ket noi SQLite an toan.
 * @param s Con tro doi tuong Storage.
 */
void storage_close(Storage *s);

/**
 * @brief Tao tai khoan nguoi choi moi voi mat khau da bam.
 * @param s Con tro Storage.
 * @param username Ten dang nhap duy nhat.
 * @param password_hash Chuoi bam mat khau.
 * @param initial_elo Diem Elo khoi tao (neu <= 0 se dung 1200).
 * @return user_id (> 0) neu thanh cong, 0 neu trung ten hoac loi DB.
 */
int storage_create_user(Storage *s, const char *username, const char *password_hash, int initial_elo);

/**
 * @brief Tim thong tin nguoi choi theo username.
 * @param s Con tro Storage.
 * @param username Ten dang nhap can tim.
 * @param out Cau truc StorageUser nhan ket qua.
 * @return 1 neu tim thay, 0 neu khong ton tai hoac loi DB.
 */
int storage_find_user(Storage *s, const char *username, StorageUser *out);

/**
 * @brief Khoi tao mot van dau moi (che do co ban, tuong thich v0.1).
 * @return game_id (> 0) neu thanh cong, 0 neu loi DB.
 */
int storage_start(Storage *s, const char *white, const char *black, const char *fen);

/**
 * @brief Khoi tao mot van dau moi voi day du thong tin user_id, che do va dong ho.
 * @param white_id ID trong bang users (truyen <= 0 neu la guest/AI).
 * @param black_id ID trong bang users (truyen <= 0 neu la guest/AI).
 * @return game_id (> 0) neu thanh cong, 0 neu loi DB.
 */
int storage_start_ex(Storage *s, int white_id, int black_id,
                     const char *white, const char *black,
                     const char *mode, const char *time_control,
                     int white_elo, int black_elo, const char *fen);

/**
 * @brief Luu mot nuoc di (va tuy chon ket qua) trong 1 transaction nguyen tu.
 * @return 1 neu commit thanh cong, 0 neu loi va da rollback.
 */
int storage_move(Storage *s, int game, int ply, const char *uci, const char *fen,
                 const char *result, const char *reason);

/**
 * @brief Phien ban mo rong cua storage_move, luu them SAN, dong ho va diem danh gia.
 * @return 1 neu commit thanh cong, 0 neu loi va da rollback.
 */
int storage_move_ex(Storage *s, int game, int ply, const char *uci, const char *san,
                    const char *fen, int time_left_ms, int eval_cp,
                    const char *result, const char *reason);

/**
 * @brief Cap nhat ket qua ket thuc cho van dau dang choi (result = '*').
 * @return 1 neu cap nhat thanh cong dung 1 dong, 0 neu van da ket thuc hoac loi.
 */
int storage_finish(Storage *s, int game, const char *result, const char *reason);

/**
 * @brief Cap nhat diem Elo, thong ke thang/thua/hoa va ghi lich su elo_history trong 1 transaction.
 * @param game_id ID van dau lien quan (<= 0 neu khong gan van cu the).
 * @param user_id ID nguoi choi trong bang users.
 * @param new_elo Diem Elo moi sau tran.
 * @param win_delta So tran thang cong them (0 hoac 1).
 * @param loss_delta So tran thua cong them (0 hoac 1).
 * @param draw_delta So tran hoa cong them (0 hoac 1).
 * @return 1 neu thanh cong, 0 neu loi va da rollback.
 */
int storage_record_elo(Storage *s, int game_id, int user_id, int new_elo,
                       int win_delta, int loss_delta, int draw_delta);

/**
 * @brief Lay danh sach bang xep hang Top nguoi choi theo Elo giam dan.
 * @param out Mang StorageUser dau ra.
 * @param max_count So luong toi da can lay.
 * @return So ban ghi thuc te da doc (>= 0), -1 neu loi DB.
 */
int storage_leaderboard(Storage *s, StorageUser *out, int max_count);

/**
 * @brief Lay danh sach lich su cac van dau gan nhat cua mot nguoi choi (co phan trang).
 * @param username Ten nguoi choi (khop Trang hoac Den).
 * @param offset Vi tri ban ghi bat dau (>= 0).
 * @param out Mang StorageGame dau ra.
 * @param max_count So luong van toi da can lay.
 * @return So ban ghi thuc te da doc (>= 0), -1 neu loi DB.
 */
int storage_user_games_paged(Storage *s, const char *username, int offset,
                             StorageGame *out, int max_count);

/**
 * @brief Lay danh sach lich su cac van dau gan nhat cua mot nguoi choi.
 * @param username Ten nguoi choi (khop Trang hoac Den).
 * @param out Mang StorageGame dau ra.
 * @param max_count So luong van toi da can lay.
 * @return So ban ghi thuc te da doc (>= 0), -1 neu loi DB.
 */
int storage_user_games(Storage *s, const char *username, StorageGame *out, int max_count);

/**
 * @brief Lay lich su bien dong Elo cua nguoi choi theo thu tu thoi gian tang dan.
 * @param user_id ID nguoi choi trong bang users.
 * @param out Mang StorageEloPoint dau ra.
 * @param max_count So moc toi da can lay.
 * @return So ban ghi da doc (>= 0), -1 neu loi DB.
 */
int storage_elo_history(Storage *s, int user_id, StorageEloPoint *out, int max_count);

/**
 * @brief Cap nhat moc thoi gian dang nhap gan nhat (last_login_at) cho nguoi choi.
 * @return 1 neu cap nhat thanh cong, 0 neu khong tim thay hoac loi DB.
 */
int storage_touch_login(Storage *s, int user_id);

/**
 * @brief Lay toan bo chuoi nuoc di cua mot van dau theo thu tu ply tang dan (Replay).
 * @param game_id ID van dau can phat lai.
 * @param out Mang StorageMove dau ra.
 * @param max_count Suc chua mang out.
 * @return So nuoc di da doc (>= 0), -1 neu loi DB.
 */
int storage_game_moves(Storage *s, int game_id, StorageMove *out, int max_count);

/**
 * @brief Lay thong tin chi tiet mot van dau theo game_id.
 * @param game_id ID van dau can truy van.
 * @param out Cau truc StorageGame nhan ket qua.
 * @return 1 neu tim thay, 0 neu khong ton tai hoac loi DB.
 */
int storage_get_game(Storage *s, int game_id, StorageGame *out);

/**
 * @brief Luu chuoi bien ban PGN da sinh vao dong van dau tuong ung trong bang games.
 * @return 1 neu cap nhat thanh cong, 0 neu loi DB.
 */
int storage_set_pgn(Storage *s, int game_id, const char *pgn);

/**
 * @brief Gan tournament_id cho mot van dau trong bang games.
 */
int storage_game_set_tournament(Storage *s, int game_id, int tournament_id);

/**
 * @brief Tao mot giai dau moi trong bang tournaments.
 * @return tournament_id (> 0) neu thanh cong, 0 neu loi DB.
 */
int storage_tournament_create(Storage *s, const char *name, int max_players, const char *time_control);

/**
 * @brief Luu hoac cap nhat ket qua mot cap dau thuoc giai dau trong bang tournament_matches.
 */
int storage_tournament_save_match(Storage *s, int tournament_id, int round_num, int slot_num,
                                  int white_id, int black_id, int game_id, int winner_id,
                                  const char *status);

/**
 * @brief Danh dau giai dau da ket thuc kem nha vo dich.
 */
int storage_tournament_finish(Storage *s, int tournament_id, int winner_id, const char *status);

#endif
