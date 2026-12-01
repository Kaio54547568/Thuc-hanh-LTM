/*
 * log.h - Ghi nhat ky hoat dong he thong (co timestamp va muc do)
 *
 * Chuc nang: ghi log ra stderr va tuy chon ghi song song ra file log
 *            phuc vu theo doi ket noi mang, van dau va go loi.
 */

#ifndef CHESS_LOG_H
#define CHESS_LOG_H

/* Cac muc do nhat ky he thong. */
typedef enum {
    LOG_INFO = 0,
    LOG_WARN = 1,
    LOG_ERROR = 2,
    LOG_NET = 3
} LogLevel;

/**
 * @brief Khoi tao he thong ghi log; co the chi dinh duong dan file log.
 * @param file_path Duong dan file log (truyen NULL neu chi in ra stderr).
 * @return 0 neu thanh cong (hoac khong mo file), -1 neu mo file that bai (van in stderr).
 */
int log_init(const char *file_path);

/**
 * @brief Dong file log (neu da mo) khi server tat.
 */
void log_close(void);

/**
 * @brief Ghi mot dong log kem thoi gian thuc va muc do.
 * @param level Muc do log (INFO, WARN, ERROR, NET).
 * @param fmt Chuoi dinh dang kieu printf.
 */
void log_write(LogLevel level, const char *fmt, ...);

#endif
