/*
 * matchmake.h - Giao diện hàng đợi ghép trận tự động theo trình độ Elo
 *
 * Người phụ trách: Tạ Hoàng Việt
 * Mục đích module: quản lý hàng đợi tìm trận nhanh theo time_control và biên độ Elo
 *                  (mở rộng dần từ 100 đến 400 điểm theo thời gian chờ).
 * Luồng xử lý chính: nhận MATCHMAKE_JOIN/CANCEL -> lưu vào hàng đợi -> event loop
 *                    gọi matchmake_tick() định kỳ để ghép cặp và tạo phòng PvP.
 */

#ifndef CHESS_MATCHMAKE_H
#define CHESS_MATCHMAKE_H

#include "cJSON.h"
#include <time.h>

/**
 * @brief Kiểm tra tên lệnh JSON có thuộc nhóm ghép trận (MATCHMAKE_JOIN / MATCHMAKE_CANCEL) không.
 * @param type Chuỗi loại bản tin cần kiểm tra.
 * @return 1 nếu thuộc nhóm ghép trận, 0 nếu không.
 */
int matchmake_is_command(const char *type);

/**
 * @brief Xử lý lệnh MATCHMAKE_JOIN và MATCHMAKE_CANCEL từ client i.
 * @param i Chỉ số client trong mảng clients[].
 * @param req Gói tin JSON yêu cầu.
 */
void matchmake_handle(int i, const cJSON *req);

/**
 * @brief Loại bỏ client i khỏi hàng đợi tìm trận khi ngắt kết nối hoặc vào trận khác.
 * @param i Chỉ số client cần gỡ khỏi hàng đợi.
 */
void matchmake_remove_client(int i);

/**
 * @brief Kiểm tra client có đang nằm trong hàng đợi tìm trận không.
 * @param client_idx Chỉ số client trong mảng clients[].
 * @return 1 nếu đang xếp hàng, 0 nếu không.
 */
int matchmake_is_queued(int client_idx);

/**
 * @brief Chạy định kỳ trong event loop để dọn entry lỗi và ghép cặp phù hợp Elo.
 * @param now Mốc thời gian hiện tại (giây epoch) dùng để tính thời gian chờ.
 */
void matchmake_tick(time_t now);

#endif
