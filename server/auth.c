/*
 * auth.c - Khung cai dat xac thuc tai khoan va phien dang nhap (Khanh phu trach)
 *
 * Huong dan trien khai:
 *   - Dung storage_create_user() va storage_find_user() tu server/storage.h.
 *   - Dung OpenSSL <openssl/evp.h> (PKCS5_PBKDF2_HMAC) + <openssl/rand.h> (RAND_bytes)
 *     de bam mat khau kem salt va sinh session_token an toan.
 */

#include "auth.h"
#include "app.h"
#include <string.h>

int auth_is_command(const char *type) {
    return strcmp(type, "REGISTER") == 0 ||
           strcmp(type, "LOGIN") == 0 ||
           strcmp(type, "RESUME") == 0;
}

void auth_handle(int i, const cJSON *req) {
    /* TODO(Khanh): Cai dat REGISTER, LOGIN, RESUME theo docs/GIAO_THUC.md muc 2. */
    error(i, "NOT_IMPLEMENTED", req);
}
