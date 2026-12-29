/*
 * net.c - Cài đặt các hàm socket TCP/UDP đa nền tảng
 *
 * Người phụ trách: Đinh Ngọc Khánh
 * Chức năng: khởi tạo Winsock hoặc bỏ qua SIGPIPE, chuyển socket sang non-blocking,
 *            thăm dò sự kiện bằng poll/WSAPoll, phân giải địa chỉ IPv4 bằng getaddrinfo()
 *            và cung cấp các thao tác truyền/nhận TCP/UDP.
 * Luồng chính: net_init() -> net_resolve_ipv4() -> net_listen()/net_connect()/net_udp_bind()
 *              -> net_poll() -> net_send()/net_recv()/net_udp_sendto()/net_udp_recvfrom() -> net_close().
 */

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* Kích hoạt getaddrinfo() khi biên dịch với -std=c11 */
#endif

#include "net.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

#ifndef _WIN32
#include <fcntl.h>  /* fcntl, O_NONBLOCK */
#include <signal.h> /* signal, SIGPIPE */
#endif

/**
 * @brief Khởi tạo hệ thống mạng của hệ điều hành.
 *
 * Trên Windows gọi WSAStartup(2.2). Trên POSIX bỏ qua SIGPIPE để thao tác ghi vào
 * socket đã bị đối tác đóng chỉ trả về -1 (errno = EPIPE) thay vì kết thúc tiến trình server.
 *
 * @return 0 nếu thành công, mã lỗi Winsock nếu thất bại trên Windows.
 */
int net_init(void) {
#ifdef _WIN32
    // Trên Windows cần gọi WSAStartup(2.2) trước khi dùng bất kỳ hàm Winsock nào
    WSADATA data;
    return WSAStartup(MAKEWORD(2, 2), &data);
#else
    // Bỏ qua tín hiệu SIGPIPE trên Linux để gửi vào socket đã đóng chỉ trả -1/EPIPE thay vì làm sập cả server
    signal(SIGPIPE, SIG_IGN);
    return 0;
#endif
}

/**
 * @brief Đóng một socket hợp lệ và bỏ qua an toàn nếu là NET_INVALID.
 * @param s Socket cần đóng.
 */
void net_close(socket_t s) {
    if (s == NET_INVALID) return;
#ifdef _WIN32
    closesocket(s);
#else
    close(s);
#endif
}

/**
 * @brief Chuyển socket sang chế độ không chặn (non-blocking I/O).
 *
 * Trên POSIX dùng fcntl() giữ nguyên cờ cũ rồi bật O_NONBLOCK để tránh treo event loop
 * khi send/recv/accept/connect chưa sẵn sàng. Trên Windows dùng ioctlsocket(FIONBIO).
 *
 * @param s Socket cần cấu hình.
 * @return 0 nếu thành công, -1 (POSIX) hoặc SOCKET_ERROR (Windows) nếu thất bại.
 */
int net_nonblock(socket_t s) {
#ifdef _WIN32
    u_long value = 1;
    return ioctlsocket(s, FIONBIO, &value);
#else
    int flags = fcntl(s, F_GETFL, 0);
    if (flags < 0) return -1;
    return fcntl(s, F_SETFL, flags | O_NONBLOCK);
#endif
}

/**
 * @brief Kiểm tra lỗi gần nhất có phải trạng thái tạm thời của non-blocking I/O hay không.
 *
 * EAGAIN/EWOULDBLOCK: bộ đệm kernel tạm rỗng hoặc đầy.
 * EINTR: lời gọi bị ngắt bởi tín hiệu hệ thống.
 * EINPROGRESS: connect() non-blocking đang hoàn tất bắt tay 3 bước TCP ở nền.
 *
 * @return 1 nếu không phải lỗi kết nối nghiêm trọng, 0 nếu là lỗi thực sự.
 */
int net_would_block(void) {
#ifdef _WIN32
    int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS || e == WSAEINTR;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR || errno == EINPROGRESS;
#endif
}

/**
 * @brief Chờ sự kiện I/O trên mảng socket bằng poll() hoặc WSAPoll().
 *
 * Dùng WSAPoll() trên Windows vì Winsock không hỗ trợ trực tiếp hàm poll() của POSIX
 * và ánh xạ sang cấu trúc WSAPOLLFD tương đương.
 *
 * @param fds Mảng các cấu trúc pollfd/WSAPOLLFD cần theo dõi.
 * @param count Số phần tử trong mảng fds.
 * @param ms Thời gian chờ tối đa tính bằng mili-giây (-1 là chờ vô hạn).
 * @return Số socket có sự kiện, 0 nếu hết giờ chờ, -1 nếu lỗi.
 */
int net_poll(net_pollfd *fds, unsigned count, int ms) {
#ifdef _WIN32
    return WSAPoll(fds, count, ms);
#else
    return poll(fds, count, ms);
#endif
}

