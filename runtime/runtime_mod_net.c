// P4.3: Runtime Mods networking helpers (Forge `forge_socket_*` parity starter).
// Small non-blocking TCP/UDP socket API for Lua mods; native mods can use host sockets directly. POSIX only
// (Linux/Android); Windows builds report "networking not supported in this build" until winsock is wired.
#include "runtime_mod_internal.h"
#include <errno.h>
#include <pthread.h>
#include "net/ldn_mod.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32)
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#define NET_CLOSE close
#define NET_ERRNO errno
#else
#include <stdio.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#define NET_CLOSE closesocket
#define NET_ERRNO WSAGetLastError()
#define NET_INPROGRESS(e) ((e) == WSAEWOULDBLOCK || (e) == WSAEINPROGRESS)
#define NET_WOULDBLOCK(e) ((e) == WSAEWOULDBLOCK || (e) == WSAEINPROGRESS || (e) == WSAEINTR)
static int g_wsa_ready;
static int net_wsa_init(void) {
    if (!g_wsa_ready) {
        WSADATA w;
        if (WSAStartup(MAKEWORD(2, 2), &w) != 0) return -1;
        g_wsa_ready = 1;
    }
    return 0;
}
static const char *net_strerror(int e) {
    static char buf[128];
    DWORD n = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, (DWORD)e, 0, buf, sizeof buf, NULL);
    if (!n) { snprintf(buf, sizeof buf, "winsock error %d", e); }
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ')) buf[--n] = 0;
    return buf;
}
#endif
#if !defined(_WIN32)
#define NET_INPROGRESS(e) ((e) == EINPROGRESS || (e) == EWOULDBLOCK)
#define NET_WOULDBLOCK(e) ((e) == EAGAIN || (e) == EWOULDBLOCK || (e) == EINTR)
#define net_wsa_init() 0
static const char *net_strerror(int e) { return strerror(e); }
#endif

#define NET_MAX 64
#define NET_MAX_IO (1024 * 1024)

typedef struct { int used; int fd; int udp; } RmNetSock;
static RmNetSock g_net[NET_MAX];
#if defined(_WIN32)
static CRITICAL_SECTION g_net_lock;
static LONG g_net_lock_state;
static void net_lock(void) {
    if (InterlockedCompareExchange(&g_net_lock_state, 1, 0) == 0) InitializeCriticalSection(&g_net_lock);
    EnterCriticalSection(&g_net_lock);
}
static void net_unlock(void) { LeaveCriticalSection(&g_net_lock); }
#else
static pthread_mutex_t g_net_lock = PTHREAD_MUTEX_INITIALIZER;
static void net_lock(void) { pthread_mutex_lock(&g_net_lock); }
static void net_unlock(void) { pthread_mutex_unlock(&g_net_lock); }
#endif

static RmNetSock *net_get(int handle) {
    if (handle < 1 || handle > NET_MAX) return NULL;
    RmNetSock *s = &g_net[handle - 1];
    return s->used ? s : NULL;
}
static int net_alloc(int fd, int udp) {
    for (int i = 0; i < NET_MAX; i++)
        if (!g_net[i].used) {
            g_net[i].used = 1;
            g_net[i].fd = fd;
            g_net[i].udp = udp;
            return i + 1;
        }
    return 0;
}
static int net_wait(int fd, int want_write, int timeout_ms) {
    if (timeout_ms < 0) timeout_ms = 60000;
    if (timeout_ms > 60000) timeout_ms = 60000;
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(fd, &fds);
    struct timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    int rc = select(fd + 1, want_write ? NULL : &fds, want_write ? &fds : NULL, NULL, &tv);
    if (rc > 0) return 1;
    if (rc == 0) return 0;
    return -1;
}
static int net_set_nonblock(int fd) {
#if !defined(_WIN32)
    int fl = fcntl(fd, F_GETFL, 0);
    return fl < 0 ? -1 : fcntl(fd, F_SETFL, fl | O_NONBLOCK);
#else
    u_long on = 1;
    return ioctlsocket(fd, FIONBIO, &on) == 0 ? 0 : -1;
#endif
}
static int net_resolve4(const char *host, int port, struct sockaddr_in *out) {
    net_wsa_init();
    if (!host || !*host || port < 0 || port > 65535) return -1;
    memset(out, 0, sizeof *out);
    out->sin_family = AF_INET;
    out->sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, host, &out->sin_addr) == 1) return 0;
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res) return -1;
    memcpy(&out->sin_addr, &((struct sockaddr_in *)res->ai_addr)->sin_addr, sizeof out->sin_addr);
    freeaddrinfo(res);
    return 0;
}

