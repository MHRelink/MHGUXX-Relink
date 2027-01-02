// B4-min handshake host layer: drives HELLO, QUERY/ANSWER and the task compatibility gate on top of the pure
// protocol/state core (mod_handshake.h) and dependency model (mod_handshake_deps.h).
//
// Scope: host-side state, HELLO cadence, QUERY responder, requester gate state machine (retry/timeout/legacy
// fallback/self-check/answer-derived evaluation/aggregation), and compatibility.json.handshake formatting. No OS,
// network, socket, environment, file or clock dependency: every external effect is an injected callback in
// RmHsHostOps. Time is caller-supplied monotonic milliseconds. No heap allocation, no global mutable state in the
// handshake logic itself. Thread safety is the caller's (runtime/net/handshake.c serializes with a recursive mutex).
//
// Report binding: `rm_hs_host_format_report_json` formats one host; `rm_hs_host_report_bind` + `rm_hs_host_report_json`
// let runtime_mod_report.inc read the process-wide runtime host without linking the OS adapter in headless tests.
// Unbound (or shutdown/NULL host) formats `null`.
//
// Detail log: with cfg->detail_log true (adapter: MHGU_RM_HANDSHAKE_LOG=1; default off) every HELLO/QUERY/ANSWER
// tx/rx, gate begin/retry/timeout/cancel/final and non-self inbound drop is logged through ops->log as
// "detail: ...". Lines contain only LDN virtual IPv4 addresses, the process-random instance, mapping version/digest,
// ABI/formats/lag values, request ids, verdict/reason names and frame lengths: no raw frame bytes, real network
// addresses, account/console identifiers, file paths or save data. Detail logging never changes protocol behaviour.
#ifndef RM_MOD_HANDSHAKE_HOST_H
#define RM_MOD_HANDSHAKE_HOST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "mod_handshake.h"
#include "mod_handshake_deps.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Wire/cadence constants (HANDSHAKE §3.3.3 / §5; B2 format v2 stays OFF: supports_v2=false, content_fmt=1). */
#define RM_HS_HOST_PROTOCOL 1u
#define RM_HS_HOST_HELLO_INTERVAL_MS 2000u
#define RM_HS_HOST_LOG_INTERVAL_MS 5000u
#define RM_HS_HOST_REPORT_MAX 4096u
#define RM_HS_HOST_ABI_ACTUAL 18u
#define RM_HS_HOST_ABI_MIN 13u
#define RM_HS_HOST_ABI_MAX 18u
#define RM_HS_HOST_CONTENT_FMT 1u
#define RM_HS_HOST_WID_VER 2u
#define RM_HS_HOST_SAVE_VER 3u
#define RM_HS_HOST_ICON_BITS 8u
#define RM_HS_HOST_MAX_PROVIDERS 128u
#define RM_HS_GATE_RETRY_MS 750u
#define RM_HS_GATE_TIMEOUT_MS 1500u
#define RM_HS_GATE_SUMMARY_MAX 256u
#define RM_HS_GATE_MAX_ISSUES 8u
#define RM_HS_GATE_DETAIL_MAX 512u

/* Gate states. */
enum {
    RMHS_GATE_IDLE = 0,
    RMHS_GATE_PENDING = 1,
    RMHS_GATE_DONE = 2
};

/* External effects. `net_up`/`own_ip`/`now_ms`/`send_broadcast` are required at init; the rest are optional.
 *   - `send_unicast`: send one frame to `to_ip` (falls back to `send_broadcast` when NULL);
 *   - `providers`: fill up to `cap` active local providers (NULL = empty provider set);
 *   - `quest_online`: fill the parsed `online` declaration for `quest_id` when present (NULL = none);
 *   - `participants`: fill up to `cap` connected hub peer IPs (excluding self); when NULL, fresh HELLO peers are used. */
typedef struct RmHsHostOps {
    bool (*net_up)(void *ctx);
    uint32_t (*own_ip)(void *ctx);
    uint64_t (*now_ms)(void *ctx);
    bool (*send_broadcast)(void *ctx, const uint8_t *frame, size_t len);
    void (*log)(void *ctx, const char *line);
    void (*identity)(void *ctx, uint32_t *out_version, uint8_t out_digest[16], bool *out_available);
    uint8_t (*lag_comp)(void *ctx);
    bool (*send_unicast)(void *ctx, uint32_t to_ip, const uint8_t *frame, size_t len);
    size_t (*providers)(void *ctx, RmHsProvider *out, size_t cap);
    bool (*quest_online)(void *ctx, uint32_t quest_id, RmHsOnline *out);
    size_t (*participants)(void *ctx, uint32_t *out_ips, size_t cap);
} RmHsHostOps;

