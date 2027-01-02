// Host-only checks of the B4-min handshake host layer (runtime/mod_handshake_host.c) on top of the pure protocol core
// (runtime/mod_handshake.c). No OS/network/runtime harness/game files: fake ops provide net_up, own_ip, monotonic
// clock, send capture, log capture, identity snapshot and lag-compensation value. Covers the slice-1 wiring contract:
// switch (default on, only exact "0" off), offline no-send/no-wait + peer clearing, HELLO cadence (0/2000/4000 ms),
// immediate resend on mapping/format/own-ip/lag changes, peer table / duplicate / updated / instance change / ip
// migration / TTL expiry / self & spoof drops, malformed/oversized/unknown-type drops, inbound rate limit, send
// failure retry + rate-limited logs, deterministic report JSON (enabled/disabled/null/binding), identity normalisation
// (unavailable -> version 0 + zero digest), instance normalisation, and format setter validation.
//
// Build/run: `make test-handshake-host` (clang -std=c99 -O2 -g -Wall -Wextra -Werror, links only mod_handshake_host.c
// and mod_handshake.c). No heap allocation in the modules under test; valgrind-clean.
#include <stdio.h>
#include <string.h>

#include "../runtime/mod_handshake_host.h"

/* ---- tiny test harness --------------------------------------------------------------------------- */

static int checks = 0;
static int failures = 0;

static void check_cond(int line, int ok, const char *expr) {
    checks++;
    if (!ok) {
        failures++;
        printf("FAIL %s:%d: %s\n", __FILE__, line, expr);
    }
}

static void check_int(int line, const char *expr, long got, long want) {
    checks++;
    if (got != want) {
        failures++;
        printf("FAIL %s:%d: %s = %ld (want %ld)\n", __FILE__, line, expr, got, want);
    }
}

static void check_u64(int line, const char *expr, unsigned long long got, unsigned long long want) {
    checks++;
    if (got != want) {
        failures++;
        printf("FAIL %s:%d: %s = 0x%llx (want 0x%llx)\n", __FILE__, line, expr, got, want);
    }
}

static void check_str(int line, const char *expr, const char *got, const char *want) {
    checks++;
    if (!got || strcmp(got, want) != 0) {
        failures++;
        printf("FAIL %s:%d: %s\n  got:  %s\n  want: %s\n", __FILE__, line, expr, got ? got : "(null)", want);
    }
}

#define CHECK(cond) check_cond(__LINE__, (cond) ? 1 : 0, #cond)
#define CHECK_EQ(got, want) check_int(__LINE__, #got, (long)(got), (long)(want))
#define CHECK_U64(got, want) check_u64(__LINE__, #got, (unsigned long long)(got), (unsigned long long)(want))
#define CHECK_STR(got, want) check_str(__LINE__, #got, (got), (want))

/* ---- fake dependencies --------------------------------------------------------------------------- */

#define MAX_LOGS 128
#define MAX_FRAMES 32
#define LOG_LEN 256

typedef struct Fake {
    uint64_t now_ms;
    bool net_up;
    uint32_t own_ip;
    uint32_t mapping_version;
    uint8_t mapping_digest[16];
    bool mapping_available;
    uint8_t lag_comp;
    bool send_ok;
    int send_calls;
    int send_ok_calls;
    int frame_count;
    uint8_t frames[MAX_FRAMES][RMHS_MAX_FRAME];
    size_t frame_lens[MAX_FRAMES];
    int log_count;
    char logs[MAX_LOGS][LOG_LEN];
    int lock_calls, unlock_calls;
    void *lock_ctx_seen;
} Fake;

static const uint32_t LOCAL_IP = 0x0A0000F1u;  /* 10.0.0.241 */
static const uint32_t PEER_IP = 0x0A0000F2u;   /* 10.0.0.242 */
static const uint32_t PEER2_IP = 0x0A0000F3u;  /* 10.0.0.243 */
static const uint32_t PEER3_IP = 0x0A0000F4u;
static const uint32_t PEER4_IP = 0x0A0000F5u;
static const uint32_t PEER5_IP = 0x0A0000F6u;
static const uint32_t OTHER_IP = 0x0A0000F9u;
static const uint64_t LOCAL_INST = 0x1111111111111111ULL;
static const uint64_t PEER_INST = 0x2222222222222222ULL;
static const uint64_t PEER2_INST = 0x3333333333333333ULL;
static const uint64_t PEER3_INST = 0x4444444444444444ULL;
static const uint64_t PEER4_INST = 0x5555555555555555ULL;
static const uint64_t PEER5_INST = 0x6666666666666666ULL;

static void fill_digest(uint8_t d[16], uint8_t base) {
    for (int i = 0; i < 16; i++) d[i] = (uint8_t)(base + i);
}

static bool f_net_up(void *ctx) { return ((Fake *)ctx)->net_up; }
static uint32_t f_own_ip(void *ctx) { return ((Fake *)ctx)->own_ip; }
static uint64_t f_now_ms(void *ctx) { return ((Fake *)ctx)->now_ms; }

static bool f_send(void *ctx, const uint8_t *frame, size_t len) {
    Fake *f = (Fake *)ctx;
    f->send_calls++;
    if (!f->send_ok) return false;
    if (f->frame_count < MAX_FRAMES && len <= RMHS_MAX_FRAME) {
        memcpy(f->frames[f->frame_count], frame, len);
        f->frame_lens[f->frame_count] = len;
        f->frame_count++;
    }
    f->send_ok_calls++;
    return true;
}

static void f_log(void *ctx, const char *line) {
    Fake *f = (Fake *)ctx;
    if (f->log_count < MAX_LOGS) {
        snprintf(f->logs[f->log_count], LOG_LEN, "%s", line ? line : "");
    }
    f->log_count++;
}

static void f_identity(void *ctx, uint32_t *out_version, uint8_t out_digest[16], bool *out_available) {
    Fake *f = (Fake *)ctx;
    *out_version = f->mapping_version;
    memcpy(out_digest, f->mapping_digest, 16);
    *out_available = f->mapping_available;
}

static uint8_t f_lag_comp(void *ctx) { return ((Fake *)ctx)->lag_comp; }

static void fake_lock(void *ctx) {
    Fake *f = (Fake *)ctx;
    f->lock_calls++;
    f->lock_ctx_seen = ctx;
}

static void fake_unlock(void *ctx) {
    Fake *f = (Fake *)ctx;
    f->unlock_calls++;
}

static const RmHsHostOps OPS = {f_net_up,   f_own_ip, f_now_ms, f_send, f_log, f_identity,
                                f_lag_comp, NULL,     NULL,     NULL,   NULL};

static void fake_init(Fake *f) {
    memset(f, 0, sizeof *f);
    f->now_ms = 0;
    f->net_up = true;
    f->own_ip = LOCAL_IP;
    f->mapping_version = 7;
    fill_digest(f->mapping_digest, 0x00);
    f->mapping_available = true;
    f->lag_comp = RMHS_LAG_ON;
    f->send_ok = true;
}

static int host_init(Fake *f, RmHsHost *h, const char *env, uint64_t instance) {
    RmHsHostConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.env_value = env;
    cfg.instance = instance;
    cfg.abi_actual = RM_HS_HOST_ABI_ACTUAL;
    cfg.abi_min = RM_HS_HOST_ABI_MIN;
    cfg.abi_max = RM_HS_HOST_ABI_MAX;
    cfg.content_fmt = RM_HS_HOST_CONTENT_FMT;
    cfg.wid_ver = RM_HS_HOST_WID_VER;
    cfg.save_ver = RM_HS_HOST_SAVE_VER;
    cfg.icon_bits = RM_HS_HOST_ICON_BITS;
    return rm_hs_host_init(h, &OPS, f, &cfg);
}

static void host_setup(Fake *f, RmHsHost *h) {
    fake_init(f);
    CHECK_EQ(host_init(f, h, "1", LOCAL_INST), 0);
}

static int host_init_detail(Fake *f, RmHsHost *h, uint64_t instance, bool detail_log) {
    RmHsHostConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.env_value = "1";
    cfg.instance = instance;
    cfg.abi_actual = RM_HS_HOST_ABI_ACTUAL;
    cfg.abi_min = RM_HS_HOST_ABI_MIN;
    cfg.abi_max = RM_HS_HOST_ABI_MAX;
    cfg.content_fmt = RM_HS_HOST_CONTENT_FMT;
    cfg.wid_ver = RM_HS_HOST_WID_VER;
    cfg.save_ver = RM_HS_HOST_SAVE_VER;
    cfg.icon_bits = RM_HS_HOST_ICON_BITS;
    cfg.detail_log = detail_log;
    return rm_hs_host_init(h, &OPS, f, &cfg);
}

/* A HELLO is a symmetric peer description: sender is the peer (from_ip == claimed ip for valid packets). */
static void hello_default(RmHsHello *h, uint64_t instance, uint32_t ip, uint32_t mver, const uint8_t dig[16],
                          uint8_t lag) {
    memset(h, 0, sizeof *h);
    h->instance = instance;
    h->ip = ip;
    h->mapping_version = mver;
    memcpy(h->mapping_digest, dig, 16);
    h->abi_actual = 18;
    h->abi_min = 13;
    h->abi_max = 18;
    h->content_fmt = 1;
    h->wid_ver = 2;
    h->save_ver = 3;
    h->icon_bits = 8;
    h->supports_v2 = false;
    h->lag_comp = lag;
}

static int make_peer_frame(uint8_t *frame, size_t cap, uint64_t instance, uint32_t ip, uint32_t mver,
                           const uint8_t dig[16], uint8_t lag) {
    RmHsHello hh;
    hello_default(&hh, instance, ip, mver, dig, lag);
    return rm_hs_encode_hello(frame, cap, &hh);
}

/* Build and deliver one valid HELLO; returns the encoded length or a negative encode error. */
static int deliver_peer(RmHsHost *h, Fake *f, uint32_t from_ip, uint64_t instance, uint32_t claimed_ip, uint32_t mver,
                        const uint8_t dig[16], uint8_t lag) {
    uint8_t frame[RMHS_MAX_FRAME];
    int n = make_peer_frame(frame, sizeof frame, instance, claimed_ip, mver, dig, lag);
    if (n <= 0) return n;
    f->now_ms += 0; /* caller controls the clock */
    rm_hs_host_receive(h, from_ip, frame, (size_t)n);
    return n;
}

static int log_has_count(const Fake *f, const char *needle) {
    int n = 0, lim = f->log_count < MAX_LOGS ? f->log_count : MAX_LOGS;
    for (int i = 0; i < lim; i++)
        if (strstr(f->logs[i], needle)) n++;
    return n;
}

static int log_has(const Fake *f, const char *needle) { return log_has_count(f, needle) > 0; }

static int decode_frame(const uint8_t *frame, size_t len, RmHsHello *out) {
    return rm_hs_decode_hello(frame, len, out);
}

/* Latest successfully sent frame decoded; returns 0 on failure. */
static int decode_last_frame(const Fake *f, RmHsHello *out) {
    if (f->frame_count <= 0) return -1;
    return decode_frame(f->frames[f->frame_count - 1], f->frame_lens[f->frame_count - 1], out);
}

static size_t format_report(const RmHsHost *h, char *out, size_t cap) {
    return rm_hs_host_format_report_json(h, out, cap);
}

static int report_has(const RmHsHost *h, const char *needle) {
    char buf[RM_HS_HOST_REPORT_MAX];
    if (format_report(h, buf, sizeof buf) >= sizeof buf) return 0;
    return strstr(buf, needle) != NULL;
}

static void expected_peer_json(char *out, size_t cap, const char *ip, uint64_t instance, uint32_t mver,
                               const uint8_t dig[16], const char *lag, unsigned long long age_ms) {
    char dg[33];
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 16; i++) {
        dg[2 * i] = hex[dig[i] >> 4];
        dg[2 * i + 1] = hex[dig[i] & 15];
    }
    dg[32] = 0;
    snprintf(out, cap,
             "{\"ip\":\"%s\",\"instance\":\"0x%016llx\",\"mapping_version\":%u,\"mapping_digest\":\"%s\","
             "\"abi_actual\":18,\"abi_min\":13,\"abi_max\":18,\"formats\":{\"content\":1,\"wid\":2,\"save\":3,"
             "\"icon\":8},\"lag_comp\":\"%s\",\"age_ms\":%llu}",
             ip, (unsigned long long)instance, (unsigned)mver, dg, lag, age_ms);
}

static void expected_report(char *out, size_t cap, bool enabled, uint64_t instance, const char *peers_json,
                            unsigned long long hello_tx, unsigned long long hello_rx, unsigned long long drops,
                            unsigned long long malformed) {
    snprintf(out, cap,
             "{\"enabled\":%s,\"protocol\":1,\"instance\":\"0x%016llx\",\"peers\":[%s],"
             "\"stats\":{\"hello_tx\":%llu,\"hello_rx\":%llu,\"drops\":%llu,\"malformed\":%llu}}",
             enabled ? "true" : "false", (unsigned long long)instance, peers_json, hello_tx, hello_rx, drops,
             malformed);
}

/* ---- 1. switch: only exact "0" disables; disabled = no sends, disabled report, inbound dropped ---------- */

