/*
 * udp.c - Kênh UDP cho khách vãng lai xem trận đấu và điều khiển WATCH/LIST_ROOMS
 *
 * Người phụ trách: Nguyễn Sĩ Lộc
 * Luồng xử lý chính:
 *   - Kênh TCP (tin cậy): LIST_ROOMS liệt kê phòng đang chạy; WATCH_JOIN cấp token 32-hex
 *     kèm snapshot bàn cờ ban đầu; WATCH_LEAVE hủy theo dõi.
 *   - Kênh UDP (độ trễ thấp): khán giả gửi bắt tay UDP_HELLO chứa token để server ghi nhận
 *     IP:port UDP và duy trì keep-alive (client gửi mỗi 5 giây, server timeout sau 15 giây).
 *     Mỗi khi bàn cờ đổi trạng thái, server phát UDP_STATE (<= 1400B, kèm số thứ tự seq
 *     tăng dần để phía nhận loại bỏ gói cũ hoặc bị đảo thứ tự).
 */

#include "udp.h"
#include "app.h"
#include "crypto.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define UDP_PACKET_LIMIT 1400 /* Giới hạn payload <=1400B để tránh phân mảnh IP (MTU Ethernet 1500B trừ IP/UDP header và dự phòng) */

/**
 * @brief Tìm chỉ số phòng trong mảng rooms[] dựa theo game_id từ cơ sở dữ liệu.
 * @param game_id ID ván đấu (games.id) cần tìm.
 * @return Chỉ số r (0..MAX_ROOMS-1) nếu phòng đang hoạt động, -1 nếu không tìm thấy.
 */
static int find_room_by_game_id(int game_id) {
    if (game_id <= 0) return -1;
    for (int r = 0; r < MAX_ROOMS; r++) {
        if (rooms[r].active && rooms[r].game == game_id) return r;
    }
    return -1;
}

/**
 * @brief Đóng gói JSON ảnh chụp trạng thái phòng cho TCP WATCH_OK hoặc gói UDP_STATE.
 *
 * Khi include_udp_meta = 1 (gói UDP), hàm lược bỏ các trường tĩnh (tên người chơi, FEN,
 * mode, time_control) để giữ datagram gọn <=1400B tránh phân mảnh IP, đồng thời gắn
 * magic "CHESSUDP" và số thứ tự seq tăng dần để client phát hiện gói đến sai thứ tự.
 *
 * @param r Chỉ số phòng trong mảng rooms[].
 * @param type Loại bản tin ("STATE" hoặc "UDP_STATE").
 * @param include_udp_meta 1 nếu đóng gói cho kênh UDP, 0 nếu nhúng vào phản hồi TCP WATCH_OK.
 * @param seq Số thứ tự gói UDP tăng dần (bỏ qua khi include_udp_meta = 0).
 * @param last_move Nước đi UCI gần nhất (có thể NULL).
 * @param result Kết quả ván đấu (có thể NULL).
 * @param reason Lý do kết thúc ván đấu (có thể NULL).
 * @return Đối tượng cJSON mới cấp phát (người gọi có trách nhiệm giải phóng bằng cJSON_Delete).
 */
