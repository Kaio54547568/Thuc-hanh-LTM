/*
 * crypto.c - Cài đặt băm mật khẩu PBKDF2-HMAC-SHA256 và sinh token bằng OpenSSL
 *
 * Người phụ trách: Đinh Ngọc Khánh
 * Mục đích module: bảo vệ mật khẩu bằng PBKDF2-HMAC-SHA256 (100.000 vòng, salt 16 byte)
 *                  và sinh token ngẫu nhiên an toàn mật mã cho phiên TCP/UDP.
 * Định dạng lưu trữ trong DB: "pbkdf2$<iter>$<salt_hex>$<hash_hex>"
 *   - <iter>: số vòng lặp PBKDF2 (mặc định 100000, cho phép nâng cấp về sau).
 *   - <salt_hex>: 32 ký tự hex tương ứng 16 byte salt ngẫu nhiên từ RAND_bytes.
 *   - <hash_hex>: 64 ký tự hex tương ứng 32 byte khóa dẫn xuất SHA-256.
 * Luồng xử lý chính: chuyển đổi hex <-> byte, gọi OpenSSL (RAND_bytes,
 *                    PKCS5_PBKDF2_HMAC, CRYPTO_memcmp) và xóa bộ đệm nhạy cảm
 *                    bằng OPENSSL_cleanse() trước khi rời hàm.
 */

#include "crypto.h"
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PBKDF2_ITERATIONS 100000 /* 100.000 vòng lặp giúp làm chậm đáng kể tấn công dò mật khẩu brute-force */
#define SALT_BYTES        16     /* Salt ngẫu nhiên 16 byte (128 bit) chống rainbow table và trùng hash giữa các tài khoản */
#define HASH_BYTES        32     /* Độ dài khóa dẫn xuất SHA-256 (32 byte = 256 bit) */

/**
 * @brief Chuyển mảng byte nhị phân sang chuỗi hex chữ thường kết thúc bằng '\0'.
 * @param in Mảng byte đầu vào.
 * @param len Số byte cần mã hóa.
 * @param out Bộ đệm đích (kích thước tối thiểu len * 2 + 1).
 */
static void bytes_to_hex(const unsigned char *in, size_t len, char *out) {
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < len; i++) {
        out[i * 2] = hex[(in[i] >> 4) & 0x0f];
        out[i * 2 + 1] = hex[in[i] & 0x0f];
    }
    out[len * 2] = '\0';
}

/**
 * @brief Đổi một ký tự hex ('0'-'9', 'a'-'f', 'A'-'F') sang giá trị 4 bit (0..15).
 * @param c Ký tự hex cần giải mã.
 * @return Giá trị nguyên 0..15 nếu hợp lệ, -1 nếu ký tự không phải hex.
 */
static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/**
 * @brief Giải mã chuỗi hex độ dài chẵn sang mảng byte nhị phân.
 * @param hex Chuỗi hex đầu vào.
 * @param hex_len Độ dài chuỗi hex (phải đúng bằng out_len * 2).
 * @param out Bộ đệm byte đầu ra.
 * @param out_len Số byte mong đợi.
 * @return 1 nếu giải mã thành công, 0 nếu sai độ dài hoặc có ký tự ngoài hex.
 */
static int hex_to_bytes(const char *hex, size_t hex_len, unsigned char *out, size_t out_len) {
    if (hex_len != out_len * 2) return 0;
    for (size_t i = 0; i < out_len; i++) {
        int hi = hex_nibble(hex[i * 2]);
        int lo = hex_nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return 0;
        out[i] = (unsigned char)((hi << 4) | lo);
    }
    return 1;
}

/**
 * @brief Sinh chuỗi hex ngẫu nhiên an toàn gồm (byte_len * 2) ký tự.
 *
 * Dùng OpenSSL RAND_bytes() (CSPRNG) để token không thể đoán trước; sau khi đổi
 * sang hex sẽ gọi OPENSSL_cleanse() xóa sạch byte ngẫu nhiên gốc khỏi bộ nhớ stack.
 *
 * @param out Bộ đệm kết quả (kích thước tối thiểu byte_len * 2 + 1).
 * @param byte_len Số byte ngẫu nhiên cần sinh (1..64 byte).
 * @return 1 nếu thành công, 0 nếu tham số không hợp lệ hoặc lỗi RNG.
 */
int crypto_random_hex(char *out, size_t byte_len) {
    if (!out || byte_len == 0 || byte_len > 64) return 0;
    // Bước 1: Lấy byte ngẫu nhiên an toàn mật mã từ bộ sinh CSPRNG của OpenSSL
    unsigned char buf[64];
    if (RAND_bytes(buf, (int)byte_len) != 1) return 0;
    // Bước 2: Chuyển sang chuỗi hex và xóa sạch bộ đệm nhị phân trên stack để tránh rò rỉ
    bytes_to_hex(buf, byte_len, out);
    OPENSSL_cleanse(buf, byte_len);
    return 1;
}

