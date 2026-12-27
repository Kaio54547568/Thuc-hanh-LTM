/*
 * tournament.c - Quản lý giải đấu mini Knockout 4/8 người
 *
 * Người phụ trách: Nguyễn Sĩ Lộc
 * Mục đích module: duy trì trạng thái giải đấu loại trực tiếp (4 hoặc 8 suất),
 *                  ghép cặp hạt giống đầu-cuối, bù AI, tạo phòng đấu qua matchmake
 *                  và tự động đẩy người thắng lên vòng bán kết / chung kết.
 * Luồng xử lý chính:
 *   - TOURNAMENT_CREATE / LIST / JOIN / LEAVE / START: quản lý phòng chờ và khởi tạo nhánh.
 *   - fill_ai: điền bot AI vào các suất còn thiếu khi bắt đầu giải nếu bật tùy chọn.
 *   - launch_match(): xử lý Human vs Human, Human vs AI, AI vs AI và bỏ cuộc/walkover.
 *   - tournament_on_game_finish(): lưu kết quả, đẩy nhánh và công bố nhà vô địch.
 */

#include "tournament.h"
#include "app.h"
#include "matchmake.h"
#include "rating.h"
#include <stdio.h>
#include <string.h>

#define MAX_TOURNAMENTS 4 /* Số giải đấu lưu đồng thời tối đa trong RAM của server */
#define MAX_T_PLAYERS   8 /* Số người chơi tối đa mỗi giải Knockout (4 hoặc 8 suất) */
#define MAX_T_MATCHES   7 /* Tổng số trận tối đa của giải 8 người (4 tứ kết + 2 bán kết + 1 chung kết) */

/* Thông tin một suất tham dự (người chơi thật hoặc bot AI) trong giải đấu. */
typedef struct {
    int active;         /* 1 nếu suất đang được sử dụng */
    int is_ai;          /* 1 nếu là bot AI bù vào cho đủ nhánh */
    int client_slot;    /* Chỉ số trong mảng clients[] (-1 nếu là AI hoặc đã thoát) */
    int user_id;        /* Khóa chính users.id trong SQLite (0 nếu là AI/guest) */
    char name[25];      /* Tên hiển thị trên nhánh đấu */
    int elo;            /* Elo dùng để xếp hạng và phân định tie-break khi hòa/hủy */
} TPlayer;

/* Thông tin một cặp đấu thuộc một vòng của nhánh Knockout. */
typedef struct {
    int round_num;      /* Số vòng: 1 = Tứ kết (8 người) hoặc Bán kết (4 người), 2/3 = vòng sau */
    int slot_num;       /* Thứ tự cặp đấu trong vòng (bắt đầu từ 0) */
    int p_idx[2];       /* Chỉ số 2 đấu thủ trong t->players[] (-1 nếu chưa xác định) */
    int game_id;        /* games.id trong SQLite (0 nếu xử thắng walkover hoặc AI vs AI) */
    int winner_p_idx;   /* Chỉ số người thắng trong t->players[] (-1 nếu chưa xong) */
    char status[16];    /* Trạng thái cặp đấu: "pending", "playing", "done" */
} TMatch;

/* Trạng thái đầy đủ của một giải đấu mini Knockout trong bộ nhớ server. */
typedef struct {
    int active;             /* 1 nếu khe giải đấu đang được dùng */
    int id;                 /* tournaments.id tương ứng trong SQLite */
    int host_slot;          /* Slot client tạo giải (-1 nếu chủ phòng đã rời) */
    char name[48];          /* Tên hiển thị của giải đấu */
    int max_players;        /* Quy mô giải: 4 hoặc 8 người */
    int total_rounds;       /* Tổng số vòng: 2 (với 4 người) hoặc 3 (với 8 người) */
    char time_control[24];  /* Cấu hình đồng hồ áp dụng chung cho mọi ván trong giải */
    int fill_ai;            /* 1 nếu cho phép bù bot AI vào chỗ trống khi bắt đầu */
    char status[16];        /* Trạng thái giải: "waiting", "running", "finished" */
    int round;              /* Số thứ tự vòng đấu đang diễn ra (0 khi chờ) */
    int player_count;       /* Số suất hiện có trong mảng players[] */
    TPlayer players[MAX_T_PLAYERS]; /* Danh sách đấu thủ tham dự giải */
    int match_count;        /* Tổng số cặp đấu đã sinh trong mảng matches[] */
    TMatch matches[MAX_T_MATCHES];  /* Danh sách toàn bộ cặp đấu qua các vòng */
    int winner_p_idx;       /* Chỉ số nhà vô địch trong players[] (-1 nếu chưa xong) */
} Tournament;

