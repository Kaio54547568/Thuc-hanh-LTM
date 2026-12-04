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

/**
 * @brief Cap phien tam (session_token) cho guest khi dang nhap bang HELLO de ho tro RESUME trong 15s.
 */
void auth_issue_guest_token(int i, char out_token[65]);

/**
 * @brief Cap nhat trang thai phien khi client i ngat ket noi (luu room/game/side neu dang cho reconnect).
 */
void auth_on_disconnect(int i, int room_idx, int game_id, int side);

/**
 * @brief Xoa lien ket phong khoi tat ca phien khi van dau game_id da ket thuc.
 */
void auth_clear_room_sessions(int game_id);

/**
 * @brief Kiem tra ten nguoi choi co dang giu cho reconnect trong phong chua het han grace khong.
 */
int auth_name_in_grace(const char *name);

#endif
