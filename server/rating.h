/*
 * rating.h - Tinh toan diem Elo va bang xep hang (Viet phu trach)
 *
 * Chuc nang: tinh xac suat thang ky vong va cap nhat diem Elo moi cho hai nguoi choi
 *            sau moi van xep hang (thang=1.0, hoa=0.5, thua=0.0).
 */

#ifndef CHESS_RATING_H
#define CHESS_RATING_H

#define ELO_DEFAULT 1200    /* Diem Elo khoi tao cho tai khoan moi */
#define ELO_FLOOR   100     /* Nguong diem Elo thap nhat */

/**
 * @brief Tinh xac suat thang ky vong cua nguoi choi A truoc doi thu B.
 */
double rating_expected_score(int elo_a, int elo_b);

/**
 * @brief Tinh diem Elo moi cua hai nguoi choi sau mot van dau.
 * @param elo_white Elo hien tai cua ben Trang.
 * @param elo_black Elo hien tai cua ben Den.
 * @param white_score Ket qua cua Trang: 1.0 (thang), 0.5 (hoa), 0.0 (thua).
 * @param k_factor He so K (mac dinh 32).
 * @param new_white Con tro nhan Elo moi cua Trang.
 * @param new_black Con tro nhan Elo moi cua Den.
 */
void rating_calc_elo(int elo_white, int elo_black, double white_score, int k_factor,
                     int *new_white, int *new_black);

/**
 * @brief Tinh he so K dong theo trinh do Elo (K=32 <1600, K=24 1600..1999, K=16 >=2000).
 * @param elo Diem Elo hien tai cua nguoi choi.
 * @return He so K tuong ung.
 */
int rating_k_factor(int elo);

/**
 * @brief Tinh diem Elo moi cua hai nguoi choi theo he so K dong cho tung ben.
 */
void rating_calc_elo_dynamic(int elo_white, int elo_black, double white_score,
                             int *new_white, int *new_black);

/**
 * @brief Quy doi diem Elo sang bac hang (bronze, silver, gold, platinum, master).
 * @param elo Diem Elo hien tai.
 * @return Chuoi ten bac hang ASCII khong bao gio NULL.
 */
const char *rating_tier_name(int elo);

/**
 * @brief Tinh bien do chenh lech Elo toi da cho phep khi ghep tran theo thoi gian cho.
 * @param wait_sec So giay da cho trong hang doi (>= 0).
 * @return Nguong chenh lech Elo toi da: min(400, 100 + 50 * (wait_sec / 5)).
 */
int rating_match_window(int wait_sec);

#endif
