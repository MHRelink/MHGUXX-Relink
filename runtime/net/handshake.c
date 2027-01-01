// B4-min minimal handshake transport (wiring slice 1): HELLO exchange on the LDN virtual network.
//
// This is the OS/network adapter for the pure host layer (runtime/mod_handshake_host.c): it binds the real
// environment switch, LDN state, monotonic clock, B1.2b identity snapshot, LagCompensation setting and a virtual UDP
// socket bound to port 47360 (via vsock_host_open_udp/sendto/close, the same virtual network the mod LDN API and
// hitsync crossplay use). Sends are UDP broadcasts to 0xFFFFFFFF:47360; receives arrive through vsock_deliver's
// port-47360 intercept (runtime/net/vsock.c), which runs before the game socket/quarantine gates so HELLO exchange
// works during the XTH B-entry join quarantine. No new thread: tick runs from the game's input polling next to
// hitsync_tick(); receive runs on the network thread that delivers the datagram.
//
// Switch: MHGU_RM_HANDSHAKE parsed once at init with rm_hs_enabled_from_env (only exact "0" disables; default on;
// restart to change). Disabled: no socket is opened, no HELLO is sent, incoming 47360 datagrams are counted as
// disabled drops by the core and ignored; compatibility.json.handshake reports enabled:false with empty peers.
//
// Detail log: MHGU_RM_HANDSHAKE_LOG parsed once at init with rm_hs_detail_log_from_env (only exact "1" enables;
// default off; restart to change). When on, the host layer prints one "detail: ..." line per HELLO/QUERY/ANSWER
// tx/rx, gate begin/retry/timeout/cancel/final and non-self inbound drop through the same LOG line as the normal
// rate-limited diagnostics. Detail lines carry only LDN virtual IPv4 addresses, the process-random instance,
// mapping version/digest, ABI/formats/lag, request ids, verdicts/reason names and frame lengths; no raw frames,
// real network addresses, account/console ids, file paths or save data.
//
// Reserved port: 47360 belongs to this handshake. vsock_deliver consumes every UDP datagram addressed to 47360
// before game/mod sockets, so a Lua rm.net_ldn_open(47360) or game socket on the same port will not receive traffic;
// ports 47318 (hitsync), 47319 (latejoin), 47321/47322 (live-join sidecars) and 47350 (MSYNC) are unaffected.
// Offline (ldn_net_up() false or own ip 0): no sends, peers cleared; nothing waits on a peer. No F_AUX transport and
// no QUERY/ANSWER in this slice.
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "../config.h"
#include "../hle.h"
#include "../mod_handshake_host.h"
#include "../runtime_mod.h"
#include "ldn_mod.h"
#include "net.h"

static RmHsHost g_hs;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static bool g_mu_recursive;   // recursive: a broadcast send loops back into handshake_udp_received on this thread
static int g_initialized;     // atomic flag, also guards against receive before init / after shutdown
static int g_enabled;         // atomic copy of the switch: makes disabled ticks a single load
static int g_aux_enabled;     // atomic copy of MHGU_RM_HANDSHAKE_AUX=1 (opt-in native-LDN F_AUX 0xF0 mirror)
static int g_udp_fd = -1;     // virtual UDP socket bound to active handshake port (-1: not open)
static uint16_t g_udp_port;
static uint16_t g_cfg_port = RM_HANDSHAKE_UDP_PORT;  // atomic: active handshake port (MHGU_RM_HANDSHAKE_PORT or 47360)

uint16_t handshake_udp_port(void) {
    uint16_t p = __atomic_load_n(&g_cfg_port, __ATOMIC_ACQUIRE);
    return p ? p : RM_HANDSHAKE_UDP_PORT;
}

// ---- RmHsHostOps: real dependencies --------------------------------------------------------------------------

static bool hs_net_up(void *ctx) {
    (void)ctx;
    return ldn_net_up();
}

static uint32_t hs_own_ip(void *ctx) {
    (void)ctx;
    return ldn_own_ip();
}

static uint64_t hs_now_ms(void *ctx) {
    (void)ctx;
    return plat_now_ns() / 1000000ull;
}

