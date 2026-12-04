/*
 * udp.h - Kenh UDP phat luong xem tran dau cho khach vang lai (Khanh phu trach)
 *
 * Chuc nang: mo socket UDP non-blocking (port = tcp_port + 1), nhan UDP_HELLO keep-alive,
 *            quan ly danh sach khan gia theo tung phong va phat UDP_STATE toi khan gia.
 */

#ifndef CHESS_UDP_H
#define CHESS_UDP_H

#include "net.h"
#include "cJSON.h"
#include <time.h>

#define UDP_MAX_SPECTATORS 64   /* So khan gia UDP toi da server theo doi dong thoi */
#define UDP_KEEPALIVE_SEC  15   /* Xoa khan gia neu qua 15 giay khong nhan UDP_HELLO */

/* Thong tin mot khan gia dang xem mot phong qua UDP. */
typedef struct {
    int active;                 /* 1 neu slot da dang ky qua WATCH_JOIN */
    int bound;                  /* 1 neu da nhan duoc UDP_HELLO va co dia chi UDP hop le */
    int client_slot;            /* Chi so TCP client dang ky (-1 neu khong gan) */
    int room_id;                /* ID van dau (games.id) dang theo doi */
    char token[33];             /* Token 32-hex cap boi WATCH_OK de xac thuc UDP_HELLO */
    struct sockaddr_in addr;    /* Dia chi IP/port UDP cua khan gia */
    time_t last_seen;           /* Moc thoi gian nhan UDP_HELLO / WATCH_JOIN gan nhat */
} UdpSpectator;

/* Quan ly socket UDP va tap khan gia phia server. */
typedef struct {
    socket_t fd;                                /* Socket UDP non-blocking cua server */
    unsigned short port;                        /* Cong UDP dang mo */
    unsigned seq;                               /* So thu tu goi UDP tang dan */
    UdpSpectator spectators[UDP_MAX_SPECTATORS];/* Danh sach khan gia dang ky */
} UdpHub;

/**
 * @brief Khoi tao va bind socket UDP cho kenh khach vang lai.
 * @return 0 neu thanh cong, -1 neu that bai.
 */
int udp_hub_init(UdpHub *hub, const char *host, unsigned short port);

/**
 * @brief Dong socket UDP khi tat server.
 */
void udp_hub_close(UdpHub *hub);

/**
 * @brief Doc va xu ly cac datagram UDP den (UDP_HELLO) khi socket co POLLIN.
 */
void udp_hub_poll_recv(UdpHub *hub);

/**
 * @brief Don dep cac khan gia qua han keep-alive UDP_KEEPALIVE_SEC.
 */
void udp_hub_prune_stale(UdpHub *hub, time_t now);

/**
 * @brief Dem so khan gia dang xem mot phong cu the.
 */
int udp_hub_count_room(const UdpHub *hub, int room_id);

/**
 * @brief Phat goi UDP_STATE toi tat ca khan gia dang xem phong r.
 */
void udp_hub_broadcast_room(UdpHub *hub, int r, const char *last_move,
                            const char *result, const char *reason);

/**
 * @brief Xu ly cac lenh TCP dieu khien xem tran (WATCH_JOIN, WATCH_LEAVE, LIST_ROOMS).
 */
int udp_is_tcp_command(const char *type);
void udp_handle_tcp(int i, UdpHub *hub, const cJSON *req);

/**
 * @brief Go bo dang ky xem tran cua client i khi ngat ket noi TCP.
 */
void udp_remove_client(int i, UdpHub *hub);

#endif
