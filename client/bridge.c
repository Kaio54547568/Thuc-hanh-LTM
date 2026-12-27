/*
 * client/bridge.c - Bộ chuyển tiếp IPC JSON-lines cho client desktop Python
 *
 * Người phụ trách: Nguyễn Sĩ Lộc
 * Mục đích:
 *   - Tái sử dụng nguyên vẹn luồng mạng net_worker.c ở chế độ không giao diện (CHESS_HEADLESS),
 *     nhờ đó toàn bộ socket TCP/UDP vẫn do mã C sở hữu.
 * Luồng xử lý chính:
 *   - Đọc cấu hình kết nối từ dòng stdin đầu tiên (tránh lộ mật khẩu/token trên argv).
 *   - Chạy song song luồng network_worker và luồng read_commands để chuyển tiếp JSON hai chiều.
 *   - Đẩy các sự kiện JSON nhận từ server ra stdout cho tới khi mất kết nối hoặc nhận EOF.
 */
#define CHESS_HEADLESS
#include "net_worker.c"
#include <stdio.h>
#include <stdlib.h>
BridgeApp app;

/**
 * @brief Đọc các lệnh JSON-lines giới hạn kích thước từ stdin trên luồng riêng.
 *
 * Luồng xử lý:
 *   - Bước 1: Đọc từng dòng từ stdin với bộ đệm giới hạn FRAME_MAX + 2 byte để tránh tràn bộ nhớ.
 *   - Bước 2: Phân tích JSON; bỏ qua dòng lỗi cú pháp, dừng ngay khi gặp lệnh BRIDGE_CLOSE.
 *   - Bước 3: Kiểm tra hàng đợi outgoing tránh tích tụ quá 128 lệnh rồi đẩy cho worker gửi.
 *   - Bước 4: Khi stdin đóng (EOF) hoặc đầy hàng đợi, đặt cờ stop (atomic) yêu cầu dừng gọn.
 *
 * @param unused Con trỏ tham số không sử dụng (theo chữ ký GThreadFunc).
 * @return Luôn trả về NULL khi luồng đọc kết thúc.
 */
static gpointer read_commands(gpointer unused) {
    (void)unused;
    char line[FRAME_MAX + 2]; /* Chừa chỗ cho ký tự xuống dòng và '\0' */
    while (fgets(line, sizeof(line), stdin)) {
        cJSON *j = cJSON_Parse(line);
        if (!j) continue;
        if (!strcmp(json_string(j, "type"), "BRIDGE_CLOSE")) {
            cJSON_Delete(j); break;
        }
        /* Giới hạn 128 lệnh chờ gửi để chặn tình trạng phình bộ nhớ nếu mạng bị nghẽn. */
        if (g_async_queue_length(app.outgoing) >= 128) {
            cJSON_Delete(j); break;
        }
        g_async_queue_push(app.outgoing, j);
    }
    g_atomic_int_set(&app.stop, 1);
    return NULL;
}

/**
 * @brief Điểm vào tiến trình bridge: nhận cấu hình qua stdin và chuyển tiếp JSON-lines hai chiều.
 *
 * Luồng xử lý:
 *   - Bước 1: Khởi tạo tầng socket bằng net_init() và đọc dòng JSON cấu hình đầu tiên từ stdin
 *             để mật khẩu và session_token không bao giờ xuất hiện trong danh sách tham số argv.
 *   - Bước 2: Sao chép thông tin kết nối vào Connection rồi xóa sạch bộ đệm line chứa bí mật.
 *   - Bước 3: Tạo 2 hàng đợi GAsyncQueue, khởi chạy luồng tcp-udp (network_worker) và ipc-input.
 *   - Bước 4: Liên tục rút sự kiện từ app.incoming (timeout 100ms) và in ra stdout + fflush().
 *   - Bước 5: Khi gặp DISCONNECTED hoặc cờ stop, đặt cờ dừng và chờ luồng worker kết thúc sạch.
 *
 * @return 0 nếu dừng bình thường, 1 nếu lỗi khởi tạo mạng hoặc cấu hình stdin không hợp lệ.
 */
int main(void) {
    char line[4096];
    /* Bước 1: Khởi tạo socket và đọc dòng cấu hình đầu tiên từ stdin. */
    if (net_init() || !fgets(line, sizeof(line), stdin)) return 1;
    cJSON *j = cJSON_Parse(line);
    if (!j) return 1;
    /* Bước 2: Nạp cấu hình vào struct cấp phát heap rồi xóa ngay dữ liệu nhạy cảm trên stack. */
    Connection *c = g_new0(Connection, 1);
    g_strlcpy(c->host, json_string(j, "host"), sizeof(c->host));
    g_strlcpy(c->name, json_string(j, "name"), sizeof(c->name));
    g_strlcpy(c->password, json_string(j, "password"), sizeof(c->password));
    g_strlcpy(c->session_token, json_string(j, "session_token"), sizeof(c->session_token));
    c->port = (unsigned short)cJSON_GetNumberValue(cJSON_GetObjectItem(j, "port"));
    c->auth_mode = (int)cJSON_GetNumberValue(cJSON_GetObjectItem(j, "auth_mode"));
    cJSON_Delete(j);
    memset(line, 0, sizeof(line));
    /* Bước 3: Khởi tạo hai hàng đợi JSON và tách luồng mạng + luồng đọc stdin. */
    app.incoming = g_async_queue_new(); app.outgoing = g_async_queue_new();
    GThread *worker = g_thread_new("tcp-udp", network_worker, c);
    GThread *reader = g_thread_new("ipc-input", read_commands, NULL);
    g_thread_unref(reader); /* Khi tiến trình thoát, HĐH sẽ đóng stdin nếu luồng đọc còn đang chờ. */
    /* Bước 4: Vòng bơm sự kiện từ worker ra stdout theo định dạng mỗi bản tin một dòng. */
    for (;;) {
        j = g_async_queue_timeout_pop(app.incoming, 100000);
        if (!j) { if (g_atomic_int_get(&app.stop)) break; else continue; }
        gboolean closed = !strcmp(json_string(j, "type"), "DISCONNECTED");
        char *text = cJSON_PrintUnformatted(j);
        if (text) { puts(text); fflush(stdout); cJSON_free(text); }
        cJSON_Delete(j);
        if (closed) break;
    }
    /* Bước 5: Đảm bảo luồng mạng thoát hẳn trước khi tiến trình bridge kết thúc. */
    g_atomic_int_set(&app.stop, 1); g_thread_join(worker);
    return 0;
}