static void test_switch_and_disabled(void) {
    static const char *const envs[] = {NULL, "", "1", "0", "00", " 0", "off", "false", "on"};
    static const int want[] = {1, 1, 1, 0, 1, 1, 1, 1, 1};
    puts("== switch: only exact \"0\" disables ==");
    for (size_t i = 0; i < sizeof envs / sizeof *envs; i++) {
        Fake f;
        RmHsHost h;
        fake_init(&f);
        CHECK_EQ(host_init(&f, &h, envs[i], LOCAL_INST), 0);
        CHECK_EQ(rm_hs_host_enabled(&h), want[i]);
        rm_hs_host_tick(&h);
        CHECK_EQ(f.send_calls, want[i]); /* enabled: one HELLO; disabled: none */
        if (want[i]) {
            RmHsHello hh;
            CHECK_EQ(decode_last_frame(&f, &hh), 0);
            CHECK_U64(hh.mapping_version, 7);
        } else {
            CHECK_EQ(f.frame_count, 0);
            CHECK_EQ(f.log_count, 0);
        }
        rm_hs_host_shutdown(&h);
    }
}

static void test_disabled_report_and_receive(void) {
    Fake f;
    RmHsHost h;
    uint8_t frame[RMHS_MAX_FRAME];
    char buf[RM_HS_HOST_REPORT_MAX + 64], want[RM_HS_HOST_REPORT_MAX + 64];
    int n;
    puts("== disabled: no sends, disabled report, incoming ignored/dropped ==");
    fake_init(&f);
    CHECK_EQ(host_init(&f, &h, "0", 0x2a), 0);
    CHECK(!rm_hs_host_enabled(&h));
    CHECK_EQ(rm_hs_host_instance(&h), 0x2a);

    /* Many ticks: still no send, no callbacks logged. */
    for (int i = 0; i < 5; i++) {
        f.now_ms = (uint64_t)i * 2000u;
        rm_hs_host_tick(&h);
    }
    CHECK_EQ(f.send_calls, 0);
    CHECK_EQ(f.frame_count, 0);
    CHECK_EQ(f.log_count, 0);

    /* Inbound valid HELLO + garbage while disabled: every datagram is a disabled drop, never parsed. */
    fill_digest(f.mapping_digest, 0x10);
    n = make_peer_frame(frame, sizeof frame, PEER_INST, PEER_IP, 7, f.mapping_digest, RMHS_LAG_ON);
    CHECK(n > 0);
    rm_hs_host_receive(&h, PEER_IP, frame, (size_t)n);
    {
        static const uint8_t junk[5] = {1, 2, 3, 4, 5};
        rm_hs_host_receive(&h, PEER_IP, junk, sizeof junk);
    }
    CHECK_EQ(rm_hs_host_peer_count(&h), 0);
    {
        RmHsHostStats st;
        rm_hs_host_stats(&h, &st);
        CHECK_U64(st.hello_tx, 0);
        CHECK_U64(st.hello_rx, 0);
        CHECK_U64(st.drops, 2);
        CHECK_U64(st.malformed, 0); /* disabled drops happen before parsing */
        CHECK_U64(st.dropped_offline, 0);
        CHECK_U64(st.send_fail, 0);
    }
    expected_report(want, sizeof want, false, 0x2a, "", 0, 0, 2, 0);
    format_report(&h, buf, sizeof buf);
    CHECK_STR(buf, want);
    rm_hs_host_shutdown(&h);
}

/* ---- 2. offline: no sends, no waits, peers cleared; online starts immediately -------------------------- */

static void test_offline_and_receive(void) {
    Fake f;
    RmHsHost h;
    RmHsHello hh;
    char buf[RM_HS_HOST_REPORT_MAX + 64], want[RM_HS_HOST_REPORT_MAX + 64];
    puts("== offline: no sends/no waits; incoming dropped; online starts immediately ==");
    fake_init(&f);
    f.net_up = false;
    f.own_ip = 0;
    CHECK_EQ(host_init(&f, &h, "1", LOCAL_INST), 0);
    for (int i = 0; i < 6; i++) {
        f.now_ms = (uint64_t)i * 1000u;
        rm_hs_host_tick(&h);
    }
    CHECK_EQ(f.send_calls, 0);
    CHECK_EQ(f.frame_count, 0);
    CHECK_EQ(f.log_count, 0);
    CHECK_EQ(rm_hs_host_peer_count(&h), 0);

    /* A valid peer HELLO arriving while offline is dropped without parsing and does not create a peer. */
    {
        uint8_t dig[16];
        fill_digest(dig, 0x10);
        CHECK(deliver_peer(&h, &f, PEER_IP, PEER_INST, PEER_IP, 7, dig, RMHS_LAG_ON) > 0);
    }
    {
        RmHsHostStats st;
        rm_hs_host_stats(&h, &st);
        CHECK_U64(st.dropped_offline, 1);
        CHECK_U64(st.drops, 1);
        CHECK_U64(st.malformed, 0);
        CHECK_U64(st.hello_rx, 0);
    }
    CHECK_EQ(rm_hs_host_peer_count(&h), 0);
    expected_report(want, sizeof want, true, LOCAL_INST, "", 0, 0, 1, 0);
    format_report(&h, buf, sizeof buf);
    CHECK_STR(buf, want);

    /* Network comes up with an address: the very next tick sends HELLO immediately (no 2 s wait). */
    f.net_up = true;
    f.own_ip = LOCAL_IP;
    f.now_ms = 6000;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 1);
    CHECK_EQ(decode_last_frame(&f, &hh), 0);
    CHECK_U64(hh.instance, LOCAL_INST);
    CHECK_EQ(hh.ip, LOCAL_IP);
    CHECK_EQ(f.send_ok_calls, 1);
    {
        RmHsHostStats st;
        rm_hs_host_stats(&h, &st);
        CHECK_U64(st.hello_tx, 1);
    }
    /* Not due again until 6000 + 2000 = 8000. */
    f.now_ms = 7999;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 1);
    f.now_ms = 8000;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 2);
    CHECK_EQ(f.send_ok_calls, 2);
    rm_hs_host_shutdown(&h);
}

/* ---- 3. cadence: HELLO at t=0 then every 2000 ms ------------------------------------------------------ */

static void test_cadence(void) {
    Fake f;
    RmHsHost h;
    RmHsHello hh;
    puts("== HELLO cadence: t=0 / 2000 / 4000 ms ==");
    host_setup(&f, &h);
    f.now_ms = 0;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 1);
    CHECK_EQ(f.log_count, 1);
    CHECK(log_has(&f, "hello sent: ip=10.0.0.241 mapping=v7 digest=000102030405060708090a0b0c0d0e0f formats=1/2/3/8 "
                      "lag=on"));
    CHECK_EQ(f.frame_lens[0], 57); /* header 12 + HELLO payload 40 + LAG_COMP TLV 5 */
    CHECK_EQ(decode_last_frame(&f, &hh), 0);
    CHECK_U64(hh.instance, LOCAL_INST);
    CHECK_EQ(hh.ip, LOCAL_IP);
    CHECK_U64(hh.mapping_version, 7);
    CHECK_EQ(hh.supports_v2, 0);
    CHECK_EQ(hh.content_fmt, 1);
    CHECK_EQ(hh.wid_ver, 2);
    CHECK_EQ(hh.save_ver, 3);
    CHECK_EQ(hh.icon_bits, 8);
    CHECK_EQ(hh.abi_actual, 18);
    CHECK_EQ(hh.abi_min, 13);
    CHECK_EQ(hh.abi_max, 18);
    CHECK_EQ(hh.lag_comp, RMHS_LAG_ON);
    /* raw header: magic RMHS, v1, HELLO, flags 0, payload 45 (40+5), reserved 0 */
    CHECK_EQ(f.frames[0][0], 'R');
    CHECK_EQ(f.frames[0][1], 'M');
    CHECK_EQ(f.frames[0][2], 'H');
    CHECK_EQ(f.frames[0][3], 'S');
    CHECK_EQ(f.frames[0][4], 1);
    CHECK_EQ(f.frames[0][5], 1);
    CHECK_EQ(f.frames[0][6], 0);
    CHECK_EQ(f.frames[0][7], 0);
    CHECK_EQ(f.frames[0][8], 45);
    CHECK_EQ(f.frames[0][9], 0);
    CHECK_EQ(f.frames[0][10], 0);
    CHECK_EQ(f.frames[0][11], 0);

    f.now_ms = 1;
    rm_hs_host_tick(&h);
    f.now_ms = 1999;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 1);
    f.now_ms = 2000;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 2);
    CHECK_EQ(f.log_count, 1); /* periodic keepalives are not logged */
    f.now_ms = 3999;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 2);
    f.now_ms = 4000;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 3);
    CHECK_EQ(f.send_calls, 3);
    {
        RmHsHostStats st;
        rm_hs_host_stats(&h, &st);
        CHECK_U64(st.hello_tx, 3);
        CHECK_U64(st.send_fail, 0);
    }
    rm_hs_host_shutdown(&h);
}

/* ---- 4. immediate resend on mapping version/digest/availability change -------------------------------- */

static void test_mapping_changes(void) {
    Fake f;
    RmHsHost h;
    RmHsHello hh;
    uint8_t dig2[16];
    puts("== mapping change: immediate HELLO resend (version, digest, availability) ==");
    host_setup(&f, &h);
    f.now_ms = 0;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 1);
    CHECK_EQ(decode_last_frame(&f, &hh), 0);
    CHECK_U64(hh.mapping_version, 7);
    CHECK_EQ(hh.mapping_digest[0], 0x00);
    CHECK_EQ(hh.mapping_digest[15], 0x0f);

    /* Version change at t=100: immediate resend, no 2 s wait. */
    f.mapping_version = 8;
    f.now_ms = 100;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 2);
    CHECK_EQ(f.frame_lens[1], 57);
    CHECK_EQ(decode_last_frame(&f, &hh), 0);
    CHECK_U64(hh.mapping_version, 8);
    CHECK_EQ(hh.mapping_digest[0], 0x00);
    f.now_ms = 101;
    rm_hs_host_tick(&h);
    f.now_ms = 2099;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 2); /* no extra send before the next due clock */

    /* Digest-only change (version unchanged) at t=150: immediate resend. */
    fill_digest(dig2, 0x40);
    memcpy(f.mapping_digest, dig2, 16);
    f.now_ms = 150;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 3);
    CHECK_EQ(decode_last_frame(&f, &hh), 0);
    CHECK_U64(hh.mapping_version, 8);
    CHECK_EQ(hh.mapping_digest[0], 0x40);
    CHECK_EQ(hh.mapping_digest[15], 0x4f);

    /* Identity unavailable: HELLO advertises version 0 and an all-zero digest (documented normalisation). */
    f.mapping_available = false;
    f.mapping_version = 9;
    f.now_ms = 300;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 4);
    CHECK_EQ(decode_last_frame(&f, &hh), 0);
    CHECK_U64(hh.mapping_version, 0);
    for (int i = 0; i < 16; i++) CHECK_EQ(hh.mapping_digest[i], 0);
    {
        RmHsHostStats st;
        rm_hs_host_stats(&h, &st);
        CHECK_U64(st.hello_rx, 0);
    }

    /* Availability restored with new values: immediate resend. */
    f.mapping_available = true;
    f.mapping_version = 9;
    memcpy(f.mapping_digest, dig2, 16);
    f.now_ms = 400;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 5);
    CHECK_EQ(decode_last_frame(&f, &hh), 0);
    CHECK_U64(hh.mapping_version, 9);
    CHECK_EQ(hh.mapping_digest[0], 0x40);

    /* Same values again: no resend. */
    f.now_ms = 500;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 5);
    /* Normal periodic keepalive continues from the last successful send (400 + 2000). */
    f.now_ms = 2400;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 6);
    {
        RmHsHostStats st;
        rm_hs_host_stats(&h, &st);
        CHECK_U64(st.hello_tx, 6);
    }
    rm_hs_host_shutdown(&h);
}

/* ---- 5. immediate resend on lag / format change; invalid formats rejected ------------------------------ */

static void test_lag_and_format_changes(void) {
    Fake f;
    RmHsHost h;
    RmHsHello hh;
    puts("== lag / format change: immediate HELLO resend; TLV on/off/unknown ==");
    fake_init(&f);
    f.lag_comp = RMHS_LAG_UNKNOWN;
    CHECK_EQ(host_init(&f, &h, "1", LOCAL_INST), 0);
    f.now_ms = 0;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 1);
    CHECK_EQ(f.frame_lens[0], 52); /* no LAG TLV */
    CHECK_EQ(decode_last_frame(&f, &hh), 0);
    CHECK_EQ(hh.lag_comp, RMHS_LAG_UNKNOWN);

    f.lag_comp = RMHS_LAG_ON;
    f.now_ms = 100;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 2);
    CHECK_EQ(f.frame_lens[1], 57);
    CHECK_EQ(decode_last_frame(&f, &hh), 0);
    CHECK_EQ(hh.lag_comp, RMHS_LAG_ON);

    f.lag_comp = RMHS_LAG_OFF;
    f.now_ms = 200;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 3);
    CHECK_EQ(f.frame_lens[2], 57);
    CHECK_EQ(decode_last_frame(&f, &hh), 0);
    CHECK_EQ(hh.lag_comp, RMHS_LAG_OFF);

    f.lag_comp = RMHS_LAG_UNKNOWN;
    f.now_ms = 300;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 4);
    CHECK_EQ(f.frame_lens[3], 52);
    CHECK_EQ(decode_last_frame(&f, &hh), 0);
    CHECK_EQ(hh.lag_comp, RMHS_LAG_UNKNOWN);

    /* Format capability change: immediate resend; the supports-v2 header flag stays 0 (B2 off). */
    CHECK_EQ(rm_hs_host_set_formats(&h, 1, 3, 4, 16), 0);
    f.now_ms = 400;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 5);
    CHECK_EQ(decode_last_frame(&f, &hh), 0);
    CHECK_EQ(hh.content_fmt, 1);
    CHECK_EQ(hh.wid_ver, 3);
    CHECK_EQ(hh.save_ver, 4);
    CHECK_EQ(hh.icon_bits, 16);
    CHECK_EQ(hh.supports_v2, 0);
    CHECK_EQ(f.frames[4][6], 0); /* header flags bit0 still 0 */
    CHECK_EQ(f.frames[4][7], 0);

    /* Invalid format values are rejected and leave the current formats untouched. */
    CHECK_EQ(rm_hs_host_set_formats(&h, 0, 2, 3, 8), RMHS_ERR_ARG);
    CHECK_EQ(rm_hs_host_set_formats(&h, 3, 2, 3, 8), RMHS_ERR_ARG);
    CHECK_EQ(rm_hs_host_set_formats(&h, 1, 4, 3, 8), RMHS_ERR_ARG);
    CHECK_EQ(rm_hs_host_set_formats(&h, 1, 2, 5, 8), RMHS_ERR_ARG);
    CHECK_EQ(rm_hs_host_set_formats(&h, 1, 2, 3, 32), RMHS_ERR_ARG);
    f.now_ms = 500;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 5); /* rejected setter changed nothing */

    /* Setting the same values does not cause a resend. */
    CHECK_EQ(rm_hs_host_set_formats(&h, 1, 3, 4, 16), 0);
    f.now_ms = 600;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 5);

    {
        RmHsHostStats st;
        rm_hs_host_stats(&h, &st);
        CHECK_U64(st.hello_tx, 5);
    }
    rm_hs_host_shutdown(&h);
}