static void hs_send_aux_mirror(const uint8_t *frame, size_t len) {
    uint8_t aux[RMHS_AUX_MAX_FRAME];
    size_t aux_len = 0;
    uint32_t own_ip;
    if (!__atomic_load_n(&g_aux_enabled, __ATOMIC_ACQUIRE) || ldn_crossplay()) return;
    own_ip = ldn_own_ip();
    if (!own_ip) return;
    if (rm_hs_aux_wrap(own_ip, frame, len, aux, sizeof aux, &aux_len) == RMHS_ERR_OK)
        ldn_send_aux(aux, (uint32_t)aux_len);
}

static bool hs_send_broadcast(void *ctx, const uint8_t *frame, size_t len) {
    int fd = g_udp_fd;
    uint16_t port = handshake_udp_port();
    (void)ctx;
    if (fd < 0 || !frame || len == 0 || len > RMHS_MAX_FRAME) return false;
    {   // virtual UDP broadcast; ldn_send loops the broadcast back to us synchronously (dropped as self by the core)
        int r = vsock_host_sendto(fd, frame, (uint32_t)len, 0xFFFFFFFFu, port);
        hs_send_aux_mirror(frame, len);
        return r == (int)len;
    }
}

static void hs_log_line(void *ctx, const char *line) {
    (void)ctx;
    if (line) LOG("[rm] handshake: %s\n", line);
}

static void hs_identity(void *ctx, uint32_t *out_version, uint8_t out_digest[16], bool *out_available) {
    (void)ctx;
    runtime_mods_identity_snapshot(out_version, out_digest, out_available);
}

static uint8_t hs_lag_comp(void *ctx) {
    (void)ctx;
    if (!config_runtime_ready()) return RMHS_LAG_UNKNOWN;  // config not loaded: do not claim on/off
    return config_live_lag_compensation() ? RMHS_LAG_ON : RMHS_LAG_OFF;
}

static bool hs_send_unicast(void *ctx, uint32_t to_ip, const uint8_t *frame, size_t len) {
    int fd = g_udp_fd;
    uint16_t port = handshake_udp_port();
    (void)ctx;
    if (fd < 0 || !frame || len == 0 || len > RMHS_MAX_FRAME) return false;
    {
        uint32_t dst = to_ip ? to_ip : 0xFFFFFFFFu;
        int r = vsock_host_sendto(fd, frame, (uint32_t)len, dst, port);
        hs_send_aux_mirror(frame, len);
        return r == (int)len;
    }
}

static size_t hs_providers(void *ctx, RmHsProvider *out, size_t cap) {
    (void)ctx;
    return runtime_mods_handshake_providers(out, cap);
}

static bool hs_quest_online(void *ctx, uint32_t quest_id, RmHsOnline *out) {
    (void)ctx;
    return runtime_mods_handshake_quest_online(quest_id, out);
}

static size_t hs_participants(void *ctx, uint32_t *out_ips, size_t cap) {
    (void)ctx;
    if (!out_ips || cap == 0 || !ldn_net_up()) return 0;
    {
        int max = cap > RMHS_MAX_PEERS ? (int)RMHS_MAX_PEERS : (int)cap;
        int n = ldn_players(out_ips, NULL, max);
        return n > 0 ? (size_t)n : 0;
    }
}

// Per-process session instance: random, nonzero, never persisted. Mixed from the monotonic clock, pid, our virtual
// ip (0 before a network exists), a stack/static address and arc4random; splitmix64 finaliser.
static uint64_t hs_make_instance(void) {
    uint64_t x = plat_now_ns();
    x ^= (uint64_t)plat_process_id() * 0x9e3779b97f4a7c15ull;
    x ^= (uint64_t)ldn_own_ip() << 32;
    x ^= (uint64_t)(uintptr_t)&g_hs;
    x ^= ((uint64_t)arc4random() << 32) | (uint64_t)arc4random();
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ull;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebull;
    x ^= x >> 31;
    return x ? x : 1u;
}

// One recursive mutex serialises tick (game thread), receive (network thread) and report snapshots (F1/UI thread). It
// must be recursive because ldn_send() delivers our own broadcast back through vsock_deliver() on the sending thread
// before it returns; the self copy re-enters handshake_udp_received() while the tick still holds the lock.
static bool hs_mutex_ready(void) {
    pthread_mutexattr_t attr;
    int rc;
    if (g_mu_recursive) return true;
    if (pthread_mutexattr_init(&attr) != 0) return false;
    rc = pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    if (rc == 0) {
        pthread_mutex_destroy(&g_mu);
        rc = pthread_mutex_init(&g_mu, &attr);
    }
    pthread_mutexattr_destroy(&attr);
    g_mu_recursive = (rc == 0);
    return g_mu_recursive;
}

