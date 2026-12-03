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
 * @brief Tinh bien do chenh lech Elo toi da cho phep khi ghep tran theo thoi gian cho.
 * @param wait_sec So giay da cho trong hang doi (>= 0).
 * @return Nguong chenh lech Elo toi da: min(400, 100 + 50 * (wait_sec / 5)).
 */
int rating_match_window(int wait_sec);

#endif