typedef struct RmHsHostConfig {
    const char *env_value;
    uint64_t instance;
    uint8_t abi_actual, abi_min, abi_max;
    uint8_t content_fmt, wid_ver, save_ver, icon_bits;
    /* Opt-in diagnostic detail log (MHGU_RM_HANDSHAKE_LOG=1 -> true; default false when zero-initialised). */
    bool detail_log;
} RmHsHostConfig;

/* Snapshot for tests/diagnostics/report. */
typedef struct RmHsHostStats {
    uint64_t hello_tx;
    uint64_t hello_rx;
    uint64_t drops;
    uint64_t malformed;
    uint64_t send_fail;
    uint64_t dropped_offline;
    uint64_t query_tx;
    uint64_t answer_tx;
    uint64_t answer_rx;
} RmHsHostStats;

/* One per-item failure/degrade diagnostic entry captured during gate evaluation (W2 UX / F1 panel). */
typedef struct RmHsGateIssue {
    uint32_t peer_ip;           /* 0 = local self-block / aggregate */
    uint8_t category;           /* RMHS_CAT_* (0 if peer-level reason without a single dep) */
    uint8_t flags;              /* RMHS_DEP_* */
    uint8_t reason;             /* RMHS_REASON_* */
    uint32_t id;                /* local dependency id (0 if none) */
    uint32_t peer_id;           /* peer observed id (0 if none) */
    char key[RMHS_KEY_MAX + 1]; /* local logical key (empty if unkeyed) */
} RmHsGateIssue;

/* Compact result of one task compatibility gate evaluation. */
typedef struct RmHsGateResult {
    uint8_t state;   /* RMHS_GATE_* */
    uint8_t mode;    /* RMHS_MODE_* */
    uint8_t verdict; /* RMHS_OK / RMHS_DEGRADE / RMHS_BLOCK */
    uint8_t peer_count;
    uint32_t quest_id;
    uint32_t request_id;
    bool timed_out;
    bool self_blocked;
    uint8_t reason_count;
    uint8_t reasons[RMHS_MAX_REASONS];
    char summary[RM_HS_GATE_SUMMARY_MAX];
    uint8_t issue_count;
    uint8_t issue_total;
    RmHsGateIssue issues[RM_HS_GATE_MAX_ISSUES];
    char detail[RM_HS_GATE_DETAIL_MAX];
} RmHsGateResult;

typedef struct RmHsHostSent {
    uint32_t ip;
    uint32_t mapping_version;
    uint8_t mapping_digest[16];
    uint8_t abi_actual, abi_min, abi_max;
    uint8_t content_fmt, wid_ver, save_ver, icon_bits;
    uint8_t lag_comp;
} RmHsHostSent;

/* Active / pending gate state (bounded, allocation-free). */
typedef struct RmHsHostGate {
    uint8_t state;
    uint8_t mode;
    uint32_t quest_id;
    uint32_t request_id;
    uint64_t started_ms;
    bool retried;
    bool timed_out;
    bool self_blocked;
    bool need_resolved;
    bool hit_settlement;
    RmHsFormatReq fmt;
    RmHsDep deps[RMHS_MAX_DEPS];
    size_t dep_count;
    uint8_t deps_digest[16];
    uint32_t target_ips[RMHS_MAX_PEERS];
    bool answered[RMHS_MAX_PEERS];
    size_t target_count;
    RmHsAggregate agg;
    char summary[RM_HS_GATE_SUMMARY_MAX];
    uint8_t issue_count;
    uint8_t issue_total;
    RmHsGateIssue issues[RM_HS_GATE_MAX_ISSUES];
    char detail[RM_HS_GATE_DETAIL_MAX];
} RmHsHostGate;

typedef struct RmHsHost {
    bool initialized;
    bool enabled;
    bool detail_log;
    const RmHsHostOps *ops;
    void *ctx;
    RmHsState state;
    uint64_t instance;
    uint8_t abi_actual, abi_min, abi_max;
    uint8_t content_fmt, wid_ver, save_ver, icon_bits;
    /* HELLO send cadence / change detection */
    bool hello_sent;
    uint64_t last_hello_ms;
    RmHsHostSent sent;
    /* online/offline edges */
    bool was_online;
    uint32_t online_ip;
    /* rate-limited log clocks */
    bool hello_log_seen;
    uint64_t hello_log_ms;
    bool send_fail_log_seen;
    uint64_t send_fail_log_ms;
    bool drop_log_seen;
    uint64_t drop_log_ms;
    bool query_log_seen;
    uint64_t query_log_ms;
    bool expire_log_seen;
    uint64_t expire_log_ms;
    /* counters */
    uint64_t hello_tx;
    uint64_t send_fail;
    uint64_t dropped_offline;
    uint64_t query_tx;
    uint64_t answer_tx;
    uint64_t answer_rx;
    /* gate state */
    uint32_t next_request_id;
    RmHsHostGate gate;
    bool has_last_gate;
    RmHsGateResult last_gate;
} RmHsHost;