int rm_host_net_tcp_connect(const char *host, int port, int timeout_ms) {
    if (net_wsa_init() != 0) { rm_host_set_error("net_tcp_connect: WSAStartup failed"); return 0; }
    struct sockaddr_in sa;
    if (net_resolve4(host, port, &sa) != 0) { rm_host_set_error("net_tcp_connect: cannot resolve '%s'", host ? host : "?"); return 0; }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { rm_host_set_error("net_tcp_connect: socket: %s", net_strerror(NET_ERRNO)); return 0; }
    net_set_nonblock(fd);
    int rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc != 0 && !NET_INPROGRESS(NET_ERRNO)) {
        rm_host_set_error("net_tcp_connect: %s", net_strerror(NET_ERRNO));
        NET_CLOSE(fd);
        return 0;
    }
    net_lock();
    if (rc != 0) {
        int w = net_wait(fd, 1, timeout_ms);
        if (w <= 0) {
            net_unlock();
            rm_host_set_error(w == 0 ? "net_tcp_connect: timeout" : "net_tcp_connect: select failed");
            NET_CLOSE(fd);
            return 0;
        }
        int err = 0; socklen_t el = sizeof err;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, (char *)&err, (socklen_t *)&el);
        if (err != 0) {
            net_unlock();
            rm_host_set_error("net_tcp_connect: %s", strerror(err));
            NET_CLOSE(fd);
            return 0;
        }
    }
    int h = net_alloc(fd, 0);
    net_unlock();
    if (!h) { rm_host_set_error("net_tcp_connect: too many sockets (max %d)", NET_MAX); NET_CLOSE(fd); }
    return h;
}

int rm_host_net_tcp_listen(int port, int *out_port) {
    if (net_wsa_init() != 0) { rm_host_set_error("net_tcp_listen: WSAStartup failed"); return 0; }
    if (port < 0 || port > 65535) { rm_host_set_error("net_tcp_listen: port 0..65535"); return 0; }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { rm_host_set_error("net_tcp_listen: socket: %s", net_strerror(NET_ERRNO)); return 0; }
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof one);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    sa.sin_port = htons((uint16_t)port);
    if (bind(fd, (struct sockaddr *)&sa, sizeof sa) != 0 || listen(fd, 8) != 0) {
        rm_host_set_error("net_tcp_listen: %s", net_strerror(NET_ERRNO));
        NET_CLOSE(fd);
        return 0;
    }
    socklen_t sl = sizeof sa;
    if (getsockname(fd, (struct sockaddr *)&sa, &sl) == 0 && out_port) *out_port = ntohs(sa.sin_port);
    net_set_nonblock(fd);
    net_lock();
    int h = net_alloc(fd, 0);
    net_unlock();
    if (!h) { rm_host_set_error("net_tcp_listen: too many sockets (max %d)", NET_MAX); NET_CLOSE(fd); }
    return h;
}

int rm_host_net_accept(int handle, int timeout_ms) {
    net_lock();
    RmNetSock *s = net_get(handle);
    if (!s || s->udp) { net_unlock(); rm_host_set_error("net_accept: not a listening TCP socket"); return -1; }
    int w = net_wait(s->fd, 0, timeout_ms);
    if (w == 0) { net_unlock(); return 0; }
    if (w < 0) { rm_host_set_error("net_accept: select failed"); net_unlock(); return -1; }
    int cfd = accept(s->fd, NULL, NULL);
    if (cfd < 0) {
        rm_host_set_error("net_accept: %s", net_strerror(NET_ERRNO));
        net_unlock();
        return -1;
    }
    net_set_nonblock(cfd);
    int h = net_alloc(cfd, 0);
    net_unlock();
    if (!h) { rm_host_set_error("net_accept: too many sockets (max %d)", NET_MAX); NET_CLOSE(cfd); return -1; }
    return h;
}

