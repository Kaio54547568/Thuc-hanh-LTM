/*
 * ai.h - Bo may AI co vua phia server (Viet phu trach)
 *
 * Chuc nang: danh gia the co tinh (centipawn cho Trang) va tim nuoc di tot nhat
 *            bang Minimax + cat tia Alpha-Beta (phuc vu ca choi voi may lan goi y Hint).
 * Ghi chu: thuan C11, chi phu thuoc server/chess.h de unit test doc lap.
 */

#ifndef CHESS_AI_H
#define CHESS_AI_H

#include "chess.h"

/**
 * @brief Chuyen ten do kho ("easy", "medium", "hard") thanh do sau tim kiem.
 * @return 1 (easy), 2 (medium), 3 (hard), hoac 0 neu chuoi khong hop le.
 */
int ai_parse_difficulty(const char *diff);

/**
 * @brief Danh gia loi the the co hien tai (don vi centipawn; >0 la Trang uu the).
 * @param g Trang thai ban co can danh gia.
 * @return Diem loi the tinh bang centipawn.
 */
int ai_eval(const Chess *g);

/**
 * @brief Tim nuoc di tot nhat cho ben dang den luot o do sau chi dinh.
 * @param g Trang thai ban co hien tai.
 * @param depth Do sau tim kiem (vd 1=Easy, 2=Medium, 3=Hard).
 * @param out_uci Bo dem nhan nuoc di UCI tot nhat (it nhat 6 byte).
 * @param out_eval_cp Con tro nhan diem danh gia cho Trang (co the NULL).
 * @return 1 neu tim duoc nuoc di hop le, 0 neu khong con nuoc di.
 */
int ai_best_move(const Chess *g, int depth, char out_uci[6], int *out_eval_cp);

#endif