/* ---- 6. peers: report rows, deterministic sort, ages, TTL expiry, exact JSON --------------------------- */

static void test_peers_report_and_ttl(void) {
    Fake f;
    RmHsHost h;
    uint8_t dig1[16], dig2[16];
    char buf[RM_HS_HOST_REPORT_MAX + 64], want[RM_HS_HOST_REPORT_MAX + 64], p1[384], p2[384], peers[800];
    size_t n;
    puts("== peers/report: deterministic sort, age_ms, exact JSON, TTL 5 s expiry ==");
    host_setup(&f, &h);
    fill_digest(dig1, 0x10);
    fill_digest(dig2, 0xa0);

    f.now_ms = 0;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 1);

    /* Deliver peer2 (.3) first, then peer1 (.2): report must be sorted by numeric IP. */
    f.now_ms = 1000;
    CHECK(deliver_peer(&h, &f, PEER2_IP, PEER2_INST, PEER2_IP, 3, dig2, RMHS_LAG_UNKNOWN) > 0);
    f.now_ms = 1200;
    CHECK(deliver_peer(&h, &f, PEER_IP, PEER_INST, PEER_IP, 7, dig1, RMHS_LAG_ON) > 0);
    f.now_ms = 1500;
    CHECK_EQ(rm_hs_host_peer_count(&h), 2);
    {
        RmHsHostStats st;
        rm_hs_host_stats(&h, &st);
        CHECK_U64(st.hello_rx, 2);
        CHECK_U64(st.drops, 0);
        CHECK_U64(st.malformed, 0);
        CHECK_U64(st.hello_tx, 1);
    }
    expected_peer_json(p1, sizeof p1, "10.0.0.242", PEER_INST, 7, dig1, "on", 300);
    expected_peer_json(p2, sizeof p2, "10.0.0.243", PEER2_INST, 3, dig2, "unknown", 500);
    snprintf(peers, sizeof peers, "%s,%s", p1, p2);
    expected_report(want, sizeof want, true, LOCAL_INST, peers, 1, 2, 0, 0);
    format_report(&h, buf, sizeof buf);
    CHECK_STR(buf, want);

    /* Measurement and bounded-buffer semantics (snprintf-style length, always NUL-terminated when cap > 0). */
    n = format_report(&h, NULL, 0);
    CHECK_EQ(n, strlen(want));
    CHECK_EQ(format_report(&h, buf, sizeof buf), n);
    {
        char small[24];
        memset(small, 'x', sizeof small);
        CHECK_EQ(format_report(&h, small, sizeof small), n);
        CHECK_EQ(strlen(small), sizeof small - 1);
        CHECK_EQ(small[sizeof small - 1], 0);
    }
    {
        char one[1];
        one[0] = 'x';
        CHECK_EQ(format_report(&h, one, 1), n);
        CHECK_EQ(one[0], 0);
    }
    {
        char none[4];
        memset(none, 'z', sizeof none);
        CHECK_EQ(format_report(&h, none, 0), n);
        CHECK_EQ(none[0], 'z'); /* cap 0 writes nothing */
    }

    /* TTL boundary: age 4999 fresh, age 5000 expired. Report filters fresh peers at the current clock without
     * mutating the table; a tick expires them and logs once (rate-limited). */
    f.now_ms = 5999; /* peer2 age 4999, peer1 age 4799 */
    CHECK_EQ(rm_hs_host_peer_count(&h), 2);
    f.now_ms = 6000; /* peer2 age 5000 (expired), peer1 age 4800 (fresh) */
    CHECK_EQ(rm_hs_host_peer_count(&h), 1);
    expected_peer_json(p1, sizeof p1, "10.0.0.242", PEER_INST, 7, dig1, "on", 4800);
    expected_report(want, sizeof want, true, LOCAL_INST, p1, 1, 2, 0, 0);
    format_report(&h, buf, sizeof buf);
    CHECK_STR(buf, want);

    rm_hs_host_tick(&h); /* expires peer2 (.3); also sends HELLO (last sent at t=0, due at 2000) */
    CHECK_EQ(f.frame_count, 2);
    CHECK(log_has(&f, "1 peer(s) expired (ttl=5000ms)"));
    CHECK_EQ(rm_hs_host_state(&h)->stats.peers_expired, 1);
    CHECK_EQ(rm_hs_host_peer_count(&h), 1);

    /* peer1 (.2, seen 1200) expires at 6200. */
    f.now_ms = 6199;
    CHECK_EQ(rm_hs_host_peer_count(&h), 1);
    f.now_ms = 6200;
    CHECK_EQ(rm_hs_host_peer_count(&h), 0);
    expected_report(want, sizeof want, true, LOCAL_INST, "", 2, 2, 0, 0);
    format_report(&h, buf, sizeof buf);
    CHECK_STR(buf, want);
    rm_hs_host_tick(&h);
    CHECK_EQ(rm_hs_host_state(&h)->stats.peers_expired, 2);
    CHECK_EQ(f.frame_count, 2); /* last send at 6000; 6200 is not due yet */
    /* The second expiry is 200 ms after the first: the 5 s log clock suppresses it (stats still count both). */
    CHECK_EQ(log_has_count(&f, "peer(s) expired"), 1);
    rm_hs_host_shutdown(&h);
}

/* ---- 7. duplicate / updated / instance change / ip migration / self / spoof --------------------------- */

static void test_duplicate_update_migrate_self_spoof(void) {
    Fake f;
    RmHsHost h;
    uint8_t dig1[16], dig2[16], frame[RMHS_MAX_FRAME];
    char buf[RM_HS_HOST_REPORT_MAX + 64];
    int n;
    puts("== duplicate/updated/instance change/ip migration/self/spoof ==");
    host_setup(&f, &h);
    fill_digest(dig1, 0x10);
    fill_digest(dig2, 0x20);

    f.now_ms = 1000;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 1);
    n = make_peer_frame(frame, sizeof frame, PEER_INST, PEER_IP, 7, dig1, RMHS_LAG_ON);
    CHECK(n > 0);

    /* New peer. */
    rm_hs_host_receive(&h, PEER_IP, frame, (size_t)n);
    CHECK_EQ(rm_hs_host_state(&h)->stats.hello_rx, 1);
    CHECK_EQ(rm_hs_host_state(&h)->stats.hello_duplicate, 0);
    CHECK_EQ(rm_hs_host_state(&h)->stats.hello_updated, 0);
    CHECK_EQ(log_has_count(&f, "peer 10.0.0.242 hello:"), 1);
    CHECK(log_has(&f, "instance=0x2222222222222222 mapping=v7 digest=101112131415161718191a1b1c1d1e1f "
                      "abi=18/13/18 formats=1/2/3/8 lag=on"));

    /* Exact duplicate: refreshes TTL, keeps cached state, no log. */
    f.now_ms = 1100;
    rm_hs_host_receive(&h, PEER_IP, frame, (size_t)n);
    CHECK_EQ(rm_hs_host_state(&h)->stats.hello_rx, 2);
    CHECK_EQ(rm_hs_host_state(&h)->stats.hello_duplicate, 1);
    CHECK_EQ(rm_hs_host_state(&h)->stats.hello_updated, 0);
    CHECK_EQ(log_has_count(&f, "peer 10.0.0.242 "), 1);
    CHECK_EQ(rm_hs_host_peer_count(&h), 1);

    /* Changed HELLO from same ip+instance (lag off): updated, logged, TTL refreshed. */
    f.now_ms = 1200;
    n = make_peer_frame(frame, sizeof frame, PEER_INST, PEER_IP, 7, dig1, RMHS_LAG_OFF);
    CHECK(n > 0);
    rm_hs_host_receive(&h, PEER_IP, frame, (size_t)n);
    CHECK_EQ(rm_hs_host_state(&h)->stats.hello_rx, 3);
    CHECK_EQ(rm_hs_host_state(&h)->stats.hello_duplicate, 1);
    CHECK_EQ(rm_hs_host_state(&h)->stats.hello_updated, 1);
    CHECK_EQ(log_has_count(&f, "peer 10.0.0.242 updated:"), 1);
    f.now_ms = 1300;
    CHECK(report_has(&h, "\"lag_comp\":\"off\",\"age_ms\":100"));

    /* Same ip, new instance: replaces the slot (updated, not a second peer). */
    f.now_ms = 1400;
    n = make_peer_frame(frame, sizeof frame, PEER3_INST, PEER_IP, 9, dig2, RMHS_LAG_ON);
    CHECK(n > 0);
    rm_hs_host_receive(&h, PEER_IP, frame, (size_t)n);
    CHECK_EQ(rm_hs_host_state(&h)->stats.hello_rx, 4);
    CHECK_EQ(rm_hs_host_state(&h)->stats.hello_updated, 2);
    CHECK_EQ(rm_hs_host_peer_count(&h), 1);
    f.now_ms = 1500;
    n = (int)format_report(&h, buf, sizeof buf);
    CHECK(n > 0);
    CHECK(strstr(buf, "\"ip\":\"10.0.0.242\",\"instance\":\"0x4444444444444444\",\"mapping_version\":9") != NULL);
    CHECK(strstr(buf, "\"age_ms\":100") != NULL);
    CHECK(strstr(buf, "0x2222222222222222") == NULL);

    /* Same instance from a new ip: migrates the slot. */
    f.now_ms = 1600;
    n = make_peer_frame(frame, sizeof frame, PEER3_INST, PEER2_IP, 9, dig2, RMHS_LAG_ON);
    CHECK(n > 0);
    rm_hs_host_receive(&h, PEER2_IP, frame, (size_t)n);
    CHECK_EQ(rm_hs_host_state(&h)->stats.hello_rx, 5);
    CHECK_EQ(rm_hs_host_peer_count(&h), 1);
    f.now_ms = 1700;
    n = (int)format_report(&h, buf, sizeof buf);
    CHECK(strstr(buf, "\"ip\":\"10.0.0.243\",\"instance\":\"0x4444444444444444\"") != NULL);
    CHECK(strstr(buf, "\"ip\":\"10.0.0.242\"") == NULL);

    /* Self loopback: from our own ip (broadcast comes back to the sender) -> DROP_SELF before spoof. */
    f.now_ms = 1800;
    n = make_peer_frame(frame, sizeof frame, 0x7777777777777777ULL, LOCAL_IP, 1, dig1, RMHS_LAG_UNKNOWN);
    CHECK(n > 0);
    rm_hs_host_receive(&h, LOCAL_IP, frame, (size_t)n);
    CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_self, 1);
    CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_spoofed, 0);
    CHECK_EQ(rm_hs_host_state(&h)->stats.hello_rx, 5);
    CHECK_EQ(rm_hs_host_peer_count(&h), 1);

    /* Own instance claimed from a peer ip: DROP_SELF. */
    n = make_peer_frame(frame, sizeof frame, LOCAL_INST, OTHER_IP, 7, dig1, RMHS_LAG_ON);
    CHECK(n > 0);
    rm_hs_host_receive(&h, OTHER_IP, frame, (size_t)n);
    CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_self, 2);
    CHECK_EQ(rm_hs_host_state(&h)->stats.hello_rx, 5);
    CHECK_EQ(rm_hs_host_peer_count(&h), 1);

    /* Spoofed source: HELLO claims an ip different from the transport source -> DROP_SPOOFED, no peer change. */
    n = make_peer_frame(frame, sizeof frame, 0x8888888888888888ULL, PEER3_IP, 7, dig1, RMHS_LAG_ON);
    CHECK(n > 0);
    rm_hs_host_receive(&h, OTHER_IP, frame, (size_t)n);
    CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_spoofed, 1);
    CHECK_EQ(rm_hs_host_state(&h)->stats.hello_rx, 5);
    CHECK_EQ(rm_hs_host_peer_count(&h), 1);
    f.now_ms = 1900;
    n = (int)format_report(&h, buf, sizeof buf);
    CHECK(strstr(buf, "\"ip\":\"10.0.0.243\",\"instance\":\"0x4444444444444444\"") != NULL);
    {
        RmHsHostStats st;
        rm_hs_host_stats(&h, &st);
        CHECK_U64(st.drops, 3); /* self + self + spoof */
        CHECK_U64(st.malformed, 0);
    }
    rm_hs_host_shutdown(&h);
}

/* ---- 8. malformed / oversized / unknown type / unknown TLV / unknown QUERY ----------------------------- */