static void hs_lock(void *ctx) {
    (void)ctx;
    pthread_mutex_lock(&g_mu);
}

static void hs_unlock(void *ctx) {
    (void)ctx;
    pthread_mutex_unlock(&g_mu);
}

// ---- public adapter API (declared in net.h) ------------------------------------------------------------------

void handshake_init(void) {
    static const RmHsHostOps ops = {hs_net_up,        hs_own_ip,       hs_now_ms,      hs_send_broadcast,
                                    hs_log_line,      hs_identity,     hs_lag_comp,    hs_send_unicast,
                                    hs_providers,     hs_quest_online, hs_participants};
    RmHsHostConfig cfg;
    if (!hs_mutex_ready()) {
        LOG("[rm] handshake: mutex init failed; handshake unavailable\n");
        return;
    }
    pthread_mutex_lock(&g_mu);
    if (__atomic_load_n(&g_initialized, __ATOMIC_ACQUIRE)) {
        pthread_mutex_unlock(&g_mu);
        return;
    }
    memset(&cfg, 0, sizeof cfg);
    cfg.env_value = getenv("MHGU_RM_HANDSHAKE");
    cfg.detail_log = rm_hs_detail_log_from_env(getenv("MHGU_RM_HANDSHAKE_LOG"));
    cfg.instance = hs_make_instance();
    cfg.abi_actual = RM_HS_HOST_ABI_ACTUAL;
    cfg.abi_min = RM_HS_HOST_ABI_MIN;
    cfg.abi_max = RM_HS_HOST_ABI_MAX;
    cfg.content_fmt = RM_HS_HOST_CONTENT_FMT;
    cfg.wid_ver = RM_HS_HOST_WID_VER;
    cfg.save_ver = RM_HS_HOST_SAVE_VER;
    cfg.icon_bits = RM_HS_HOST_ICON_BITS;
    if (rm_hs_host_init(&g_hs, &ops, NULL, &cfg) != 0) {
        LOG("[rm] handshake: host init failed; handshake unavailable\n");
        pthread_mutex_unlock(&g_mu);
        return;
    }
    g_udp_fd = -1;
    g_udp_port = 0;
    {
        const char *port_env = getenv("MHGU_RM_HANDSHAKE_PORT");
        uint16_t port = rm_hs_port_from_env(port_env, RM_HANDSHAKE_UDP_PORT);
        bool aux_on = rm_hs_aux_from_env(getenv("MHGU_RM_HANDSHAKE_AUX"));
        __atomic_store_n(&g_cfg_port, port, __ATOMIC_RELEASE);
        __atomic_store_n(&g_aux_enabled, aux_on ? 1 : 0, __ATOMIC_RELEASE);
        if (port_env && port_env[0] && port == RM_HANDSHAKE_UDP_PORT && strcmp(port_env, "47360") != 0)
            LOG("[rm] handshake: ignoring invalid/reserved MHGU_RM_HANDSHAKE_PORT='%s'; using %u\n",
                port_env, (unsigned)RM_HANDSHAKE_UDP_PORT);
        if (rm_hs_host_enabled(&g_hs)) {
            g_udp_fd = vsock_host_open_udp(port, &g_udp_port);
            if (g_udp_fd < 0)
                LOG("[rm] handshake: enabled, but virtual UDP port %u could not be opened; HELLO sends will fail\n",
                    (unsigned)port);
            else
                LOG("[rm] handshake: enabled (protocol 1, UDP port %u, aux=%s, instance 0x%016llx, detail_log=%s)\n",
                    (unsigned)g_udp_port, aux_on ? "on" : "off", (unsigned long long)rm_hs_host_instance(&g_hs),
                    cfg.detail_log ? "on" : "off");
        } else {
            LOG("[rm] handshake: disabled (MHGU_RM_HANDSHAKE=0); no HELLO sent\n");
        }
    }
    // The report reads the process-wide host through this binding; lock callbacks use the same mutex as tick/rx.
    // A shutdown leaves the pointer bound and clears the host, so a later report formats "null".
    rm_hs_host_report_bind(&g_hs, hs_lock, hs_unlock, NULL);
    __atomic_store_n(&g_enabled, rm_hs_host_enabled(&g_hs) ? 1 : 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_initialized, 1, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_mu);
}