static cJSON *build_room_snapshot(int r, const char *type, int include_udp_meta,
                                  unsigned seq, const char *last_move,
                                  const char *result, const char *reason) {
    const Room *room = &rooms[r];
    const Chess *g = &room->chess;

    char board[65], fen[128];
    memcpy(board, g->board, 64);
    board[64] = '\0';
    chess_fen(g, fen);

    int64_t now_ms = clock_now_ms();
    int64_t w_ms = match_room_time_left_ms(room, 0, now_ms);
    int64_t b_ms = match_room_time_left_ms(room, 1, now_ms);

    cJSON *j = cJSON_CreateObject();
    if (include_udp_meta) {
        cJSON_AddStringToObject(j, "magic", "CHESSUDP");
        cJSON_AddStringToObject(j, "type", type);
        cJSON_AddNumberToObject(j, "room_id", room->game);
        cJSON_AddNumberToObject(j, "seq", (double)seq);
    }
    cJSON_AddNumberToObject(j, "ply", room->ply);
    if (!include_udp_meta) {
        cJSON_AddStringToObject(j, "white", room->player_names[0]);
        cJSON_AddStringToObject(j, "black", room->player_names[1]);
        cJSON_AddStringToObject(j, "fen", fen);
        cJSON_AddStringToObject(j, "mode", room->mode[0] ? room->mode : "pvp");
        cJSON_AddStringToObject(j, "time_control",
                                room->time_control[0] ? room->time_control : "untimed");
    }
    cJSON_AddStringToObject(j, "board", board);
    cJSON_AddStringToObject(j, "turn", g->turn ? "black" : "white");
    cJSON_AddBoolToObject(j, "check", chess_in_check(g, g->turn));
    cJSON_AddStringToObject(j, "last_move", last_move ? last_move : "");
    cJSON_AddNumberToObject(j, "white_time_ms", (double)w_ms);
    cJSON_AddNumberToObject(j, "black_time_ms", (double)b_ms);
    cJSON_AddBoolToObject(j, "paused", room->paused != 0);
    cJSON_AddBoolToObject(j, "terminal", (result && *result) ? 1 : 0);
    cJSON_AddNumberToObject(j, "spectators_count", udp_hub_count_room(&udp_hub, room->game));
    cJSON_AddNumberToObject(j, "eval_cp", room->last_eval_cp);
    if (include_udp_meta) {
        cJSON_AddStringToObject(j, "result", result ? result : "");
        cJSON_AddStringToObject(j, "reason", reason ? reason : "");
    }
    return j;
}

/**
 * @brief Gửi một datagram UDP thô tới khán giả đã hoàn tất bắt tay UDP_HELLO.
 *
 * Chỉ gửi khi kích thước <= UDP_PACKET_LIMIT (1400B) nhằm tránh phân mảnh ở tầng IP
 * trên đường truyền MTU chuẩn 1500B (vì mất 1 mảnh sẽ làm hỏng toàn bộ datagram JSON).
 *
 * @param hub Con trỏ cấu trúc UdpHub chứa socket UDP.
 * @param sp Con trỏ thông tin khán giả đích.
 * @param payload Bộ đệm chuỗi JSON đã tuần tự hóa.
 * @param len Độ dài byte của payload.
 */
static void send_udp_packet_to(UdpHub *hub, const UdpSpectator *sp, const char *payload, size_t len) {
    if (!hub || hub->fd == NET_INVALID || !sp->active || !sp->bound) return;
    if (len == 0 || len > UDP_PACKET_LIMIT) return;
    net_udp_sendto(hub->fd, payload, len, &sp->addr);
}

/**
 * @brief Khởi tạo UdpHub, tạo/bind socket UDP non-blocking và đặt lại toàn bộ slot khán giả.
 * @param hub Con trỏ cấu trúc UdpHub cần khởi tạo.
 * @param host Chuỗi địa chỉ IPv4 lắng nghe.
 * @param port Cổng UDP cần mở.
 * @return 0 nếu thành công, -1 nếu không thể bind socket UDP.
 */
int udp_hub_init(UdpHub *hub, const char *host, unsigned short port) {
    memset(hub, 0, sizeof(*hub));
    hub->fd = net_udp_bind(host, port);
    hub->port = port;
    for (int i = 0; i < UDP_MAX_SPECTATORS; i++) {
        hub->spectators[i].client_slot = -1;
    }
    return (hub->fd == NET_INVALID) ? -1 : 0;
}

/**
 * @brief Đóng socket UDP và vô hiệu hóa mô tả file khi server dừng.
 * @param hub Con trỏ cấu trúc UdpHub.
 */
void udp_hub_close(UdpHub *hub) {
    if (!hub) return;
    net_close(hub->fd);
    hub->fd = NET_INVALID;
}

