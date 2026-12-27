#ifndef QEMU_NET_H
#define QEMU_NET_H

#include "qemu/queue.h"
#include "hw/qdev-core.h"
#include "net/queue.h"

#define MAC_ARG(x) ((uint8_t *)(x))[0], ((uint8_t *)(x))[1], \
                   ((uint8_t *)(x))[2], ((uint8_t *)(x))[3], \
                   ((uint8_t *)(x))[4], ((uint8_t *)(x))[5]

/* Largest packet taken from a backend */
#define NET_BUFSIZE (4096 + 65536)

struct MACAddr {
    uint8_t a[6];
};

/* What a network card is configured with: its address and the hub port it
 * is plugged into */
typedef struct NICConf {
    MACAddr macaddr;
    NetClientState *peer;
} NICConf;

/* Net clients: the cards, the NAT and socket backends, and the hub's ports */

typedef enum NetClientDriver {
    NET_CLIENT_DRIVER_NIC,
    NET_CLIENT_DRIVER_USER,
    NET_CLIENT_DRIVER_SOCKET,
    NET_CLIENT_DRIVER_HUBPORT,
} NetClientDriver;

typedef bool (NetCanReceive)(NetClientState *);
typedef ssize_t (NetReceive)(NetClientState *, const uint8_t *, size_t);
typedef ssize_t (NetReceiveIOV)(NetClientState *, const struct iovec *, int);
typedef void (NetCleanup) (NetClientState *);
typedef void (LinkStatusChanged)(NetClientState *);
typedef struct SocketReadState SocketReadState;
typedef void (SocketReadStateFinalize)(SocketReadState *rs);

typedef struct NetClientInfo {
    NetClientDriver type;
    size_t size;
    NetReceive *receive;
    NetReceiveIOV *receive_iov;
    NetCanReceive *can_receive;
    NetCleanup *cleanup;
    LinkStatusChanged *link_status_changed;
} NetClientInfo;

struct NetClientState {
    NetClientInfo *info;
    int link_down;
    QTAILQ_ENTRY(NetClientState) next;
    NetClientState *peer;
    NetQueue *incoming_queue;
    char *model;
    char *name;
    unsigned receive_disabled : 1;
};

typedef struct NICState {
    NetClientState nc;
    NICConf *conf;
    MemReentrancyGuard *reentrancy_guard;
    void *opaque;
} NICState;

struct SocketReadState {
    /* 0 = getting length, 1 = getting data */
    int state;
    uint32_t index;
    uint32_t packet_len;
    uint8_t buf[NET_BUFSIZE];
    SocketReadStateFinalize *finalize;
};

int net_fill_rstate(SocketReadState *rs, const uint8_t *buf, int size);
void net_socket_rs_init(SocketReadState *rs, SocketReadStateFinalize *finalize);
NetClientState *qemu_find_netdev(const char *id);
NetClientState *qemu_new_net_client(NetClientInfo *info,
                                    NetClientState *peer,
                                    const char *model,
                                    const char *name);
NICState *qemu_new_nic(NetClientInfo *info,
                       NICConf *conf,
                       const char *model,
                       const char *name,
                       MemReentrancyGuard *reentrancy_guard,
                       void *opaque);
void qemu_del_nic(NICState *nic);
NetClientState *qemu_get_queue(NICState *nic);
NICState *qemu_get_nic(NetClientState *nc);
void *qemu_get_nic_opaque(NetClientState *nc);
void qemu_del_net_client(NetClientState *nc);
int qemu_can_receive_packet(NetClientState *nc);
int qemu_can_send_packet(NetClientState *nc);
ssize_t qemu_sendv_packet(NetClientState *nc, const struct iovec *iov,
                          int iovcnt);
ssize_t qemu_sendv_packet_async(NetClientState *nc, const struct iovec *iov,
                                int iovcnt, NetPacketSent *sent_cb);
ssize_t qemu_send_packet(NetClientState *nc, const uint8_t *buf, int size);
ssize_t qemu_send_packet_async(NetClientState *nc, const uint8_t *buf,
                               int size, NetPacketSent *sent_cb);
void qemu_purge_queued_packets(NetClientState *nc);
void qemu_flush_queued_packets(NetClientState *nc);
void qemu_flush_or_purge_queued_packets(NetClientState *nc, bool purge);
void qemu_macaddr_default_if_unset(MACAddr *macaddr);

/* Raises or drops the link of the client called @name (and of its peer, if
 * that is a card) */
void net_set_link(const char *name, bool up);

/* The backends, by the name they are found under. False with @errp set when
 * one could not be made. */
#ifdef CONFIG_SLIRP
struct Slirp;
struct Slirp *net_init_slirp(const char *name, Error **errp);
struct Slirp *net_slirp_find(const char *name);
#endif
bool net_init_socket_listen(const char *name, const char *host_port,
                            Error **errp);
bool net_init_socket_connect(const char *name, const char *host_port,
                             Error **errp);
/* xemu: a connect-mode socket netdev, once its connection is up. */
bool net_socket_is_connected(NetClientState *nc);

/* from net.c */
void net_init_clients(void);

#endif
