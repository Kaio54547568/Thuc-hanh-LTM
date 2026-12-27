/*
 * clock.c - Cài đặt đồng hồ thi đấu thực tế bằng đồng hồ đơn điệu
 *
 * Người phụ trách: Nguyễn Sĩ Lộc
 * Chức năng: lấy mốc thời gian đơn điệu (CLOCK_MONOTONIC/GetTickCount64), thời gian thực
 *            Unix epoch và phân tích chuỗi cấu hình thời gian thi đấu cho từng phòng cờ.
 * Luồng chính: clock_parse_control() kiểm tra và đổi cấu hình sang mili-giây ->
 *              clock_now_ms() đo khoảng trôi lượt đi/RTT; clock_epoch_ms() gắn nhãn thời gian PONG.
 */

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* Kích hoạt clock_gettime(CLOCK_MONOTONIC) khi biên dịch với -std=c11 */
#endif

#include "clock.h"
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

/**
 * @brief Lấy mốc thời gian đơn điệu hiện tại tính bằng mili-giây.
 *
 * Ưu tiên CLOCK_MONOTONIC vì giá trị chỉ tăng đều, không nhảy lùi hay nhảy tới khi
 * hệ điều hành đồng bộ NTP hoặc người dùng đổi giờ hệ thống. Dự phòng time(NULL) nếu lỗi.
 *
 * @return Số mili-giây đơn điệu hiện tại.
 */
int64_t clock_now_ms(void) {
#ifdef _WIN32
    return (int64_t)GetTickCount64();
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return (int64_t)time(NULL) * 1000;
    }
    return (int64_t)ts.tv_sec * 1000 + (int64_t)(ts.tv_nsec / 1000000);
#endif
}

/**
 * @brief Lấy thời gian thực Unix epoch hiện tại tính bằng mili-giây.
 *
 * Dùng CLOCK_REALTIME (POSIX) hoặc GetSystemTimeAsFileTime() trừ độ lệch 1601->1970 (Windows)
 * để tạo dấu thời gian tham chiếu server_ts gửi trong bản tin PONG.
 *
 * @return Số mili-giây tính từ 1970-01-01T00:00:00Z.
 */
int64_t clock_epoch_ms(void) {
#ifdef _WIN32
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    uint64_t ticks = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    /* Đổi từ mốc 100ns kể từ 1601-01-01 (Windows FILETIME) về mili-giây Unix epoch (1970-01-01). */
    return (int64_t)((ticks - 116444736000000000ULL) / 10000ULL);
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0) {
        return (int64_t)time(NULL) * 1000;
    }
    return (int64_t)ts.tv_sec * 1000 + (int64_t)(ts.tv_nsec / 1000000);
#endif
}

/**
 * @brief Phân tích cặp số nguyên dương dạng "A" hoặc "A+B".
 * @param s Chuỗi cần phân tích.
 * @param min_a Giá trị nhỏ nhất hợp lệ của thành phần chính A.
 * @param max_a Giá trị lớn nhất hợp lệ của thành phần chính A.
 * @param out_a Con trỏ nhận giá trị A.
 * @param out_b Con trỏ nhận giá trị B (0 nếu chuỗi không có phần "+B", giới hạn 0..60).
 * @return 1 nếu chuỗi đúng định dạng và nằm trong biên, 0 nếu sai.
 */
static int parse_pair(const char *s, long min_a, long max_a, long *out_a, long *out_b) {
    if (!s || !*s) return 0;
    char *end = NULL;
    /* Bước 1: Đọc giá trị thời gian cơ bản A và kiểm tra giới hạn [min_a, max_a]. */
    long a = strtol(s, &end, 10);
    if (end == s || a < min_a || a > max_a) return 0;

    /* Bước 2: Nếu có dấu '+' thì đọc thêm thời gian cộng mỗi nước B (0..60 giây). */
    long b = 0;
    if (*end == '+') {
        const char *p = end + 1;
        if (!*p) return 0;
        b = strtol(p, &end, 10);
        if (end == p || b < 0 || b > 60) return 0;
    }
    if (*end != '\0') return 0;

    *out_a = a;
    *out_b = b;
    return 1;
}

/**
 * @brief Phân tích chuỗi cấu hình đồng hồ thi đấu sang mili-giây.
 *
 * Luồng xử lý:
 *   - Bước 1: Nếu rỗng hoặc "untimed" thì đặt timed = 0.
 *   - Bước 2: Nếu có tiền tố "sec:" thì phân tích theo đơn vị giây (1..3600s, phục vụ kiểm thử).
 *   - Bước 3: Mặc định phân tích theo đơn vị phút (1..180 phút) kèm increment giây (0..60s).
 *
 * @param tc Chuỗi cấu hình thời gian.
 * @param timed Con trỏ nhận cờ có giới hạn thời gian (1) hay không (0), có thể NULL.
 * @param base_ms Con trỏ nhận thời gian khởi đầu mỗi bên (ms), có thể NULL.
 * @param inc_ms Con trỏ nhận thời gian cộng sau mỗi nước hợp lệ (ms), có thể NULL.
 * @return 1 nếu cấu hình hợp lệ, 0 nếu sai định dạng hoặc vượt giới hạn.
 */
int clock_parse_control(const char *tc, int *timed, int64_t *base_ms, int64_t *inc_ms) {
    /* Bước 1: Không giới hạn thời gian khi cấu hình rỗng hoặc là "untimed". */
    if (!tc || !*tc || strcmp(tc, "untimed") == 0) {
        if (timed) *timed = 0;
        if (base_ms) *base_ms = 0;
        if (inc_ms) *inc_ms = 0;
        return 1;
    }

    long base = 0, inc = 0;
    /* Bước 2: Hỗ trợ tiền tố "sec:" tính theo giây cho demo hoặc test tự động nhanh. */
    if (strncmp(tc, "sec:", 4) == 0) {
        if (!parse_pair(tc + 4, 1, 3600, &base, &inc)) return 0;
        if (timed) *timed = 1;
        if (base_ms) *base_ms = (int64_t)base * 1000;
        if (inc_ms) *inc_ms = (int64_t)inc * 1000;
        return 1;
    }

    /* Bước 3: Định dạng chuẩn "<phút>" hoặc "<phút>+<giây>" đổi sang mili-giây. */
    if (!parse_pair(tc, 1, 180, &base, &inc)) return 0;
    if (timed) *timed = 1;
    if (base_ms) *base_ms = (int64_t)base * 60000;
    if (inc_ms) *inc_ms = (int64_t)inc * 1000;
    return 1;
}
