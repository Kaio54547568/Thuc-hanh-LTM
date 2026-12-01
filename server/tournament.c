/*
 * tournament.c - Khung cai dat che do Giai dau mini (Khanh phu trach)
 */

#include "tournament.h"
#include "app.h"
#include <string.h>

int tournament_is_command(const char *type) {
    return strncmp(type, "TOURNAMENT_", 11) == 0;
}

void tournament_handle(int i, const cJSON *req) {
    /* TODO(Khanh): Cai dat TOURNAMENT_LIST/CREATE/JOIN/LEAVE/START theo docs/GIAO_THUC.md. */
    error(i, "NOT_IMPLEMENTED", req);
}

void tournament_on_game_finish(int game_id, const char *result) {
    /* TODO(Khanh): Cap nhat ket qua nhanh dau va mo cap vong tiep theo. */
    (void)game_id;
    (void)result;
}
