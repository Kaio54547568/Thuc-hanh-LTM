/*
 * clock.h - Đồng hồ thi đấu cờ vua phía server
 *
 * Người phụ trách: Nguyễn Sĩ Lộc
 * Chức năng: đọc mốc thời gian đơn điệu (CLOCK_MONOTONIC, không bị ảnh hưởng khi đổi giờ hệ thống),
 *            cung cấp thời gian thực Unix epoch cho PONG và phân tích chuỗi cấu hình thời gian
 *            ("untimed", "3+2", "5+0", "sec:2+0").
 */

#ifndef CHESS_CLOCK_H
#define CHESS_CLOCK_H

#include <stdint.h>

/**
 * @brief Lấy mốc thời gian đơn điệu hiện tại tính bằng mili-giây.
 *
 * Dùng CLOCK_MONOTONIC (POSIX) hoặc GetTickCount64() (Windows) để đo thời gian lượt đi
 * và RTT chính xác, tránh sai lệch khi đồng hồ hệ thống bị NTP điều chỉnh hoặc người dùng đổi giờ.
 *
 * @return Số mili-giây tăng đều (monotonic).
 */
int64_t clock_now_ms(void);

/**
 * @brief Lấy thời gian thực Unix epoch tính bằng mili-giây (dùng cho server_ts trong bản tin PONG).
 * @return Số mili-giây tính từ 1970-01-01T00:00:00Z.
 */
int64_t clock_epoch_ms(void);

/**
 * @brief Phân tích chuỗi cấu hình thời gian thi đấu.
 *
 * Định dạng hỗ trợ:
 *   - NULL, "", "untimed" -> timed = 0
 *   - "<phút>" hoặc "<phút>+<giây>" (1..180 phút, 0..60 giây cộng thêm) -> timed = 1
 *   - "sec:<giây>" hoặc "sec:<giây>+<inc>" (1..3600 giây, dùng cho demo/test nhanh) -> timed = 1
 *
 * @param tc Chuỗi cấu hình thời gian đầu vào.
 * @param timed Con trỏ nhận cờ có đồng hồ (1) hay không giới hạn (0).
 * @param base_ms Con trỏ nhận thời gian ban đầu mỗi bên (ms).
 * @param inc_ms Con trỏ nhận thời gian cộng thêm sau mỗi nước đi hợp lệ (ms).
 * @return 1 nếu chuỗi hợp lệ, 0 nếu sai định dạng hoặc vượt giới hạn.
 */
int clock_parse_control(const char *tc, int *timed, int64_t *base_ms, int64_t *inc_ms);

#endif