/**
 * @brief Rút toàn bộ datagram UDP_HELLO đang chờ trên socket non-blocking.
 *
 * Luồng xử lý:
 *   - Bước 1: Lặp net_udp_recvfrom() cho tới khi hết gói (non-blocking trả <=0).
 *   - Bước 2: Phân tích JSON và kiểm tra magic "CHESSUDP", type "UDP_HELLO", room_id và token.
 *   - Bước 3: Đối chiếu slot khán giả đang active, gắn địa chỉ IP:port nguồn và gia hạn last_seen
 *             (giữ kết nối sống với chu kỳ keep-alive 5s của client / timeout 15s phía server).
 *   - Bước 4: Nếu là lần bắt tay đầu tiên (first_bind), gửi ngay gói UDP_STATE kèm seq hiện tại.
 *
 * @param hub Con trỏ cấu trúc UdpHub.
 */
void udp_hub_poll_recv(UdpHub *hub) {
    if (!hub || hub->fd == NET_INVALID) return;
    char buf[1408];
    struct sockaddr_in from;

    /* Bước 1: Đọc hết các gói tin đang nằm trong bộ đệm nhận của kernel. */
    for (;;) {
        int n = net_udp_recvfrom(hub->fd, buf, sizeof(buf) - 1, &from);
        if (n <= 0) break;
        buf[n] = '\0';

        /* Bước 2: Kiểm tra định dạng JSON và các trường bắt buộc của gói bắt tay UDP_HELLO. */
        cJSON *msg = cJSON_Parse(buf);
        if (!msg) continue;

        const char *magic = json_string(msg, "magic");
        const char *type = json_string(msg, "type");
        const char *token = json_string(msg, "token");
        const cJSON *rid = cJSON_GetObjectItemCaseSensitive(msg, "room_id");

        if (strcmp(magic, "CHESSUDP") == 0 && strcmp(type, "UDP_HELLO") == 0 &&
            cJSON_IsNumber(rid) && rid->valueint > 0 && *token) {
            int room_id = rid->valueint;
            int r = find_room_by_game_id(room_id);
            if (r >= 0) {
                /* Bước 3: Xác thực token của khán giả, gắn địa chỉ UDP nguồn và làm mới mốc keep-alive. */
                for (int k = 0; k < UDP_MAX_SPECTATORS; k++) {
                    UdpSpectator *sp = &hub->spectators[k];
                    if (sp->active && sp->room_id == room_id &&
                        strcmp(sp->token, token) == 0) {
                        int first_bind = !sp->bound;
                        sp->addr = from;
                        sp->bound = 1;
                        sp->last_seen = time(NULL);

                        /* Bước 4: Gửi ngay trạng thái bàn cờ hiện tại khi khán giả bắt tay UDP lần đầu. */
                        if (first_bind) {
                            log_write(LOG_NET, "UDP_HELLO bound room=%d spectators=%d",
                                      room_id, udp_hub_count_room(hub, room_id));
                            /* Tăng hub->seq để gói khởi tạo luôn có thứ tự mới nhất, tránh bị client lọc nhầm. */
                            cJSON *pkt = build_room_snapshot(r, "UDP_STATE", 1, ++hub->seq,
                                                             rooms[r].last_move, "", "");
                            char *txt = cJSON_PrintUnformatted(pkt);
                            if (txt) {
                                size_t plen = strlen(txt);
                                send_udp_packet_to(hub, sp, txt, plen);
                                log_write(LOG_NET, "UDP_STATE init room=%d seq=%u bytes=%zu",
                                          room_id, hub->seq, plen);
                                cJSON_free(txt);
                            }
                            cJSON_Delete(pkt);
                        }
                        break;
                    }
                }
            }
        }
        cJSON_Delete(msg);
    }
}

/**
 * @brief Loại bỏ các khán giả không gửi lại UDP_HELLO quá UDP_KEEPALIVE_SEC (15 giây).
 *
 * UDP không có kết nối nên server không biết khi client tắt đột ngột; cơ chế keep-alive
 * (client gửi mỗi 5s, server quét timeout sau 15s = lỡ 3 chu kỳ) giúp giải phóng slot.
 *
 * @param hub Con trỏ cấu trúc UdpHub.
 * @param now Mốc thời gian hiện tại (epoch giây).
 */
