/*
 * net.h - Lớp bọc socket TCP/UDP đa nền tảng (POSIX & Windows Winsock)
 *
 * Người phụ trách: Đinh Ngọc Khánh
 * Chức năng: thống nhất kiểu dữ liệu socket, chế độ non-blocking (O_NONBLOCK),
 *            I/O multiplexing (poll/WSAPoll) và các thao tác kết nối TCP/UDP cơ bản
 *            giữa Linux/macOS và Windows.
 * Luồng chính: khởi tạo tầng mạng -> tạo/bind hoặc connect socket -> đặt non-blocking
 *              -> theo dõi sự kiện qua poll/WSAPoll -> send/recv hoặc sendto/recvfrom -> đóng socket.
 */

#ifndef CHESS_NET_H
#define CHESS_NET_H

#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET socket_t;        /* Kiểu định danh socket trên Windows */
typedef WSAPOLLFD net_pollfd;   /* Cấu trúc thăm dò sự kiện cho WSAPoll() trên Windows */
#define NET_INVALID INVALID_SOCKET /* Giá trị đánh dấu socket không hợp lệ trên Windows */
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <poll.h>
typedef int socket_t;           /* File descriptor của socket trên POSIX */
typedef struct pollfd net_pollfd; /* Cấu trúc thăm dò sự kiện cho poll() trên POSIX */
#define NET_INVALID (-1)        /* Giá trị đánh dấu socket không hợp lệ trên POSIX */
#endif

/**
 * @brief Khởi tạo hệ thống mạng của hệ điều hành (Winsock trên Windows, bỏ qua SIGPIPE trên POSIX).
 * @return 0 nếu thành công, giá trị khác 0 nếu thất bại.
 */
int net_init(void);

/**
 * @brief Đóng một socket hợp lệ và bỏ qua an toàn nếu là NET_INVALID.
 * @param s Socket cần đóng.
 */
void net_close(socket_t s);

/**
 * @brief Chuyển socket sang chế độ không chặn (non-blocking I/O: O_NONBLOCK / FIONBIO).
 * @param s Socket cần cấu hình.
 * @return 0 nếu thành công, -1 nếu thất bại.
 */
int net_nonblock(socket_t s);

/**
 * @brief Kiểm tra lỗi gần nhất có phải do thao tác non-blocking chưa sẵn sàng hay không.
 *
 * Dùng sau send/recv/connect để phân biệt trạng thái tạm thời (EAGAIN/EWOULDBLOCK/
 * EINTR/EINPROGRESS) với lỗi mạng nghiêm trọng cần đóng kết nối.
 *
 * @return 1 nếu thao tác nên thử lại sau, 0 nếu là lỗi thực sự.
 */
int net_would_block(void);

/**
 * @brief Chờ sự kiện I/O trên mảng socket bằng poll() (POSIX) hoặc WSAPoll() (Windows).
 * @param fds Mảng các cấu trúc pollfd/WSAPOLLFD cần theo dõi.
 * @param count Số phần tử trong mảng fds.
 * @param ms Thời gian chờ tối đa tính bằng mili-giây (-1 là chờ vô hạn).
 * @return Số socket có sự kiện, 0 nếu hết giờ, -1 nếu lỗi.
 */
int net_poll(net_pollfd *fds, unsigned count, int ms);

/**
 * @brief Tạo socket TCP server, bind địa chỉ/cổng, bật listen và chuyển non-blocking.
 * @param host Địa chỉ IPv4 hoặc hostname cần bind (ví dụ "0.0.0.0", "127.0.0.1").
 * @param port Cổng TCP lắng nghe (1..65535).
 * @return socket_t hợp lệ nếu thành công, NET_INVALID nếu thất bại.
 */
socket_t net_listen(const char *host, unsigned short port);

/**
 * @brief Kết nối TCP non-blocking tới server có kiểm soát timeout.
 *
 * Vì connect() ở chế độ O_NONBLOCK trả về EINPROGRESS, hàm chờ POLLOUT bằng net_poll()
 * rồi kiểm tra SO_ERROR qua getsockopt() để xác nhận bắt tay 3 bước TCP thành công.
 *
 * @param host Địa chỉ IPv4 hoặc hostname của server.
 * @param port Cổng TCP của server.
 * @param timeout_ms Thời gian chờ kết nối tối đa (mili-giây).
 * @return socket_t đã kết nối nếu thành công, NET_INVALID nếu thất bại hoặc timeout.
 */
socket_t net_connect(const char *host, unsigned short port, int timeout_ms);

/**
 * @brief Gửi dữ liệu qua socket TCP.
 * @param s Socket đã kết nối.
 * @param data Con trỏ vùng nhớ dữ liệu cần gửi.
 * @param size Số byte muốn gửi.
 * @return Số byte đã gửi (>= 0), hoặc -1 nếu lỗi.
 */
int net_send(socket_t s, const void *data, size_t size);

/**
 * @brief Nhận dữ liệu từ socket TCP.
 * @param s Socket đã kết nối.
 * @param data Vùng đệm lưu dữ liệu nhận được.
 * @param size Kích thước tối đa của vùng đệm.
 * @return Số byte nhận được (> 0), 0 nếu đối tác đóng kết nối, -1 nếu lỗi.
 */
int net_recv(socket_t s, void *data, size_t size);

/**
 * @brief Tạo socket UDP non-blocking và bind vào địa chỉ/cổng chỉ định (phía server).
 * @param host Địa chỉ IPv4 hoặc hostname cần bind (ví dụ "0.0.0.0").
 * @param port Cổng UDP cần mở (hoặc 0 để hệ điều hành cấp phát tự do).
 * @return socket_t UDP hợp lệ nếu thành công, NET_INVALID nếu thất bại.
 */
socket_t net_udp_bind(const char *host, unsigned short port);

/**
 * @brief Tạo socket UDP non-blocking cho client (không cần bind cổng cố định).
 * @return socket_t UDP hợp lệ nếu thành công, NET_INVALID nếu thất bại.
 */
socket_t net_udp_open(void);

/**
 * @brief Phân giải hostname/IPv4 và cổng thành cấu trúc struct sockaddr_in.
 * @param out Cấu trúc sockaddr_in đầu ra.
 * @param host Chuỗi địa chỉ IPv4 hoặc hostname.
 * @param port Cổng đích (host byte order, hàm tự đổi sang network byte order bằng htons).
 * @return 0 nếu thành công, -1 nếu địa chỉ không hợp lệ hoặc không phân giải được.
 */
int net_resolve_ipv4(struct sockaddr_in *out, const char *host, unsigned short port);

/**
 * @brief Gửi một datagram UDP tới địa chỉ đích.
 * @param s Socket UDP.
 * @param data Con trỏ dữ liệu cần gửi.
 * @param size Số byte cần gửi.
 * @param to Con trỏ địa chỉ đích IPv4.
 * @return Số byte đã gửi (>= 0), hoặc -1 nếu lỗi.
 */
int net_udp_sendto(socket_t s, const void *data, size_t size, const struct sockaddr_in *to);

/**
 * @brief Nhận một datagram UDP và lấy địa chỉ nguồn gửi tới.
 * @param s Socket UDP.
 * @param data Vùng đệm nhận dữ liệu.
 * @param size Kích thước vùng đệm.
 * @param from Con trỏ nhận địa chỉ người gửi (có thể NULL nếu không cần).
 * @return Số byte nhận được (>= 0), hoặc -1 nếu lỗi hoặc chưa có dữ liệu.
 */
int net_udp_recvfrom(socket_t s, void *data, size_t size, struct sockaddr_in *from);

#endif
