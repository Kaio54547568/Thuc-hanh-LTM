/*
 * chess.h - Bo may kiem tra luat co vua thuan C11
 *
 * Chuc nang: bieu dien trang thai ban co 64 o, kiem tra nuoc di hop le,
 *            nhap thanh, bat tot qua duong, phong cap, chieu/chieu het,
 *            cac quy tac hoa (stalemate, 50 nuoc, thieu luc luong) va FEN.
 * Ghi chu: module khong phu thuoc socket, GTK hay SQLite de unit test doc lap.
 */

#ifndef CHESS_RULES_H
#define CHESS_RULES_H

/* Quy uoc ban co: board[0] = a8 ... board[63] = h1; chu HOA = Trang, chu thuong = Den, '.' = trong. */
typedef struct {
    char board[64];     /* Trang thai 64 o ban co */
    int turn;           /* Luot di hien tai: 0 = Trang, 1 = Den */
    unsigned castling;  /* Bitmask quyen nhap thanh: WK=1, WQ=2, BK=4, BQ=8 */
    int ep;             /* Chi so o bat tot qua duong (0..63), hoac -1 neu khong co */
    int halfmove;       /* So nua nuoc tu lan an quan hoac di tot gan nhat (luat 50 nuoc) */
    int fullmove;       /* So luot day du, bat dau tu 1 va tang sau nuoc cua Den */
} Chess;

/**
 * @brief Khoi tao ban co o trang thai xuat phat chuan.
 * @param g Con tro trang thai ban co can khoi tao.
 */
void chess_init(Chess *g);

/**
 * @brief Chuyen ky hieu o dai so (vd "e2") thanh chi so mang 0..63.
 * @param s Chuoi toa do co it nhat 2 ky tu ('a'..'h', '1'..'8').
 * @return Chi so 0..63 neu hop le, -1 neu sai dinh dang.
 */
int chess_square(const char *s);

/**
 * @brief Kiem tra Vua cua mot ben co dang bi chieu hay khong.
 * @param g Trang thai ban co.
 * @param side Ben can kiem tra (0 = Trang, 1 = Den).
 * @return 1 neu dang bi chieu (hoac khong tim thay Vua), 0 neu an toan.
 */
int chess_in_check(const Chess *g, int side);

/**
 * @brief Thuc hien va kiem tra nuoc di UCI (gom an toan Vua, nhap thanh, en passant, phong cap).
 * @param g Trang thai ban co (chi thay doi khi nuoc di hop le).
 * @param uci Chuoi nuoc di UCI (vd "e2e4", "e1g1", "e7e8q").
 * @param error Bo dem ghi ly do loi (co the NULL).
 * @param error_size Kich thuoc bo dem error.
 * @return 1 neu nuoc di hop le va da ap dung, 0 neu bat hop le.
 */
int chess_move(Chess *g, const char *uci, char *error, unsigned error_size);

/**
 * @brief Kiem tra ben den luot con it nhat mot nuoc di hop le nao khong.
 * @param g Trang thai ban co.
 * @return 1 neu con nuoc hop le, 0 neu het nuoc (checkmate hoac stalemate).
 */
int chess_has_moves(const Chess *g);

/**
 * @brief Liet ke cac nuoc di hop le cua ben den luot duoi dang UCI.
 * @param g Trang thai ban co.
 * @param out Mang chuoi UCI dau ra (moi phan tu it nhat 6 byte).
 * @param max_moves So nuoc toi da co the ghi vao out.
 * @return Tong so nuoc di hop le tim duoc.
 */
int chess_legal_moves(const Chess *g, char out[][6], int max_moves);

/**
 * @brief Chuyen mot nuoc di UCI hop le thanh ky hieu dai so chuan SAN (vd "Nf3", "O-O", "exd6", "e8=Q#").
 * @param before Trang thai ban co truoc khi di nuoc nay.
 * @param uci Chuoi nuoc di UCI can chuyen.
 * @param out Bo dem nhan chuoi SAN (it nhat 16 byte).
 * @return 1 neu nuoc di hop le va sinh SAN thanh cong, 0 neu nuoc di bat hop le.
 */
int chess_move_san(const Chess *before, const char *uci, char out[16]);

/**
 * @brief Xuat trang thai ban co day du ra chuoi FEN (6 truong).
 * @param g Trang thai ban co.
 * @param out Bo dem ket qua co kich thuoc it nhat 128 byte.
 */
void chess_fen(const Chess *g, char out[128]);

/**
 * @brief Tao khoa vi tri (4 truong dau FEN) de phat hien hoa lap lai 3 lan.
 * @param g Trang thai ban co.
 * @param out Bo dem ket qua co kich thuoc it nhat 96 byte.
 */
void chess_position_key(const Chess *g, char out[96]);

/**
 * @brief Nap va kiem tra tinh hop le cua mot chuoi FEN bat ky (thiet lap the co tuy bien).
 * @param g Con tro trang thai ban co dau ra (chi ghi de khi FEN hop le).
 * @param fen Chuoi FEN 6 truong (hoac 4 truong toi thieu, mac dinh halfmove=0, fullmove=1).
 * @param error Bo dem ghi chi tiet loi (co the NULL).
 * @param error_size Kich thuoc bo dem error.
 * @return 1 neu nap thanh cong, 0 neu FEN sai dinh dang hoac phi logic.
 */
int chess_from_fen(Chess *g, const char *fen, char *error, unsigned error_size);

/**
 * @brief Kiem tra dieu kien hoa theo luat 50 nuoc (100 nua nuoc khong an quan/di tot).
 * @param g Trang thai ban co.
 * @return 1 neu du dieu kien hoa 50 nuoc, 0 neu chua.
 */
int chess_is_fifty_move_draw(const Chess *g);

/**
 * @brief Kiem tra dieu kien hoa do hai ben khong du luc luong chieu het.
 * @param g Trang thai ban co.
 * @return 1 neu thieu luc luong (K vs K, K+N vs K, K+B vs K, K+B vs K+B cung mau o), 0 neu du.
 */
int chess_is_insufficient_material(const Chess *g);

#endif
