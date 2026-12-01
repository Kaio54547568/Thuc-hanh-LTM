/*
 * tournament.h - Quan ly giai dau mini Knockout 4/8 nguoi (Khanh phu trach)
 *
 * Chuc nang: tao giai dau, cho nguoi choi tham gia/roi giai, ghep nhanh dau,
 *            khoi tao phong cho tung vong va day nguoi thang vao vong sau.
 */

#ifndef CHESS_TOURNAMENT_H
#define CHESS_TOURNAMENT_H

#include "cJSON.h"

/**
 * @brief Kiem tra ten lenh JSON co thuoc nhom giai dau (TOURNAMENT_*) khong.
 */
int tournament_is_command(const char *type);

/**
 * @brief Xu ly cac lenh TOURNAMENT_LIST/CREATE/JOIN/LEAVE/START cho client i.
 */
void tournament_handle(int i, const cJSON *req);

/**
 * @brief Thong bao cho giai dau khi mot van dau (game_id) vua ket thuc de day nhanh.
 */
void tournament_on_game_finish(int game_id, const char *result);

#endif
