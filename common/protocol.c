/*
 * protocol.c - Xu ly framing TCP va hang doi ban tin JSON
 *
 * Ly do thiet ke: TCP la giao thuc dong byte (byte stream), khong giu ranh gioi goi tin.
 * Moi thong diep duoc dong goi gom [4 byte uint32 big-endian do dai] + [payload JSON UTF-8]
 * de xu ly tron ven ca truong hop 1 goi bi chia nho hoac nhieu goi bi gop chung khi recv().
 */

#include "protocol.h"
#include <stdlib.h>
#include <string.h>

int stream_feed(Stream *s, const void *bytes, size_t n) {
    /* Chan tran bo dem neu client day du lieu qua nhanh ma khong rut kip. */
    if (n > STREAM_CAP - s->size) return -1;
    memcpy(s->data + s->size, bytes, n);
    s->size += n;
    return 0;
}

int stream_next(Stream *s, cJSON **j) {
    *j = NULL;

    /* Buoc 1: Can toi thieu 4 byte header de biet do dai payload. */
    if (s->size < 4) return 0;

    uint32_t n;
    memcpy(&n, s->data, 4);
    n = ntohl(n); /* Chuyen tu network byte order (big-endian) ve host byte order */
    if (n == 0 || n > FRAME_MAX) return -1;

    /* Buoc 2: Neu chua nhan du (4 + n) byte thi cho lan recv() tiep theo. */
    if (s->size < n + 4) return 0;

    /* Buoc 3: Copy payload ra buffer rieng co '\0' va parse nghiem ngat (khong thua du lieu). */
    char *body = (char *)malloc(n + 1);
    if (!body) return -1;
    memcpy(body, s->data + 4, n);
    body[n] = '\0';

    const char *end = NULL;
    *j = cJSON_ParseWithLengthOpts(body, n + 1, &end, 1);
    int valid = (*j && cJSON_IsObject(*j) && end == body + n);
    free(body);
    if (!valid) {
        cJSON_Delete(*j);
        *j = NULL;
        return -1;
    }

    /* Buoc 4: Don phan byte con lai trong Stream len dau buffer cho ban tin ke tiep. */
    memmove(s->data, s->data + n + 4, s->size - n - 4);
    s->size -= n + 4;
    return 1;
}

int stream_queue(Stream *s, const cJSON *j) {
    char *body = cJSON_PrintUnformatted(j);
    if (!body) return -1;

    size_t len = strlen(body);
    if (len == 0 || len > FRAME_MAX || len + 4 > STREAM_CAP - s->size) {
        free(body);
        return -1;
    }

    /* Ghi header do dai 4 byte (big-endian) ngay truoc chuoi JSON. */
    uint32_t n = htonl((uint32_t)len);
    stream_feed(s, &n, 4);
    stream_feed(s, body, len);
    free(body);
    return 0;
}

int stream_flush(Stream *s, socket_t fd) {
    while (s->size > 0) {
        int n = net_send(fd, s->data, s->size);
        if (n < 0) {
            /* Kernel tam day bo dem gui -> giu lai phan chua gui de POLLOUT lan sau xu ly. */
            return net_would_block() ? 0 : -1;
        }
        if (n == 0) return -1;

        memmove(s->data, s->data + n, s->size - (size_t)n);
        s->size -= (size_t)n;
    }
    return 0;
}

const char *json_string(const cJSON *j, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(j, key);
    return cJSON_IsString(v) ? v->valuestring : "";
}

cJSON *message(const char *type) {
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "type", type);
    return j;
}
