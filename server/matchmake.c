/*
 * matchmake.c - Hàng đợi ghép trận tự động theo điểm Elo và cấu hình đồng hồ
 *
 * Người phụ trách: Tạ Hoàng Việt
 * Mục đích module: nhận yêu cầu MATCHMAKE_JOIN / MATCHMAKE_CANCEL, quản lý hàng đợi
 *                  tối đa MAX_CLIENTS người chơi và tự động ghép cặp theo time_control
 *                  kèm cửa sổ Elo mở rộng dần từ 100 lên 400 điểm theo thời gian chờ.
 * Luồng xử lý chính:
 *   - Thêm vào hàng đợi: kiểm tra client rảnh -> kiểm tra time_control -> lưu entry ->
 *                        phản hồi "queued" và gọi thử matchmake_tick() ngay.
 *   - Chu kỳ ghép trận: dọn client mất kết nối/đã vào phòng -> duyệt cặp cùng
 *                       time_control trong rating_match_window() -> tạo phòng PvP.
 */

#include "matchmake.h"
#include "app.h"
#include "rating.h"
#include "tournament.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * MatchmakeEntry - Một phần tử đang chờ trong hàng đợi ghép trận tự động
 */
typedef struct {
    int active;             /* 1 nếu phần tử hàng đợi đang hoạt động */
    int client_idx;         /* Chỉ số client trong mảng clients[] */
    char time_control[24];  /* Cấu hình đồng hồ yêu cầu (vd "3+2", "5+0", "untimed") */
    time_t joined_at;       /* Mốc thời gian tham gia hàng đợi để tính cửa sổ Elo mở rộng */
} MatchmakeEntry;

static MatchmakeEntry queue[MAX_CLIENTS];

/**
 * @brief Gửi bản tin MATCHMAKE_STATUS thông báo trạng thái xếp hàng cho client.
 * @param i Chỉ số client nhận thông báo.
 * @param req Gói tin yêu cầu gốc (để dội lại request_id nếu có).
 * @param status Chuỗi trạng thái (vd "queued", "cancelled").
 * @param tc Chuỗi time_control đi kèm (có thể NULL khi hủy).
 */
static void send_matchmake_status(int i, const cJSON *req, const char *status, const char *tc) {
    cJSON *j = message("MATCHMAKE_STATUS");
    const char *id = json_string(req, "request_id");
    if (*id) cJSON_AddStringToObject(j, "request_id", id);
    cJSON_AddStringToObject(j, "status", status);
    if (tc && *tc) cJSON_AddStringToObject(j, "time_control", tc);
    emit(i, j);
    cJSON_Delete(j);
}

/**
 * @brief Kiểm tra tên lệnh JSON có thuộc nhóm ghép trận (MATCHMAKE_JOIN / MATCHMAKE_CANCEL) không.
 * @param type Chuỗi loại bản tin cần kiểm tra.
 * @return 1 nếu thuộc nhóm ghép trận, 0 nếu không.
 */
int matchmake_is_command(const char *type) {
    return strcmp(type, "MATCHMAKE_JOIN") == 0 ||
           strcmp(type, "MATCHMAKE_CANCEL") == 0;
}

/**
 * @brief Kiểm tra client có đang nằm trong hàng đợi tìm trận hay không.
 * @param client_idx Chỉ số client trong mảng clients[].
 * @return 1 nếu đang xếp hàng, 0 nếu không.
 */
int matchmake_is_queued(int client_idx) {
    for (int k = 0; k < MAX_CLIENTS; k++) {
        if (queue[k].active && queue[k].client_idx == client_idx) return 1;
    }
    return 0;
}

/**
 * @brief Gỡ client i khỏi hàng đợi ghép trận (gọi khi hủy, ngắt kết nối hoặc vào phòng).
 * @param i Chỉ số client cần loại bỏ.
 */
void matchmake_remove_client(int i) {
    for (int k = 0; k < MAX_CLIENTS; k++) {
        if (queue[k].active && queue[k].client_idx == i) {
            memset(&queue[k], 0, sizeof(queue[k]));
        }
    }
}

/**
 * @brief Xử lý lệnh MATCHMAKE_JOIN và MATCHMAKE_CANCEL cho client i.
 * @param i Chỉ số client trong mảng clients[].
 * @param req Gói tin JSON yêu cầu.
 */