/* ---- lifecycle & transport ----------------------------------------------------------------------- */

int rm_hs_host_init(RmHsHost *h, const RmHsHostOps *ops, void *ctx, const RmHsHostConfig *cfg);
void rm_hs_host_shutdown(RmHsHost *h);
void rm_hs_host_tick(RmHsHost *h);
void rm_hs_host_receive(RmHsHost *h, uint32_t from_ip, const uint8_t *data, size_t len);
int rm_hs_host_set_formats(RmHsHost *h, uint8_t content_fmt, uint8_t wid_ver, uint8_t save_ver, uint8_t icon_bits);

/* ---- requester gate API (Slice 2b) --------------------------------------------------------------- */

/* Begin a task compatibility gate check.
 *   - `mode`: RMHS_MODE_DEPART, RMHS_MODE_JOIN, or RMHS_MODE_MIDJOIN.
 *   - `task`: task info (quest_id/map_id/species[]; NULL = empty).
 *   - `target_ip`: 0 to query every connected hub peer (depart), or a specific peer IP (join / midjoin).
 * Offline / 0 peers (T12) completes immediately with OK (0 packets). Disabled switch (T16) evaluates legacy
 * immediately (v1 -> OK+ADVISORY, v2 -> BLOCK+NO_HANDSHAKE; 0 packets). Local format v2 inability self-blocks
 * immediately (BLOCK+FORMAT_UNSUPPORTED). Otherwise broadcasts/unicasts QUERY and enters RMHS_GATE_PENDING until all
 * target peers answer or RM_HS_GATE_TIMEOUT_MS elapses (with one retry at RM_HS_GATE_RETRY_MS).
 * Returns 0 on success (caller polls rm_hs_host_gate_poll) or negative RMHS_ERR_*. */
int rm_hs_host_gate_begin(RmHsHost *h, uint8_t mode, const RmHsTaskInfo *task, uint32_t target_ip);

/* Inspect the current gate state. Returns RMHS_GATE_* (IDLE / PENDING / DONE); copies compact result into `out` when
 * non-NULL. */
int rm_hs_host_gate_poll(const RmHsHost *h, RmHsGateResult *out);

/* Cancel any pending gate and reset current gate state to IDLE (preserves last_gate for diagnostics/report). */
void rm_hs_host_gate_cancel(RmHsHost *h);

/* ---- accessors & compatibility.json.handshake ---------------------------------------------------- */

bool rm_hs_host_initialized(const RmHsHost *h);
bool rm_hs_host_enabled(const RmHsHost *h);
uint64_t rm_hs_host_instance(const RmHsHost *h);
size_t rm_hs_host_peer_count(const RmHsHost *h);
void rm_hs_host_stats(const RmHsHost *h, RmHsHostStats *out);
const RmHsState *rm_hs_host_state(const RmHsHost *h);

size_t rm_hs_host_format_report_json(const RmHsHost *h, char *out, size_t cap);

/* Read-only snapshot for the F1 Runtime Mods handshake status panel (W2). */
typedef struct RmHsUiPeer {
    uint32_t ip;
    uint32_t mapping_version;
    uint32_t age_ms;
    uint8_t abi_actual, abi_min, abi_max;
    uint8_t content_fmt, wid_ver, save_ver, icon_bits;
    uint8_t lag_comp;
    bool supports_v2;
} RmHsUiPeer;

typedef struct RmHsUiSnapshot {
    bool available;
    bool enabled;
    bool detail_log;
    uint64_t instance;
    uint8_t peer_count;
    RmHsUiPeer peers[RMHS_MAX_PEERS];
    RmHsHostStats stats;
    bool has_last_gate;
    RmHsGateResult last_gate;
} RmHsUiSnapshot;

bool rm_hs_host_ui_snapshot_from(const RmHsHost *h, RmHsUiSnapshot *out);
bool rm_hs_host_ui_snapshot(RmHsUiSnapshot *out);

typedef void (*RmHsHostLockFn)(void *ctx);
void rm_hs_host_report_bind(const RmHsHost *host, RmHsHostLockFn lock, RmHsHostLockFn unlock, void *lock_ctx);
size_t rm_hs_host_report_json(char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* RM_MOD_HANDSHAKE_HOST_H */