/**
 * @brief Gửi dữ liệu qua socket TCP.
 * @param s Socket đã kết nối.
 * @param p Con trỏ vùng nhớ dữ liệu cần gửi.
 * @param n Số byte muốn gửi.
 * @return Số byte thực tế đã gửi (>= 0), hoặc -1 nếu lỗi.
 */
int net_send(socket_t s, const void *p, size_t n) {
    return (int)send(s, (const char *)p, (int)n, 0);
}

/**
 * @brief Nhận dữ liệu từ socket TCP.
 * @param s Socket đã kết nối.
 * @param p Vùng đệm lưu dữ liệu nhận được.
 * @param n Kích thước tối đa của vùng đệm.
 * @return Số byte nhận được (> 0), 0 nếu đối tác đóng kết nối, hoặc -1 nếu lỗi.
 */
int net_recv(socket_t s, void *p, size_t n) {
    return (int)recv(s, (char *)p, (int)n, 0);
}

/**
 * @brief Phân giải chuỗi IPv4 hoặc hostname kèm cổng thành struct sockaddr_in.
 *
 * Luồng xử lý:
 *   - Bước 1: Chuyển cổng sang network byte order bằng htons() và thử inet_pton() trước.
 *   - Bước 2: Nếu không phải địa chỉ IPv4 dạng số, gọi getaddrinfo() để phân giải hostname.
 *
 * @param out Cấu trúc sockaddr_in đầu ra.
 * @param host Chuỗi địa chỉ IPv4 hoặc hostname (ví dụ "127.0.0.1", "localhost").
 * @param port Cổng đích (host byte order).
 * @return 0 nếu thành công, -1 nếu tham số không hợp lệ hoặc không phân giải được.
 */
int net_resolve_ipv4(struct sockaddr_in *out, const char *host, unsigned short port) {
    if (!out || !host || !*host) return -1;
    memset(out, 0, sizeof(*out));

    // Bước 1: Đổi cổng sang network byte order (htons) và thử phân tích nhanh địa chỉ IPv4 dạng số
    out->sin_family = AF_INET;
    out->sin_port = htons(port);
    if (inet_pton(AF_INET, host, &out->sin_addr) == 1) {
        return 0;
    }

    // Bước 2: Nếu đầu vào là tên miền/hostname (vd "localhost"), gọi getaddrinfo() để phân giải sang IPv4
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    char port_str[16];
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    snprintf(port_str, sizeof(port_str), "%u", (unsigned)port);

    if (getaddrinfo(host, port_str, &hints, &res) != 0 || !res) {
        return -1;
    }
    memcpy(out, res->ai_addr, sizeof(*out));
    freeaddrinfo(res);
    return 0;
}

/**
 * @brief Tạo socket TCP lắng nghe của server ở chế độ non-blocking.
 *
 * Luồng xử lý:
 *   - Bước 1: Phân giải địa chỉ và tạo socket AF_INET, SOCK_STREAM.
 *   - Bước 2: Bật SO_REUSEADDR để khởi động lại server ngay không bị kẹt TIME_WAIT.
 *   - Bước 3: bind(), listen(backlog=64) và chuyển socket sang non-blocking.
 *
 * @param host Địa chỉ IPv4 hoặc hostname cần bind.
 * @param port Cổng TCP lắng nghe.
 * @return socket_t hợp lệ nếu thành công, NET_INVALID nếu thất bại.
 */
socket_t net_listen(const char *host, unsigned short port) {
    struct sockaddr_in addr;
    if (net_resolve_ipv4(&addr, host, port) != 0) return NET_INVALID;

    // Bước 1: Tạo socket TCP IPv4 (AF_INET, SOCK_STREAM)
    socket_t s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == NET_INVALID) return NET_INVALID;

    // Bước 2: Bật SO_REUSEADDR để khởi động lại server ngay không bị báo lỗi Address already in use (TIME_WAIT)
    int yes = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, sizeof(yes));

    // Bước 3: Gán IP/cổng (bind), mở hàng đợi kết nối tối đa 64 (listen) và chuyển sang non-blocking cho vòng poll()
    if (bind(s, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
        listen(s, 64) != 0 ||
        net_nonblock(s) != 0) {
        net_close(s);
        return NET_INVALID;
    }
    return s;
}

/**
 * @brief Kết nối TCP non-blocking tới server với giới hạn thời gian timeout_ms.
 *
 * Luồng xử lý:
 *   - Bước 1: Tạo socket TCP và bật non-blocking trước khi connect().
 *   - Bước 2: Gọi connect(); nếu trả EINPROGRESS/WSAEWOULDBLOCK thì chờ POLLOUT bằng net_poll().
 *   - Bước 3: Đọc SO_ERROR qua getsockopt() để xác nhận bắt tay 3 bước TCP thực sự thành công.
 *
 * @param host Địa chỉ IPv4 hoặc hostname của server.
 * @param port Cổng TCP của server.
 * @param timeout_ms Thời gian chờ tối đa tính bằng mili-giây.
 * @return socket_t đã kết nối nếu thành công, NET_INVALID nếu thất bại hoặc timeout.
 */
