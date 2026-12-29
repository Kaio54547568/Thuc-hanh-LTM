/*
 * log.c - Cài đặt ghi nhật ký hoạt động có timestamp cho server
 *
 * Người phụ trách: Đinh Ngọc Khánh
 * Mục đích module: định dạng mốc thời gian YYYY-MM-DD HH:MM:SS an toàn đa luồng
 *                  (localtime_r trên POSIX / localtime_s trên Windows), gắn nhãn
 *                  mức độ log và ghi đồng bộ ra cả stderr lẫn file log.
 * Luồng xử lý chính: log_init() mở file ở chế độ "a" -> log_write() định dạng
 *                    thời gian + nội dung -> fprintf() và fflush() ngay cả hai luồng.
 */

#include "log.h"
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

static FILE *g_log_file = NULL; /* Con trỏ file log toàn cục (NULL nếu chỉ ghi ra stderr) */

/**
 * @brief Ánh xạ giá trị enum LogLevel sang chuỗi nhãn hiển thị trong dòng log.
 * @param level Mức độ log cần chuyển đổi.
 * @return Chuỗi nhãn ngắn ("INFO", "WARN", "ERROR" hoặc "NET").
 */
static const char *level_tag(LogLevel level) {
    switch (level) {
    case LOG_INFO:  return "INFO";
    case LOG_WARN:  return "WARN";
    case LOG_ERROR: return "ERROR";
    case LOG_NET:   return "NET";
    default:        return "INFO";
    }
}

/**
 * @brief Khởi tạo hệ thống ghi log và mở file log ở chế độ ghi nối tiếp ("a").
 * @param file_path Đường dẫn file log (truyền NULL hoặc rỗng nếu chỉ ghi ra stderr).
 * @return 0 nếu thành công (hoặc không dùng file), -1 nếu mở file thất bại.
 */
int log_init(const char *file_path) {
    log_close();
    if (!file_path || !*file_path) return 0;
    g_log_file = fopen(file_path, "a");
    return g_log_file ? 0 : -1;
}

/**
 * @brief Đóng file log hiện tại (nếu đang mở) và đưa con trỏ về NULL.
 */
void log_close(void) {
    if (g_log_file) {
        fclose(g_log_file);
        g_log_file = NULL;
    }
}

/**
 * @brief Ghi một dòng log đồng bộ ra stderr và file log kèm timestamp thực tế.
 *
 * Luồng xử lý:
 *   - Bước 1: Chuyển time_t sang struct tm bằng localtime_s (Windows) hoặc
 *     localtime_r (POSIX) để tránh dùng bộ đệm tĩnh không an toàn của localtime().
 *   - Bước 2: Định dạng nội dung vào bộ đệm stack msg[1024] bằng vsnprintf() chống tràn.
 *   - Bước 3: Ghi đồng bộ ra cả stderr và file log (nếu mở), gọi fflush() ngay sau
 *     mỗi lần ghi để đảm bảo không bị mất các dòng log cuối khi tiến trình crash.
 *
 * @param level Mức độ log (LOG_INFO, LOG_WARN, LOG_ERROR, LOG_NET).
 * @param fmt Chuỗi định dạng kiểu printf.
 */
void log_write(LogLevel level, const char *fmt, ...) {
    // Bước 1: Lấy mốc thời gian hiện tại bằng hàm an toàn đa luồng (localtime_r trên Linux / localtime_s trên Windows)
    time_t now = time(NULL);
    struct tm tm_now;
#ifdef _WIN32
    localtime_s(&tm_now, &now);
#else
    localtime_r(&now, &tm_now);
#endif
    char ts[32];
    strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tm_now);

    // Bước 2: Định dạng nội dung log vào bộ đệm stack cố định 1024 byte (vsnprintf chống tràn bộ nhớ)
    char msg[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);

    // Bước 3: Ghi đồng bộ ra cả terminal (stderr) lẫn file server.log và fflush ngay để không mất dòng log cuối
    const char *tag = level_tag(level);
    fprintf(stderr, "[%s] [%s] %s\n", ts, tag, msg);
    fflush(stderr);
    if (g_log_file) {
        fprintf(g_log_file, "[%s] [%s] %s\n", ts, tag, msg);
        fflush(g_log_file);
    }
}
