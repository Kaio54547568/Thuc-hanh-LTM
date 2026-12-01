/*
 * client/ui_tournament.c - Khung giao dien Giai dau (Bracket UI) & Khach xem UDP (Loc phu trach)
 *
 * Huong dan trien khai:
 *   - Xu ly cac su kien WATCH_OK, UDP_STATE, TOURNAMENT_STATE, CHAT_MSG.
 *   - Hien thi so do nhanh dau Knockout 4/8 nguoi va khung chat khan gia/phong dau.
 */

#include "app.h"

void ui_tournament_handle_event(const char *type, const cJSON *msg) {
    /* TODO(Loc): Cap nhat UI giai dau, spectator UDP va chat phong dau. */
    (void)type;
    (void)msg;
}