socket_t net_connect(const char *host, unsigned short port, int timeout_ms) {
    struct sockaddr_in addr;
    if (net_resolve_ipv4(&addr, host, port) != 0) return NET_INVALID;

    // Bước 1: Tạo socket TCP và chuyển sang non-blocking trước khi gọi connect() để kiểm soát được timeout
    socket_t s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == NET_INVALID) return NET_INVALID;
    if (net_nonblock(s) != 0) {
        net_close(s);
        return NET_INVALID;
    }

    // Bước 2: Bắt đầu kết nối TCP; với non-blocking, EINPROGRESS nghĩa là bắt tay 3 bước đang chạy ở nền
    if (connect(s, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        if (!net_would_block()) {
            net_close(s);
            return NET_INVALID;
        }
        net_pollfd p = {0};
        p.fd = s;
        p.events = POLLOUT;
        if (net_poll(&p, 1, timeout_ms) <= 0) {
            net_close(s);
            return NET_INVALID;
        }
        // Bước 3: POLLOUT vẫn sáng kể cả khi bị từ chối kết nối nên bắt buộc kiểm tra SO_ERROR để xác nhận thành công
        int error = 0;
#ifdef _WIN32
        int len = sizeof(error);
#else
        socklen_t len = sizeof(error);
#endif
        if (getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&error, &len) != 0 || error != 0) {
            net_close(s);
            return NET_INVALID;
        }
    }
    return s;
}

/**
 * @brief Tạo socket UDP non-blocking cho client (không bind cổng cố định).
 * @return socket_t UDP hợp lệ nếu thành công, NET_INVALID nếu thất bại.
 */
socket_t net_udp_open(void) {
    socket_t s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == NET_INVALID) return NET_INVALID;
    if (net_nonblock(s) != 0) {
        net_close(s);
        return NET_INVALID;
    }
    return s;
}

/**
 * @brief Tạo socket UDP non-blocking và bind vào địa chỉ/cổng chỉ định.
 *
 * Luồng xử lý:
 *   - Bước 1: Phân giải địa chỉ và tạo socket UDP non-blocking qua net_udp_open().
 *   - Bước 2: Bật SO_REUSEADDR và gọi bind() để nhận datagram trên cổng UDP đã chọn.
 *
 * @param host Địa chỉ IPv4 hoặc hostname cần bind.
 * @param port Cổng UDP cần mở (0 để hệ điều hành tự cấp phát).
 * @return socket_t UDP hợp lệ nếu thành công, NET_INVALID nếu thất bại.
 */
socket_t net_udp_bind(const char *host, unsigned short port) {
    struct sockaddr_in addr;
    if (net_resolve_ipv4(&addr, host, port) != 0) return NET_INVALID;

    /* Bước 1: Tạo socket UDP non-blocking. */
    socket_t s = net_udp_open();
    if (s == NET_INVALID) return NET_INVALID;

    /* Bước 2: Gán địa chỉ/cổng UDP để nhận datagram từ khách vãng lai. */
    int yes = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, sizeof(yes));
    if (bind(s, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        net_close(s);
        return NET_INVALID;
    }
    return s;
}

/**
 * @brief Gửi một datagram UDP tới địa chỉ IPv4 đích.
 * @param s Socket UDP.
 * @param data Con trỏ dữ liệu cần gửi.
 * @param size Số byte cần gửi.
 * @param to Con trỏ địa chỉ đích IPv4.
 * @return Số byte đã gửi (>= 0), hoặc -1 nếu lỗi hoặc tham số không hợp lệ.
 */
int net_udp_sendto(socket_t s, const void *data, size_t size, const struct sockaddr_in *to) {
    if (s == NET_INVALID || !to) return -1;
    return (int)sendto(s, (const char *)data, (int)size, 0, (const struct sockaddr *)to, sizeof(*to));
}

/**
 * @brief Nhận một datagram UDP và lấy địa chỉ nguồn gửi tới.
 * @param s Socket UDP.
 * @param data Vùng đệm lưu dữ liệu nhận được.
 * @param size Kích thước tối đa của vùng đệm.
 * @param from Con trỏ nhận địa chỉ người gửi (có thể NULL nếu không cần).
 * @return Số byte nhận được (>= 0), hoặc -1 nếu lỗi hoặc chưa có dữ liệu.
 */
int net_udp_recvfrom(socket_t s, void *data, size_t size, struct sockaddr_in *from) {
    if (s == NET_INVALID) return -1;
#ifdef _WIN32
    int len = from ? (int)sizeof(*from) : 0;
#else
    socklen_t len = from ? (socklen_t)sizeof(*from) : 0;
#endif
    return (int)recvfrom(s, (char *)data, (int)size, 0,
                         (struct sockaddr *)from, from ? &len : NULL);
}