void udp_hub_prune_stale(UdpHub *hub, time_t now) {
    if (!hub) return;
    for (int i = 0; i < UDP_MAX_SPECTATORS; i++) {
        if (hub->spectators[i].active &&
            now - hub->spectators[i].last_seen >= UDP_KEEPALIVE_SEC) {
            int cslot = hub->spectators[i].client_slot;
            int expired_room = hub->spectators[i].room_id;
            if (cslot >= 0 && cslot < MAX_CLIENTS &&
                clients[cslot].watching_room == expired_room) {
                clients[cslot].watching_room = 0;
                /* Bao qua TCP de client con online co the tu dang ky lai UDP neu van muon xem. */
                if (clients[cslot].fd != NET_INVALID && !clients[cslot].closing &&
                    find_room_by_game_id(expired_room) >= 0) {
                    cJSON *ev = message("UDP_EXPIRED");
                    cJSON_AddNumberToObject(ev, "room_id", expired_room);
                    emit(cslot, ev);
                    cJSON_Delete(ev);
                }
            }
            memset(&hub->spectators[i], 0, sizeof(hub->spectators[i]));
            hub->spectators[i].client_slot = -1;
        }
    }
}

/**
 * @brief Đếm số khán giả đang đăng ký theo dõi một ván đấu cụ thể.
 * @param hub Con trỏ cấu trúc UdpHub.
 * @param room_id ID ván đấu (games.id).
 * @return Tổng số khán giả đang active trong phòng đó.
 */
int udp_hub_count_room(const UdpHub *hub, int room_id) {
    if (!hub || room_id <= 0) return 0;
    int count = 0;
    for (int i = 0; i < UDP_MAX_SPECTATORS; i++) {
        if (hub->spectators[i].active && hub->spectators[i].room_id == room_id) count++;
    }
    return count;
}

/**
 * @brief Phát bản tin UDP_STATE tới toàn bộ khán giả đã bắt tay của phòng r.
 *
 * Luồng xử lý:
 *   - Bước 1: Bỏ qua sớm nếu phòng không có khán giả nào đã bound (tiết kiệm serialize JSON).
 *   - Bước 2: Đóng gói snapshot với ++hub->seq để client chống đảo gói UDP.
 *   - Bước 3: Kiểm tra độ dài <= UDP_PACKET_LIMIT (1400B) rồi gửi tới từng khán giả.
 *
 * @param hub Con trỏ cấu trúc UdpHub.
 * @param r Chỉ số phòng trong mảng rooms[].
 * @param last_move Nước đi UCI vừa thực hiện (NULL thì dùng rooms[r].last_move).
 * @param result Kết quả ván đấu ("" nếu đang chơi).
 * @param reason Lý do kết thúc ("" nếu đang chơi).
 */
