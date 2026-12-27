/*
 * tournament.h - Quản lý giải đấu mini Knockout 4/8 người
 *
 * Người phụ trách: Nguyễn Sĩ Lộc
 * Mục đích module: định nghĩa giao diện xử lý giải đấu loại trực tiếp (Knockout)
 *                  quy mô 4 hoặc 8 người chơi, hỗ trợ bù AI và tự động đẩy nhánh.
 * Luồng xử lý chính:
 *   - Nhận và xử lý các lệnh TOURNAMENT_LIST / CREATE / JOIN / LEAVE / START.
 *   - Lắng nghe sự kiện kết thúc ván để cập nhật nhánh đấu và mở vòng kế tiếp.
 *   - Xử lý ngắt kết nối (rời phòng chờ hoặc walkover nếu giải đang diễn ra).
 */

#ifndef CHESS_TOURNAMENT_H
#define CHESS_TOURNAMENT_H

#include "cJSON.h"

/**
 * @brief Kiểm tra tên lệnh JSON có thuộc nhóm giải đấu (tiền tố "TOURNAMENT_") không.
 * @param type Chuỗi trường "type" của gói tin JSON cần kiểm tra.
 * @return Khác 0 nếu là lệnh giải đấu, 0 nếu không phải.
 */
int tournament_is_command(const char *type);

/**
 * @brief Xử lý các lệnh TOURNAMENT_LIST/CREATE/JOIN/LEAVE/START cho client i.
 * @param i Chỉ số slot của client gửi yêu cầu trong mảng clients[].
 * @param req Gói tin JSON yêu cầu đã parse.
 */
void tournament_handle(int i, const cJSON *req);

/**
 * @brief Thông báo cho giải đấu khi một ván đấu (game_id) vừa kết thúc để đẩy nhánh.
 * @param game_id ID ván đấu vừa kết thúc trong bảng games.
 * @param result Chuỗi kết quả ván cờ ("1-0", "0-1", "1/2-1/2", "aborted").
 */
void tournament_on_game_finish(int game_id, const char *result);

/**
 * @brief Kiểm tra client có đang tham gia một giải đấu chưa kết thúc hay không.
 * @param client_idx Chỉ số slot của client cần kiểm tra trong mảng clients[].
 * @return 1 nếu đang thuộc giải waiting/running, 0 nếu không.
 */
int tournament_is_playing(int client_idx);

/**
 * @brief Gỡ hoặc ngắt liên kết client khỏi giải đấu khi người chơi ngắt kết nối.
 * @param client_idx Chỉ số slot của client vừa ngắt kết nối.
 */
void tournament_remove_client(int client_idx);

/**
 * @brief Gan lai client_slot cua nguoi choi vao cac giai dau dang hoat dong sau khi RESUME/LOGIN.
 */
void tournament_on_client_resume(int client_idx, int user_id, const char *name);

/**
 * @brief Thu khoi chay lai cac cap dau bi tam hoan do loi tai nguyen (khong bao gio xu thang gia).
 */
void tournament_tick(void);

#endif
