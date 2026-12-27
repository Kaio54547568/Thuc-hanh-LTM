/*
 * crypto.h - Giao diện tiện ích băm mật khẩu và sinh token ngẫu nhiên bằng OpenSSL
 *
 * Người phụ trách: Đinh Ngọc Khánh
 * Mục đích module:
 *   - Băm mật khẩu theo chuẩn PBKDF2-HMAC-SHA256 kèm salt ngẫu nhiên 16 byte.
 *   - Xác minh mật khẩu bằng so sánh hằng thời gian (CRYPTO_memcmp) chống timing attack.
 *   - Sinh chuỗi hex ngẫu nhiên an toàn mật mã (RAND_bytes) cho session_token và token UDP.
 * Ghi chú: thuần C11 + OpenSSL (-lcrypto), không phụ thuộc socket/SQLite/GTK để unit test độc lập.
 */

#ifndef CHESS_CRYPTO_H
#define CHESS_CRYPTO_H

#include <stddef.h>

#define CRYPTO_HASH_MAX 128 /* Kích thước tối đa của chuỗi hash "pbkdf2$<iter>$<salt_hex>$<hash_hex>" */

/**
 * @brief Băm mật khẩu bằng PBKDF2-HMAC-SHA256 với salt ngẫu nhiên 16 byte.
 * @param password Mật khẩu gốc (tối thiểu 1 ký tự).
 * @param out Bộ đệm nhận chuỗi định dạng "pbkdf2$<iter>$<salt_hex>$<hash_hex>".
 * @param out_cap Kích thước tối đa của out (khuyến nghị >= 128 byte).
 * @return 1 nếu thành công, 0 nếu tham số sai hoặc lỗi OpenSSL.
 */
int crypto_hash_password(const char *password, char *out, size_t out_cap);

/**
 * @brief Xác minh mật khẩu đầu vào khớp với chuỗi băm đã lưu trong DB.
 * @param password Mật khẩu người dùng nhập.
 * @param stored_hash Chuỗi băm lấy từ cột users.password_hash.
 * @return 1 nếu khớp, 0 nếu sai mật khẩu hoặc định dạng hash không hợp lệ.
 */
int crypto_verify_password(const char *password, const char *stored_hash);

/**
 * @brief Sinh chuỗi hex ngẫu nhiên an toàn gồm (byte_len * 2) ký tự.
 * @param out Bộ đệm kết quả (kích thước tối thiểu byte_len * 2 + 1).
 * @param byte_len Số byte ngẫu nhiên cần sinh (vd 32 byte cho token 64-hex).
 * @return 1 nếu thành công, 0 nếu lỗi bộ sinh số ngẫu nhiên (RNG).
 */
int crypto_random_hex(char *out, size_t byte_len);

#endif