void udp_hub_broadcast_room(UdpHub *hub, int r, const char *last_move,
                            const char *result, const char *reason) {
    if (!hub || hub->fd == NET_INVALID || r < 0 || r >= MAX_ROOMS || !rooms[r].active) return;

    /* Bước 1: Chỉ đóng gói khi có ít nhất một khán giả đã hoàn tất bắt tay UDP_HELLO. */
    int room_id = rooms[r].game;
    int has_bound = 0;
    for (int i = 0; i < UDP_MAX_SPECTATORS; i++) {
        if (hub->spectators[i].active && hub->spectators[i].bound &&
            hub->spectators[i].room_id == room_id) {
            has_bound = 1;
            break;
        }
    }
    if (!has_bound) return;

    /* Bước 2: Sinh gói UDP_STATE kèm số thứ tự seq tăng dần để client loại bỏ gói đến trễ/đảo. */
    const char *lm = (last_move && *last_move) ? last_move : rooms[r].last_move;
    cJSON *pkt = build_room_snapshot(r, "UDP_STATE", 1, ++hub->seq, lm, result, reason);
    char *txt = cJSON_PrintUnformatted(pkt);
    cJSON_Delete(pkt);
    if (!txt) return;

    /* Bước 3: Chỉ phát khi payload <=1400B để tránh phân mảnh IP (MTU 1500B). */
    size_t len = strlen(txt);
    if (len <= UDP_PACKET_LIMIT) {
        int sent_cnt = 0;
        for (int i = 0; i < UDP_MAX_SPECTATORS; i++) {
            if (hub->spectators[i].active && hub->spectators[i].bound &&
                hub->spectators[i].room_id == room_id) {
                send_udp_packet_to(hub, &hub->spectators[i], txt, len);
                sent_cnt++;
            }
        }
        log_write(LOG_NET, "UDP_STATE broadcast room=%d seq=%u bytes=%zu spectators=%d",
                  room_id, hub->seq, len, sent_cnt);
    }
    cJSON_free(txt);
}

/**
 * @brief Xóa trạng thái xem trận của TCP client i trong cả clients[] và bảng khán giả UDP.
 * @param i Chỉ số slot TCP client.
 * @param hub Con trỏ cấu trúc UdpHub.
 */
void udp_remove_client(int i, UdpHub *hub) {
    if (i >= 0 && i < MAX_CLIENTS) {
        clients[i].watching_room = 0;
    }
    if (!hub) return;
    for (int k = 0; k < UDP_MAX_SPECTATORS; k++) {
        if (hub->spectators[k].active && hub->spectators[k].client_slot == i) {
            memset(&hub->spectators[k], 0, sizeof(hub->spectators[k]));
            hub->spectators[k].client_slot = -1;
        }
    }
}

/**
 * @brief Kiểm tra tên lệnh TCP có do module UDP/khán giả đảm nhiệm hay không.
 * @param type Giá trị trường "type" trong bản tin JSON TCP.
 * @return 1 nếu là WATCH_JOIN, WATCH_LEAVE hoặc LIST_ROOMS; 0 nếu không.
 */
int udp_is_tcp_command(const char *type) {
    return strcmp(type, "WATCH_JOIN") == 0 ||
           strcmp(type, "WATCH_LEAVE") == 0 ||
           strcmp(type, "LIST_ROOMS") == 0;
}

/**
 * @brief Xử lý các lệnh TCP điều khiển kênh xem trận (LIST_ROOMS, WATCH_LEAVE, WATCH_JOIN).
 *
 * Luồng xử lý với WATCH_JOIN:
 *   - Bước 1: Kiểm tra người dùng không đang trong ván đấu và phòng tồn tại.
 *   - Bước 2: Gỡ đăng ký phòng cũ (nếu có), cấp slot trống trong bảng UDP_MAX_SPECTATORS.
 *   - Bước 3: Sinh token ngẫu nhiên 32-hex để xác thực gói UDP_HELLO gửi sau đó.
 *   - Bước 4: Phản hồi WATCH_OK qua TCP kèm cổng UDP, token và ảnh chụp state ban đầu.
 *
 * @param i Chỉ số slot TCP client gửi yêu cầu.
 * @param hub Con trỏ cấu trúc UdpHub.
 * @param req Bản tin JSON yêu cầu.
 */