/* Bảng lưu tối đa MAX_TOURNAMENTS giải đấu ngay trong luồng event loop duy nhất. */
static Tournament tournaments[MAX_TOURNAMENTS];

/**
 * @brief Tìm giải đấu đang hoạt động theo tournament_id của SQLite.
 * @param id ID giải đấu cần tìm.
 * @return Con trỏ Tournament nếu tìm thấy, NULL nếu không tồn tại hoặc id <= 0.
 */
static Tournament *find_tournament(int id) {
    if (id <= 0) return NULL;
    for (int k = 0; k < MAX_TOURNAMENTS; k++) {
        if (tournaments[k].active && tournaments[k].id == id) return &tournaments[k];
    }
    return NULL;
}

/**
 * @brief Tìm vị trí của một client người thật trong danh sách đấu thủ của giải.
 * @param t Con trỏ giải đấu cần tra cứu.
 * @param client_slot Chỉ số slot của client trong mảng clients[].
 * @return Chỉ số trong t->players[] nếu có mặt, -1 nếu không tìm thấy.
 */
static int find_player_in_tournament(const Tournament *t, int client_slot) {
    for (int p = 0; p < t->player_count; p++) {
        if (t->players[p].active && !t->players[p].is_ai &&
            t->players[p].client_slot == client_slot) {
            return p;
        }
    }
    return -1;
}

/**
 * @brief Đóng gói toàn bộ thông tin giải đấu (danh sách người chơi và nhánh đấu) sang JSON.
 * @param t Con trỏ giải đấu cần tuần tự hóa.
 * @param type Tên loại bản tin JSON (vd "TOURNAMENT_STATE").
 * @param request_id Mã yêu cầu để đối chiếu phía client (có thể NULL).
 * @return Đối tượng cJSON mới cấp phát (bên gọi chịu trách nhiệm cJSON_Delete).
 */
static cJSON *build_tournament_json(const Tournament *t, const char *type, const char *request_id) {
    cJSON *j = message(type);
    if (request_id && *request_id) cJSON_AddStringToObject(j, "request_id", request_id);
    cJSON_AddNumberToObject(j, "tournament_id", t->id);
    cJSON_AddStringToObject(j, "name", t->name);
    cJSON_AddNumberToObject(j, "max_players", t->max_players);
    cJSON_AddStringToObject(j, "time_control", t->time_control);
    cJSON_AddBoolToObject(j, "fill_ai", t->fill_ai != 0);
    cJSON_AddStringToObject(j, "status", t->status);
    cJSON_AddNumberToObject(j, "round", t->round);
    cJSON_AddStringToObject(j, "winner",
                            (t->winner_p_idx >= 0) ? t->players[t->winner_p_idx].name : "");

    cJSON *parr = cJSON_AddArrayToObject(j, "players");
    for (int p = 0; p < t->player_count; p++) {
        cJSON *pj = cJSON_CreateObject();
        cJSON_AddStringToObject(pj, "name", t->players[p].name);
        cJSON_AddNumberToObject(pj, "elo", t->players[p].elo);
        cJSON_AddBoolToObject(pj, "is_ai", t->players[p].is_ai != 0);
        cJSON_AddItemToArray(parr, pj);
    }

    cJSON *marr = cJSON_AddArrayToObject(j, "matches");
    for (int m = 0; m < t->match_count; m++) {
        const TMatch *tm = &t->matches[m];
        cJSON *mj = cJSON_CreateObject();
        cJSON_AddNumberToObject(mj, "round", tm->round_num);
        cJSON_AddNumberToObject(mj, "slot", tm->slot_num);
        cJSON_AddStringToObject(mj, "white", (tm->p_idx[0] >= 0) ? t->players[tm->p_idx[0]].name : "");
        cJSON_AddStringToObject(mj, "black", (tm->p_idx[1] >= 0) ? t->players[tm->p_idx[1]].name : "");
        cJSON_AddNumberToObject(mj, "game_id", tm->game_id);
        cJSON_AddStringToObject(mj, "winner",
                                (tm->winner_p_idx >= 0) ? t->players[tm->winner_p_idx].name : "");
        cJSON_AddStringToObject(mj, "status", tm->status);
        cJSON_AddItemToArray(marr, mj);
    }
    return j;
}