static void test_bad_packets(void) {
    Fake f;
    RmHsHost h;
    uint8_t dig1[16], dig2[16], frame[RMHS_MAX_FRAME], over[2048];
    int n, malformed_cases = 0;
    puts("== malformed/oversized/unknown-type drops; unknown TLV skipped; QUERY ignored ==");
    host_setup(&f, &h);
    fill_digest(dig1, 0x10);
    fill_digest(dig2, 0x20);
    f.now_ms = 0;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 1);

    /* Establish two peers first: one plain, one with a valid unknown TLV appended (forward compatibility). */
    f.now_ms = 100;
    CHECK(deliver_peer(&h, &f, PEER_IP, PEER_INST, PEER_IP, 7, dig1, RMHS_LAG_ON) > 0);
    n = make_peer_frame(frame, sizeof frame, PEER2_INST, PEER2_IP, 3, dig2, RMHS_LAG_ON);
    CHECK_EQ(n, 57);
    {
        /* Append unknown TLV (type 9, flags 0, len 2, bytes AA BB); payload_len 45 -> 51, frame 57 -> 63. */
        frame[57] = 9;
        frame[58] = 0;
        frame[59] = 2;
        frame[60] = 0;
        frame[61] = 0xAA;
        frame[62] = 0xBB;
        frame[8] = 51;
        frame[9] = 0;
        rm_hs_host_receive(&h, PEER2_IP, frame, 63);
    }
    CHECK_EQ(rm_hs_host_peer_count(&h), 2);
    CHECK_EQ(rm_hs_host_state(&h)->stats.hello_rx, 2);
    CHECK_EQ(log_has_count(&f, "peer 10.0.0.243 hello:"), 1);

    /* Malformed matrix. Each is a non-self datagram and spends one rate-limit token (burst 16 total). */
    {
        static const uint8_t junk[12] = {'R', 'M', 'H', 'S', 1, 1, 0, 0, 0, 0, 0, 0};
        uint8_t bad[RMHS_MAX_FRAME];
        int cases = 0;

        /* zero length */
        rm_hs_host_receive(&h, OTHER_IP, junk, 0);
        cases++;
        /* short (<12) */
        rm_hs_host_receive(&h, OTHER_IP, junk, 5);
        cases++;
        /* bad magic */
        memcpy(bad, junk, 12);
        bad[0] = 'X';
        rm_hs_host_receive(&h, OTHER_IP, bad, 12);
        cases++;
        /* bad version */
        memcpy(bad, junk, 12);
        bad[4] = 2;
        rm_hs_host_receive(&h, OTHER_IP, bad, 12);
        cases++;
        /* unknown type 9 (rejected by the core as malformed) */
        memcpy(bad, junk, 12);
        bad[5] = 9;
        rm_hs_host_receive(&h, OTHER_IP, bad, 12);
        cases++;
        /* reserved header flag bit set */
        memcpy(bad, junk, 12);
        bad[6] = 2;
        rm_hs_host_receive(&h, OTHER_IP, bad, 12);
        cases++;
        /* reserved header word nonzero */
        memcpy(bad, junk, 12);
        bad[10] = 1;
        rm_hs_host_receive(&h, OTHER_IP, bad, 12);
        cases++;
        /* payload_len mismatch (declares 40, frame is 12) */
        memcpy(bad, junk, 12);
        bad[8] = 40;
        rm_hs_host_receive(&h, OTHER_IP, bad, 12);
        cases++;
        /* truncated HELLO: header ok (payload_len 10), decode fails (< 40) */
        memcpy(bad, junk, 12);
        bad[8] = 10;
        memset(bad + 12, 0, 10);
        rm_hs_host_receive(&h, OTHER_IP, bad, 22);
        cases++;
        /* oversized datagram (> 1024) with a zero payload_len header: len mismatch */
        memset(over, 0, sizeof over);
        memcpy(over, junk, 12);
        rm_hs_host_receive(&h, OTHER_IP, over, sizeof over);
        cases++;
        /* oversized payload_len (> 1012) in the header */
        memcpy(bad, junk, 12);
        bad[8] = 0xFF;
        bad[9] = 0x03;
        rm_hs_host_receive(&h, OTHER_IP, bad, 12);
        cases++;

        malformed_cases = cases;
        CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_malformed, cases);
        {
            RmHsHostStats st;
            rm_hs_host_stats(&h, &st);
            CHECK_U64(st.drops, (unsigned)cases);
            CHECK_U64(st.malformed, (unsigned)cases);
            CHECK_U64(st.hello_rx, 2);
        }
        /* Bad packets never touch the peer table. */
        CHECK_EQ(rm_hs_host_peer_count(&h), 2);
        f.now_ms = 200;
        CHECK(report_has(&h, "\"ip\":\"10.0.0.242\""));
        CHECK(report_has(&h, "\"ip\":\"10.0.0.243\""));
        /* Drop log is emitted once (rate-limited) and names malformed. */
        CHECK_EQ(log_has_count(&f, "inbound datagram dropped (malformed)"), 1);
    }

    /* A valid QUERY is decoded by the core (query_rx) and answered cleanly without touching peers or drops. */
    {
        RmHsQuery q;
        RmHsAnswer ans;
        RmHsHostStats st;
        uint8_t qf[RMHS_MAX_FRAME];
        int qn;
        memset(&q, 0, sizeof q);
        q.request_id = 0x12345678u;
        q.mode = RMHS_MODE_JOIN;
        q.flags = 0;
        q.dep_count = 0;
        qn = rm_hs_encode_query(qf, sizeof qf, &q);
        CHECK(qn > 0);
        rm_hs_host_receive(&h, OTHER_IP, qf, (size_t)qn);
        CHECK_EQ(rm_hs_host_state(&h)->stats.query_rx, 1);
        CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_malformed, malformed_cases);
        CHECK_EQ(f.send_calls, 2); /* initial HELLO + 1 ANSWER */
        CHECK_EQ(rm_hs_decode_answer(f.frames[f.frame_count - 1], f.frame_lens[f.frame_count - 1], &ans), 0);
        CHECK_EQ(ans.request_id, 0x12345678u);
        CHECK_EQ(ans.result_count, 0);
        CHECK_EQ(ans.verdict, RMHS_OK);
        rm_hs_host_stats(&h, &st);
        CHECK_U64(st.answer_tx, 1);
        CHECK_EQ(rm_hs_host_peer_count(&h), 2);
        CHECK(log_has(&f, "query answered:"));
    }
    rm_hs_host_shutdown(&h);
}

/* ---- 9. inbound rate limit: burst 16, 8/s, self/disabled do not spend tokens ---------------------------- */

static void test_rate_limit(void) {
    Fake f;
    RmHsHost h;
    uint8_t junk[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    puts("== inbound rate limit: burst 16, 8/s refill, malformed consumes, self does not ==");
    host_setup(&f, &h);
    f.now_ms = 0;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 1);

    /* 16 malformed datagrams at t=0: all parsed/counted as malformed, tokens exhausted. */
    for (int i = 0; i < 16; i++) rm_hs_host_receive(&h, OTHER_IP, junk, sizeof junk);
    CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_malformed, 16);
    CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_rate_limit, 0);
    CHECK_EQ(log_has_count(&f, "inbound datagram dropped (malformed)"), 1); /* rate-limited log */

    /* 17th at t=0: rate-limited before parsing (malformed stays 16). */
    rm_hs_host_receive(&h, OTHER_IP, junk, sizeof junk);
    CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_malformed, 16);
    CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_rate_limit, 1);

    /* 124 ms later: still no refill (124 * 8 / 1000 == 0). */
    f.now_ms = 124;
    rm_hs_host_receive(&h, OTHER_IP, junk, sizeof junk);
    CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_malformed, 16);
    CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_rate_limit, 2);

    /* 125 ms: one token refilled -> one malformed accepted, next one limited again. */
    f.now_ms = 125;
    rm_hs_host_receive(&h, OTHER_IP, junk, sizeof junk);
    CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_malformed, 17);
    CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_rate_limit, 2);
    rm_hs_host_receive(&h, OTHER_IP, junk, sizeof junk);
    CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_malformed, 17);
    CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_rate_limit, 3);

    /* Self loopback does not spend a token (and is dropped as self before parsing). */
    rm_hs_host_receive(&h, LOCAL_IP, junk, sizeof junk);
    CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_self, 1);
    CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_rate_limit, 3);

    /* At t=5000 the bucket has refilled (>=16 tokens) and the drop log clock elapsed: accepted as malformed and
     * logged again. */
    f.now_ms = 5000;
    rm_hs_host_receive(&h, OTHER_IP, junk, sizeof junk);
    CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_malformed, 18);
    CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_rate_limit, 3);
    CHECK_EQ(log_has_count(&f, "inbound datagram dropped (malformed)"), 2);

    /* Full burst recovers after 2 s (16 tokens at 8/s); 16 accepted malformed then the 17th is limited again. */
    {
        uint32_t before_mal = rm_hs_host_state(&h)->stats.dropped_malformed;
        uint32_t before_rl = rm_hs_host_state(&h)->stats.dropped_rate_limit;
        f.now_ms = 7000;
        for (int i = 0; i < 16; i++) rm_hs_host_receive(&h, OTHER_IP, junk, sizeof junk);
        CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_malformed, before_mal + 16);
        CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_rate_limit, before_rl);
        rm_hs_host_receive(&h, OTHER_IP, junk, sizeof junk);
        CHECK_EQ(rm_hs_host_state(&h)->stats.dropped_rate_limit, before_rl + 1);
    }
    {
        RmHsHostStats st;
        rm_hs_host_stats(&h, &st);
        CHECK_U64(st.hello_tx, 1);
        CHECK_U64(st.hello_rx, 0);
        CHECK_U64(st.malformed, 34); /* 16 at t=0 + 1 at t=125 + 1 at t=5000 + 16 at t=7000 */
        CHECK_U64(st.drops, 39);     /* 34 malformed + 4 rate-limited + 1 self */
        CHECK_U64(st.dropped_offline, 0);
    }
    rm_hs_host_shutdown(&h);
}

/* ---- 10. send failure: no crash, immediate retry, rate-limited log, snapshot kept ---------------------- */

static void test_send_failure(void) {
    Fake f;
    RmHsHost h;
    RmHsHello hh;
    puts("== send failure: retry next tick, rate-limited log, retry change immediately ==");
    host_setup(&f, &h);
    f.send_ok = false;
    f.now_ms = 0;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.send_calls, 1);
    CHECK_EQ(f.send_ok_calls, 0);
    CHECK_EQ(f.log_count, 1);
    CHECK(log_has(&f, "hello send failed; will retry"));
    {
        RmHsHostStats st;
        rm_hs_host_stats(&h, &st);
        CHECK_U64(st.hello_tx, 0);
        CHECK_U64(st.send_fail, 1);
    }
    /* Next tick retries immediately; the log stays throttled for 5 s. */
    f.now_ms = 1;
    rm_hs_host_tick(&h);
    f.now_ms = 100;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.send_calls, 3);
    CHECK_EQ(f.log_count, 1);
    CHECK_EQ(f.send_ok_calls, 0);
    /* At exactly 5000 ms the failure log is due again. */
    f.now_ms = 5000;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.send_calls, 4);
    CHECK_EQ(f.log_count, 2);
    CHECK_EQ(log_has_count(&f, "hello send failed; will retry"), 2);

    /* Transport recovers: next tick sends; first successful HELLO logs once. */
    f.send_ok = true;
    f.now_ms = 5001;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 1);
    CHECK_EQ(f.log_count, 3);
    CHECK(log_has(&f, "hello sent:"));
    CHECK_EQ(decode_last_frame(&f, &hh), 0);
    CHECK_U64(hh.mapping_version, 7);
    {
        RmHsHostStats st;
        rm_hs_host_stats(&h, &st);
        CHECK_U64(st.hello_tx, 1);
        CHECK_U64(st.send_fail, 4);
    }
    f.now_ms = 5002;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 1); /* established: normal 2 s cadence from 5001 */

    /* A change whose send fails is retried on the very next tick, not after the keepalive interval. */
    f.now_ms = 5100;
    f.send_ok = false;
    f.mapping_version = 8;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.send_calls, 6); /* 4 earlier + 5001 + 5100 */
    CHECK_EQ(f.frame_count, 1);
    CHECK_EQ(log_has_count(&f, "hello send failed; will retry"), 2); /* throttled (last at 5000) */
    f.now_ms = 5101;
    f.send_ok = true;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 2);
    CHECK_EQ(decode_last_frame(&f, &hh), 0);
    CHECK_U64(hh.mapping_version, 8);
    CHECK_EQ(f.frame_count, 2);
    rm_hs_host_shutdown(&h);
}

/* ---- 11. own-ip change online, offline clears peers, re-online sends immediately ------------------------ */

