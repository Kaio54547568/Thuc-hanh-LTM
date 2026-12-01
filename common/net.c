/*
 * net.c - Cai dat cac ham socket TCP/UDP da nen tang
 *
 * Chuc nang: khoi tao Winsock/bo qua SIGPIPE, chuyen non-blocking, tham do poll,
 *            phan giai dia chi IPv4 bang getaddrinfo() va cung cap cac thao tac TCP/UDP.
 */

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* Kich hoat getaddrinfo() trong che do -std=c11 */
#endif

#include "net.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

#ifndef _WIN32
#include <fcntl.h>  /* fcntl, O_NONBLOCK */
#include <signal.h> /* signal, SIGPIPE */
#endif

int net_init(void) {
#ifdef _WIN32
    WSADATA data;
    return WSAStartup(MAKEWORD(2, 2), &data);
#else
    /* Bo qua SIGPIPE de ghi vao socket da dong chi tra ve -1 (EPIPE) thay vi lam sap server. */
    signal(SIGPIPE, SIG_IGN);
    return 0;
#endif
}

void net_close(socket_t s) {
    if (s == NET_INVALID) return;
#ifdef _WIN32
    closesocket(s);
#else
    close(s);
#endif
}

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

int net_would_block(void) {
#ifdef _WIN32
    int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS || e == WSAEINTR;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR || errno == EINPROGRESS;
#endif
}

int net_poll(net_pollfd *fds, unsigned count, int ms) {
#ifdef _WIN32
    return WSAPoll(fds, count, ms);
#else
    return poll(fds, count, ms);
#endif
}

int net_send(socket_t s, const void *p, size_t n) {
    return (int)send(s, (const char *)p, (int)n, 0);
}

int net_recv(socket_t s, void *p, size_t n) {
    return (int)recv(s, (char *)p, (int)n, 0);
}

int net_resolve_ipv4(struct sockaddr_in *out, const char *host, unsigned short port) {
    if (!out || !host || !*host) return -1;
    memset(out, 0, sizeof(*out));

    /* Buoc 1: Thu parse nhanh chuoi IPv4 so (khong ton chi phi truy van DNS). */
    out->sin_family = AF_INET;
    out->sin_port = htons(port);
    if (inet_pton(AF_INET, host, &out->sin_addr) == 1) {
        return 0;
    }

    /* Buoc 2: Neu la hostname (vd "localhost"), dung getaddrinfo() de phan giai IPv4. */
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

socket_t net_listen(const char *host, unsigned short port) {
    struct sockaddr_in addr;
    if (net_resolve_ipv4(&addr, host, port) != 0) return NET_INVALID;

    /* Buoc 1: Tao socket TCP IPv4. */
    socket_t s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == NET_INVALID) return NET_INVALID;

    /* Buoc 2: Bat SO_REUSEADDR de khoi dong lai server ngay khong bi loi port ban. */
    int yes = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, sizeof(yes));

    /* Buoc 3: Bind dia chi, bat listen va chuyen sang non-blocking. */
    if (bind(s, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
        listen(s, 64) != 0 ||
        net_nonblock(s) != 0) {
        net_close(s);
        return NET_INVALID;
    }
    return s;
}

socket_t net_connect(const char *host, unsigned short port, int timeout_ms) {
    struct sockaddr_in addr;
    if (net_resolve_ipv4(&addr, host, port) != 0) return NET_INVALID;

    /* Buoc 1: Tao socket TCP va chuyen sang non-blocking truoc khi connect(). */
    socket_t s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == NET_INVALID) return NET_INVALID;
    if (net_nonblock(s) != 0) {
        net_close(s);
        return NET_INVALID;
    }

    /* Buoc 2: Thuc hien ket noi va cho POLLOUT trong gioi han timeout_ms neu dang xu ly. */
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
        /* Buoc 3: Kiem tra SO_ERROR de xac nhan bat tay 3 buoc TCP thuc su thanh cong. */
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

socket_t net_udp_open(void) {
    socket_t s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == NET_INVALID) return NET_INVALID;
    if (net_nonblock(s) != 0) {
        net_close(s);
        return NET_INVALID;
    }
    return s;
}

socket_t net_udp_bind(const char *host, unsigned short port) {
    struct sockaddr_in addr;
    if (net_resolve_ipv4(&addr, host, port) != 0) return NET_INVALID;

    /* Buoc 1: Tao socket UDP non-blocking. */
    socket_t s = net_udp_open();
    if (s == NET_INVALID) return NET_INVALID;

    /* Buoc 2: Gan dia chi/cong UDP de nhan datagram tu khach vang lai. */
    int yes = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, sizeof(yes));
    if (bind(s, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        net_close(s);
        return NET_INVALID;
    }
    return s;
}

int net_udp_sendto(socket_t s, const void *data, size_t size, const struct sockaddr_in *to) {
    if (s == NET_INVALID || !to) return -1;
    return (int)sendto(s, (const char *)data, (int)size, 0, (const struct sockaddr *)to, sizeof(*to));
}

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