int rm_host_net_send(int handle, const void *data, int len) {
    if (!data || len < 0 || len > NET_MAX_IO) { rm_host_set_error("net_send: 0..%d bytes required", NET_MAX_IO); return -2; }
    net_lock();
    RmNetSock *s = net_get(handle);
    if (!s || s->udp) { net_unlock(); rm_host_set_error("net_send: not a TCP socket"); return -2; }
    int sent = 0;
    const char *p = (const char *)data;
    while (sent < len) {
        int w = net_wait(s->fd, 1, 5000);
        if (w <= 0) { net_unlock(); rm_host_set_error(w == 0 ? "net_send: timeout" : "net_send: select failed"); return -2; }
        int n = (int)send(s->fd, p + sent, (size_t)(len - sent), 0);
        if (n > 0) { sent += (int)n; continue; }
        if (n < 0 && NET_WOULDBLOCK(NET_ERRNO)) continue;
        net_unlock();
        rm_host_set_error("net_send: %s", net_strerror(NET_ERRNO));
        return -2;
    }
    net_unlock();
    return sent;
}

int rm_host_net_recv(int handle, void *buf, int max, int timeout_ms) {
    if (!buf || max < 1 || max > NET_MAX_IO) { rm_host_set_error("net_recv: buffer 1..%d bytes required", NET_MAX_IO); return -2; }
    net_lock();
    RmNetSock *s = net_get(handle);
    if (!s || s->udp) { net_unlock(); rm_host_set_error("net_recv: not a TCP socket"); return -2; }
    int w = net_wait(s->fd, 0, timeout_ms);
    if (w == 0) { net_unlock(); return 0; }  // timeout
    if (w < 0) { rm_host_set_error("net_recv: select failed"); net_unlock(); return -2; }
    int n = (int)recv(s->fd, buf, (size_t)max, 0);
    if (n > 0) { net_unlock(); return (int)n; }
    if (n == 0) { net_unlock(); rm_host_set_error("net_recv: peer closed the connection"); return -1; }
    if (NET_WOULDBLOCK(NET_ERRNO)) { net_unlock(); return 0; }
    rm_host_set_error("net_recv: %s", net_strerror(NET_ERRNO));
    net_unlock();
    return -2;
}

int rm_host_net_udp_open(int port, int *out_port) {
    if (net_wsa_init() != 0) { rm_host_set_error("net_udp_open: WSAStartup failed"); return 0; }
    if (port < 0 || port > 65535) { rm_host_set_error("net_udp_open: port 0..65535"); return 0; }
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) { rm_host_set_error("net_udp_open: socket: %s", net_strerror(NET_ERRNO)); return 0; }
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    sa.sin_port = htons((uint16_t)port);
    if (bind(fd, (struct sockaddr *)&sa, sizeof sa) != 0) {
        rm_host_set_error("net_udp_open: bind: %s", net_strerror(NET_ERRNO));
        NET_CLOSE(fd);
        return 0;
    }
    socklen_t sl = sizeof sa;
    if (getsockname(fd, (struct sockaddr *)&sa, &sl) == 0 && out_port) *out_port = ntohs(sa.sin_port);
    net_set_nonblock(fd);
    net_lock();
    int h = net_alloc(fd, 1);
    net_unlock();
    if (!h) { rm_host_set_error("net_udp_open: too many sockets (max %d)", NET_MAX); NET_CLOSE(fd); }
    return h;
}

int rm_host_net_sendto(int handle, const char *host, int port, const void *data, int len) {
    if (!data || len < 0 || len > NET_MAX_IO) { rm_host_set_error("net_sendto: 0..%d bytes required", NET_MAX_IO); return -2; }
    struct sockaddr_in sa;
    if (net_resolve4(host, port, &sa) != 0) { rm_host_set_error("net_sendto: cannot resolve '%s'", host ? host : "?"); return -2; }
    net_lock();
    RmNetSock *s = net_get(handle);
    if (!s || !s->udp) { net_unlock(); rm_host_set_error("net_sendto: not a UDP socket"); return -2; }
    int n = (int)sendto(s->fd, data, (size_t)len, 0, (struct sockaddr *)&sa, sizeof sa);
    net_unlock();
    if (n < 0) { rm_host_set_error("net_sendto: %s", net_strerror(NET_ERRNO)); return -2; }
    return (int)n;
}

