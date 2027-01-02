// Host UDP sockets on the virtual local-play network (vsock.c + ldn.c) for Runtime Mods' rm.net_ldn_* API.
// Bound once from runtime/main.c (runtime_mod_net.c); headless runtime-mod tests bind a fake ops table.
// Addresses are host-order 32-bit integers as ldn_own_ip()/ldn_broadcast_ip() return (a.b.c.d = a<<24 | ...).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Host diagnostics only. Counts belong to one live socket, not a peer or a network session.
// TX counts local submissions, RX counts dequeues. Bytes are payload submitted/copied.
typedef struct RmLdnTraffic {
    uint64_t tx, rx, tx_bytes, rx_bytes, full, truncated;
    uint32_t queued, peak;
} RmLdnTraffic;

typedef struct RmNetLdnOps {
    // Create a UDP socket bound to `port` (0 = ephemeral); returns a vsock fd >= 0 or -1; *out_port = bound port.
    int (*open_udp)(uint16_t port, uint16_t *out_port);
    // Send `len` bytes to host-order `ip`/`port` (ip 0xFFFFFFFF = broadcast); returns len or -1.
    int (*sendto)(int fd, const void *data, uint32_t len, uint32_t ip, uint16_t port);
    // Non-blocking receive: returns bytes copied (0 = empty datagram), or -1 when no datagram is queued / bad fd.
    int (*recvfrom)(int fd, void *buf, uint32_t max, uint32_t *from_ip, uint16_t *from_port);
    void (*close)(int fd);
    uint32_t (*own_ip)(void);
    uint32_t (*broadcast_ip)(void);
    bool (*net_up)(void);
    int (*lag_compensation)(void);
    bool (*actor_pending)(unsigned slot); // internal live-join gate, not part of the mod ABI
    bool (*traffic)(int fd, RmLdnTraffic *out); // optional, read-only; never consumes a datagram
    uint16_t (*reserved_port)(void);      // optional: active runtime-mod handshake UDP port (default 47360)
} RmNetLdnOps;

// runtime_mod_net.c: bind/unbind the ops table (main.c binds the real vsock/LDN implementation at startup).
void rm_net_ldn_bind(const RmNetLdnOps *ops);

// vsock.c implementations (linked only in the host; headless tests use a fake RmNetLdnOps).
int vsock_host_open_udp(uint16_t port, uint16_t *out_port);
int vsock_host_sendto(int fd, const void *data, uint32_t len, uint32_t ip, uint16_t port);
int vsock_host_recvfrom(int fd, void *buf, uint32_t max, uint32_t *from_ip, uint16_t *from_port);
void vsock_host_close(int fd);
bool vsock_host_traffic(int fd, RmLdnTraffic *out);

#ifdef __cplusplus
}
#endif
