/*
 * net.h - Lop boc socket TCP/UDP da nen tang (POSIX & Windows Winsock)
 *
 * Chuc nang: thong nhat kieu du lieu socket, co che non-blocking, I/O multiplexing
 *            (poll/WSAPoll) va cac thao tac ket noi TCP/UDP co ban giua Linux/macOS va Windows.
 */

#ifndef CHESS_NET_H
#define CHESS_NET_H

#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET socket_t;        /* Kieu socket tren Windows */
typedef WSAPOLLFD net_pollfd;   /* Cau truc tham do su kien tren Windows */
#define NET_INVALID INVALID_SOCKET
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <poll.h>
typedef int socket_t;           /* File descriptor socket tren POSIX */
typedef struct pollfd net_pollfd; /* Cau truc tham do su kien poll() tren POSIX */
#define NET_INVALID (-1)
#endif

/**
 * @brief Khoi tao he thong mang cua he dieu hanh.
 * @return 0 neu thanh cong, gia tri khac 0 neu that bai.
 */
int net_init(void);

/**
 * @brief Dong mot socket hop le va bo qua neu la NET_INVALID.
 * @param s Socket can dong.
 */
void net_close(socket_t s);

/**
 * @brief Chuyen socket sang che do khong chan (non-blocking I/O).
 * @param s Socket can cau hinh.
 * @return 0 neu thanh cong, -1 neu that bai.
 */
int net_nonblock(socket_t s);

/**
 * @brief Kiem tra loi gan nhat co phai do thao tac non-blocking chua san sang khong.
 * @return 1 neu la EAGAIN/EWOULDBLOCK/EINTR/EINPROGRESS, 0 neu la loi that su.
 */
int net_would_block(void);

/**
 * @brief Cho su kien I/O tren mang cac socket bang poll() hoac WSAPoll().
 * @param fds Mang cac cau truc pollfd can theo doi.
 * @param count So phan tu trong mang fds.
 * @param ms Thoi gian cho toi da tinh bang mili-giay (-1 la vo han).
 * @return So socket co su kien, 0 neu het gio, -1 neu loi.
 */
int net_poll(net_pollfd *fds, unsigned count, int ms);

/**
 * @brief Tao socket TCP server, bind dia chi/cong, listen va bat non-blocking.
 * @param host Dia chi IPv4 hoac hostname can bind (vd "0.0.0.0", "127.0.0.1").
 * @param port Cong TCP lang nghe (1..65535).
 * @return socket_t hop le neu thanh cong, NET_INVALID neu that bai.
 */
socket_t net_listen(const char *host, unsigned short port);

/**
 * @brief Ket noi TCP non-blocking toi server co kiem soat timeout.
 * @param host Dia chi IPv4 hoac hostname cua server.
 * @param port Cong TCP cua server.
 * @param timeout_ms Thoi gian cho ket noi toi da (mili-giay).
 * @return socket_t da ket noi neu thanh cong, NET_INVALID neu that bai/timeout.
 */
socket_t net_connect(const char *host, unsigned short port, int timeout_ms);

/**
 * @brief Gui du lieu qua socket TCP.
 * @param s Socket da ket noi.
 * @param data Con tro vung nho du lieu can gui.
 * @param size So byte muon gui.
 * @return So byte da gui (>= 0), hoac -1 neu loi.
 */
int net_send(socket_t s, const void *data, size_t size);

/**
 * @brief Nhan du lieu tu socket TCP.
 * @param s Socket da ket noi.
 * @param data Vung dem luu du lieu nhan duoc.
 * @param size Kich thuoc toi da cua vung dem.
 * @return So byte nhan duoc (> 0), 0 neu dong ket noi, -1 neu loi.
 */
int net_recv(socket_t s, void *data, size_t size);

/**
 * @brief Tao socket UDP non-blocking va bind vao dia chi/cong chi dinh (phia server).
 * @param host Dia chi IPv4 hoac hostname can bind (vd "0.0.0.0").
 * @param port Cong UDP can mo (hoac 0 de he dieu hanh cap phat tu do).
 * @return socket_t UDP hop le neu thanh cong, NET_INVALID neu that bai.
 */
socket_t net_udp_bind(const char *host, unsigned short port);

/**
 * @brief Tao socket UDP non-blocking cho client (khong can bind cong co dinh).
 * @return socket_t UDP hop le neu thanh cong, NET_INVALID neu that bai.
 */
socket_t net_udp_open(void);

/**
 * @brief Phan giai hostname/IPv4 va cong thanh struct sockaddr_in.
 * @param out Cau truc sockaddr_in dau ra.
 * @param host Chuoi IPv4 hoac hostname.
 * @param port Cong dich (host byte order).
 * @return 0 neu thanh cong, -1 neu dia chi khong hop le hoac khong phan giai duoc.
 */
int net_resolve_ipv4(struct sockaddr_in *out, const char *host, unsigned short port);

/**
 * @brief Gui mot datagram UDP toi dia chi dich.
 * @param s Socket UDP.
 * @param data Con tro du lieu can gui.
 * @param size So byte can gui.
 * @param to Con tro dia chi dich IPv4.
 * @return So byte da gui (>= 0), hoac -1 neu loi.
 */
int net_udp_sendto(socket_t s, const void *data, size_t size, const struct sockaddr_in *to);

/**
 * @brief Nhan mot datagram UDP va lay dia chi nguon gui toi.
 * @param s Socket UDP.
 * @param data Vung dem nhan du lieu.
 * @param size Kich thuoc vung dem.
 * @param from Con tro nhan dia chi nguoi gui (co the NULL neu khong can).
 * @return So byte nhan duoc (>= 0), hoac -1 neu loi / chua co du lieu.
 */
int net_udp_recvfrom(socket_t s, void *data, size_t size, struct sockaddr_in *from);

#endif
