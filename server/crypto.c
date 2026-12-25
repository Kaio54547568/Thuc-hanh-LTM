/*
 * crypto.c - Cai dat bam mat khau PBKDF2-HMAC-SHA256 va sinh token bang OpenSSL
 */

#include "crypto.h"
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PBKDF2_ITERATIONS 100000
#define SALT_BYTES        16
#define HASH_BYTES        32

static void bytes_to_hex(const unsigned char *in, size_t len, char *out) {
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < len; i++) {
        out[i * 2] = hex[(in[i] >> 4) & 0x0f];
        out[i * 2 + 1] = hex[in[i] & 0x0f];
    }
    out[len * 2] = '\0';
}

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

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

int crypto_random_hex(char *out, size_t byte_len) {
    if (!out || byte_len == 0 || byte_len > 64) return 0;
    unsigned char buf[64];
    if (RAND_bytes(buf, (int)byte_len) != 1) return 0;
    bytes_to_hex(buf, byte_len, out);
    OPENSSL_cleanse(buf, byte_len);
    return 1;
}

int crypto_hash_password(const char *password, char *out, size_t out_cap) {
    if (!password || !*password || !out || out_cap < 120) return 0;

    unsigned char salt[SALT_BYTES];
    unsigned char dk[HASH_BYTES];
    if (RAND_bytes(salt, SALT_BYTES) != 1) return 0;

    int ok = PKCS5_PBKDF2_HMAC(password, (int)strlen(password),
                               salt, SALT_BYTES, PBKDF2_ITERATIONS,
                               EVP_sha256(), HASH_BYTES, dk);
    if (ok != 1) return 0;

    char salt_hex[SALT_BYTES * 2 + 1];
    char dk_hex[HASH_BYTES * 2 + 1];
    bytes_to_hex(salt, SALT_BYTES, salt_hex);
    bytes_to_hex(dk, HASH_BYTES, dk_hex);
    OPENSSL_cleanse(dk, sizeof(dk));

    int n = snprintf(out, out_cap, "pbkdf2$%d$%s$%s", PBKDF2_ITERATIONS, salt_hex, dk_hex);
    return (n > 0 && (size_t)n < out_cap) ? 1 : 0;
}

int crypto_verify_password(const char *password, const char *stored_hash) {
    if (!password || !stored_hash) return 0;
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

    unsigned char salt[SALT_BYTES];
    unsigned char expected[HASH_BYTES];
    unsigned char actual[HASH_BYTES];
    if (!hex_to_bytes(p_salt, salt_hex_len, salt, SALT_BYTES)) return 0;
    if (!hex_to_bytes(p_dk, dk_hex_len, expected, HASH_BYTES)) return 0;

    if (PKCS5_PBKDF2_HMAC(password, (int)strlen(password),
                          salt, SALT_BYTES, (int)iter,
                          EVP_sha256(), HASH_BYTES, actual) != 1) {
        return 0;
    }

    int match = (CRYPTO_memcmp(actual, expected, HASH_BYTES) == 0) ? 1 : 0;
    OPENSSL_cleanse(actual, sizeof(actual));
    return match;
}