/**
 * @brief Băm mật khẩu theo chuẩn PBKDF2-HMAC-SHA256 kèm salt ngẫu nhiên 16 byte.
 *
 * Chuỗi xuất ra có định dạng "pbkdf2$<iter>$<salt_hex>$<hash_hex>" giúp lưu kèm
 * cả số vòng lặp và salt riêng của từng người dùng ngay trong một cột DB.
 *
 * @param password Mật khẩu gốc (tối thiểu 1 ký tự).
 * @param out Bộ đệm nhận chuỗi băm định dạng pbkdf2$.
 * @param out_cap Kích thước tối đa của out (tối thiểu 120 byte).
 * @return 1 nếu thành công, 0 nếu tham số sai hoặc lỗi OpenSSL.
 */
int crypto_hash_password(const char *password, char *out, size_t out_cap) {
    if (!password || !*password || !out || out_cap < 120) return 0;

    // Bước 1: Sinh salt ngẫu nhiên 16 byte để hai tài khoản đặt cùng mật khẩu vẫn có hash khác nhau
    unsigned char salt[SALT_BYTES];
    unsigned char dk[HASH_BYTES];
    if (RAND_bytes(salt, SALT_BYTES) != 1) return 0;

    // Bước 2: Chạy PBKDF2-HMAC-SHA256 lặp 100.000 vòng (cố tình làm chậm kẻ tấn công brute-force nếu lộ DB)
    int ok = PKCS5_PBKDF2_HMAC(password, (int)strlen(password),
                               salt, SALT_BYTES, PBKDF2_ITERATIONS,
                               EVP_sha256(), HASH_BYTES, dk);
    if (ok != 1) return 0;

    // Bước 3: Chuyển salt và khóa dẫn xuất sang hex, sau đó xóa sạch mảng byte nhạy cảm trong RAM
    char salt_hex[SALT_BYTES * 2 + 1];
    char dk_hex[HASH_BYTES * 2 + 1];
    bytes_to_hex(salt, SALT_BYTES, salt_hex);
    bytes_to_hex(dk, HASH_BYTES, dk_hex);
    OPENSSL_cleanse(dk, sizeof(dk));

    // Bước 4: Đóng gói thành chuỗi tự mô tả "pbkdf2$<số_vòng>$<salt_hex>$<hash_hex>" để lưu vào SQLite
    int n = snprintf(out, out_cap, "pbkdf2$%d$%s$%s", PBKDF2_ITERATIONS, salt_hex, dk_hex);
    return (n > 0 && (size_t)n < out_cap) ? 1 : 0;
}

/**
 * @brief Xác minh mật khẩu đầu vào khớp với chuỗi băm PBKDF2 đã lưu trong DB.
 *
 * Dùng CRYPTO_memcmp() để so sánh hai digest theo thời gian hằng (constant-time),
 * tránh rò rỉ số byte khớp qua chênh lệch thời gian phản hồi (timing attack).
 *
 * @param password Mật khẩu người dùng nhập.
 * @param stored_hash Chuỗi băm định dạng "pbkdf2$<iter>$<salt_hex>$<hash_hex>".
 * @return 1 nếu khớp, 0 nếu sai mật khẩu hoặc định dạng hash không hợp lệ.
 */
int crypto_verify_password(const char *password, const char *stored_hash) {
    if (!password || !stored_hash) return 0;
    // Bước 1: Kiểm tra tiền tố và tách số vòng lặp, salt_hex, hash_hex từ chuỗi đã lưu trong DB
    if (strncmp(stored_hash, "pbkdf2$", 7) != 0) return 0;

    const char *p_iter = stored_hash + 7;
    char *end = NULL;
    long iter = strtol(p_iter, &end, 10);
    if (!end || *end != '$' || iter < 1000 || iter > 5000000) return 0;

    const char *p_salt = end + 1;
    const char *sep = strchr(p_salt, '$');
    if (!sep) return 0;

    size_t salt_hex_len = (size_t)(sep - p_salt);
    const char *p_dk = sep + 1;
    size_t dk_hex_len = strlen(p_dk);

    // Bước 2: Giải mã salt (16 byte) và digest kỳ vọng (32 byte) từ dạng hex về nhị phân
    unsigned char salt[SALT_BYTES];
    unsigned char expected[HASH_BYTES];
    unsigned char actual[HASH_BYTES];
    if (!hex_to_bytes(p_salt, salt_hex_len, salt, SALT_BYTES)) return 0;
    if (!hex_to_bytes(p_dk, dk_hex_len, expected, HASH_BYTES)) return 0;

    // Bước 3: Băm lại mật khẩu người dùng vừa nhập với đúng salt và số vòng lặp đã lưu
    if (PKCS5_PBKDF2_HMAC(password, (int)strlen(password),
                          salt, SALT_BYTES, (int)iter,
                          EVP_sha256(), HASH_BYTES, actual) != 1) {
        return 0;
    }

    // Bước 4: So sánh hằng thời gian bằng CRYPTO_memcmp (chống tấn công đo thời gian) rồi xóa bộ đệm tạm
    int match = (CRYPTO_memcmp(actual, expected, HASH_BYTES) == 0) ? 1 : 0;
    OPENSSL_cleanse(actual, sizeof(actual));
    return match;
}
