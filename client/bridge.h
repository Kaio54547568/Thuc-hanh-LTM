/*
 * client/bridge.h - Ngữ cảnh luồng mạng tối giản cho client desktop Python (không phụ thuộc GTK)
 *
 * Người phụ trách: Nguyễn Sĩ Lộc
 * Mục đích:
 *   - Cung cấp cấu trúc BridgeApp và Connection tương thích với net_worker.c khi biên dịch
 *     với cờ CHESS_HEADLESS để Python desktop giao tiếp qua IPC JSON-lines.
 */
#ifndef CHESS_BRIDGE_H
#define CHESS_BRIDGE_H
#include <glib.h>
#include "protocol.h"
/* Ngữ cảnh hàng đợi JSON-lines và cờ dừng dùng chung giữa luồng IPC và luồng mạng. */
typedef struct { GAsyncQueue *incoming, *outgoing; gint stop; } BridgeApp;
extern BridgeApp app;
/* Cấu hình kết nối và thông tin xác thực đọc từ dòng stdin đầu tiên. */
typedef struct {
    char host[64], name[25], password[129], session_token[65]; /* Địa chỉ server và thông tin đăng nhập/phiên */
    unsigned short port; /* Cổng TCP của server */
    int auth_mode;       /* 0 = khách (HELLO), 1 = LOGIN, 2 = REGISTER, 3 = RESUME */
} Connection;
#endif