static void test_ip_change_and_offline_clear(void) {
    Fake f;
    RmHsHost h;
    uint8_t dig1[16], dig2[16];
    RmHsHello hh;
    puts("== own-ip change clears peers + immediate HELLO; offline clears peers; re-online sends at once ==");
    host_setup(&f, &h);
    fill_digest(dig1, 0x10);
    fill_digest(dig2, 0x20);
    f.now_ms = 1000;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 1);
    CHECK(deliver_peer(&h, &f, PEER_IP, PEER_INST, PEER_IP, 7, dig1, RMHS_LAG_ON) > 0);
    CHECK(deliver_peer(&h, &f, PEER2_IP, PEER2_INST, PEER2_IP, 7, dig2, RMHS_LAG_ON) > 0);
    CHECK_EQ(rm_hs_host_peer_count(&h), 2);

    /* Own ip changes while online: peers from the old virtual network are dropped and HELLO goes out immediately. */
    f.own_ip = 0x0A0000F8u; /* 10.0.0.248 */
    f.now_ms = 1100;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 2);
    CHECK_EQ(decode_last_frame(&f, &hh), 0);
    CHECK_EQ(hh.ip, 0x0A0000F8u);
    CHECK_EQ(rm_hs_host_peer_count(&h), 0);
    CHECK_EQ(rm_hs_host_state(&h)->stats.peers_expired, 0); /* explicit clear, not expiry */
    CHECK(report_has(&h, "\"peers\":[]"));

    /* Peer arrives on the new network, then the network goes down: no send, peers cleared, one log line. */
    CHECK(deliver_peer(&h, &f, PEER_IP, PEER_INST, PEER_IP, 7, dig1, RMHS_LAG_ON) > 0);
    CHECK_EQ(rm_hs_host_peer_count(&h), 1);
    f.net_up = false;
    f.own_ip = 0;
    f.now_ms = 1200;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 2);
    CHECK_EQ(rm_hs_host_peer_count(&h), 0);
    CHECK_EQ(log_has_count(&f, "network down: paused (no HELLO sent)"), 1);
    f.now_ms = 1300;
    rm_hs_host_tick(&h);
    CHECK_EQ(log_has_count(&f, "network down: paused (no HELLO sent)"), 1); /* edge-triggered once */
    /* Receive while offline: dropped without adding a peer even if it were fresh. */
    CHECK(deliver_peer(&h, &f, PEER2_IP, PEER2_INST, PEER2_IP, 7, dig2, RMHS_LAG_ON) > 0);
    CHECK_EQ(rm_hs_host_peer_count(&h), 0);

    /* Back online (same ip as before the outage): sends immediately despite the recent last send. */
    f.net_up = true;
    f.own_ip = 0x0A0000F8u;
    f.now_ms = 1350;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 3);
    CHECK_EQ(decode_last_frame(&f, &hh), 0);
    CHECK_EQ(hh.ip, 0x0A0000F8u);
    f.now_ms = 1351;
    rm_hs_host_tick(&h);
    f.now_ms = 3349;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 3);
    f.now_ms = 3350;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 4);
    {
        RmHsHostStats st;
        rm_hs_host_stats(&h, &st);
        CHECK_U64(st.hello_tx, 4);
        CHECK_U64(st.dropped_offline, 1);
    }
    rm_hs_host_shutdown(&h);
}

/* ---- 12. full peer table: 4 peers, oldest evicted ------------------------------------------------------ */

static void test_peer_eviction(void) {
    Fake f;
    RmHsHost h;
    uint8_t dig[16];
    char buf[RM_HS_HOST_REPORT_MAX + 64];
    static const uint32_t ips[5] = {PEER_IP, PEER2_IP, PEER3_IP, PEER4_IP, PEER5_IP};
    static const uint64_t insts[5] = {PEER_INST, PEER2_INST, PEER3_INST, PEER4_INST, PEER5_INST};
    puts("== peer table full: 5th distinct peer evicts the oldest slot ==");
    host_setup(&f, &h);
    f.now_ms = 0;
    rm_hs_host_tick(&h);
    fill_digest(dig, 0x10);
    for (int i = 0; i < 5; i++) {
        f.now_ms = 100 + (uint64_t)i * 10u;
        CHECK(deliver_peer(&h, &f, ips[i], insts[i], ips[i], (uint32_t)(i + 1), dig, RMHS_LAG_ON) > 0);
    }
    CHECK_EQ(rm_hs_host_peer_count(&h), 4);
    CHECK_EQ(rm_hs_host_state(&h)->stats.peers_evicted, 1);
    CHECK_EQ(rm_hs_host_state(&h)->stats.hello_rx, 5);
    f.now_ms = 200;
    CHECK(format_report(&h, buf, sizeof buf) > 0);
    CHECK(strstr(buf, "\"ip\":\"10.0.0.242\"") == NULL); /* oldest (.242) evicted */
    CHECK(strstr(buf, "\"ip\":\"10.0.0.243\"") != NULL);
    CHECK(strstr(buf, "\"ip\":\"10.0.0.244\"") != NULL);
    CHECK(strstr(buf, "\"ip\":\"10.0.0.245\"") != NULL);
    CHECK(strstr(buf, "\"ip\":\"10.0.0.246\"") != NULL);
    rm_hs_host_shutdown(&h);
}

/* ---- 13. report binding / nullability / measurement --------------------------------------------------- */

static void test_report_binding_and_null(void) {
    Fake f;
    RmHsHost h;
    char buf[256];
    char want[256];
    size_t n;
    puts("== report binding: unbound/NULL/uninitialised -> null; bound host + lock callbacks; shutdown -> null ==");
    rm_hs_host_report_bind(NULL, NULL, NULL, NULL);
    CHECK_EQ(rm_hs_host_report_json(buf, sizeof buf), 4);
    CHECK_STR(buf, "null");
    CHECK_EQ(rm_hs_host_report_json(NULL, 0), 4);
    {
        char small[2];
        CHECK_EQ(rm_hs_host_report_json(small, sizeof small), 4);
        CHECK_STR(small, "n");
    }

    /* Explicit formatter: NULL, zeroed host, shut-down host -> null. */
    CHECK_EQ(format_report(NULL, buf, sizeof buf), 4);
    CHECK_STR(buf, "null");
    memset(&h, 0, sizeof h);
    CHECK_EQ(format_report(&h, buf, sizeof buf), 4);
    CHECK_STR(buf, "null");
    CHECK(!rm_hs_host_initialized(&h));
    CHECK(!rm_hs_host_enabled(&h));
    CHECK_EQ(rm_hs_host_peer_count(&h), 0);
    CHECK_U64(rm_hs_host_instance(&h), 0);
    {
        RmHsHostStats st;
        memset(&st, 0x5a, sizeof st);
        rm_hs_host_stats(&h, &st);
        CHECK_U64(st.hello_tx, 0);
        CHECK_U64(st.drops, 0);
        CHECK_U64(st.send_fail, 0);
    }
    CHECK(rm_hs_host_state(NULL) == NULL);

    /* No ops/init validation. */
    {
        RmHsHostConfig cfg;
        memset(&cfg, 0, sizeof cfg);
        cfg.content_fmt = 1;
        cfg.wid_ver = 2;
        cfg.save_ver = 3;
        cfg.icon_bits = 8;
        fake_init(&f);
        CHECK_EQ(rm_hs_host_init(NULL, &OPS, &f, &cfg), RMHS_ERR_ARG);
        CHECK_EQ(rm_hs_host_init(&h, NULL, &f, &cfg), RMHS_ERR_ARG);
        CHECK_EQ(rm_hs_host_init(&h, &OPS, &f, NULL), RMHS_ERR_ARG);
        {
            RmHsHostOps ops = OPS;
            ops.net_up = NULL;
            CHECK_EQ(rm_hs_host_init(&h, &ops, &f, &cfg), RMHS_ERR_ARG);
            ops = OPS;
            ops.own_ip = NULL;
            CHECK_EQ(rm_hs_host_init(&h, &ops, &f, &cfg), RMHS_ERR_ARG);
            ops = OPS;
            ops.now_ms = NULL;
            CHECK_EQ(rm_hs_host_init(&h, &ops, &f, &cfg), RMHS_ERR_ARG);
            ops = OPS;
            ops.send_broadcast = NULL;
            CHECK_EQ(rm_hs_host_init(&h, &ops, &f, &cfg), RMHS_ERR_ARG);
        }
        /* Invalid formats rejected at init. */
        cfg.content_fmt = 0;
        CHECK_EQ(rm_hs_host_init(&h, &OPS, &f, &cfg), RMHS_ERR_ARG);
        cfg.content_fmt = 1;
        cfg.wid_ver = 4;
        CHECK_EQ(rm_hs_host_init(&h, &OPS, &f, &cfg), RMHS_ERR_ARG);
        cfg.wid_ver = 2;
        cfg.save_ver = 0;
        CHECK_EQ(rm_hs_host_init(&h, &OPS, &f, &cfg), RMHS_ERR_ARG);
        cfg.save_ver = 3;
        cfg.icon_bits = 0;
        CHECK_EQ(rm_hs_host_init(&h, &OPS, &f, &cfg), RMHS_ERR_ARG);
    }

    /* Optional callbacks: no identity/lag/log callbacks -> unavailable identity (0 + zero digest) and no lag TLV.
     * Instance 0 is normalised to 1. */
    {
        RmHsHost h2;
        RmHsHostConfig cfg;
        RmHsHostOps ops = OPS;
        Fake f2;
        RmHsHello hh;
        memset(&cfg, 0, sizeof cfg);
        cfg.env_value = "1";
        cfg.instance = 0;
        cfg.abi_actual = 18;
        cfg.abi_min = 13;
        cfg.abi_max = 18;
        cfg.content_fmt = 1;
        cfg.wid_ver = 2;
        cfg.save_ver = 3;
        cfg.icon_bits = 8;
        ops.log = NULL;
        ops.identity = NULL;
        ops.lag_comp = NULL;
        fake_init(&f2);
        CHECK_EQ(rm_hs_host_init(&h2, &ops, &f2, &cfg), 0);
        CHECK_U64(rm_hs_host_instance(&h2), 1);
        rm_hs_host_tick(&h2);
        CHECK_EQ(f2.frame_count, 1);
        CHECK_EQ(f2.frame_lens[0], 52); /* unknown lag -> no TLV */
        CHECK_EQ(decode_last_frame(&f2, &hh), 0);
        CHECK_U64(hh.instance, 1);
        CHECK_U64(hh.mapping_version, 0);
        for (int i = 0; i < 16; i++) CHECK_EQ(hh.mapping_digest[i], 0);
        CHECK_EQ(hh.lag_comp, RMHS_LAG_UNKNOWN);
        CHECK_EQ(f2.log_count, 0);
        rm_hs_host_shutdown(&h2);
    }

    /* Binding: lock/unlock wrap formatting; bound host emits the object; unbinding gives null again. */
    host_setup(&f, &h);
    f.now_ms = 10;
    rm_hs_host_tick(&h);
    rm_hs_host_report_bind(&h, fake_lock, fake_unlock, &f);
    n = rm_hs_host_report_json(buf, sizeof buf);
    CHECK_EQ(f.lock_calls, 1);
    CHECK_EQ(f.unlock_calls, 1);
    CHECK(f.lock_ctx_seen == &f);
    expected_report(want, sizeof want, true, LOCAL_INST, "", 1, 0, 0, 0);
    CHECK_STR(buf, want);
    CHECK_EQ(n, strlen(want));
    CHECK_EQ(rm_hs_host_report_json(NULL, 0), n);
    CHECK_EQ(f.lock_calls, 2);
    CHECK_EQ(f.unlock_calls, 2);

    /* Shutdown while still bound: the host is cleared, so the bound formatter now writes null. */
    rm_hs_host_shutdown(&h);
    CHECK_EQ(rm_hs_host_report_json(buf, sizeof buf), 4);
    CHECK_STR(buf, "null");
    rm_hs_host_report_bind(NULL, NULL, NULL, NULL);
    CHECK_EQ(rm_hs_host_report_json(buf, sizeof buf), 4);
    CHECK_STR(buf, "null");
}

/* ---- 14. writes/malformed never crash after shutdown; tick/receive no-ops on uninitialised host --------- */

static void test_noops_after_shutdown(void) {
    Fake f;
    RmHsHost h;
    uint8_t frame[RMHS_MAX_FRAME];
    RmHsHello hh;
    int n;
    puts("== uninitialised/shutdown host: tick/receive/set_formats are no-ops ==");
    fake_init(&f);
    memset(&h, 0, sizeof h);
    rm_hs_host_tick(&h);
    rm_hs_host_receive(&h, PEER_IP, (const uint8_t *)"garbage", 7);
    CHECK_EQ(f.send_calls, 0);
    CHECK_EQ(f.log_count, 0);
    CHECK_EQ(rm_hs_host_set_formats(&h, 1, 2, 3, 8), RMHS_ERR_ARG);
    CHECK_EQ(rm_hs_host_peer_count(&h), 0);
    rm_hs_host_shutdown(&h);
    rm_hs_host_shutdown(NULL);

    host_setup(&f, &h);
    f.now_ms = 0;
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 1);
    n = make_peer_frame(frame, sizeof frame, PEER_INST, PEER_IP, 7, f.mapping_digest, RMHS_LAG_ON);
    CHECK(n > 0);
    rm_hs_host_receive(&h, PEER_IP, frame, (size_t)n);
    CHECK_EQ(rm_hs_host_peer_count(&h), 1);
    rm_hs_host_shutdown(&h);
    CHECK(!rm_hs_host_initialized(&h));
    CHECK_EQ(rm_hs_host_peer_count(&h), 0);
    CHECK_EQ(decode_last_frame(&f, &hh), 0); /* (the HELLO captured before shutdown is still valid) */
    rm_hs_host_shutdown(&h);                /* idempotent */
}

/* ---- 16. Slice 2b: two-host QUERY/ANSWER + gate state machine (T2/T3/T4/T6/T7/T8/T9/T10/T11/T12/T13/T16) - */

typedef struct NodeEnv {
    uint64_t *clock_ms;
    bool net_up;
    uint32_t own_ip;
    uint32_t mapping_version;
    uint8_t mapping_digest[16];
    bool mapping_available;
    uint8_t lag_comp;
    RmHsProvider provs[8];
    size_t prov_count;
    bool has_quest_online;
    uint32_t quest_online_id;
    RmHsOnline quest_online;
    uint32_t part_ips[RMHS_MAX_PEERS];
    size_t part_count;
    /* back-to-back delivery bus */
    RmHsHost *peers[3];
    uint32_t peer_ips[3];
    size_t peer_links;
    bool drop_tx;
    int unicast_calls;
} NodeEnv;

