/*
 * clock.c - Cai dat dong ho thi dau thuc te bang monotonic clock
 */

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* Kich hoat clock_gettime(CLOCK_MONOTONIC) duoi -std=c11 */
#endif

#include "clock.h"
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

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

int64_t clock_epoch_ms(void) {
#ifdef _WIN32
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    uint64_t ticks = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    return (int64_t)((ticks - 116444736000000000ULL) / 10000ULL);
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0) {
        return (int64_t)time(NULL) * 1000;
    }
    return (int64_t)ts.tv_sec * 1000 + (int64_t)(ts.tv_nsec / 1000000);
#endif
}

/* Parse mot cap so nguyen duong dang "A" hoac "A+B". */
static int parse_pair(const char *s, long min_a, long max_a, long *out_a, long *out_b) {
    if (!s || !*s) return 0;
    char *end = NULL;
    long a = strtol(s, &end, 10);
    if (end == s || a < min_a || a > max_a) return 0;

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

int clock_parse_control(const char *tc, int *timed, int64_t *base_ms, int64_t *inc_ms) {
    if (!tc || !*tc || strcmp(tc, "untimed") == 0) {
        if (timed) *timed = 0;
        if (base_ms) *base_ms = 0;
        if (inc_ms) *inc_ms = 0;
        return 1;
    }

    long base = 0, inc = 0;
    if (strncmp(tc, "sec:", 4) == 0) {
        if (!parse_pair(tc + 4, 1, 3600, &base, &inc)) return 0;
        if (timed) *timed = 1;
        if (base_ms) *base_ms = (int64_t)base * 1000;
        if (inc_ms) *inc_ms = (int64_t)inc * 1000;
        return 1;
    }

    if (!parse_pair(tc, 1, 180, &base, &inc)) return 0;
    if (timed) *timed = 1;
    if (base_ms) *base_ms = (int64_t)base * 60000;
    if (inc_ms) *inc_ms = (int64_t)inc * 1000;
    return 1;
}