/**
 * @brief Phát bản tin TOURNAMENT_STATE tới tất cả đấu thủ còn kết nối và một client bổ sung (nếu có).
 * @param t Con trỏ giải đấu cần phát trạng thái.
 * @param extra_slot Slot client bổ sung cần nhận thông báo (vd người vừa rời/khởi tạo, truyền -1 nếu bỏ qua).
 */
static void broadcast_tournament_state(const Tournament *t, int extra_slot) {
    cJSON *ev = build_tournament_json(t, "TOURNAMENT_STATE", NULL);
    /* Dùng mảng cờ sent[] để tránh gửi trùng 2 lần nếu extra_slot cũng nằm trong danh sách đấu thủ. */
    int sent[MAX_CLIENTS] = {0};

    for (int p = 0; p < t->player_count; p++) {
        int s = t->players[p].client_slot;
        if (s >= 0 && s < MAX_CLIENTS && clients[s].fd != NET_INVALID && !clients[s].closing) {
            emit(s, ev);
            sent[s] = 1;
        }
    }
    if (extra_slot >= 0 && extra_slot < MAX_CLIENTS &&
        clients[extra_slot].fd != NET_INVALID && !sent[extra_slot]) {
        emit(extra_slot, ev);
    }
    cJSON_Delete(ev);
}

/**
 * @brief Khởi chạy một cặp đấu (hỗ trợ Người vs Người, Người vs AI, AI vs AI và xử thua walkover).
 * @param t Con trỏ giải đấu chứa cặp đấu.
 * @param m Con trỏ cặp đấu cần khởi chạy và cập nhật trạng thái.
 */
static void launch_match(Tournament *t, TMatch *m) {
    /* Bước 1: Kiểm tra trạng thái online và rảnh phòng của từng đấu thủ trong cặp. */
    TPlayer *p0 = &t->players[m->p_idx[0]];
    TPlayer *p1 = &t->players[m->p_idx[1]];

    int s0 = (!p0->is_ai && p0->client_slot >= 0 && clients[p0->client_slot].fd != NET_INVALID &&
              clients[p0->client_slot].room < 0) ? p0->client_slot : -1;
    int s1 = (!p1->is_ai && p1->client_slot >= 0 && clients[p1->client_slot].fd != NET_INVALID &&
              clients[p1->client_slot].room < 0) ? p1->client_slot : -1;

    /* Bước 2: Nếu cả hai là AI hoặc đều đã thoát/bận thì chốt thắng ngay để nhánh đấu không bị kẹt. */
    if ((p0->is_ai && p1->is_ai) || (s0 < 0 && s1 < 0)) {
        m->winner_p_idx = m->p_idx[0];
        snprintf(m->status, sizeof(m->status), "done");
        storage_tournament_save_match(&db, t->id, m->round_num, m->slot_num,
                                      p0->user_id, p1->user_id, 0,
                                      t->players[m->winner_p_idx].user_id, "done");
        return;
    }

    /* Bước 3: Nếu một bên rời giải hoặc mất kết nối trước khi mở vòng thì xử thắng walkover cho bên còn lại. */
    if (!p0->is_ai && s0 < 0) {
        m->winner_p_idx = m->p_idx[1];
        snprintf(m->status, sizeof(m->status), "done");
        storage_tournament_save_match(&db, t->id, m->round_num, m->slot_num,
                                      p0->user_id, p1->user_id, 0,
                                      t->players[m->winner_p_idx].user_id, "done");
        return;
    }
    if (!p1->is_ai && s1 < 0) {
        m->winner_p_idx = m->p_idx[0];
        snprintf(m->status, sizeof(m->status), "done");
        storage_tournament_save_match(&db, t->id, m->round_num, m->slot_num,
                                      p0->user_id, p1->user_id, 0,
                                      t->players[m->winner_p_idx].user_id, "done");
        return;
    }

    /* Bước 4: Tạo phòng cờ chế độ "tournament" qua match_create_room() (truyền -1 cho phía AI). */
    int r = match_create_room(p0->is_ai ? -1 : s0, p1->is_ai ? -1 : s1,
                              "tournament", t->time_control, "");
    if (r < 0) {
        m->winner_p_idx = m->p_idx[0];
        snprintf(m->status, sizeof(m->status), "done");
        return;
    }

    /* Bước 5: Liên kết game_id với giải trong SQLite, phát STATE đầu trận và gắn AI (mức 2) nếu cần. */
    m->game_id = rooms[r].game;
    snprintf(m->status, sizeof(m->status), "playing");
    storage_game_set_tournament(&db, m->game_id, t->id);
    storage_tournament_save_match(&db, t->id, m->round_num, m->slot_num,
                                  p0->user_id, p1->user_id, m->game_id, 0, "playing");

    state(r, "", "");
    if (p0->is_ai || p1->is_ai) {
        match_bind_ai(r, 2, p0->is_ai ? 0 : 1);
    }
}

