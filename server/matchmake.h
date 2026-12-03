/*
 * matchmake.h - Hang doi ghep tran tu dong theo trinh do Elo (Viet phu trach)
 *
 * Chuc nang: quan ly nguoi choi dang tim tran, ghep cap theo khoang chenh lech Elo
 *            (mo rong dan theo thoi gian cho) va huy hang doi khi ngat ket noi.
 */

#ifndef CHESS_MATCHMAKE_H
#define CHESS_MATCHMAKE_H

#include "cJSON.h"
#include <time.h>

/**
 * @brief Kiem tra ten lenh JSON co thuoc nhom ghep tran (MATCHMAKE_*) khong.
 */
int matchmake_is_command(const char *type);

/**
 * @brief Xu ly lenh MATCHMAKE_JOIN va MATCHMAKE_CANCEL tu client i.
 */
void matchmake_handle(int i, const cJSON *req);

/**
 * @brief Loai bo client i khoi hang doi tim tran khi ngat ket noi hoac vao tran khac.
 */
void matchmake_remove_client(int i);

/**
 * @brief Kiem tra client i co dang trong hang doi tim tran khong.
 */
int matchmake_is_queued(int client_idx);

/**
 * @brief Chay dinh ky trong event loop de tim va ghep cap hai nguoi choi phu hop Elo.
 */
void matchmake_tick(time_t now);

#endif
