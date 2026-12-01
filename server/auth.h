/*
 * auth.h - Module quan ly tai khoan, bam mat khau va phien dang nhap (Khanh phu trach)
 *
 * Chuc nang: xu ly REGISTER, LOGIN, RESUME; bam/kiem tra mat khau bang OpenSSL (-lcrypto);
 *            cap va quan ly session_token phuc vu khop lai ket noi khi rot mang.
 */

#ifndef CHESS_AUTH_H
#define CHESS_AUTH_H

#include "cJSON.h"

/**
 * @brief Kiem tra ten lenh JSON co thuoc nhom xac thuc (REGISTER, LOGIN, RESUME) khong.
 * @param type Chuoi loai ban tin.
 * @return 1 neu thuoc nhom auth, 0 neu khong.
 */
int auth_is_command(const char *type);

/**
 * @brief Xu ly cac lenh REGISTER, LOGIN, RESUME cho client tai slot i.
 * @param i Chi so client trong mang clients[].
 * @param req Goi tin JSON yeu cau.
 */
void auth_handle(int i, const cJSON *req);

#endif