void matchmake_handle(int i, const cJSON *req) {
    const char *type = json_string(req, "type");
    Client *c = &clients[i];

    if (strcmp(type, "MATCHMAKE_CANCEL") == 0) {
        if (!matchmake_is_queued(i)) {
            error(i, "NO_INVITE", req);
            return;
        }
        matchmake_remove_client(i);
        send_matchmake_status(i, req, "cancelled", NULL);
        lobby();
        return;
    }

    /* Bước 1: Kiểm tra trạng thái rảnh (chưa vào phòng/lời mời/hàng đợi/giải đấu) và tính hợp lệ của time_control. */
    if (c->room >= 0 || lobby_has_invite(i) || matchmake_is_queued(i) || tournament_is_playing(i)) {
        error(i, "BUSY", req);
        return;
    }

    const char *raw_tc = json_string(req, "time_control");
    const char *tc = (raw_tc && *raw_tc) ? raw_tc : "untimed";
    if (!clock_parse_control(tc, NULL, NULL, NULL)) {
        error(i, "BAD_TIME_CONTROL", req);
        return;
    }

    /* Bước 2: Đưa vào slot trống đầu tiên, báo trạng thái 'queued' và thử ghép cặp ngay. */
    int slot = -1;
    for (int k = 0; k < MAX_CLIENTS; k++) {
        if (!queue[k].active) {
            slot = k;
            break;
        }
    }
    if (slot < 0) {
        error(i, "SERVER_FULL", req);
        return;
    }

    memset(&queue[slot], 0, sizeof(queue[slot]));
    queue[slot].active = 1;
    queue[slot].client_idx = i;
    snprintf(queue[slot].time_control, sizeof(queue[slot].time_control), "%s", tc);
    queue[slot].joined_at = time(NULL);

    send_matchmake_status(i, req, "queued", queue[slot].time_control);
    lobby();
    matchmake_tick(queue[slot].joined_at);
}

/**
 * @brief Chạy định kỳ trong event loop để dọn hàng đợi và ghép cặp người chơi phù hợp Elo.
 *
 * Sử dụng rating_match_window(max_wait) với thời gian chờ lớn hơn trong cặp để
 * người chờ lâu không bị bỏ sót. Người xếp hàng trước được ưu tiên cầm quân Trắng.
 *
 * @param now Mốc thời gian hiện tại (giây epoch).
 */
void matchmake_tick(time_t now) {
    /* Bước 1: Dọn dẹp các entry có client đã ngắt kết nối, chưa đăng nhập hoặc đã vào phòng. */
    for (int k = 0; k < MAX_CLIENTS; k++) {
        if (!queue[k].active) continue;
        int idx = queue[k].client_idx;
        if (idx < 0 || idx >= MAX_CLIENTS || clients[idx].fd == NET_INVALID ||
            clients[idx].closing || !clients[idx].name[0] || clients[idx].room >= 0) {
            memset(&queue[k], 0, sizeof(queue[k]));
        }
    }

    /* Bước 2: Duyệt các cặp cùng time_control và so chênh lệch Elo với cửa sổ động theo thời gian chờ. */
    for (int a = 0; a < MAX_CLIENTS; a++) {
        if (!queue[a].active) continue;
        for (int b = a + 1; b < MAX_CLIENTS; b++) {
            if (!queue[b].active) continue;
            if (strcmp(queue[a].time_control, queue[b].time_control) != 0) continue;

            int idx_a = queue[a].client_idx;
            int idx_b = queue[b].client_idx;
            int elo_a = (clients[idx_a].elo > 0) ? clients[idx_a].elo : ELO_DEFAULT;
            int elo_b = (clients[idx_b].elo > 0) ? clients[idx_b].elo : ELO_DEFAULT;
            int diff = abs(elo_a - elo_b);

            int wait_a = (now > queue[a].joined_at) ? (int)(now - queue[a].joined_at) : 0;
            int wait_b = (now > queue[b].joined_at) ? (int)(now - queue[b].joined_at) : 0;
            int max_wait = (wait_a > wait_b) ? wait_a : wait_b;
            if (diff > rating_match_window(max_wait)) continue;

            /* Người vào hàng đợi sớm hơn được ưu tiên cầm quân Trắng. */
            int white_idx = (queue[a].joined_at <= queue[b].joined_at) ? idx_a : idx_b;
            int black_idx = (white_idx == idx_a) ? idx_b : idx_a;

            /* Bước 3: Tạo phòng PvP; nếu server đầy phòng thì giữ nguyên hàng đợi để thử lại sau. */
            int r = match_create_room(white_idx, black_idx, "pvp", queue[a].time_control, "");
            if (r == -1) return; /* SERVER_FULL: giữ hàng đợi để ghép khi có phòng trống */
            if (r < 0) continue;

            memset(&queue[a], 0, sizeof(queue[a]));
            memset(&queue[b], 0, sizeof(queue[b]));
            state(r, "", "");
            lobby();
            break;
        }
    }
}
