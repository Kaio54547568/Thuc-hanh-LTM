/*
 * protocol.h - Đóng gói/giải gói khung bản tin TCP (Length-Prefixed JSON)
 *
 * Người phụ trách: Tạ Hoàng Việt
 * Chức năng: tách ranh giới bản tin trên dòng byte TCP bằng header 4 byte độ dài
 *            (network byte order qua htonl/ntohl) và quản lý hàng đợi gửi/nhận không chặn.
 * Luồng chính: chiều nhận dùng stream_feed() -> stream_next();
 *              chiều gửi dùng message() -> stream_queue() -> stream_flush().
 */

#ifndef CHESS_PROTOCOL_H
#define CHESS_PROTOCOL_H

#include "net.h"
#include "cJSON.h"

#define FRAME_MAX 65536             /* Kích thước JSON tối đa mỗi bản tin (64 KB, đủ cho REPLAY/HISTORY) */
#define STREAM_CAP (FRAME_MAX * 4)  /* Sức chứa bộ đệm dòng (256 KB) tránh ngắt client chậm quá sớm */

/* Bộ đệm dòng byte cho một chiều đọc hoặc ghi của socket TCP. */
typedef struct {
    unsigned char data[STREAM_CAP]; /* Vùng nhớ lưu byte chờ tách khung hoặc chờ gửi */
    size_t size;                    /* Số byte hợp lệ hiện có trong data */
} Stream;

/**
 * @brief Nạp thêm byte thô nhận từ socket vào bộ đệm Stream.
 * @param s Con trỏ Stream đích.
 * @param bytes Dữ liệu byte vừa đọc được.
 * @param count Số byte cần nạp.
 * @return 0 nếu thành công, -1 nếu bộ đệm Stream bị tràn (vượt STREAM_CAP).
 */
int stream_feed(Stream *s, const void *bytes, size_t count);

/**
 * @brief Tách và phân tích bản tin JSON tiếp theo từ Stream nếu đã nhận đủ byte.
 * @param s Con trỏ Stream đầu vào.
 * @param json Con trỏ nhận đối tượng cJSON (bên gọi phải gọi cJSON_Delete khi trả về 1).
 * @return 1 nếu tách được 1 JSON object hợp lệ, 0 nếu chưa đủ byte, -1 nếu khung hoặc JSON sai.
 */
int stream_next(Stream *s, cJSON **json);

/**
 * @brief Đóng gói một đối tượng cJSON thành frame (4-byte big-endian + JSON) vào Stream gửi.
 * @param s Con trỏ Stream đầu ra.
 * @param json Đối tượng JSON cần gửi.
 * @return 0 nếu xếp hàng thành công, -1 nếu JSON quá dài hoặc tràn hàng đợi gửi.
 */
int stream_queue(Stream *s, const cJSON *json);

/**
 * @brief Đẩy dữ liệu còn tồn trong Stream ra socket TCP ở chế độ non-blocking.
 * @param s Con trỏ Stream gửi.
 * @param fd Socket TCP đích.
 * @return 0 nếu đã gửi hết hoặc đang chờ kernel sẵn sàng (would block), -1 nếu mất kết nối.
 */
int stream_flush(Stream *s, socket_t fd);

/**
 * @brief Lấy an toàn giá trị chuỗi của một khóa trong JSON object.
 * @param j Đối tượng cJSON.
 * @param key Tên khóa cần đọc.
 * @return Chuỗi giá trị nếu hợp lệ, ngược lại trả về "" (không bao giờ trả NULL).
 */
const char *json_string(const cJSON *j, const char *key);

/**
 * @brief Tạo nhanh một JSON object bản tin mới với trường "type".
 * @param type Tên loại bản tin (ví dụ "HELLO", "MOVE", "STATE").
 * @return Con trỏ cJSON mới cấp phát (bên gọi chịu trách nhiệm gọi cJSON_Delete).
 */
cJSON *message(const char *type);

#endif
