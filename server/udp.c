/*
 * udp.c - Khung cai dat kenh UDP cho khach vang lai xem tran dau (Khanh phu trach)
 *
 * Huong dan trien khai:
 *   - Dung net_udp_bind(), net_udp_recvfrom(), net_udp_sendto() tu common/net.h.
 *   - Moi goi UDP phai <= 1400 byte va co magic="CHESSUDP", room_id, seq.
 */

#include "udp.h"
#include "app.h"
#include <string.h>

int udp_hub_init(UdpHub *hub, const char *host, unsigned short port) {
    memset(hub, 0, sizeof(*hub));
    hub->fd = net_udp_bind(host, port);
    hub->port = port;
    return (hub->fd == NET_INVALID) ? -1 : 0;
}

void udp_hub_close(UdpHub *hub) {
    if (!hub) return;
    net_close(hub->fd);
    hub->fd = NET_INVALID;
}

void udp_hub_poll_recv(UdpHub *hub) {
    /* TODO(Khanh): Nhan UDP_HELLO va cap nhat hub->spectators[]. */
    char buf[512];
    struct sockaddr_in from;
    while (net_udp_recvfrom(hub->fd, buf, sizeof(buf) - 1, &from) > 0) {
        /* Doc het datagram dang cho de tranh tich tu bo dem kernel. */
    }
}

void udp_hub_prune_stale(UdpHub *hub, time_t now) {
    for (int i = 0; i < UDP_MAX_SPECTATORS; i++) {
        if (hub->spectators[i].active && now - hub->spectators[i].last_seen >= UDP_KEEPALIVE_SEC) {
            hub->spectators[i].active = 0;
        }
    }
}

int udp_hub_count_room(const UdpHub *hub, int room_id) {
    int count = 0;
    for (int i = 0; i < UDP_MAX_SPECTATORS; i++) {
        if (hub->spectators[i].active && hub->spectators[i].room_id == room_id) count++;
    }
    return count;
}

void udp_hub_broadcast_room(UdpHub *hub, int r, const char *last_move,
                            const char *result, const char *reason) {
    /* TODO(Khanh): Dong goi UDP_STATE va goi net_udp_sendto() toi tung khan gia. */
    (void)hub;
    (void)r;
    (void)last_move;
    (void)result;
    (void)reason;
}

int udp_is_tcp_command(const char *type) {
    return strcmp(type, "WATCH_JOIN") == 0 ||
           strcmp(type, "WATCH_LEAVE") == 0 ||
           strcmp(type, "LIST_ROOMS") == 0;
}

void udp_handle_tcp(int i, UdpHub *hub, const cJSON *req) {
    /* TODO(Khanh): Cai dat WATCH_JOIN, WATCH_LEAVE, LIST_ROOMS theo docs/GIAO_THUC.md. */
    (void)hub;
    error(i, "NOT_IMPLEMENTED", req);
}