/**
 * @brief Kiểm tra vòng hiện tại đã hoàn tất để đẩy người thắng lên vòng sau hoặc chốt vô địch.
 * @param t Con trỏ giải đấu đang chạy.
 */
static void advance_tournament_if_ready(Tournament *t) {
    /* Vòng lặp while xử lý dây chuyền trong trường hợp vòng mới toàn cặp AI vs AI/walkover kết thúc tức thì. */
    while (strcmp(t->status, "running") == 0) {
        /* Bước 1: Quét mọi cặp đấu của vòng hiện tại để thu danh sách người thắng. */
        int all_done = 1;
        int cur_winners[4] = {-1, -1, -1, -1};
        int cur_count = 0;

        for (int m = 0; m < t->match_count; m++) {
            if (t->matches[m].round_num != t->round) continue;
            if (strcmp(t->matches[m].status, "done") != 0 || t->matches[m].winner_p_idx < 0) {
                all_done = 0;
                break;
            }
            if (cur_count < 4) cur_winners[cur_count++] = t->matches[m].winner_p_idx;
        }
        if (!all_done) break;

        /* Bước 2: Nếu đã qua vòng cuối hoặc chỉ còn 1 người thắng thì kết thúc giải và ghi DB. */
        if (t->round >= t->total_rounds || cur_count <= 1) {
            t->winner_p_idx = (cur_count >= 1) ? cur_winners[0] : -1;
            snprintf(t->status, sizeof(t->status), "finished");
            int win_uid = (t->winner_p_idx >= 0) ? t->players[t->winner_p_idx].user_id : 0;
            storage_tournament_finish(&db, t->id, win_uid, "finished");
            break;
        }

        /* Bước 3: Ghép cặp liền kề (0 vs 1, 2 vs 3) cho vòng tiếp theo rồi khởi chạy đồng loạt. */
        int next_round = t->round + 1;
        int pairs = cur_count / 2;
        int first_new_idx = t->match_count;
        t->round = next_round;

        for (int s = 0; s < pairs && t->match_count < MAX_T_MATCHES; s++) {
            TMatch *nm = &t->matches[t->match_count++];
            memset(nm, 0, sizeof(*nm));
            nm->round_num = next_round;
            nm->slot_num = s;
            nm->p_idx[0] = cur_winners[s * 2];
            nm->p_idx[1] = cur_winners[s * 2 + 1];
            nm->winner_p_idx = -1;
            snprintf(nm->status, sizeof(nm->status), "pending");
        }
        for (int idx = first_new_idx; idx < t->match_count; idx++) {
            launch_match(t, &t->matches[idx]);
        }
    }
}

/**
 * @brief Kiểm tra tên lệnh JSON có thuộc nhóm giải đấu (tiền tố "TOURNAMENT_") hay không.
 * @param type Chuỗi trường "type" của gói tin JSON.
 * @return Khác 0 nếu là lệnh giải đấu, 0 nếu không phải.
 */