static bool n_net_up(void *c) { return ((NodeEnv *)c)->net_up; }
static uint32_t n_own_ip(void *c) { return ((NodeEnv *)c)->own_ip; }
static uint64_t n_now_ms(void *c) { return *((NodeEnv *)c)->clock_ms; }
static void n_identity(void *c, uint32_t *v, uint8_t d[16], bool *av) {
    NodeEnv *e = (NodeEnv *)c;
    *v = e->mapping_version;
    memcpy(d, e->mapping_digest, 16);
    *av = e->mapping_available;
}
static uint8_t n_lag(void *c) { return ((NodeEnv *)c)->lag_comp; }
static size_t n_provs(void *c, RmHsProvider *out, size_t cap) {
    NodeEnv *e = (NodeEnv *)c;
    size_t n = e->prov_count < cap ? e->prov_count : cap;
    if (n) memcpy(out, e->provs, n * sizeof *out);
    return n;
}
static bool n_qonline(void *c, uint32_t qid, RmHsOnline *out) {
    NodeEnv *e = (NodeEnv *)c;
    if (!e->has_quest_online || e->quest_online_id != qid) return false;
    *out = e->quest_online;
    return true;
}
static size_t n_parts(void *c, uint32_t *out, size_t cap) {
    NodeEnv *e = (NodeEnv *)c;
    size_t n = e->part_count < cap ? e->part_count : cap;
    if (n) memcpy(out, e->part_ips, n * sizeof *out);
    return n;
}
static bool n_bcast(void *c, const uint8_t *frame, size_t len) {
    NodeEnv *e = (NodeEnv *)c;
    if (e->drop_tx) return true;
    for (size_t i = 0; i < e->peer_links; i++)
        if (e->peers[i]) rm_hs_host_receive(e->peers[i], e->own_ip, frame, len);
    return true;
}
static bool n_ucast(void *c, uint32_t to_ip, const uint8_t *frame, size_t len) {
    NodeEnv *e = (NodeEnv *)c;
    e->unicast_calls++;
    if (e->drop_tx) return true;
    for (size_t i = 0; i < e->peer_links; i++)
        if (e->peers[i] && e->peer_ips[i] == to_ip) rm_hs_host_receive(e->peers[i], e->own_ip, frame, len);
    return true;
}

static const RmHsHostOps NODE_OPS = {n_net_up, n_own_ip, n_now_ms, n_bcast,   NULL,  n_identity,
                                     n_lag,    n_ucast,  n_provs,  n_qonline, n_parts};

static RmHsProvider mk_prov(uint8_t cat, uint8_t kind, uint32_t cid, uint32_t gid, uint32_t ver, const char *key,
                            const char *owner) {
    RmHsProvider p;
    memset(&p, 0, sizeof p);
    p.category = cat;
    p.kind = kind;
    p.status = RMHS_PROVIDER_ACTIVE;
    p.catalog_id = cid;
    p.guest_id = gid;
    p.version = ver;
    if (key) snprintf(p.key, sizeof p.key, "%s", key);
    if (owner) snprintf(p.owner, sizeof p.owner, "%s", owner);
    return p;
}

static void init_node(NodeEnv *e, RmHsHost *h, uint64_t *clk, uint32_t ip, uint64_t inst, const char *env_val) {
    RmHsHostConfig cfg;
    memset(e, 0, sizeof *e);
    e->clock_ms = clk;
    e->net_up = true;
    e->own_ip = ip;
    e->mapping_version = 1;
    fill_digest(e->mapping_digest, (uint8_t)(ip & 0xffu));
    e->mapping_available = true;
    e->lag_comp = RMHS_LAG_ON;
    memset(&cfg, 0, sizeof cfg);
    cfg.env_value = env_val;
    cfg.instance = inst;
    cfg.abi_actual = RM_HS_HOST_ABI_ACTUAL;
    cfg.abi_min = RM_HS_HOST_ABI_MIN;
    cfg.abi_max = RM_HS_HOST_ABI_MAX;
    cfg.content_fmt = 1;
    cfg.wid_ver = 2;
    cfg.save_ver = 3;
    cfg.icon_bits = 8;
    CHECK_EQ(rm_hs_host_init(h, &NODE_OPS, e, &cfg), RMHS_ERR_OK);
}

static void test_gate_and_query_answer(void) {
    uint64_t clk = 0;
    NodeEnv ea, eb, ec;
    RmHsHost ha, hb, hc;
    RmHsTaskInfo task;
    RmHsGateResult gr;
    char rep[RM_HS_HOST_REPORT_MAX];

    puts("== Slice 2b: two-host & 3-peer QUERY/ANSWER gate (T2-T16, NEED_RESOLVED, report) ==");

    init_node(&ea, &ha, &clk, LOCAL_IP, 0xA001, NULL);
    init_node(&eb, &hb, &clk, PEER_IP, 0xB002, NULL);
    ea.peers[0] = &hb;
    ea.peer_ips[0] = PEER_IP;
    ea.peer_links = 1;
    ea.part_ips[0] = PEER_IP;
    ea.part_count = 1;
    eb.peers[0] = &ha;
    eb.peer_ips[0] = LOCAL_IP;
    eb.peer_links = 1;
    eb.part_ips[0] = LOCAL_IP;
    eb.part_count = 1;

    /* T12: offline/solo (0 participants) -> immediate OK, zero packets */
    ea.net_up = false;
    memset(&task, 0, sizeof task);
    task.quest_id = 10101;
    CHECK_EQ(rm_hs_host_gate_begin(&ha, RMHS_MODE_DEPART, &task, 0), RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_poll(&ha, &gr), RMHS_GATE_DONE);
    CHECK_EQ(gr.verdict, RMHS_OK);
    CHECK_EQ(gr.peer_count, 0);
    CHECK_EQ(ea.unicast_calls, 0);
    ea.net_up = true;

    /* Exchange HELLOs at t=100 */
    clk = 100;
    rm_hs_host_tick(&ha);
    rm_hs_host_tick(&hb);
    CHECK_EQ(rm_hs_host_peer_count(&ha), 1);
    CHECK_EQ(rm_hs_host_peer_count(&hb), 1);

    /* T4/T9: matching keyed quest + map (different numeric catalog id + different mapping digest) -> OK + ADVISORY */
    CHECK_EQ(rm_hs_online_parse(
                 "{\"online\":{\"guest_id\":10000101,\"version\":2,"
                 "\"requires\":[{\"category\":\"map\",\"key\":\"akumi/map/bird\",\"guest_id\":78,\"version\":2}]}}",
                 &ea.quest_online),
             RMHS_ERR_OK);
    ea.has_quest_online = true;
    ea.quest_online_id = 10000101;
    ea.provs[0] = mk_prov(RMHS_CAT_QUEST, RMHS_KIND_QUEST, 0x100, 10000101, 2, "akumi/quest/q1", "akumi");
    ea.provs[1] = mk_prov(RMHS_CAT_MAP, RMHS_KIND_MAP, 0x200, 78, 2, "akumi/map/bird", "akumi");
    ea.prov_count = 2;
    eb.provs[0] = mk_prov(RMHS_CAT_QUEST, RMHS_KIND_QUEST, 0x150, 10000101, 2, "akumi/quest/q1", "akumi");
    eb.provs[1] = mk_prov(RMHS_CAT_MAP, RMHS_KIND_MAP, 0x250, 91, 2, "akumi/map/bird", "akumi");
    eb.prov_count = 2;

    memset(&task, 0, sizeof task);
    task.quest_id = 10000101;
    CHECK_EQ(rm_hs_host_gate_begin(&ha, RMHS_MODE_DEPART, &task, 0), RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_poll(&ha, &gr), RMHS_GATE_DONE);
    CHECK_EQ(gr.verdict, RMHS_OK);
    CHECK_EQ(gr.peer_count, 1);
    CHECK(!gr.timed_out);
    CHECK(strstr(gr.summary, "verdict=OK") != NULL);

    /* Report now includes last_gate object */
    CHECK(rm_hs_host_format_report_json(&ha, rep, sizeof rep) < sizeof rep);
    CHECK(strstr(rep, "\"last_gate\":{\"quest\":10000101,\"mode\":\"depart\",\"verdict\":\"OK\"") != NULL);

    /* Bidirectional self-check symmetry (issue #85, Akumi-xu):
     * case 0: both match -> OK
     * case 1: initiator A missing required keyed map, B matches -> BLOCK (self-blocked, missing)
     * case 2: A matches, peer B missing -> BLOCK (missing)
     * case 3: initiator A has same_id_diff_content map, B matches -> BLOCK (self-blocked, same_id_diff_content)
     * case 4: A matches, peer B has same_id_diff_content -> BLOCK (same_id_diff_content)
     * case 5: both missing -> BLOCK (self-blocked, missing) */
    {
        static NodeEnv sa, sb;
        static RmHsHost sx, sy;
        uint64_t st = 0;
        for (int i = 0; i < 6; i++) {
            RmHsGateResult sgr;
            st = 0;
            init_node(&sa, &sx, &st, LOCAL_IP, 0xA001, NULL);
            init_node(&sb, &sy, &st, PEER_IP, 0xB002, NULL);
            memcpy(sb.mapping_digest, sa.mapping_digest, 16);
            sa.peers[0] = &sy; sa.peer_ips[0] = sa.part_ips[0] = PEER_IP;
            sb.peers[0] = &sx; sb.peer_ips[0] = sb.part_ips[0] = LOCAL_IP;
            sa.peer_links = sb.peer_links = sa.part_count = sb.part_count = 1;
            sa.quest_online = sb.quest_online = ea.quest_online;
            sa.has_quest_online = sb.has_quest_online = true;
            sa.quest_online_id = sb.quest_online_id = task.quest_id;
            sa.provs[0] = sb.provs[0] = ea.provs[0];
            sa.provs[1] = sb.provs[1] = ea.provs[1];
            sa.prov_count = (i == 1 || i == 5) ? 1 : 2;
            sb.prov_count = (i == 2 || i == 5) ? 1 : 2;
            RmHsProvider mismatch = mk_prov(RMHS_CAT_MAP, RMHS_KIND_MAP, 0x200, 78, 2, "other/map/desert", "other");
            if (i == 3) sa.provs[1] = mismatch;
            if (i == 4) sb.provs[1] = mismatch;
            st = 100; rm_hs_host_tick(&sx); rm_hs_host_tick(&sy);
            CHECK_EQ(rm_hs_host_peer_count(&sx), 1);
            CHECK_EQ(rm_hs_host_peer_count(&sy), 1);
            CHECK_EQ(rm_hs_host_gate_begin(&sx, RMHS_MODE_DEPART, &task, 0), RMHS_ERR_OK);
            CHECK_EQ(rm_hs_host_gate_poll(&sx, &sgr), RMHS_GATE_DONE);
            CHECK(!sgr.timed_out);
            if (i == 0) {
                CHECK_EQ(sgr.verdict, RMHS_OK);
                CHECK(!sgr.self_blocked);
            } else {
                CHECK_EQ(sgr.verdict, RMHS_BLOCK);
                if (i == 1 || i == 3 || i == 5) {
                    CHECK(sgr.self_blocked);
                    CHECK(sgr.issue_count >= 1);
                    CHECK(sgr.issues[0].peer_ip == 0);
                } else {
                    CHECK(!sgr.self_blocked);
                }
            }
            rm_hs_host_shutdown(&sx);
            rm_hs_host_shutdown(&sy);
        }
    }

    /* T7: peer missing required map -> BLOCK(MISSING) */
    eb.prov_count = 1; /* drop map provider */
    CHECK_EQ(rm_hs_host_gate_begin(&ha, RMHS_MODE_DEPART, &task, 0), RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_poll(&ha, &gr), RMHS_GATE_DONE);
    CHECK_EQ(gr.verdict, RMHS_BLOCK);
    CHECK(strstr(gr.summary, "missing=map:akumi/map/bird") != NULL);

    /* T8: same numeric id, different key -> BLOCK(SAME_ID_DIFF_CONTENT) */
    eb.provs[1] = mk_prov(RMHS_CAT_MAP, RMHS_KIND_MAP, 0x250, 78, 2, "other/map/desert", "other");
    eb.prov_count = 2;
    CHECK_EQ(rm_hs_host_gate_begin(&ha, RMHS_MODE_DEPART, &task, 0), RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_poll(&ha, &gr), RMHS_GATE_DONE);
    CHECK_EQ(gr.verdict, RMHS_BLOCK);
    CHECK(strstr(gr.summary, "same_id_diff_content=map:akumi/map/bird") != NULL);

    /* T10: cosmetic missing -> DEGRADE(COSMETIC) */
    CHECK_EQ(rm_hs_online_parse(
                 "{\"online\":{\"guest_id\":10000101,\"version\":2,"
                 "\"requires\":[{\"category\":\"equipment\",\"key\":\"akumi/wpn/fx\",\"required\":false,\"cosmetic\":true}]}}",
                 &ea.quest_online),
             RMHS_ERR_OK);
    eb.prov_count = 1;
    CHECK_EQ(rm_hs_host_gate_begin(&ha, RMHS_MODE_DEPART, &task, 0), RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_poll(&ha, &gr), RMHS_GATE_DONE);
    CHECK_EQ(gr.verdict, RMHS_DEGRADE);
    CHECK(strstr(gr.summary, "cosmetic=equipment:akumi/wpn/fx") != NULL);

    /* T11: both LagCompensation off on hit_settlement quest -> DEGRADE(ADVISORY) */
    ea.lag_comp = RMHS_LAG_OFF;
    eb.lag_comp = RMHS_LAG_OFF;
    clk = 200;
    rm_hs_host_tick(&ha);
    rm_hs_host_tick(&hb);
    CHECK_EQ(rm_hs_online_parse("{\"online\":{\"guest_id\":10000101,\"version\":2,\"hit_settlement\":true}}",
                                &ea.quest_online),
             RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_begin(&ha, RMHS_MODE_DEPART, &task, 0), RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_poll(&ha, &gr), RMHS_GATE_DONE);
    CHECK_EQ(gr.verdict, RMHS_DEGRADE);
    CHECK(strstr(gr.summary, "advisory") != NULL);
    ea.lag_comp = RMHS_LAG_ON;
    eb.lag_comp = RMHS_LAG_ON;
    clk = 300;
    rm_hs_host_tick(&ha);
    rm_hs_host_tick(&hb);

    /* T6 / self-block: quest requires format v2 while local HELLO is v1 -> immediate BLOCK(FORMAT_UNSUPPORTED) */
    CHECK_EQ(rm_hs_online_parse(
                 "{\"online\":{\"guest_id\":10000101,\"version\":2,\"formats\":{\"content_v2\":true}}}",
                 &ea.quest_online),
             RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_begin(&ha, RMHS_MODE_DEPART, &task, 0), RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_poll(&ha, &gr), RMHS_GATE_DONE);
    CHECK_EQ(gr.verdict, RMHS_BLOCK);
    CHECK(gr.self_blocked);
    CHECK(strstr(gr.summary, "format_unsupported") != NULL);

    /* T2 / T3: unresponsive peer -> retry at 750 ms, timeout at 1500 ms -> legacy v1 OK+ADVISORY */
    CHECK_EQ(rm_hs_online_parse("{\"online\":{\"guest_id\":10000101,\"version\":2}}", &ea.quest_online), RMHS_ERR_OK);
    ea.drop_tx = true;
    clk = 1000;
    CHECK_EQ(rm_hs_host_gate_begin(&ha, RMHS_MODE_DEPART, &task, 0), RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_poll(&ha, &gr), RMHS_GATE_PENDING);
    {
        RmHsHostStats st0, st1;
        rm_hs_host_stats(&ha, &st0);
        clk = 1750;
        rm_hs_host_tick(&ha);
        CHECK_EQ(rm_hs_host_gate_poll(&ha, &gr), RMHS_GATE_PENDING);
        rm_hs_host_stats(&ha, &st1);
        CHECK_U64(st1.query_tx, st0.query_tx + 1); /* retried once at 750 ms */
    }
    clk = 2500;
    rm_hs_host_tick(&ha);
    CHECK_EQ(rm_hs_host_gate_poll(&ha, &gr), RMHS_GATE_DONE);
    CHECK(gr.timed_out);
    CHECK_EQ(gr.verdict, RMHS_OK);
    CHECK(strstr(gr.summary, "advisory") != NULL);
    ea.drop_tx = false;

    /* Join NEED_RESOLVED: joiner B only knows quest_id; host A backfills required map -> B self-checks missing -> BLOCK */
    CHECK_EQ(rm_hs_online_parse(
                 "{\"online\":{\"guest_id\":10000101,\"version\":2,"
                 "\"requires\":[{\"category\":\"map\",\"key\":\"akumi/map/bird\",\"guest_id\":78,\"version\":2}]}}",
                 &ea.quest_online),
             RMHS_ERR_OK);
    eb.prov_count = 1; /* B has quest, lacks map */
    clk = 2600;
    rm_hs_host_tick(&ha);
    rm_hs_host_tick(&hb);
    CHECK_EQ(rm_hs_host_gate_begin(&hb, RMHS_MODE_MIDJOIN, &task, LOCAL_IP), RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_poll(&hb, &gr), RMHS_GATE_DONE);
    CHECK_EQ(gr.verdict, RMHS_BLOCK);
    CHECK(strstr(gr.summary, "missing=map:akumi/map/bird") != NULL);

    /* T13: 3-peer aggregation (A queries B + C: B has map, C lacks map -> BLOCK) */
    init_node(&ec, &hc, &clk, PEER2_IP, 0xC003, NULL);
    ea.peers[1] = &hc;
    ea.peer_ips[1] = PEER2_IP;
    ea.peer_links = 2;
    ea.part_ips[1] = PEER2_IP;
    ea.part_count = 2;
    ec.peers[0] = &ha;
    ec.peer_ips[0] = LOCAL_IP;
    ec.peer_links = 1;
    eb.provs[1] = mk_prov(RMHS_CAT_MAP, RMHS_KIND_MAP, 0x250, 78, 2, "akumi/map/bird", "akumi");
    eb.prov_count = 2;
    ec.provs[0] = mk_prov(RMHS_CAT_QUEST, RMHS_KIND_QUEST, 0x160, 10000101, 2, "akumi/quest/q1", "akumi");
    ec.prov_count = 1; /* C lacks map */
    clk = 2700;
    rm_hs_host_tick(&ha);
    rm_hs_host_tick(&hb);
    rm_hs_host_tick(&hc);
    CHECK_EQ(rm_hs_host_gate_begin(&ha, RMHS_MODE_DEPART, &task, 0), RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_poll(&ha, &gr), RMHS_GATE_DONE);
    CHECK_EQ(gr.peer_count, 2);
    CHECK_EQ(gr.verdict, RMHS_BLOCK);
    CHECK(strstr(gr.summary, "peers=2") != NULL);
    CHECK(strstr(gr.summary, "missing=map:akumi/map/bird") != NULL);

    /* T16: disabled switch -> immediate legacy (v1 OK+ADVISORY, v2 BLOCK+NO_HANDSHAKE; 0 packets) */
    {
        NodeEnv ed;
        RmHsHost hd;
        init_node(&ed, &hd, &clk, PEER3_IP, 0xD004, "0");
        ed.part_ips[0] = PEER_IP;
        ed.part_count = 1;
        CHECK_EQ(rm_hs_host_gate_begin(&hd, RMHS_MODE_DEPART, &task, 0), RMHS_ERR_OK);
        CHECK_EQ(rm_hs_host_gate_poll(&hd, &gr), RMHS_GATE_DONE);
        CHECK_EQ(gr.verdict, RMHS_OK);
        CHECK(strstr(gr.summary, "advisory") != NULL);
        CHECK_EQ(ed.unicast_calls, 0);

        CHECK_EQ(rm_hs_online_parse(
                     "{\"online\":{\"guest_id\":10000101,\"version\":2,\"formats\":{\"content_v2\":true}}}",
                     &ed.quest_online),
                 RMHS_ERR_OK);
        ed.has_quest_online = true;
        ed.quest_online_id = 10000101;
        CHECK_EQ(rm_hs_host_gate_begin(&hd, RMHS_MODE_DEPART, &task, 0), RMHS_ERR_OK);
        CHECK_EQ(rm_hs_host_gate_poll(&hd, &gr), RMHS_GATE_DONE);
        CHECK_EQ(gr.verdict, RMHS_BLOCK);
        CHECK(strstr(gr.summary, "no_handshake") != NULL);
        rm_hs_host_shutdown(&hd);
    }

    rm_hs_host_shutdown(&ha);
    rm_hs_host_shutdown(&hb);
    rm_hs_host_shutdown(&hc);
}

