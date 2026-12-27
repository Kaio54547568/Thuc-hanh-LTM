/*
 * log.h - Giao diện ghi nhật ký hoạt động hệ thống có timestamp và mức độ
 *
 * Người phụ trách: Đinh Ngọc Khánh
 * Mục đích module: định nghĩa các mức log (INFO/WARN/ERROR/NET) và API ghi log
 *                  đồng bộ ra stderr kèm tùy chọn ghi song song ra file log.
 * Luồng xử lý chính: log_init() mở file ở chế độ nối tiếp -> log_write() gắn mốc
 *                    thời gian và xả bộ đệm ngay -> log_close() đóng file khi tắt server.
 */

#ifndef CHESS_LOG_H
#define CHESS_LOG_H

/* Các mức độ nhật ký hệ thống dùng để lọc và phân loại sự kiện. */
typedef enum {
    LOG_INFO = 0,   /* Sự kiện hoạt động bình thường (đăng nhập, vào phòng, v.v.) */
    LOG_WARN = 1,   /* Cảnh báo bất thường nhưng server vẫn tiếp tục chạy */
    LOG_ERROR = 2,  /* Lỗi nghiêm trọng ảnh hưởng kết nối, DB hoặc xử lý gói tin */
    LOG_NET = 3     /* Sự kiện tầng mạng (socket, TCP/UDP, timeout) */
} LogLevel;

/**
 * @brief Khởi tạo hệ thống ghi log; có thể chỉ định đường dẫn file log.
 * @param file_path Đường dẫn file log (truyền NULL nếu chỉ in ra stderr).
 * @return 0 nếu thành công (hoặc không mở file), -1 nếu mở file thất bại (vẫn in stderr).
 */
int log_init(const char *file_path);

/**
 * @brief Đóng file log (nếu đang mở) khi server tắt.
 */
void log_close(void);

/**
 * @brief Ghi một dòng log đồng bộ ra stderr và file log kèm thời gian thực và mức độ.
 * @param level Mức độ log (LOG_INFO, LOG_WARN, LOG_ERROR, LOG_NET).
 * @param fmt Chuỗi định dạng kiểu printf.
 */
void log_write(LogLevel level, const char *fmt, ...);

#endif
