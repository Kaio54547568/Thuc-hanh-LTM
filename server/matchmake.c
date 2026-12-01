/*
 * matchmake.c - Khung cai dat ghep tran theo diem Elo (Viet phu trach)
 */

#include "matchmake.h"
#include "app.h"
#include <string.h>

int matchmake_is_command(const char *type) {
    return strcmp(type, "MATCHMAKE_JOIN") == 0 ||
           strcmp(type, "MATCHMAKE_CANCEL") == 0;
}

void matchmake_handle(int i, const cJSON *req) {
    /* TODO(Viet): Cai dat hang doi MATCHMAKE_JOIN / MATCHMAKE_CANCEL theo docs/GIAO_THUC.md. */
    error(i, "NOT_IMPLEMENTED", req);
}

void matchmake_remove_client(int i) {
    /* TODO(Viet): Xoa client khoi hang doi khi roi mang. */
    (void)i;
}

void matchmake_tick(time_t now) {
    /* TODO(Viet): Duyet hang doi va ghep cap hai nguoi choi phu hop Elo. */
    (void)now;
}