/* ---- 17. W2 detail log: opt-in switch, per-event lines, no lines when off, redaction-safe fields ----------- */

static void test_detail_log(void) {
    Fake f, fr, f2;
    RmHsHost h, hr, h2;
    uint8_t frame[RMHS_MAX_FRAME], pdig[16];
    RmHsTaskInfo task;
    RmHsGateResult gr;
    int n;

    puts("== W2 detail log: opt-in MHGU_RM_HANDSHAKE_LOG model, tx/rx/gate/drop lines, off by default ==");
    fill_digest(pdig, 0x20);

    /* Default (cfg zero-initialised / detail_log=false): no "detail:" lines at all. */
    fake_init(&f);
    CHECK_EQ(host_init(&f, &h, "1", LOCAL_INST), 0);
    rm_hs_host_tick(&h);
    CHECK_EQ(f.frame_count, 1);
    n = make_peer_frame(frame, sizeof frame, PEER_INST, PEER_IP, 7, pdig, RMHS_LAG_ON);
    CHECK(n > 0);
    rm_hs_host_receive(&h, PEER_IP, frame, (size_t)n);
    rm_hs_host_receive(&h, PEER_IP, (const uint8_t *)"bad", 3);
    CHECK_EQ(log_has(&f, "detail:"), 0);
    CHECK(!log_has(&f, "detail:"));
    rm_hs_host_shutdown(&h);

    /* Enabled: HELLO tx (first / periodic), rx (new / duplicate / updated), self drop suppressed, malformed drop. */
    fake_init(&f);
    CHECK_EQ(host_init_detail(&f, &h, LOCAL_INST, true), 0);
    rm_hs_host_tick(&h);
    CHECK(log_has(&f, "detail: tx=hello reason=first ip=10.0.0.241 instance=0x1111111111111111"));
    CHECK(log_has(&f, "abi=18/13/18 formats=1/2/3/8 lag=on"));
    f.now_ms = 2000;
    rm_hs_host_tick(&h);
    CHECK(log_has(&f, "detail: tx=hello reason=periodic"));
    CHECK_EQ(log_has_count(&f, "detail: tx=hello"), 2);

    CHECK(deliver_peer(&h, &f, PEER_IP, PEER_INST, PEER_IP, 7, pdig, RMHS_LAG_ON) > 0);
    CHECK(log_has(&f, "detail: rx=hello from=10.0.0.242 ip=10.0.0.242 instance=0x2222222222222222 duplicate=0 "
                      "updated=0"));
    CHECK(log_has(&f, "detail: rx=hello from=10.0.0.242 ip=10.0.0.242 instance=0x2222222222222222 duplicate=0 "
                      "updated=0 len="));
    /* duplicate HELLO: one detail line (duplicate=1) and still no second normal "peer ... hello" line */
    CHECK(deliver_peer(&h, &f, PEER_IP, PEER_INST, PEER_IP, 7, pdig, RMHS_LAG_ON) > 0);
    CHECK(log_has(&f, "detail: rx=hello from=10.0.0.242 ip=10.0.0.242 instance=0x2222222222222222 duplicate=1 "
                      "updated=0"));
    CHECK_EQ(log_has_count(&f, "peer 10.0.0.242 hello:"), 1);
    /* updated HELLO (lag off): detail updated=1 + normal "peer ... updated" line */
    CHECK(deliver_peer(&h, &f, PEER_IP, PEER_INST, PEER_IP, 7, pdig, RMHS_LAG_OFF) > 0);
    CHECK(log_has(&f, "detail: rx=hello from=10.0.0.242 ip=10.0.0.242 instance=0x2222222222222222 duplicate=0 "
                      "updated=1"));
    CHECK(log_has(&f, "detail: rx=hello from=10.0.0.242 ip=10.0.0.242 instance=0x2222222222222222 duplicate=0 "
                      "updated=1 len="));
    CHECK(log_has(&f, "lag=off"));
    CHECK_EQ(log_has_count(&f, "peer 10.0.0.242 updated:"), 1);

    /* self loopback (own instance + own ip) is dropped by the core but never logs a detail drop */
    n = make_peer_frame(frame, sizeof frame, LOCAL_INST, LOCAL_IP, 7, pdig, RMHS_LAG_ON);
    CHECK(n > 0);
    rm_hs_host_receive(&h, LOCAL_IP, frame, (size_t)n);
    CHECK(!log_has(&f, "reason=self"));
    /* malformed packet -> detail drop + normal rate-limited drop line */
    rm_hs_host_receive(&h, PEER_IP, (const uint8_t *)"bad", 3);
    CHECK(log_has(&f, "detail: drop from=10.0.0.242 len=3 reason=malformed"));
    CHECK(log_has(&f, "inbound datagram dropped (malformed)"));
    /* offline -> detail drop reason=offline */
    f.net_up = false;
    n = make_peer_frame(frame, sizeof frame, PEER2_INST, PEER2_IP, 7, pdig, RMHS_LAG_ON);
    CHECK(n > 0);
    rm_hs_host_receive(&h, PEER2_IP, frame, (size_t)n);
    CHECK(log_has(&f, "detail: drop from=10.0.0.243 len="));
    CHECK(log_has(&f, "reason=offline"));
    f.net_up = true;

    /* Gate round trip with detail on both ends: begin/pending/tx=query, responder rx=query/answer, rx=answer/final. */
    fake_init(&fr);
    fr.own_ip = PEER_IP;
    fr.mapping_version = 7;
    memcpy(fr.mapping_digest, pdig, 16);
    fr.lag_comp = RMHS_LAG_ON;
    fr.now_ms = 2000;
    CHECK_EQ(host_init_detail(&fr, &hr, PEER_INST, true), 0);
    memset(&task, 0, sizeof task);
    task.quest_id = 11401;
    f.now_ms = 2100;
    CHECK_EQ(rm_hs_host_gate_begin(&h, RMHS_MODE_DEPART, &task, 0), RMHS_ERR_OK);
    CHECK(log_has(&f, "detail: gate begin mode=depart quest=11401 target=auto targets=1 need_resolved=0 deps=1 "
                      "online=1"));
    CHECK(log_has(&f, "detail: gate pending req=1 targets=1 started_ms=2100"));
    CHECK(log_has(&f, "detail: tx=query req=1 mode=depart quest=11401 deps=1 flags=0x00 to=broadcast len="));
    CHECK(log_has(&f, "ok=1 retry=0"));
    CHECK_EQ(f.frame_count, 3); /* hello t=0, query */
    /* last captured frame is the QUERY; deliver it to the responder */
    n = (int)f.frame_lens[f.frame_count - 1];
    CHECK_EQ(rm_hs_host_gate_poll(&h, &gr), RMHS_GATE_PENDING);
    rm_hs_host_receive(&hr, LOCAL_IP, f.frames[f.frame_count - 1], (size_t)n);
    CHECK(log_has(&fr, "detail: rx=query from=10.0.0.241 req=1 mode=depart deps=1 flags=0x00 verdict="));
    CHECK(log_has(&fr, "answer=1 len="));
    CHECK_EQ(fr.frame_count, 1); /* ANSWER */
    /* deliver ANSWER back to requester */
    rm_hs_host_receive(&h, PEER_IP, fr.frames[0], fr.frame_lens[0]);
    CHECK(log_has(&f, "detail: rx=answer from=10.0.0.242 req=1 accepted=1 verdict="));
    CHECK(log_has(&f, "detail: gate final req=1 mode=depart quest=11401 verdict="));
    CHECK(log_has(&f, "peers=1 self_blocked=0 timed_out=0 reasons="));
    CHECK_EQ(rm_hs_host_gate_poll(&h, &gr), RMHS_GATE_DONE);
    /* duplicate ANSWER after finalize is not accepted a second time (core drops/caches it before the host layer) */
    rm_hs_host_receive(&h, PEER_IP, fr.frames[0], fr.frame_lens[0]);
    CHECK_EQ(log_has_count(&f, "accepted=1"), 1);
    CHECK_EQ(rm_hs_host_gate_poll(&h, &gr), RMHS_GATE_DONE);
    rm_hs_host_shutdown(&h);
    rm_hs_host_shutdown(&hr);

    /* Retry at 750 ms, timeout at 1500 ms, then explicit cancel line. */
    fake_init(&f2);
    CHECK_EQ(host_init_detail(&f2, &h2, LOCAL_INST, true), 0);
    rm_hs_host_tick(&h2); /* HELLO at t=0 */
    CHECK(deliver_peer(&h2, &f2, PEER_IP, PEER_INST, PEER_IP, 7, pdig, RMHS_LAG_ON) > 0);
    f2.now_ms = 1000;
    CHECK_EQ(rm_hs_host_gate_begin(&h2, RMHS_MODE_DEPART, &task, 0), RMHS_ERR_OK);
    f2.now_ms = 1750;
    rm_hs_host_tick(&h2);
    CHECK(log_has(&f2, "detail: gate retry req=1 elapsed_ms=750"));
    CHECK(log_has(&f2, "detail: tx=query req=1 mode=depart quest=11401 deps=1 flags=0x00 to=broadcast"));
    CHECK(log_has(&f2, "retry=1"));
    f2.now_ms = 2500;
    rm_hs_host_tick(&h2);
    CHECK(log_has(&f2, "detail: gate timeout req=1 elapsed_ms=1500 unanswered=1"));
    CHECK(log_has(&f2, "detail: gate final req=1 mode=depart quest=11401 verdict="));
    CHECK(log_has(&f2, "timed_out=1"));
    CHECK_EQ(rm_hs_host_gate_poll(&h2, &gr), RMHS_GATE_DONE);
    CHECK(gr.timed_out);
    /* pending gate cancelled explicitly -> detail line */
    f2.now_ms = 2600;
    CHECK_EQ(rm_hs_host_gate_begin(&h2, RMHS_MODE_DEPART, &task, 0), RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_poll(&h2, &gr), RMHS_GATE_PENDING);
    rm_hs_host_gate_cancel(&h2);
    CHECK(log_has(&f2, "detail: gate cancel req=2"));
    rm_hs_host_shutdown(&h2);

    /* send failures are detailed too */
    fake_init(&f2);
    f2.send_ok = false;
    CHECK_EQ(host_init_detail(&f2, &h2, LOCAL_INST, true), 0);
    rm_hs_host_tick(&h2);
    CHECK(log_has(&f2, "detail: tx=hello len="));
    CHECK(log_has(&f2, "ok=0 reason=send"));
    rm_hs_host_shutdown(&h2);
}