int tournament_is_command(const char *type) {
    return strncmp(type, "TOURNAMENT_", 11) == 0;
}

/**
 * @brief Kiểm tra client có đang thuộc một giải đấu chưa kết thúc (waiting/running) hay không.
 * @param client_idx Chỉ số slot của client trong mảng clients[].
 * @return 1 nếu đang tham gia giải chưa kết thúc, 0 nếu không.
 */
int tournament_is_playing(int client_idx) {
    for (int k = 0; k < MAX_TOURNAMENTS; k++) {
        if (!tournaments[k].active || strcmp(tournaments[k].status, "finished") == 0) continue;
        if (find_player_in_tournament(&tournaments[k], client_idx) >= 0) return 1;
    }
    return 0;
}

/**
 * @brief Gỡ client khỏi phòng chờ hoặc đánh dấu đã mất kết nối nếu giải đấu đang diễn ra.
 * @param client_idx Chỉ số slot của client vừa ngắt kết nối.
 */
void tournament_remove_client(int client_idx) {
    for (int k = 0; k < MAX_TOURNAMENTS; k++) {
        Tournament *t = &tournaments[k];
        if (!t->active) continue;
        int p = find_player_in_tournament(t, client_idx);
        if (p < 0) continue;

        /* Giải chưa chạy thì dồn mảng loại hẳn khỏi phòng chờ; đang chạy thì giữ suất để xử walkover ở vòng sau. */
        if (strcmp(t->status, "waiting") == 0) {
            for (int m = p; m < t->player_count - 1; m++) {
                t->players[m] = t->players[m + 1];
            }
            t->player_count--;
            if (t->host_slot == client_idx) t->host_slot = -1;
            broadcast_tournament_state(t, -1);
        } else {
            t->players[p].client_slot = -1;
        }
    }
}

/**
 * @brief Xử lý sự kiện một ván đấu thuộc giải vừa kết thúc để chốt người thắng và đẩy nhánh.
 * @param game_id ID ván đấu vừa kết thúc.
 * @param result Chuỗi kết quả ("1-0", "0-1", "1/2-1/2", "aborted").
 */
void tournament_on_game_finish(int game_id, const char *result) {
    if (game_id <= 0 || !result) return;

    for (int k = 0; k < MAX_TOURNAMENTS; k++) {
        Tournament *t = &tournaments[k];
        if (!t->active || strcmp(t->status, "running") != 0) continue;

        for (int m = 0; m < t->match_count; m++) {
            TMatch *tm = &t->matches[m];
            if (tm->game_id != game_id || strcmp(tm->status, "playing") != 0) continue;

            /* Bước 1: Xác định người thắng (nếu hòa/aborted trong Knockout thì ưu tiên người thật rồi đến Elo cao hơn). */
            int winner = tm->p_idx[0];
            if (strcmp(result, "0-1") == 0) {
                winner = tm->p_idx[1];
            } else if (strcmp(result, "1/2-1/2") == 0 || strcmp(result, "aborted") == 0) {
                const TPlayer *p0 = &t->players[tm->p_idx[0]];
                const TPlayer *p1 = &t->players[tm->p_idx[1]];
                if (p0->is_ai && !p1->is_ai) winner = tm->p_idx[1];
                else if (p1->elo > p0->elo && !p1->is_ai) winner = tm->p_idx[1];
            }
            /* Bước 2: Lưu kết quả cặp đấu xuống SQLite, đẩy vòng tiếp theo và đồng bộ trạng thái tới các client. */
            tm->winner_p_idx = winner;
            snprintf(tm->status, sizeof(tm->status), "done");
            storage_tournament_save_match(&db, t->id, tm->round_num, tm->slot_num,
                                          t->players[tm->p_idx[0]].user_id,
                                          t->players[tm->p_idx[1]].user_id,
                                          game_id, t->players[winner].user_id, "done");

            advance_tournament_if_ready(t);
            broadcast_tournament_state(t, -1);
            lobby();
            return;
        }
    }
}

/**
 * @brief Điều phối và xử lý các lệnh JSON nhóm TOURNAMENT_* từ client i.
 * @param i Chỉ số slot của client gửi lệnh trong mảng clients[].
 * @param req Đối tượng JSON yêu cầu đã giải mã.
 */
