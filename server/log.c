/*
 * log.c - Cai dat ghi log co timestamp cho server
 *
 * Chuc nang: dinh dang thoi gian YYYY-MM-DD HH:MM:SS, phan loai muc log
 *            va ghi dong bo ra stderr cung file log (neu duoc bat).
 */

#include "log.h"
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

static FILE *g_log_file = NULL;

static const char *level_tag(LogLevel level) {
    switch (level) {
    case LOG_INFO:  return "INFO";
    case LOG_WARN:  return "WARN";
    case LOG_ERROR: return "ERROR";
    case LOG_NET:   return "NET";
    default:        return "INFO";
    }
}

int log_init(const char *file_path) {
    log_close();
    if (!file_path || !*file_path) return 0;
    g_log_file = fopen(file_path, "a");
    return g_log_file ? 0 : -1;
}

void log_close(void) {
    if (g_log_file) {
        fclose(g_log_file);
        g_log_file = NULL;
    }
}

void log_write(LogLevel level, const char *fmt, ...) {
    time_t now = time(NULL);
    struct tm tm_now;
#ifdef _WIN32
    localtime_s(&tm_now, &now);
#else
    localtime_r(&now, &tm_now);
#endif
    char ts[32];
    strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tm_now);

    char msg[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);

    const char *tag = level_tag(level);
    fprintf(stderr, "[%s] [%s] %s\n", ts, tag, msg);
    fflush(stderr);
    if (g_log_file) {
        fprintf(g_log_file, "[%s] [%s] %s\n", ts, tag, msg);
        fflush(g_log_file);
    }
}