/* ---- 17. W2 UX per-item detail & F1 UI snapshot ------------------------------------------------------- */

static void test_w2_ux_and_ui_snapshot(void) {
    uint64_t clk = 0;
    NodeEnv ea, eb;
    RmHsHost ha, hb;
    RmHsGateResult gr;
    RmHsUiSnapshot ui;
    RmHsTaskInfo task;
    puts("== W2 UX & F1 snapshot: per-item issues/detail (BLOCK/DEGRADE/self-block/OK) + UI snapshot ==");

    /* Unbound UI snapshot returns false */
    rm_hs_host_report_bind(NULL, NULL, NULL, NULL);
    CHECK(!rm_hs_host_ui_snapshot(&ui));
    CHECK(!ui.available);

    init_node(&ea, &ha, &clk, LOCAL_IP, 0xA010, NULL);
    init_node(&eb, &hb, &clk, PEER_IP, 0xB020, NULL);
    ea.peers[0] = &hb;
    ea.peer_ips[0] = PEER_IP;
    ea.peer_links = 1;
    ea.part_ips[0] = PEER_IP;
    ea.part_count = 1;
    eb.peers[0] = &ha;
    eb.peer_ips[0] = LOCAL_IP;
    eb.peer_links = 1;
    eb.part_ips[0] = LOCAL_IP;
    eb.part_count = 1;

    clk = 100;
    rm_hs_host_tick(&ha);
    rm_hs_host_tick(&hb);
    CHECK_EQ(rm_hs_host_peer_count(&ha), 1);

    /* Host A has quest 11401 requiring map akumi/map/volcano; Host B lacks it -> BLOCK with per-item issue */
    CHECK_EQ(rm_hs_online_parse(
                 "{\"online\":{\"guest_id\":11401,\"version\":2,"
                 "\"requires\":[{\"category\":\"map\",\"key\":\"akumi/map/volcano\",\"guest_id\":78,\"version\":2}]}}",
                 &ea.quest_online),
             RMHS_ERR_OK);
    ea.has_quest_online = true;
    ea.quest_online_id = 11401;
    ea.provs[0] = mk_prov(RMHS_CAT_QUEST, RMHS_KIND_QUEST, 0x100, 11401, 2, "akumi/quest/q1", "akumi");
    ea.provs[1] = mk_prov(RMHS_CAT_MAP, RMHS_KIND_MAP, 0x200, 78, 2, "akumi/map/volcano", "akumi");
    ea.prov_count = 2;
    eb.provs[0] = mk_prov(RMHS_CAT_QUEST, RMHS_KIND_QUEST, 0x150, 11401, 2, "akumi/quest/q1", "akumi");
    eb.prov_count = 1;

    memset(&task, 0, sizeof task);
    task.quest_id = 11401;
    CHECK_EQ(rm_hs_host_gate_begin(&ha, RMHS_MODE_DEPART, &task, 0), RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_poll(&ha, &gr), RMHS_GATE_DONE);
    CHECK_EQ(gr.verdict, RMHS_BLOCK);
    CHECK(gr.issue_count >= 1 && gr.issue_total >= 1);
    CHECK_EQ(gr.issues[0].peer_ip, PEER_IP);
    CHECK_EQ(gr.issues[0].reason, RMHS_REASON_MISSING);
    CHECK(strstr(gr.detail, "10.0.0.2") != NULL);
    CHECK(strstr(gr.detail, "missing map akumi/map/volcano") != NULL);
    CHECK(strstr(gr.detail, "Align the listed mod(s)") != NULL);

    /* UI snapshot via bound host exposes peers, stats, and last_gate with per-item issues/detail */
    rm_hs_host_report_bind(&ha, NULL, NULL, NULL);
    CHECK(rm_hs_host_ui_snapshot(&ui));
    CHECK(ui.available && ui.enabled);
    CHECK_EQ(ui.peer_count, 1);
    CHECK_EQ(ui.peers[0].ip, PEER_IP);
    CHECK(ui.has_last_gate && ui.last_gate.verdict == RMHS_BLOCK);
    CHECK(ui.last_gate.issue_count >= 1);
    CHECK(strstr(ui.last_gate.detail, "missing map akumi/map/volcano") != NULL);

    /* DEGRADE case (cosmetic equipment missing) -> detail has cosmetic fallback + continue guidance */
    CHECK_EQ(rm_hs_online_parse(
                 "{\"online\":{\"guest_id\":11401,\"version\":2,"
                 "\"requires\":[{\"category\":\"equipment\",\"key\":\"akumi/equip/cape\",\"guest_id\":200,"
                 "\"required\":false,\"cosmetic\":true}]}}",
                 &ea.quest_online),
             RMHS_ERR_OK);
    ea.provs[1] = mk_prov(RMHS_CAT_EQUIPMENT, RMHS_KIND_EQUIPMENT, 0x201, 200, 1, "akumi/equip/cape", "akumi");
    clk = 200;
    CHECK_EQ(rm_hs_host_gate_begin(&ha, RMHS_MODE_JOIN, &task, PEER_IP), RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_poll(&ha, &gr), RMHS_GATE_DONE);
    CHECK_EQ(gr.verdict, RMHS_DEGRADE);
    CHECK(gr.issue_count >= 1);
    CHECK(strstr(gr.detail, "cosmetic fallback equipment akumi/equip/cape") != NULL);
    CHECK(strstr(gr.detail, "you may continue") != NULL);

    /* Self-block case 1 (quest requires v2 content format) -> local format issue + v1-compatible guidance */
    CHECK_EQ(rm_hs_online_parse("{\"online\":{\"guest_id\":11401,\"formats\":{\"content_v2\":true}}}", &ea.quest_online),
             RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_begin(&ha, RMHS_MODE_DEPART, &task, 0), RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_poll(&ha, &gr), RMHS_GATE_DONE);
    CHECK_EQ(gr.verdict, RMHS_BLOCK);
    CHECK(gr.self_blocked && gr.issue_count == 1 && gr.issues[0].peer_ip == 0);
    CHECK_EQ(gr.issues[0].reason, RMHS_REASON_FORMAT_UNSUPPORTED);
    CHECK(strstr(gr.detail, "[local] lacks v2 format for quest") != NULL);
    CHECK(strstr(gr.detail, "Use a v1-compatible quest/loadout") != NULL);

    /* Self-block case 2 (issue #159: local missing required map) -> preserves missing reason/category/key, NOT v2 format */
    CHECK_EQ(rm_hs_online_parse("{\"online\":{\"guest_id\":11401,\"requires\":[{\"category\":\"map\",\"id\":140,"
                                "\"key\":\"hs-map/map/arena\",\"required\":true}]}}",
                                &ea.quest_online),
             RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_begin(&ha, RMHS_MODE_DEPART, &task, 0), RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_poll(&ha, &gr), RMHS_GATE_DONE);
    CHECK_EQ(gr.verdict, RMHS_BLOCK);
    CHECK(gr.self_blocked && gr.issue_count == 1 && gr.issues[0].peer_ip == 0);
    CHECK_EQ(gr.issues[0].reason, RMHS_REASON_MISSING);
    CHECK_EQ(gr.issues[0].category, RMHS_CAT_MAP);
    CHECK_STR(gr.issues[0].key, "hs-map/map/arena");
    CHECK(strstr(gr.detail, "[local] missing map hs-map/map/arena") != NULL);
    CHECK(strstr(gr.detail, "lacks required v2 format support") == NULL);
    CHECK(strstr(gr.detail, "Align the listed mod(s)") != NULL);

    /* Self-block case 3 (issue #159: local same_id_diff_content on JOIN) -> preserves same-id reason/key */
    ea.provs[1] = mk_prov(RMHS_CAT_MAP, RMHS_KIND_MAP, 140, 200, 1, "other/map/arena", "other");
    ea.prov_count = 2;
    CHECK_EQ(rm_hs_host_gate_begin(&ha, RMHS_MODE_JOIN, &task, PEER_IP), RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_poll(&ha, &gr), RMHS_GATE_DONE);
    CHECK_EQ(gr.verdict, RMHS_BLOCK);
    CHECK(gr.self_blocked && gr.issue_count == 1 && gr.issues[0].peer_ip == 0);
    CHECK_EQ(gr.issues[0].reason, RMHS_REASON_SAME_ID_DIFF_CONTENT);
    CHECK_EQ(gr.issues[0].category, RMHS_CAT_MAP);
    CHECK_STR(gr.issues[0].key, "hs-map/map/arena");
    CHECK(strstr(gr.detail, "[local] same id diff content map hs-map/map/arena") != NULL);
    CHECK(strstr(gr.detail, "lacks required v2 format support") == NULL);

    /* OK case clears issues & detail */
    ea.has_quest_online = false;
    CHECK_EQ(rm_hs_host_gate_begin(&ha, RMHS_MODE_DEPART, &task, 0), RMHS_ERR_OK);
    CHECK_EQ(rm_hs_host_gate_poll(&ha, &gr), RMHS_GATE_DONE);
    CHECK_EQ(gr.verdict, RMHS_OK);
    CHECK_EQ(gr.issue_count, 0);
    CHECK_STR(gr.detail, "");

    rm_hs_host_shutdown(&ha);
    CHECK(!rm_hs_host_ui_snapshot(&ui));
    rm_hs_host_report_bind(NULL, NULL, NULL, NULL);
    rm_hs_host_shutdown(&hb);
}

int main(void) {
    test_switch_and_disabled();
    test_disabled_report_and_receive();
    test_offline_and_receive();
    test_cadence();
    test_mapping_changes();
    test_lag_and_format_changes();
    test_peers_report_and_ttl();
    test_duplicate_update_migrate_self_spoof();
    test_bad_packets();
    test_rate_limit();
    test_send_failure();
    test_ip_change_and_offline_clear();
    test_peer_eviction();
    test_report_binding_and_null();
    test_noops_after_shutdown();
    test_gate_and_query_answer();
    test_detail_log();
    test_w2_ux_and_ui_snapshot();
    printf("handshake-host: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