void udp_handle_tcp(int i, UdpHub *hub, const cJSON *req) {
    const char *type = json_string(req, "type");
    const char *id = json_string(req, "request_id");

    if (strcmp(type, "LIST_ROOMS") == 0) {
        cJSON *resp = message("ROOMS_LIST");
        if (*id) cJSON_AddStringToObject(resp, "request_id", id);
        cJSON *arr = cJSON_AddArrayToObject(resp, "rooms");
        for (int r = 0; r < MAX_ROOMS; r++) {
            if (!rooms[r].active) continue;
            cJSON *item = cJSON_CreateObject();
            cJSON_AddNumberToObject(item, "room_id", rooms[r].game);
            cJSON_AddStringToObject(item, "white", rooms[r].player_names[0]);
            cJSON_AddStringToObject(item, "black", rooms[r].player_names[1]);
            cJSON_AddNumberToObject(item, "white_elo", rooms[r].player_elos[0]);
            cJSON_AddNumberToObject(item, "black_elo", rooms[r].player_elos[1]);
            cJSON_AddNumberToObject(item, "ply", rooms[r].ply);
            cJSON_AddStringToObject(item, "mode", rooms[r].mode[0] ? rooms[r].mode : "pvp");
            cJSON_AddStringToObject(item, "time_control",
                                    rooms[r].time_control[0] ? rooms[r].time_control : "untimed");
            cJSON_AddNumberToObject(item, "spectators_count",
                                    udp_hub_count_room(hub, rooms[r].game));
            cJSON_AddItemToArray(arr, item);
        }
        emit(i, resp);
        cJSON_Delete(resp);
        return;
    }

    if (strcmp(type, "WATCH_LEAVE") == 0) {
        udp_remove_client(i, hub);
        reply(i, "OK", req, NULL);
        lobby();
        return;
    }

    /* Bước 1 (WATCH_JOIN): Chặn người đang thi đấu và kiểm tra mã phòng hợp lệ. */
    if (clients[i].room >= 0) {
        error(i, "BUSY", req);
        return;
    }
    if (!hub || hub->fd == NET_INVALID) {
        error(i, "UDP_UNAVAILABLE", req);
        return;
    }
    const cJSON *rid = cJSON_GetObjectItemCaseSensitive(req, "room_id");
    int room_id = cJSON_IsNumber(rid) ? rid->valueint : 0;
    int r = find_room_by_game_id(room_id);
    if (r < 0) {
        error(i, "BAD_ROOM", req);
        return;
    }

    /* Bước 2: Hủy đăng ký xem phòng cũ (nếu có) và tìm một slot khán giả còn trống. */
    udp_remove_client(i, hub);
    int slot = -1;
    for (int k = 0; k < UDP_MAX_SPECTATORS; k++) {
        if (!hub->spectators[k].active) {
            slot = k;
            break;
        }
    }
    if (slot < 0) {
        error(i, "SERVER_FULL", req);
        return;
    }

    /* Bước 3: Sinh token ngẫu nhiên 16 byte (32 ký tự hex) để xác thực UDP_HELLO, chống giả mạo IP. */
    char tok[33];
    if (!crypto_random_hex(tok, 16)) {
        error(i, "STORAGE_ERROR", req);
        return;
    }

    UdpSpectator *sp = &hub->spectators[slot];
    memset(sp, 0, sizeof(*sp));
    sp->active = 1;
    sp->bound = 0;
    sp->client_slot = i;
    sp->room_id = room_id;
    snprintf(sp->token, sizeof(sp->token), "%s", tok);
    sp->last_seen = time(NULL);

    clients[i].watching_room = room_id;
    log_write(LOG_INFO, "WATCH_JOIN slot=%d user=%s room=%d udp_port=%u",
              i, clients[i].name, room_id, (unsigned)((hub->fd != NET_INVALID) ? hub->port : 0));

    /* Bước 4: Trả về WATCH_OK qua kênh TCP tin cậy kèm thông tin đầy đủ để dựng bàn cờ ban đầu. */
    cJSON *resp = message("WATCH_OK");
    if (*id) cJSON_AddStringToObject(resp, "request_id", id);
    cJSON_AddNumberToObject(resp, "room_id", room_id);
    cJSON_AddNumberToObject(resp, "udp_port", (hub->fd != NET_INVALID) ? (double)hub->port : 0.0);
    cJSON_AddStringToObject(resp, "token", tok);
    cJSON_AddItemToObject(resp, "state",
                          build_room_snapshot(r, "STATE", 0, 0, rooms[r].last_move, "", ""));
    emit(i, resp);
    cJSON_Delete(resp);
    lobby();
}
