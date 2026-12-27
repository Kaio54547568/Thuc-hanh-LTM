/*
 * protocol.c - Xử lý framing TCP và hàng đợi bản tin JSON
 *
 * Người phụ trách: Tạ Hoàng Việt
 * Lý do thiết kế: TCP là giao thức dòng byte (byte stream), không giữ ranh giới gói tin.
 *                 Mỗi thông điệp được đóng gói gồm [4 byte uint32 big-endian độ dài] +
 *                 [payload JSON UTF-8] để xử lý trọn vẹn cả trường hợp 1 gói bị chia nhỏ
 *                 hoặc nhiều gói bị gộp chung khi recv().
 * Luồng chính: chiều nhận gọi stream_feed() rồi lặp stream_next();
 *              chiều gửi gọi stream_queue() rồi xả dần bằng stream_flush().
 */

#include "protocol.h"
#include <stdlib.h>
#include <string.h>

/**
 * @brief Nạp thêm byte thô nhận từ socket vào cuối bộ đệm Stream.
 * @param s Con trỏ Stream đích.
 * @param bytes Con trỏ dữ liệu byte cần nạp.
 * @param n Số byte cần nạp.
 * @return 0 nếu thành công, -1 nếu bộ đệm Stream bị tràn (vượt STREAM_CAP).
 */
int stream_feed(Stream *s, const void *bytes, size_t n) {
    /* Chặn tràn bộ đệm nếu client đẩy dữ liệu quá nhanh mà server chưa rút kịp. */
    if (n > STREAM_CAP - s->size) return -1;
    memcpy(s->data + s->size, bytes, n);
    s->size += n;
    return 0;
}

/**
 * @brief Tách và phân tích bản tin JSON tiếp theo từ Stream nếu đã đủ khung.
 *
 * Luồng xử lý:
 *   - Bước 1: Kiểm tra đủ 4 byte header và đổi độ dài bằng ntohl() (network -> host byte order).
 *   - Bước 2: Nếu chưa nhận đủ (4 + n) byte thì chờ lần recv() tiếp theo.
 *   - Bước 3: Sao chép payload có ký tự kết thúc '\0' và parse nghiêm ngặt JSON object.
 *   - Bước 4: Dồn phần byte còn dư lên đầu buffer để phục vụ bản tin kế tiếp.
 *
 * @param s Con trỏ Stream đầu vào.
 * @param j Con trỏ nhận đối tượng cJSON (bên gọi phải giải phóng bằng cJSON_Delete khi trả về 1).
 * @return 1 nếu tách được 1 JSON object hợp lệ, 0 nếu chưa đủ byte, -1 nếu khung/JSON sai hoặc thiếu RAM.
 */
int stream_next(Stream *s, cJSON **j) {
    *j = NULL;

    /* Bước 1: Cần tối thiểu 4 byte header để biết độ dài payload. */
    if (s->size < 4) return 0;

    uint32_t n;
    memcpy(&n, s->data, 4);
    n = ntohl(n); /* Đổi từ big-endian (network byte order) về host byte order để không phụ thuộc kiến trúc CPU */
    if (n == 0 || n > FRAME_MAX) return -1;

    /* Bước 2: Nếu chưa nhận đủ (4 + n) byte thì chờ lần recv() tiếp theo. */
    if (s->size < n + 4) return 0;

    /* Bước 3: Sao chép payload ra bộ đệm riêng có '\0' và parse nghiêm ngặt (không chấp nhận dữ liệu thừa). */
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

    /* Bước 4: Dồn phần byte còn lại trong Stream lên đầu bộ đệm cho bản tin kế tiếp. */
    memmove(s->data, s->data + n + 4, s->size - n - 4);
    s->size -= n + 4;
    return 1;
}

/**
 * @brief Đóng gói một JSON object thành khung [4-byte big-endian độ dài + JSON] vào Stream gửi.
 *
 * Luồng xử lý:
 *   - Bước 1: Chuyển cJSON sang chuỗi JSON gọn (unformatted).
 *   - Bước 2: Kiểm tra giới hạn FRAME_MAX và dung lượng còn trống trong Stream.
 *   - Bước 3: Ghi header độ dài bằng htonl() rồi nối tiếp payload JSON vào Stream.
 *
 * @param s Con trỏ Stream đầu ra.
 * @param j Đối tượng JSON cần xếp hàng gửi.
 * @return 0 nếu thành công, -1 nếu serialize lỗi, JSON quá dài hoặc tràn hàng đợi gửi.
 */
int stream_queue(Stream *s, const cJSON *j) {
    /* Bước 1: Chuyển đối tượng JSON sang chuỗi gọn để tiết kiệm băng thông. */
    char *body = cJSON_PrintUnformatted(j);
    if (!body) return -1;

    /* Bước 2: Từ chối bản tin rỗng, vượt FRAME_MAX hoặc không đủ chỗ trong hàng đợi gửi. */
    size_t len = strlen(body);
    if (len == 0 || len > FRAME_MAX || len + 4 > STREAM_CAP - s->size) {
        free(body);
        return -1;
    }

    /* Bước 3: Chuyển độ dài sang big-endian bằng htonl() rồi ghi header 4 byte trước chuỗi JSON. */
    uint32_t n = htonl((uint32_t)len);
    stream_feed(s, &n, 4);
    stream_feed(s, body, len);
    free(body);
    return 0;
}

/**
 * @brief Đẩy tối đa dữ liệu đang tồn trong Stream ra socket TCP non-blocking.
 *
 * Xử lý partial send bằng cách dồn phần byte chưa gửi lên đầu bộ đệm; nếu kernel tạm đầy
 * (net_would_block() == 1) thì trả về 0 để vòng lặp poll/POLLOUT tiếp tục xả ở lượt sau.
 *
 * @param s Con trỏ Stream gửi.
 * @param fd Socket TCP đích.
 * @return 0 nếu đã gửi hết hoặc đang chờ kernel sẵn sàng, -1 nếu lỗi hoặc mất kết nối.
 */
int stream_flush(Stream *s, socket_t fd) {
    while (s->size > 0) {
        int n = net_send(fd, s->data, s->size);
        if (n < 0) {
            /* Bộ đệm gửi của kernel tạm đầy -> giữ lại phần chưa gửi để POLLOUT lần sau xử lý. */
            return net_would_block() ? 0 : -1;
        }
        if (n == 0) return -1;

        memmove(s->data, s->data + n, s->size - (size_t)n);
        s->size -= (size_t)n;
    }
    return 0;
}

/**
 * @brief Lấy an toàn giá trị chuỗi của một khóa trong đối tượng cJSON (phân biệt hoa/thường).
 * @param j Đối tượng cJSON cần đọc.
 * @param key Tên khóa cần truy vấn.
 * @return Chuỗi giá trị nếu trường tồn tại và là chuỗi, ngược lại trả về "".
 */
const char *json_string(const cJSON *j, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(j, key);
    return cJSON_IsString(v) ? v->valuestring : "";
}

/**
 * @brief Tạo mới một JSON object bản tin có sẵn trường "type".
 * @param type Tên loại bản tin giao thức.
 * @return Con trỏ cJSON mới cấp phát (bên gọi chịu trách nhiệm gọi cJSON_Delete).
 */
cJSON *message(const char *type) {
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "type", type);
    return j;
}
