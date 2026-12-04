/*
 * clock.h - Dong ho thi dau co vua phia server (Viet phu trach)
 *
 * Chuc nang: doc moc thoi gian don dieu (monotonic clock, khong bi anh huong doi gio he thong),
 *            phan tich chuoi cau hinh thoi gian ("untimed", "3+2", "5+0", "sec:2+0")
 *            va tinh thoi gian con lai cho tung ben.
 */

#ifndef CHESS_CLOCK_H
#define CHESS_CLOCK_H

#include <stdint.h>

/**
 * @brief Lay moc thoi gian don dieu hien tai tinh bang mili-giay.
 * @return So mili-giay tang deu (monotonic).
 */
int64_t clock_now_ms(void);

/**
 * @brief Lay thoi gian thuc Unix epoch tinh bang mili-giay (dung cho server_ts trong PONG).
 * @return So mili-giay tu 1970-01-01T00:00:00Z.
 */
int64_t clock_epoch_ms(void);

/**
 * @brief Phan tich chuoi cau hinh thoi gian thi dau.
 *
 * Dinh dang ho tro:
 *   - NULL, "", "untimed"      -> timed = 0
 *   - "<phut>" hoac "<phut>+<giay>" (1..180 phut, 0..60 giay increment) -> timed = 1
 *   - "sec:<giay>" hoac "sec:<giay>+<inc>" (1..3600 giay, dung cho demo/test nhanh) -> timed = 1
 *
 * @param tc Chuoi cau hinh thoi gian.
 * @param timed Con tro nhan co co dong ho (1) hay khong gioi han (0).
 * @param base_ms Con tro nhan thoi gian ban dau moi ben (ms).
 * @param inc_ms Con tro nhan thoi gian cong them moi nuoc (ms).
 * @return 1 neu chuoi hop le, 0 neu sai dinh dang hoac vuot gioi han.
 */
int clock_parse_control(const char *tc, int *timed, int64_t *base_ms, int64_t *inc_ms);

#endif