void handshake_shutdown(void) {
    if (!g_mu_recursive) return;
    pthread_mutex_lock(&g_mu);
    if (!__atomic_load_n(&g_initialized, __ATOMIC_ACQUIRE)) {
        pthread_mutex_unlock(&g_mu);
        return;
    }
    __atomic_store_n(&g_initialized, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_enabled, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_aux_enabled, 0, __ATOMIC_RELEASE);
    if (g_udp_fd >= 0) {
        vsock_host_close(g_udp_fd);
        g_udp_fd = -1;
    }
    g_udp_port = 0;
    rm_hs_host_shutdown(&g_hs);  // report binding still points here; formatter sees initialized=false -> "null"
    pthread_mutex_unlock(&g_mu);
    LOG("[rm] handshake: stopped\n");
}

void handshake_tick(void) {
    if (!__atomic_load_n(&g_initialized, __ATOMIC_ACQUIRE) || !__atomic_load_n(&g_enabled, __ATOMIC_ACQUIRE)) return;
    pthread_mutex_lock(&g_mu);
    if (__atomic_load_n(&g_initialized, __ATOMIC_ACQUIRE)) rm_hs_host_tick(&g_hs);
    pthread_mutex_unlock(&g_mu);
}

void handshake_udp_received(uint32_t src_ip, const uint8_t *data, size_t len) {
    if (!__atomic_load_n(&g_initialized, __ATOMIC_ACQUIRE)) return;
    pthread_mutex_lock(&g_mu);
    if (__atomic_load_n(&g_initialized, __ATOMIC_ACQUIRE)) rm_hs_host_receive(&g_hs, src_ip, data, len);
    pthread_mutex_unlock(&g_mu);
}

void handshake_aux_received(const void *data, uint32_t len) {
    uint32_t src_ip = 0;
    const uint8_t *frame = NULL;
    size_t frame_len = 0;
    if (!data || len < RMHS_AUX_HEAD + RMHS_HEADER_SIZE) return;
    if (((const uint8_t *)data)[0] != RMHS_AUX_MAGIC) return;
    if (!__atomic_load_n(&g_initialized, __ATOMIC_ACQUIRE)) return;
    if (rm_hs_aux_unwrap((const uint8_t *)data, (size_t)len, &src_ip, &frame, &frame_len) != RMHS_ERR_OK) return;
    pthread_mutex_lock(&g_mu);
    if (__atomic_load_n(&g_initialized, __ATOMIC_ACQUIRE)) rm_hs_host_receive(&g_hs, src_ip, frame, frame_len);
    pthread_mutex_unlock(&g_mu);
}

int handshake_gate_begin(uint8_t mode, const RmHsTaskInfo *task, uint32_t target_ip) {
    int rc = RMHS_ERR_ARG;
    if (!__atomic_load_n(&g_initialized, __ATOMIC_ACQUIRE)) return RMHS_ERR_ARG;
    pthread_mutex_lock(&g_mu);
    if (__atomic_load_n(&g_initialized, __ATOMIC_ACQUIRE))
        rc = rm_hs_host_gate_begin(&g_hs, mode, task, target_ip);
    pthread_mutex_unlock(&g_mu);
    return rc;
}

int handshake_gate_poll(RmHsGateResult *out) {
    int st = RMHS_GATE_IDLE;
    if (!__atomic_load_n(&g_initialized, __ATOMIC_ACQUIRE)) {
        if (out) memset(out, 0, sizeof *out);
        return RMHS_GATE_IDLE;
    }
    pthread_mutex_lock(&g_mu);
    if (__atomic_load_n(&g_initialized, __ATOMIC_ACQUIRE)) st = rm_hs_host_gate_poll(&g_hs, out);
    else if (out) memset(out, 0, sizeof *out);
    pthread_mutex_unlock(&g_mu);
    return st;
}

void handshake_gate_cancel(void) {
    if (!__atomic_load_n(&g_initialized, __ATOMIC_ACQUIRE)) return;
    pthread_mutex_lock(&g_mu);
    if (__atomic_load_n(&g_initialized, __ATOMIC_ACQUIRE)) rm_hs_host_gate_cancel(&g_hs);
    pthread_mutex_unlock(&g_mu);
}