void tournament_handle(int i, const cJSON *req) {
    const char *type = json_string(req, "type");
    const char *id = json_string(req, "request_id");

    /* Nhánh 1: Trả về danh sách các giải đấu hiện có trong RAM. */
    if (strcmp(type, "TOURNAMENT_LIST") == 0) {
        cJSON *resp = message("TOURNAMENT_LIST_DATA");
        if (*id) cJSON_AddStringToObject(resp, "request_id", id);
        cJSON *arr = cJSON_AddArrayToObject(resp, "tournaments");
        for (int k = 0; k < MAX_TOURNAMENTS; k++) {
            if (!tournaments[k].active) continue;
            cJSON *item = build_tournament_json(&tournaments[k], "TOURNAMENT_ITEM", NULL);
            cJSON_DeleteItemFromObject(item, "type");
            cJSON_AddItemToArray(arr, item);
        }
        emit(i, resp);
        cJSON_Delete(resp);
        return;
    }

    /* Nhánh 2: Tạo giải đấu Knockout mới quy mô 4 hoặc 8 người. */
    if (strcmp(type, "TOURNAMENT_CREATE") == 0) {
        /* Bước 1: Kiểm tra người tạo không đang trong phòng/hàng đợi/giải khác và hợp lệ hóa tham số. */
        if (clients[i].room >= 0 || matchmake_is_queued(i) || tournament_is_playing(i)) {
            error(i, "BUSY", req);
            return;
        }
        const char *name = json_string(req, "name");
        if (!*name || strlen(name) > 47) {
            error(i, "BAD_NAME", req);
            return;
        }
        const cJSON *mp = cJSON_GetObjectItemCaseSensitive(req, "max_players");
        int max_players = cJSON_IsNumber(mp) ? mp->valueint : 4;
        if (max_players != 4 && max_players != 8) {
            error(i, "BAD_OPTION", req);
            return;
        }
        const char *raw_tc = json_string(req, "time_control");
        const char *tc = (raw_tc && *raw_tc) ? raw_tc : "untimed";
        if (!clock_parse_control(tc, NULL, NULL, NULL)) {
            error(i, "BAD_TIME_CONTROL", req);
            return;
        }

        /* Bước 2: Tìm khe trống trong mảng tournaments[] (tái sử dụng khe của giải đã finished). */
        int slot = -1;
        for (int k = 0; k < MAX_TOURNAMENTS; k++) {
            if (!tournaments[k].active || strcmp(tournaments[k].status, "finished") == 0) {
                slot = k;
                break;
            }
        }
        if (slot < 0) {
            error(i, "SERVER_FULL", req);
            return;
        }

        /* Bước 3: Lưu giải xuống SQLite trước khi kích hoạt trong RAM để có tournament_id bền vững. */
        int tid = storage_tournament_create(&db, name, max_players, tc);
        if (tid <= 0) {
            error(i, "STORAGE_ERROR", req);
            return;
        }

        /* Bước 4: Khởi tạo cấu trúc giải chờ người tham gia và phản hồi TOURNAMENT_STATE cho người tạo. */
        Tournament *t = &tournaments[slot];
        memset(t, 0, sizeof(*t));
        t->active = 1;
        t->id = tid;
        t->host_slot = i;
        snprintf(t->name, sizeof(t->name), "%s", name);
        t->max_players = max_players;
        t->total_rounds = (max_players == 8) ? 3 : 2;
        snprintf(t->time_control, sizeof(t->time_control), "%s", tc);
        t->fill_ai = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "fill_ai")) ? 1 : 0;
        snprintf(t->status, sizeof(t->status), "waiting");
        t->winner_p_idx = -1;

        cJSON *resp = build_tournament_json(t, "TOURNAMENT_STATE", id);
        emit(i, resp);
        cJSON_Delete(resp);
        return;
    }

    const cJSON *tid_item = cJSON_GetObjectItemCaseSensitive(req, "tournament_id");
    Tournament *t = find_tournament(cJSON_IsNumber(tid_item) ? tid_item->valueint : 0);
    if (!t) {
        error(i, "BAD_TOURNAMENT", req);
        return;
    }

    /* Nhánh 3: Đăng ký người chơi vào phòng chờ giải đấu đang mở. */
    if (strcmp(type, "TOURNAMENT_JOIN") == 0) {
        if (strcmp(t->status, "waiting") != 0) {
            error(i, "TOURNAMENT_STARTED", req);
            return;
        }
        if (clients[i].room >= 0 || matchmake_is_queued(i) || tournament_is_playing(i)) {
            error(i, "BUSY", req);
            return;
        }
        if (t->player_count >= t->max_players) {
            error(i, "TOURNAMENT_FULL", req);
            return;
        }

        TPlayer *p = &t->players[t->player_count++];
        memset(p, 0, sizeof(*p));
        p->active = 1;
        p->is_ai = 0;
        p->client_slot = i;
        p->user_id = clients[i].user_id;
        snprintf(p->name, sizeof(p->name), "%s", clients[i].name);
        p->elo = (clients[i].elo > 0) ? clients[i].elo : ELO_DEFAULT;

        reply(i, "OK", req, NULL);
        broadcast_tournament_state(t, -1);
        lobby();
        return;
    }

    /* Nhánh 4: Rời phòng chờ giải đấu trước khi giải bắt đầu. */
    if (strcmp(type, "TOURNAMENT_LEAVE") == 0) {
        if (strcmp(t->status, "waiting") != 0) {
            error(i, "TOURNAMENT_STARTED", req);
            return;
        }
        int p = find_player_in_tournament(t, i);
        if (p < 0) {
            error(i, "BAD_TOURNAMENT", req);
            return;
        }
        for (int m = p; m < t->player_count - 1; m++) {
            t->players[m] = t->players[m + 1];
        }
        t->player_count--;
        reply(i, "OK", req, NULL);
        broadcast_tournament_state(t, i);
        lobby();
        return;
    }

    /* Nhánh 5: Khởi chạy giải đấu (tùy chọn bù AI, ghép cặp hạt giống đầu-cuối và mở vòng 1). */
    if (strcmp(type, "TOURNAMENT_START") == 0) {
        if (strcmp(t->status, "waiting") != 0) {
            error(i, "TOURNAMENT_STARTED", req);
            return;
        }
        if (t->player_count < 1 || (!t->fill_ai && t->player_count < t->max_players)) {
            error(i, "BAD_TOURNAMENT", req);
            return;
        }

        /* Bước 1: Nếu bật fill_ai, điền thêm bot AI cho đủ 4 hoặc 8 suất tham dự. */
        int ai_num = 1;
        while (t->player_count < t->max_players) {
            TPlayer *ai_p = &t->players[t->player_count++];
            memset(ai_p, 0, sizeof(*ai_p));
            ai_p->active = 1;
            ai_p->is_ai = 1;
            ai_p->client_slot = -1;
            ai_p->elo = ELO_DEFAULT;
            snprintf(ai_p->name, sizeof(ai_p->name), "AI_%d", ai_num++);
        }

        /* Bước 2: Ghép cặp vòng 1 theo kiểu đối xứng (0 gặp cuối, 1 gặp áp cuối...) để tránh AI gặp nhau sớm nếu ít bot. */
        snprintf(t->status, sizeof(t->status), "running");
        t->round = 1;
        int pairs = t->max_players / 2;
        for (int s = 0; s < pairs; s++) {
            TMatch *tm = &t->matches[t->match_count++];
            memset(tm, 0, sizeof(*tm));
            tm->round_num = 1;
            tm->slot_num = s;
            tm->p_idx[0] = s;
            tm->p_idx[1] = t->max_players - 1 - s;
            tm->winner_p_idx = -1;
            snprintf(tm->status, sizeof(tm->status), "pending");
        }

        /* Bước 3: Phản hồi OK, khởi chạy toàn bộ cặp vòng 1, tự đẩy nhánh nếu có walkover/AI vs AI và phát trạng thái. */
        reply(i, "OK", req, NULL);
        for (int m = 0; m < pairs; m++) {
            launch_match(t, &t->matches[m]);
        }
        advance_tournament_if_ready(t);
        broadcast_tournament_state(t, i);
        lobby();
        return;
    }

    error(i, "UNKNOWN_COMMAND", req);
}