int rm_host_net_recvfrom(int handle, void *buf, int max, int timeout_ms, char *host, int hostsz, int *port) {
    if (!buf || max < 1 || max > NET_MAX_IO) { rm_host_set_error("net_recvfrom: buffer 1..%d bytes required", NET_MAX_IO); return -2; }
    net_lock();
    RmNetSock *s = net_get(handle);
    if (!s || !s->udp) { net_unlock(); rm_host_set_error("net_recvfrom: not a UDP socket"); return -2; }
    int w = net_wait(s->fd, 0, timeout_ms);
    if (w == 0) { net_unlock(); return 0; }
    if (w < 0) { rm_host_set_error("net_recvfrom: select failed"); net_unlock(); return -2; }
    struct sockaddr_in sa;
    socklen_t sl = sizeof sa;
    int n = (int)recvfrom(s->fd, buf, (size_t)max, 0, (struct sockaddr *)&sa, &sl);
    net_unlock();
    if (n < 0) { rm_host_set_error("net_recvfrom: %s", net_strerror(NET_ERRNO)); return -2; }
    if (host && hostsz > 0) {
        if (!inet_ntop(AF_INET, &sa.sin_addr, host, (socklen_t)hostsz)) host[0] = 0;
    }
    if (port) *port = ntohs(sa.sin_port);
    return (int)n;
}

void rm_host_net_close(int handle) {
    net_lock();
    RmNetSock *s = net_get(handle);
    if (s) {
        NET_CLOSE(s->fd);
        s->used = 0;
        s->fd = -1;
    }
    net_unlock();
}

int rm_host_net_resolve(const char *host, char *out, int outsz) {
    struct sockaddr_in sa;
    if (!out || outsz < 8 || net_resolve4(host, 0, &sa) != 0) { rm_host_set_error("net_resolve: cannot resolve '%s'", host ? host : "?"); return -1; }
    if (!inet_ntop(AF_INET, &sa.sin_addr, out, (socklen_t)outsz)) { rm_host_set_error("net_resolve: inet_ntop failed"); return -1; }
    return 0;
}

// ---- rm.net_ldn_*: UDP broadcast/receive on the game's virtual local-play network (vsock.c/ldn.c) ----------------
// rm.net_* above uses the host OS socket stack; this family uses the same virtual network as the game's own
// nn::socket traffic (LDN/hub/Ryujinx), which is what Forge mods like MHGURecomp-Multiplayer-Visual-Sync use for
// MSYNC-style broadcast (port 47350, 255.255.255.255). Ops are bound from main.c; headless tests bind a fake table.
typedef struct {
    RmMod *owner;
    int fd;
    uint16_t port;
    int active;
} RmLdnSock;
static const RmNetLdnOps *g_ldn_ops;
static RmLdnSock g_ldn[RM_LDN_MAX];
static pthread_mutex_t g_ldn_mu = PTHREAD_MUTEX_INITIALIZER;

void rm_net_ldn_bind(const RmNetLdnOps *ops) {
    pthread_mutex_lock(&g_ldn_mu);
    g_ldn_ops = ops;
    pthread_mutex_unlock(&g_ldn_mu);
}

bool rm_ldn_quest_state(unsigned *pending) {
    pthread_mutex_lock(&g_ldn_mu);
    RmNetLdnOps ops = g_ldn_ops ? *g_ldn_ops : (RmNetLdnOps){0};
    pthread_mutex_unlock(&g_ldn_mu);
    if (!ops.net_up || !ops.net_up()) return false;
    unsigned mask = 0;
    if (ops.actor_pending)
        for (unsigned i = 0; i < 4; i++) if (ops.actor_pending(i)) mask |= 1u << i;
    *pending = mask;
    return true;
}

// Diagnostics only. Keep live owners under the socket lock, never the UI callback.
// Compare effective ports, including those assigned for open(0).
int rm_net_ldn_bindings(RmLdnBinding out[RM_LDN_MAX]) {
    int n = 0;
    pthread_mutex_lock(&g_ldn_mu);
    for (int i = 0; i < RM_LDN_MAX; i++) {
        const RmLdnSock *s = &g_ldn[i];
        if (!s->active || !s->port) continue;
        RmLdnBinding *b = &out[n++];
        *b = (RmLdnBinding){.handle = i + 1, .port = s->port};
        snprintf(b->owner, sizeof b->owner, "%s", s->owner->id);
        // Match drop_owner's lock order. Keep the fd from being closed and reused during the copy.
        if (g_ldn_ops && g_ldn_ops->traffic) b->have_traffic = g_ldn_ops->traffic(s->fd, &b->traffic);
        for (int j = 0; j < RM_LDN_MAX; j++) {
            if (j == i || !g_ldn[j].active || g_ldn[j].port != s->port) continue;
            b->shared = true;
            break;
        }
    }
    pthread_mutex_unlock(&g_ldn_mu);
    return n;
}

