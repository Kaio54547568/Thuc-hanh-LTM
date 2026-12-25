/*
 * crypto.h - Tien ich bam mat khau va sinh token ngau nhien bang OpenSSL (Khanh phu trach)
 *
 * Chuc nang:
 *   - Bam mat khau theo chuan PBKDF2-HMAC-SHA256 kem salt ngau nhien 16 byte.
 *   - Kiem tra mat khau bang so sanh hang thoi gian (CRYPTO_memcmp).
 *   - Sinh chuoi hex ngau nhien an toan (RAND_bytes) cho session_token va token UDP.
 * Ghi chu: thuan C11 + OpenSSL (-lcrypto), khong phu thuoc socket/SQLite/GTK de unit test doc lap.
 */

#ifndef CHESS_CRYPTO_H
#define CHESS_CRYPTO_H

#include <stddef.h>

#define CRYPTO_HASH_MAX 128

/**
 * @brief Bam mat khau bang PBKDF2-HMAC-SHA256 voi salt ngau nhien 16 byte.
 * @param password Mat khau goc (toi thieu 1 ky tu).
 * @param out Bo dem nhan chuoi dinh dang "pbkdf2$<iter>$<salt_hex>$<hash_hex>".
 * @param out_cap Kich thuoc toi da cua out (khuyen nghi >= 128 byte).
 * @return 1 neu thanh cong, 0 neu tham so sai hoac loi OpenSSL.
 */
int crypto_hash_password(const char *password, char *out, size_t out_cap);

/**
 * @brief Xac minh mat khau dau vao khop voi chuoi bam da luu trong DB.
 * @param password Mat khau nguoi dung nhap.
 * @param stored_hash Chuoi bam lay tu users.password_hash.
 * @return 1 neu khop, 0 neu sai mat khau hoac dinh dang hash khong hop le.
 */
int crypto_verify_password(const char *password, const char *stored_hash);

/**
 * @brief Sinh chuoi hex ngau nhien gom (byte_len * 2) ky tu.
 * @param out Bo dem ket qua (kich thuoc toi thieu byte_len * 2 + 1).
 * @param byte_len So byte ngau nhien can sinh (vd 32 byte cho token 64-hex).
 * @return 1 neu thanh cong, 0 neu loi RNG.
 */
int crypto_random_hex(char *out, size_t byte_len);

#endif
