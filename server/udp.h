/*
 * udp.h - Kênh UDP phát luồng xem trận đấu cho khách vãng lai
 *
 * Người phụ trách: Nguyễn Sĩ Lộc
 * Chức năng: mở socket UDP non-blocking (port = tcp_port + 1), nhận bắt tay và
 *            keep-alive UDP_HELLO (client gửi mỗi 5 giây, server giữ 15 giây),
 *            quản lý danh sách khán giả theo phòng và phát gói UDP_STATE kèm số seq.
 */

#ifndef CHESS_UDP_H
#define CHESS_UDP_H

#include "net.h"
#include "cJSON.h"
#include <time.h>

#define UDP_MAX_SPECTATORS 128  /* Số khán giả UDP tối đa server theo dõi đồng thời */
#define UDP_KEEPALIVE_SEC  15   /* Ngưỡng hết hạn (giây) nếu không nhận UDP_HELLO (client gửi mỗi 5s) */

/* Thông tin một khán giả đang theo dõi một phòng qua kênh UDP. */
typedef struct {
    int active;                 /* 1 nếu slot đã đăng ký qua lệnh TCP WATCH_JOIN */
    int bound;                  /* 1 nếu đã bắt tay UDP_HELLO và có địa chỉ UDP hợp lệ */
    int client_slot;            /* Chỉ số TCP client đăng ký (-1 nếu không gắn) */
    int room_id;                /* ID ván đấu (games.id) đang theo dõi */
    char token[33];             /* Token 32-hex cấp bởi WATCH_OK để xác thực gói UDP_HELLO */
    struct sockaddr_in addr;    /* Địa chỉ IP/port UDP đích của khán giả */
    time_t last_seen;           /* Mốc thời gian nhận UDP_HELLO / WATCH_JOIN gần nhất */
} UdpSpectator;

/* Trạng thái socket UDP và danh sách khán giả phía server. */
typedef struct {
    socket_t fd;                                /* Socket UDP non-blocking của server */
    unsigned short port;                        /* Cổng UDP đang mở */
    unsigned seq;                               /* Số thứ tự gói UDP tăng dần để chống đảo gói phía client */
    UdpSpectator spectators[UDP_MAX_SPECTATORS];/* Danh sách khán giả đang đăng ký */
} UdpHub;

/**
 * @brief Khởi tạo và bind socket UDP non-blocking cho kênh khách vãng lai.
 * @param hub Con trỏ cấu trúc UdpHub cần khởi tạo.
 * @param host Chuỗi địa chỉ IPv4 lắng nghe (vd "0.0.0.0").
 * @param port Cổng UDP cần mở (thường bằng tcp_port + 1).
 * @return 0 nếu thành công, -1 nếu thất bại.
 */
int udp_hub_init(UdpHub *hub, const char *host, unsigned short port);

/**
 * @brief Đóng socket UDP khi tắt server.
 * @param hub Con trỏ cấu trúc UdpHub.
 */
void udp_hub_close(UdpHub *hub);

/**
 * @brief Đọc và xử lý các datagram UDP đến (UDP_HELLO) khi socket báo POLLIN.
 * @param hub Con trỏ cấu trúc UdpHub.
 */
void udp_hub_poll_recv(UdpHub *hub);

/**
 * @brief Dọn dẹp các khán giả quá hạn keep-alive UDP_KEEPALIVE_SEC (15 giây).
 * @param hub Con trỏ cấu trúc UdpHub.
 * @param now Mốc thời gian hiện tại (epoch giây).
 */
void udp_hub_prune_stale(UdpHub *hub, time_t now);

/**
 * @brief Đếm số khán giả đang theo dõi một phòng cụ thể.
 * @param hub Con trỏ cấu trúc UdpHub.
 * @param room_id ID ván đấu (games.id).
 * @return Số slot khán giả đang hoạt động của phòng đó.
 */
int udp_hub_count_room(const UdpHub *hub, int room_id);

/**
 * @brief Phát gói UDP_STATE tới tất cả khán giả đã bắt tay trong phòng r.
 * @param hub Con trỏ cấu trúc UdpHub.
 * @param r Chỉ số phòng trong mảng rooms[].
 * @param last_move Nước đi UCI vừa thực hiện (có thể NULL để dùng rooms[r].last_move).
 * @param result Kết quả ván đấu (chuỗi rỗng nếu chưa kết thúc).
 * @param reason Lý do kết thúc (chuỗi rỗng nếu chưa kết thúc).
 */
void udp_hub_broadcast_room(UdpHub *hub, int r, const char *last_move,
                            const char *result, const char *reason);

/**
 * @brief Kiểm tra xem loại bản tin TCP có thuộc nhóm điều khiển xem trận hay không.
 * @param type Tên lệnh TCP (WATCH_JOIN, WATCH_LEAVE, LIST_ROOMS).
 * @return 1 nếu thuộc module UDP/xem trận, 0 nếu không.
 */
int udp_is_tcp_command(const char *type);

/**
 * @brief Xử lý các lệnh TCP điều khiển xem trận (LIST_ROOMS, WATCH_JOIN, WATCH_LEAVE).
 * @param i Chỉ số slot TCP client gửi yêu cầu.
 * @param hub Con trỏ cấu trúc UdpHub.
 * @param req Bản tin JSON yêu cầu từ client.
 */
void udp_handle_tcp(int i, UdpHub *hub, const cJSON *req);

/**
 * @brief Gỡ bỏ đăng ký xem trận của client i khi rời phòng hoặc ngắt kết nối TCP.
 * @param i Chỉ số slot TCP client.
 * @param hub Con trỏ cấu trúc UdpHub.
 */
void udp_remove_client(int i, UdpHub *hub);

#endif