static int ldn_ip_parse(const char *s, uint32_t *out) {
    if (!s || !*s) return -1;
    if (!strcmp(s, "255.255.255.255")) { *out = 0xFFFFFFFFu; return 0; }
    unsigned a, b, c, d;
    char extra;
    if (sscanf(s, "%u.%u.%u.%u%c", &a, &b, &c, &d, &extra) != 4 || a > 255 || b > 255 || c > 255 || d > 255) return -1;
    *out = (a << 24) | (b << 16) | (c << 8) | d;
    return 0;
}
static void ldn_ip_format(uint32_t ip, char *out, int outsz) {
    if (!out || outsz <= 0) return;
    snprintf(out, (size_t)outsz, "%u.%u.%u.%u", (ip >> 24) & 255, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
}

int rm_host_net_ldn_status(RmMod *m, RmNetLdnStatusV1 *out) {
    if (!m || !out || out->size != sizeof *out) {
        rm_host_set_error("net_ldn_status: expected RmNetLdnStatusV1");
        return -1;
    }
    pthread_mutex_lock(&g_ldn_mu);
    RmNetLdnOps ops = g_ldn_ops ? *g_ldn_ops : (RmNetLdnOps){0};
    pthread_mutex_unlock(&g_ldn_mu);
    if (!ops.net_up || !ops.own_ip || !ops.lag_compensation) {
        rm_host_set_error("net_ldn_status: virtual network status unavailable");
        return -1;
    }
    RmNetLdnStatusV1 status = {.size = sizeof status, .lag_compensation = !!ops.lag_compensation()};
    // A station may already have an address before joining. Recheck after sampling in case it left.
    if (ops.net_up()) {
        uint32_t ip = ops.own_ip();
        status.connected = ops.net_up();
        if (status.connected && ip) ldn_ip_format(ip, status.local_ip, sizeof status.local_ip);
    }
    *out = status;
    return 0;
}

static RmLdnSock *ldn_slot(RmMod *m, int handle) {
    if (!m || handle < 1 || handle > RM_LDN_MAX) return NULL;
    RmLdnSock *s = &g_ldn[handle - 1];
    return s->active && s->owner == m ? s : NULL;
}

int rm_host_net_ldn_open(RmMod *m, int port, int *out_port) {
    if (!m || port < 0 || port > 65535) { rm_host_set_error("net_ldn_open: port 0..65535 required"); return 0; }
    pthread_mutex_lock(&g_ldn_mu);
    const RmNetLdnOps *ops = g_ldn_ops;
    int slot = -1;
    for (int i = 0; i < RM_LDN_MAX; i++) if (!g_ldn[i].active) { slot = i; break; }
    pthread_mutex_unlock(&g_ldn_mu);
    if (!ops || !ops->open_udp) { rm_host_set_error("net_ldn_open: virtual network API unavailable (headless or unsupported build)"); return 0; }
    if (slot < 0) { rm_host_set_error("net_ldn_open: too many LDN sockets (max %d)", RM_LDN_MAX); return 0; }
    uint16_t reserved = ops->reserved_port ? ops->reserved_port() : 47360u;
    if (reserved && port == (int)reserved) {
        rm_host_set_error("net_ldn_open: UDP port %d is reserved for runtime mod handshake", port);
        return 0;
    }
    uint16_t bound = 0;
    int fd = ops->open_udp((uint16_t)port, &bound);
    if (fd < 0) { rm_host_set_error("net_ldn_open: cannot bind UDP port %d on the virtual network", port); return 0; }
    if (reserved && bound == reserved) {
        if (ops->close) ops->close(fd);
        rm_host_set_error("net_ldn_open: UDP port %u is reserved for runtime mod handshake", (unsigned)bound);
        return 0;
    }
    pthread_mutex_lock(&g_ldn_mu);
    g_ldn[slot] = (RmLdnSock){m, fd, bound, 1};
    pthread_mutex_unlock(&g_ldn_mu);
    if (out_port) *out_port = bound;
    return slot + 1;
}

int rm_host_net_ldn_send(RmMod *m, int handle, const void *data, int len) {
    if (!data && len) { rm_host_set_error("net_ldn_send: data required"); return -1; }
    if (len < 0 || len > 0xFFE0) { rm_host_set_error("net_ldn_send: length 0..65504 required"); return -1; }
    pthread_mutex_lock(&g_ldn_mu);
    const RmNetLdnOps *ops = g_ldn_ops;
    RmLdnSock *s = ldn_slot(m, handle);
    int fd = s ? s->fd : -1;
    uint16_t port = s ? s->port : 0;
    pthread_mutex_unlock(&g_ldn_mu);
    if (!s) { rm_host_set_error("net_ldn_send: unknown socket handle %d", handle); return -1; }
    if (!ops || !ops->sendto) { rm_host_set_error("net_ldn_send: virtual network API unavailable"); return -1; }
    uint32_t bcast = ops->broadcast_ip ? ops->broadcast_ip() : 0xFFFFFFFFu;
    int n = ops->sendto(fd, data, (uint32_t)len, bcast ? bcast : 0xFFFFFFFFu, port);
    if (n < 0) { rm_host_set_error("net_ldn_send: virtual network send failed"); return -1; }
    return n;
}

int rm_host_net_ldn_sendto(RmMod *m, int handle, const char *ip, int port, const void *data, int len) {
    if (!data && len) { rm_host_set_error("net_ldn_sendto: data required"); return -1; }
    if (len < 0 || len > 0xFFE0 || port < 1 || port > 65535) { rm_host_set_error("net_ldn_sendto: length 0..65504 and port 1..65535 required"); return -1; }
    uint32_t dst;
    if (ldn_ip_parse(ip, &dst) != 0) { rm_host_set_error("net_ldn_sendto: invalid IPv4 address '%s'", ip ? ip : ""); return -1; }
    pthread_mutex_lock(&g_ldn_mu);
    const RmNetLdnOps *ops = g_ldn_ops;
    RmLdnSock *s = ldn_slot(m, handle);
    int fd = s ? s->fd : -1;
    pthread_mutex_unlock(&g_ldn_mu);
    if (!s) { rm_host_set_error("net_ldn_sendto: unknown socket handle %d", handle); return -1; }
    if (!ops || !ops->sendto) { rm_host_set_error("net_ldn_sendto: virtual network API unavailable"); return -1; }
    int n = ops->sendto(fd, data, (uint32_t)len, dst, (uint16_t)port);
    if (n < 0) { rm_host_set_error("net_ldn_sendto: virtual network send failed"); return -1; }
    return n;
}

int rm_host_net_ldn_recv(RmMod *m, int handle, void *buf, int max, char *ip_out, int ipsz, int *port_out) {
    if (!buf || max < 1 || max > 0xFFFF) { rm_host_set_error("net_ldn_recv: buffer 1..65535 bytes required"); return -2; }
    pthread_mutex_lock(&g_ldn_mu);
    const RmNetLdnOps *ops = g_ldn_ops;
    RmLdnSock *s = ldn_slot(m, handle);
    int fd = s ? s->fd : -1;
    pthread_mutex_unlock(&g_ldn_mu);
    if (!s) { rm_host_set_error("net_ldn_recv: unknown socket handle %d", handle); return -2; }
    if (!ops || !ops->recvfrom) { rm_host_set_error("net_ldn_recv: virtual network API unavailable"); return -2; }
    uint32_t from_ip = 0;
    uint16_t from_port = 0;
    int n = ops->recvfrom(fd, buf, (uint32_t)max, &from_ip, &from_port);
    if (n < 0) return -1;  // no datagram queued (non-blocking)
    if (ip_out && ipsz > 0) ldn_ip_format(from_ip, ip_out, ipsz);
    if (port_out) *port_out = from_port;
    return n;
}

int rm_host_net_ldn_close(RmMod *m, int handle) {
    pthread_mutex_lock(&g_ldn_mu);
    const RmNetLdnOps *ops = g_ldn_ops;
    RmLdnSock *s = ldn_slot(m, handle);
    if (!s) { pthread_mutex_unlock(&g_ldn_mu); rm_host_set_error("net_ldn_close: unknown socket handle %d", handle); return -1; }
    int fd = s->fd;
    s->active = 0;
    s->owner = NULL;
    pthread_mutex_unlock(&g_ldn_mu);
    if (ops && ops->close) ops->close(fd);
    return 0;
}

void rm_net_ldn_drop_owner(RmMod *m) {
    if (!m) return;
    pthread_mutex_lock(&g_ldn_mu);
    const RmNetLdnOps *ops = g_ldn_ops;
    for (int i = 0; i < RM_LDN_MAX; i++) {
        if (!g_ldn[i].active || g_ldn[i].owner != m) continue;
        int fd = g_ldn[i].fd;
        g_ldn[i].active = 0;
        g_ldn[i].owner = NULL;
        if (ops && ops->close) ops->close(fd);
    }
    pthread_mutex_unlock(&g_ldn_mu);
}
