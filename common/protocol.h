/*
 * protocol.h - Dong goi/giai goi khung ban tin TCP (Length-Prefixed JSON)
 *
 * Chuc nang: tach ranh gioi ban tin tren dong byte TCP bang header 4 byte
 *            do dai (network byte order) va quan ly hang doi gui/nhan khong chan.
 */

#ifndef CHESS_PROTOCOL_H
#define CHESS_PROTOCOL_H

#include "net.h"
#include "cJSON.h"

#define FRAME_MAX 65536             /* Kich thuoc JSON toi da moi ban tin (64 KB, du cho REPLAY/HISTORY) */
#define STREAM_CAP (FRAME_MAX * 4)  /* Suc chua bo dem dong (256 KB) tranh ngat slow client qua som */

/* Bo dem dong byte cho mot chieu doc hoac ghi cua socket TCP. */
typedef struct {
    unsigned char data[STREAM_CAP]; /* Vung nho luu byte cho xu ly / cho gui */
    size_t size;                    /* So byte hop le hien co trong data */
} Stream;

/**
 * @brief Nap them byte tho nhan tu socket vao bo dem Stream.
 * @param s Con tro Stream dich.
 * @param bytes Du lieu byte vua doc duoc.
 * @param count So byte can nap.
 * @return 0 neu thanh cong, -1 neu bo dem Stream bi tran (vuot STREAM_CAP).
 */
int stream_feed(Stream *s, const void *bytes, size_t count);

/**
 * @brief Tach va parse ban tin JSON tiep theo tu Stream neu da du byte.
 * @param s Con tro Stream dau vao.
 * @param json Con tro nhan doi tuong cJSON (caller phai goi cJSON_Delete khi tra ve 1).
 * @return 1 neu tach duoc 1 JSON object hop le, 0 neu chua du byte, -1 neu khung/JSON sai.
 */
int stream_next(Stream *s, cJSON **json);

/**
 * @brief Dong goi mot cJSON object thanh frame (4-byte big-endian + JSON) vao Stream gui.
 * @param s Con tro Stream dau ra.
 * @param json Doi tuong JSON can gui.
 * @return 0 neu xep hang thanh cong, -1 neu JSON qua dai hoac tran hang doi gui.
 */
int stream_queue(Stream *s, const cJSON *json);

/**
 * @brief Day du lieu con ton trong Stream ra socket TCP o che do non-blocking.
 * @param s Con tro Stream gui.
 * @param fd Socket TCP dich.
 * @return 0 neu da gui het hoac dang cho kernel san sang (would block), -1 neu mat ket noi.
 */
int stream_flush(Stream *s, socket_t fd);

/**
 * @brief Lay an toan gia tri chuoi cua mot khoa trong JSON object.
 * @param j Doi tuong cJSON.
 * @param key Ten khoa can doc.
 * @return Chuoi gia tri neu hop le, nguoc lai tra ve "" (khong bao gio NULL).
 */
const char *json_string(const cJSON *j, const char *key);

/**
 * @brief Tao nhanh mot JSON object ban tin moi voi truong "type".
 * @param type Ten loai ban tin (vd "HELLO", "MOVE", "STATE").
 * @return Con tro cJSON moi cap phat (caller chiu trach nhiem cJSON_Delete).
 */
cJSON *message(const char *type);

#endif
