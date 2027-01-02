// Minimal multiplayer handshake core (B4-min; pre-B2 gate): pure-C wire format, offline dependency evaluation and a
// deterministic peer/answer cache state machine.
//
// Scope: protocol library only. No OS, network, socket, clock, game or UI dependency; no global mutable state; no heap
// allocation (callers pass buffers/structs). Wiring into LDN/UDP/vsock, game threads, F1/UX, `compatibility.json` or
// the runtime host API is NOT done here (and not claimed). See docs/RUNTIME-MODS-ABI-V18-HANDSHAKE.md, especially
// §3.3 for the frozen byte layout and §4 for the evaluation rules this file implements.
//
// Frozen wire format (core protocol version 1, all integers little endian):
//   Header, 12 B: magic "RMHS" (4), version u8 = 1, type u8 (1 HELLO / 2 QUERY / 3 ANSWER), flags u16 (bit0: sender
//   supports content format v2; bits 1..15 reserved = 0), payload_len u16 (<= 1012), reserved u16 = 0. A frame is
//   exactly 12 + payload_len bytes, never more than 1024 B. `rm_hs_encode_*` returns the frame length (>0) or a
//   negative RMHS_ERR_*; `rm_hs_decode_*` returns 0 or a negative error. Unknown magic/version/type and reserved
//   bits/length mismatches are rejected (no reply); unknown TLV types are skipped.
//
// Threading: none of these functions lock or touch globals; `RmHsState` belongs to one caller. Time is passed in as
// caller-supplied monotonic milliseconds (`now_ms`); the core never reads a clock. The handshake switch is parsed from
// a caller-supplied string (`rm_hs_enabled_from_env`); the core never reads the environment itself.
//
// Structs are sized for bounded, allocation-free use: `RmHsQuery` ~9 KB, `RmHsAnswer` ~19 KB, `RmHsPeerEval` ~9.5 KB,
// `RmHsAggregate` ~38 KB, `RmHsEvent` ~19 KB. Put large ones on the stack of the (future) net thread, in a static, or
// in caller-owned storage; they are never allocated by this module.
#ifndef RM_MOD_HANDSHAKE_H
#define RM_MOD_HANDSHAKE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RMHS_MAGIC "RMHS"
#define RMHS_VERSION 1u
#define RMHS_HEADER_SIZE 12u
#define RMHS_MAX_FRAME 1024u
#define RMHS_MAX_PAYLOAD (RMHS_MAX_FRAME - RMHS_HEADER_SIZE) /* 1012 */
#define RMHS_MAX_DEPS 64u
#define RMHS_MAX_REASONS 8u
#define RMHS_MAX_PEERS 4u /* a 4-player hub has at most 3 peers; 4 accepted for headroom */
#define RMHS_MAX_PENDING 4u
#define RMHS_MAX_ANSWERS 8u
#define RMHS_KEY_MAX 128u
#define RMHS_OWNER_MAX 64u
#define RMHS_HELLO_TTL_MS 5000u
#define RMHS_ANSWER_TTL_MS 5000u
#define RMHS_HELLO_INTERVAL_MS 2000u /* sender-side cadence: caller's job, recorded for wiring */
#define RMHS_RATE_BURST 16u          /* inbound datagrams allowed in a burst */
#define RMHS_RATE_PER_SEC 8u         /* sustained inbound datagrams per second */

/* Header type (u8 at header offset 5). */
enum { RMHS_HELLO = 1, RMHS_QUERY = 2, RMHS_ANSWER = 3 };

/* Header flags (u16 at header offset 6). Bit0 is the sender's "supports content format v2" declaration; other bits
 * are reserved and rejected when set. */
#define RMHS_HDR_FLAG_CONTENT_V2 0x0001u
#define RMHS_HDR_FLAGS_KNOWN RMHS_HDR_FLAG_CONTENT_V2

/* Verdicts (ANSWER payload offset 4 and evaluation results): worse = larger value. */
enum { RMHS_OK = 0, RMHS_DEGRADE = 1, RMHS_BLOCK = 2 };

/* Dependency categories (1..6, never 0). */
enum {
    RMHS_CAT_QUEST = 1,
    RMHS_CAT_SPECIES = 2,
    RMHS_CAT_MAP = 3,
    RMHS_CAT_BEHAVIOR = 4,
    RMHS_CAT_EQUIPMENT = 5,
    RMHS_CAT_REWARD = 6
};

/* Reasons. Deterministic order: reasons in wire/state arrays are unique and ascending by these values. */
enum {
    RMHS_REASON_NONE = 0,
    RMHS_REASON_MISSING = 1,
    RMHS_REASON_SAME_ID_DIFF_CONTENT = 2,
    RMHS_REASON_FORMAT_UNSUPPORTED = 3,
    RMHS_REASON_BEHAVIOR_MISMATCH = 4,
    RMHS_REASON_MAPPING_CONFLICT = 5,
    RMHS_REASON_NO_HANDSHAKE = 6,
    RMHS_REASON_COSMETIC = 7,
    RMHS_REASON_ADVISORY = 8
};

/* Dependency flags (u8): bit0 required, bit1 cosmetic-only, bit2 resolved by logical key. Bits 3..7 reserved (0).
 * required and cosmetic-only are mutually exclusive. key-resolved requires a non-empty key. */
enum { RMHS_DEP_REQUIRED = 0x01, RMHS_DEP_COSMETIC = 0x02, RMHS_DEP_KEY_RESOLVED = 0x04 };
#define RMHS_DEP_FLAGS_KNOWN 0x07u

/* QUERY payload flags: bit0 = need_resolved (ask the answerer to fill ANSWER.resolved_deps). */
#define RMHS_QUERY_FLAG_NEED_RESOLVED 0x01u
#define RMHS_QUERY_FLAGS_KNOWN RMHS_QUERY_FLAG_NEED_RESOLVED

/* QUERY mode (depart / join / midjoin). */
enum { RMHS_MODE_DEPART = 0, RMHS_MODE_JOIN = 1, RMHS_MODE_MIDJOIN = 2 };

/* HELLO TLV types (u8 type, u8 flags, u16 len, bytes[len]): type 1 LAG_COMP (len=1, value 1=on / 2=off); unknown
 * types are skipped in any message. ANSWER additionally knows type 2 RESOLVED_DEPS (u8 count + dep items); type 2
 * in HELLO/QUERY and type 1 in ANSWER/QUERY are treated as unknown and skipped. */
enum { RMHS_TLV_LAG_COMP = 1, RMHS_TLV_RESOLVED_DEPS = 2 };

/* HELLO TLV LAG_COMP values. 0 means "not stated" and is encoded by omitting the TLV. */
enum { RMHS_LAG_UNKNOWN = 0, RMHS_LAG_ON = 1, RMHS_LAG_OFF = 2 };

/* Return codes: 0 = OK, negatives = errors. Kept below -99 so they never collide with the RMHS_INGEST_DROP_* codes
 * that `rm_hs_state_ingest` returns. (Verdict RMHS_OK is also 0 but lives in its own domain.) */
enum {
    RMHS_ERR_OK = 0,
    RMHS_ERR_ARG = -100,      /* NULL pointer, out-of-range enum/flag/count, inconsistent item */
    RMHS_ERR_BOUNDS = -101,   /* buffer too small or wire payload would exceed RMHS_MAX_PAYLOAD */
    RMHS_ERR_MALFORMED = -102 /* decode: truncated, bad magic/version/type, reserved set, bad TLV or key */
};

/* `rm_hs_state_ingest` return values: positive = event delivered (also in RmHsEvent.kind), negative = dropped;
 * RMHS_ERR_ARG is returned only when `st` itself is NULL. */
enum {
    RMHS_INGEST_HELLO = 1,
    RMHS_INGEST_QUERY = 2,
    RMHS_INGEST_ANSWER = 3,
    RMHS_INGEST_DROP_DISABLED = -1,   /* handshake switch off: packet ignored */
    RMHS_INGEST_DROP_SELF = -2,       /* own instance/ip (broadcast loopback) */
    RMHS_INGEST_DROP_RATE_LIMIT = -3, /* token bucket empty */
    RMHS_INGEST_DROP_MALFORMED = -4,  /* bad frame or unknown version/type/magic */
    RMHS_INGEST_DROP_SPOOFED = -5,    /* HELLO claimed ip != transport source ip */
    RMHS_INGEST_DROP_STALE = -6       /* ANSWER with no matching peer / pending query / mapping digest */
};

/* RmHsEvent.kind values. */
enum { RMHS_EVT_NONE = 0, RMHS_EVT_HELLO = 1, RMHS_EVT_QUERY = 2, RMHS_EVT_ANSWER = 3, RMHS_EVT_DROP = 4 };

/* Parsed 12-byte header (magic/version/type/flags/payload_len/reserved validated). */
typedef struct RmHsHeader {
    uint8_t type;
    uint16_t flags;
    uint16_t payload_len;
} RmHsHeader;

/* HELLO payload. `supports_v2` is the header flags bit0; `lag_comp` is TLV 1 (RMHS_LAG_UNKNOWN when absent). `abi_*`
 * and `mapping_*` are diagnostic / advisory only: the evaluator never requires them to be equal. Format fields are
 * capability upper bounds: content_fmt 1|2 (2 = content format v2), wid_ver 1|2|3 (3 = WID3), save_ver 1..4 (3 =
 * current V3, 4 = B2 proposal), icon_bits 8|16 (16 = u16 icon slot). A v2 requirement is satisfied only when
 * `supports_v2 && content_fmt >= 2` (conservative: both signals must agree). */
typedef struct RmHsHello {
    uint64_t instance;
    uint32_t ip;
    uint32_t mapping_version;
    uint8_t mapping_digest[16];
    uint8_t abi_actual;
    uint8_t abi_min;
    uint8_t abi_max;
    uint8_t content_fmt;
    uint8_t wid_ver;
    uint8_t save_ver;
    uint8_t icon_bits;
    bool supports_v2;
    uint8_t lag_comp; /* RMHS_LAG_UNKNOWN / ON / OFF */
} RmHsHello;

/* One dependency item (QUERY order = caller's local dependency order D; also used in ANSWER.resolved_deps). `flags`
 * is RMHS_DEP_*; `key` is empty ("") for unkeyed numeric v1 deps (or `key_resolved` set with a non-empty
 * `[A-Za-z0-9._:/-]{1,128}` key). `version_or_hash` is a behavior protocol version or content definition hash; 0 =
 * unknown. At least one of `id` and `key` must identify the item (`id != 0` or `key[0] != 0`). */
typedef struct RmHsDep {
    uint8_t category;
    uint8_t flags;
    uint32_t id;
    uint32_t version_or_hash;
    char key[RMHS_KEY_MAX + 1];
} RmHsDep;

/* QUERY payload: request_id, mode, flags (need_resolved), dependency set D. */
typedef struct RmHsQuery {
    uint32_t request_id;
    uint8_t mode;
    uint8_t flags;
    bool supports_v2; /* header flags bit0 */
    uint8_t dep_count;
    RmHsDep deps[RMHS_MAX_DEPS];
} RmHsQuery;

/* Per-item evaluation result / ANSWER item: the local dep's identity plus what the peer was observed to provide.
 * `reason` is RMHS_REASON_*; `peer_id`/`peer_version_or_hash` are the peer's observed id/version/hash (0 if none or
 * unknown). `key` is the local dependency key (empty for unkeyed deps). */
typedef struct RmHsResult {
    uint8_t category;
    uint8_t flags;
    uint8_t reason;
    uint32_t id;
    uint32_t peer_id;
    uint32_t peer_version_or_hash;
    char key[RMHS_KEY_MAX + 1];
} RmHsResult;

/* ANSWER payload: request_id, verdict (RMHS_OK/DEGRADE/BLOCK), responder binding (instance + mapping version/digest)
 * so stale answers can be dropped, per-item results, aggregate reasons (unique, ascending) and optional resolved
 * deps. `supports_v2` is header flags bit0. */
typedef struct RmHsAnswer {
    uint32_t request_id;
    uint8_t verdict;
    bool supports_v2;
    uint8_t result_count;
    uint8_t reason_count;
    uint8_t resolved_count;
    uint64_t responder_instance;
    uint32_t mapping_version;
    uint8_t mapping_digest[16];
    RmHsResult results[RMHS_MAX_DEPS];
    uint8_t reasons[RMHS_MAX_REASONS];
    RmHsDep resolved[RMHS_MAX_DEPS];
} RmHsAnswer;

/* Required format F for this task/session. Zero-initialised = v1 only (no requirement). `content_v2` requires
 * content format v2; `wid_min` 3 requires WID3; `save_min` 4 requires the B2 save version; `icon_min` 16 requires u16
 * icon slots. Any v2 requirement (content_v2, wid_min > 2, save_min > 3, icon_min > 8) makes a legacy (no-HELLO)
 * peer BLOCK(NO_HANDSHAKE); peers that answer HELLO are checked field by field and BLOCK(FORMAT_UNSUPPORTED) when
 * a capability is below the minimum. */
typedef struct RmHsFormatReq {
    bool content_v2;
    uint8_t wid_min;
    uint8_t save_min;
    uint8_t icon_min;
} RmHsFormatReq;

/* What the peer is observed to provide for a local dependency, filled by RmHsLookupFn. Return false from the lookup
 * when the peer has no provider for this dependency at all (required -> MISSING, optional/cosmetic -> COSMETIC,
 * opaque unkeyed v1 numeric -> ADVISORY). `key`/`id`/`version_or_hash` are the peer's view; `owner` is diagnostic
 * (the callback compares owners and sets `mapping_conflict` when the same key resolves to a different/unknown owner,
 * or when the same (kind,id) maps differently). `key_known` says whether the peer's mapping resolved a key for the
 * item. */
typedef struct RmHsPeerDep {
    uint8_t category;
    bool key_known;
    bool mapping_conflict;
    uint32_t id;
    uint32_t version_or_hash;
    char key[RMHS_KEY_MAX + 1];
    char owner[RMHS_OWNER_MAX + 1];
} RmHsPeerDep;

/* Lookup callback: `dep` is the local dependency, `out` is filled when the peer provides something for it. */
typedef bool (*RmHsLookupFn)(void *ctx, const RmHsDep *dep, RmHsPeerDep *out);

/* One peer as seen by evaluation: a valid HELLO (has_hello = true) or legacy/no-handshake (has_hello = false), plus
 * the peer-provider lookup (ignored for legacy and for opaque unkeyed v1 numeric deps; may be NULL). */
typedef struct RmHsPeerInput {
    bool has_hello;
    RmHsHello hello;
    RmHsLookupFn lookup;
    void *lookup_ctx;
} RmHsPeerInput;

/* Evaluation options. `enabled=false` forces legacy handling for every peer (the rollback switch: v1 tasks pass
 * with an advisory, v2 tasks BLOCK(NO_HANDSHAKE)). `local_lag_comp` + `hit_settlement` implement T11: when the local
 * game has LagCompensation off, the peer's HELLO TLV says off too, and the task involves hit/settlement, the peer
 * evaluation becomes DEGRADE + ADVISORY (non-blocking). `local_mapping_*` are optional: when `local_mapping_known`,
 * a peer whose mapping version or digest differs gets ADVISORY (never a block by itself; T9). */
typedef struct RmHsEvalOptions {
    bool enabled;
    bool local_lag_comp;
    bool hit_settlement;
    bool local_mapping_known;
    uint32_t local_mapping_version;
    uint8_t local_mapping_digest[16];
} RmHsEvalOptions;

/* Result of evaluating the local dependency set D against one peer. `results[]` mirrors D in order; `reasons` is the
 * unique ascending set of non-NONE item reasons plus aggregate reasons (FORMAT_UNSUPPORTED, NO_HANDSHAKE,
 * ADVISORY). `verdict` is computed from the item reasons/flags: any block-severity reason -> BLOCK, else any
 * degrade-severity reason -> DEGRADE, else OK. */
typedef struct RmHsPeerEval {
    uint8_t verdict;
    uint8_t reason_count;
    uint8_t reasons[RMHS_MAX_REASONS];
    uint8_t result_count;
    RmHsResult results[RMHS_MAX_DEPS];
} RmHsPeerEval;

/* Aggregation over 0..RMHS_MAX_PEERS peers: 0 peers (offline/solo) -> OK with no reasons and no packets needed; any
 * BLOCK -> BLOCK; else any DEGRADE -> DEGRADE; else OK. `reasons` is the union across peers (ascending). */
typedef struct RmHsAggregate {
    uint8_t verdict;
    uint8_t reason_count;
    uint8_t reasons[RMHS_MAX_REASONS];
    uint8_t peer_count;
    RmHsPeerEval peers[RMHS_MAX_PEERS];
} RmHsAggregate;

/* Known peer (fresh HELLO within RMHS_HELLO_TTL_MS). */
typedef struct RmHsPeer {
    bool used;
    uint32_t ip;
    uint64_t instance;
    RmHsHello hello;
    uint64_t seen_ms;
    uint32_t hello_count;
} RmHsPeer;

/* Compact cached ANSWER (key: request_id + peer instance + peer mapping digest + local deps/format digest). */
typedef struct RmHsCachedAnswer {
    bool used;
    uint32_t request_id;
    uint32_t peer_ip;
    uint64_t peer_instance;
    uint8_t mapping_digest[16];
    uint8_t deps_digest[16];
    uint8_t verdict;
    uint8_t reason_count;
    uint8_t reasons[RMHS_MAX_REASONS];
    uint64_t stored_ms;
} RmHsCachedAnswer;

typedef struct RmHsPendingQuery {
    bool used;
    uint32_t request_id;
    uint8_t deps_digest[16];
    uint64_t started_ms;
} RmHsPendingQuery;

typedef struct RmHsRateLimit {
    bool started;
    uint32_t tokens;
    uint64_t last_ms;
} RmHsRateLimit;

/* Diagnostics counters (never used for verdicts). */
typedef struct RmHsStats {
    uint32_t hello_rx;
    uint32_t hello_duplicate;
    uint32_t hello_updated;
    uint32_t query_rx;
    uint32_t answer_rx;
    uint32_t answer_cached;
    uint32_t dropped_disabled;
    uint32_t dropped_self;
    uint32_t dropped_rate_limit;
    uint32_t dropped_malformed;
    uint32_t dropped_spoofed;
    uint32_t dropped_stale;
    uint32_t peers_expired;
    uint32_t peers_evicted;
    uint32_t answers_invalidated;
    uint32_t answers_expired;
} RmHsStats;

/* Peer/answer cache state. Owned by one caller/thread; no globals, no clocks, no heap. */
typedef struct RmHsState {
    bool enabled;
    uint64_t local_instance; /* 0 disables the instance self-filter */
    uint32_t local_ip;       /* 0 disables the ip self-filter */
    RmHsPeer peers[RMHS_MAX_PEERS];
    RmHsPendingQuery pending[RMHS_MAX_PENDING];
    RmHsCachedAnswer answers[RMHS_MAX_ANSWERS];
    RmHsRateLimit rate;
    RmHsStats stats;
} RmHsState;

/* Ingest result. `u` holds the decoded message for delivered events; on drops `u` is zeroed. `cached` mirrors the
 * compact entry stored in RmHsState for ANSWER events (`answer_cached` true when accepted). */
typedef struct RmHsEvent {
    uint8_t kind; /* RMHS_EVT_* */
    int result;   /* RMHS_INGEST_* */
    uint32_t from_ip;
    uint64_t now_ms;
    union {
        RmHsHello hello;
        RmHsQuery query;
        RmHsAnswer answer;
    } u;
    bool answer_cached;
    RmHsCachedAnswer cached;
} RmHsEvent;

/* ---- switch and validation helpers ---------------------------------------------------------------- */

/* Handshake switch parsed from a caller-supplied env value: NULL/""/anything except "0" -> enabled (default);
 * exactly "0" -> disabled. The core never calls getenv; the caller passes e.g. getenv("MHGU_RM_HANDSHAKE"). */
bool rm_hs_enabled_from_env(const char *value);

/* Detail-log switch parsed from a caller-supplied env value: exactly "1" -> true; NULL/""/anything else -> false
 * (opt-in, default off). The core never calls getenv; the host layer takes the boolean in RmHsHostConfig.detail_log
 * and the adapter passes getenv("MHGU_RM_HANDSHAKE_LOG"). */
bool rm_hs_detail_log_from_env(const char *value);

/* Parse MHGU_RM_HANDSHAKE_PORT (strict decimal 1024..65535, rejecting reserved Relink virtual ports 47318/47319/
 * 47321/47322/47350). Returns `default_port` on NULL, empty, invalid, out-of-range, or reserved collision. */
uint16_t rm_hs_port_from_env(const char *value, uint16_t default_port);

/* Optional native-LDN F_AUX acceleration path (W3): magic 0xF0 (0xE5..0xED existing features, 0xEE voice, 0xEF names).
 * Envelope: [0]=magic 0xF0, [1]=version 1, [2..3]=0 reserved, [4..7]=src_ip (LE), followed by the frozen RMHS wire
 * frame verbatim. Opt-in via MHGU_RM_HANDSHAKE_AUX=1 (default off); UDP remains the primary path for crossplay. */
#define RMHS_AUX_MAGIC     0xF0u
#define RMHS_AUX_VERSION   1u
#define RMHS_AUX_HEAD      8u
#define RMHS_AUX_MAX_FRAME (RMHS_AUX_HEAD + RMHS_MAX_FRAME)

/* Exact "1" -> true; NULL/""/anything else -> false (default off). */
bool rm_hs_aux_from_env(const char *value);

/* Wrap a frozen RMHS wire frame into an F_AUX 0xF0 envelope. Returns 0 or RMHS_ERR_ARG / RMHS_ERR_BOUNDS. */
int rm_hs_aux_wrap(uint32_t src_ip, const uint8_t *frame, size_t frame_len, uint8_t *out, size_t out_cap,
                   size_t *out_len);

/* Validate and unwrap an F_AUX 0xF0 envelope (zero-copy view into `aux`). Returns 0 or RMHS_ERR_ARG / RMHS_ERR_MALFORMED. */
int rm_hs_aux_unwrap(const uint8_t *aux, size_t aux_len, uint32_t *out_src_ip, const uint8_t **out_frame,
                     size_t *out_len);

/* True when `key` is 1..RMHS_KEY_MAX bytes of [A-Za-z0-9._:/-] (no NUL); NULL/empty/invalid -> false. */
bool rm_hs_key_valid(const char *key);

/* True when F needs any format v2 capability (content_v2 || wid_min > 2 || save_min > 3 || icon_min > 8). */
bool rm_hs_format_needs_v2(const RmHsFormatReq *fmt);

/* True when the peer declared v2 support in both signals: header flags bit0 and content_fmt >= 2. */
bool rm_hs_hello_supports_v2(const RmHsHello *hello);

const char *rm_hs_verdict_name(uint8_t verdict); /* "OK"/"DEGRADE"/"BLOCK" or "?" */
const char *rm_hs_reason_name(uint8_t reason);   /* "missing"/.../"advisory" or "?" */
const char *rm_hs_category_name(uint8_t cat);    /* "quest"/..."reward" or "?" */

/* ---- wire format --------------------------------------------------------------------------------- */

/* Parse/validate a 12-byte header (magic, version 1, type 1..3, reserved flag bits, payload_len <= 1012 and exact
 * frame length, reserved word 0). Returns 0 or RMHS_ERR_*. */
int rm_hs_header_parse(const uint8_t *buf, size_t len, RmHsHeader *out);

/* Encode: return frame length (>0) or RMHS_ERR_ARG / RMHS_ERR_BOUNDS. `cap` is the size of `out`; the frame never
 * exceeds RMHS_MAX_FRAME, so a cap of RMHS_MAX_FRAME always suffices. */
int rm_hs_encode_hello(uint8_t *out, size_t cap, const RmHsHello *hello);
int rm_hs_encode_query(uint8_t *out, size_t cap, const RmHsQuery *query);
int rm_hs_encode_answer(uint8_t *out, size_t cap, const RmHsAnswer *answer);

/* Decode/validate a complete frame. Return 0 or RMHS_ERR_ARG / RMHS_ERR_MALFORMED. `out` is zeroed first; its
 * contents are only meaningful on success. Unknown TLV types are skipped; malformed known TLVs are rejected. */
int rm_hs_decode_hello(const uint8_t *frame, size_t len, RmHsHello *out);
int rm_hs_decode_query(const uint8_t *frame, size_t len, RmHsQuery *out);
int rm_hs_decode_answer(const uint8_t *frame, size_t len, RmHsAnswer *out);

/* ---- offline evaluation (rules: HANDSHAKE doc §4; decisions recorded in §3.3/§4) ----------------- */

/* Default options: enabled = true, local_lag_comp = true, hit_settlement = false, local_mapping_known = false. */
void rm_hs_eval_options_init(RmHsEvalOptions *opts);

/* Evaluate local dependency set D against one peer. `fmt == NULL` means v1 only; `opts == NULL` means defaults.
 * `deps` may be NULL only when dep_count == 0. Returns 0 or RMHS_ERR_ARG; on error `out` is unspecified. */
int rm_hs_eval_peer(const RmHsDep *deps, size_t dep_count, const RmHsFormatReq *fmt,
                    const RmHsEvalOptions *opts, const RmHsPeerInput *peer, RmHsPeerEval *out);

/* Evaluate against 0..RMHS_MAX_PEERS peers and aggregate. With peer_count == 0 (offline/solo) the aggregate is
 * OK/0 peers/0 reasons and no lookup is called. Returns 0 or RMHS_ERR_ARG. */
int rm_hs_eval_peers(const RmHsDep *deps, size_t dep_count, const RmHsFormatReq *fmt,
                     const RmHsEvalOptions *opts, const RmHsPeerInput *peers, size_t peer_count,
                     RmHsAggregate *out);

/* Aggregate already-computed per-peer evaluations: copies `count` evals into `out` and combines verdict/reasons
 * (any BLOCK -> BLOCK, else any DEGRADE -> DEGRADE, else OK). `count` 0..RMHS_MAX_PEERS. */
int rm_hs_aggregate(const RmHsPeerEval *evals, size_t count, RmHsAggregate *out);

/* Worst (largest) verdict in `verdicts[0..count)`; 0 entries -> RMHS_OK. Invalid values are treated as BLOCK. */
uint8_t rm_hs_worst_verdict(const uint8_t *verdicts, size_t count);

/* Build an ANSWER from a peer evaluation (e.g. the answerer evaluating the requester's deps against its own
 * providers): copies verdict/reasons/results; responder binding is supplied by the caller; resolved_count = 0. */
int rm_hs_answer_from_eval(const RmHsPeerEval *ev, uint32_t request_id, uint64_t responder_instance,
                           uint32_t mapping_version, const uint8_t mapping_digest[16],
                           bool responder_supports_v2, RmHsAnswer *out);

/* Compact diagnostic summaries (no paths, no user data, no IPs). Examples:
 *   peer:      "verdict=BLOCK missing=map:akumi/map/sleeping-bird same_id_diff_content=item:anjanath-lab/item/scale"
 *   aggregate: "verdict=BLOCK peers=3 missing=map:akumi/map/sleeping-bird"
 * Item tokens are `<category>:<key>` or `<category>:<decimal id>` in dependency order; aggregate tokens are
 * de-duplicated across peers. Reasons without items render as a bare reason name (e.g. "verdict=DEGRADE advisory").
 * Both functions write at most `cap` bytes (always NUL-terminated when cap > 0) and return the length that would
 * have been written excluding the NUL (snprintf-style); `out == NULL`/`cap == 0` only measures. */
size_t rm_hs_format_peer_summary(const RmHsPeerEval *ev, char *out, size_t cap);
size_t rm_hs_format_aggregate_summary(const RmHsAggregate *agg, char *out, size_t cap);

/* Deterministic, non-cryptographic digest of (D, F) used as the deps component of the answer cache key. Callers
 * that change D or F must use a new digest (and/or request_id). Not an identity/content hash. */
void rm_hs_deps_digest(const RmHsDep *deps, size_t dep_count, const RmHsFormatReq *fmt, uint8_t out[16]);

/* ---- state machine: peers, pending QUERYs, answer cache, rate limit --------------------------------- */

/* Initialise/reset a state. `enabled` is the switch; `local_instance`/`local_ip` enable self-filtering (0 = off). */
void rm_hs_state_init(RmHsState *st, bool enabled, uint64_t local_instance, uint32_t local_ip);
void rm_hs_state_reset_stats(RmHsState *st);

/* Remove expired peers/answers/pending queries (age >= TTL). Also called at the start of every ingest. */
void rm_hs_state_expire(RmHsState *st, uint64_t now_ms);

/* Fresh peer lookup/listing (age < RMHS_HELLO_TTL_MS). `rm_hs_state_peer` returns NULL when absent/expired;
 * `rm_hs_state_peer_count` counts fresh peers; `rm_hs_state_peers` copies up to `cap` fresh peers (in slot order)
 * and returns how many were copied. */
const RmHsPeer *rm_hs_state_peer(const RmHsState *st, uint32_t ip, uint64_t now_ms);
size_t rm_hs_state_peer_count(const RmHsState *st, uint64_t now_ms);
size_t rm_hs_state_peers(const RmHsState *st, uint64_t now_ms, RmHsPeer *out, size_t cap);

/* Ingest one datagram from `from_ip` at monotonic `now_ms`. Pipeline: enabled switch -> from_ip self-filter ->
 * token bucket (one token per non-self datagram, valid or malformed) -> header/decode -> per-type handling:
 *   HELLO:  reject claimed ip != from_ip (spoofed); self-drop own instance or claimed ip == local_ip (an own-ip
 *           claim from another source is caught as spoofed first); upsert peer keyed by ip/instance;
 *           identical duplicate refreshes TTL and keeps cached answers; changed HELLO (formats/mapping/instance/ip)
 *           invalidates that peer's cached answers; new instance at the same ip replaces the peer.
 *   QUERY:  delivered as RMHS_INGEST_QUERY; no peer requirement, no state change besides stats.
 *   ANSWER: must match a fresh known peer (ip, HELLO instance, HELLO mapping digest) and a pending QUERY
 *           (request_id, fresh <= TTL); otherwise dropped as stale. Accepted answers are cached under
 *           (request_id, peer instance, mapping digest, pending deps digest) with TTL 5 s.
 * On drop, `ev->kind` is RMHS_EVT_DROP and `ev->result` is the negative code; `ev` may be NULL. */
int rm_hs_state_ingest(RmHsState *st, const uint8_t *pkt, size_t len, uint32_t from_ip, uint64_t now_ms,
                       RmHsEvent *ev);

/* Register/refresh an outstanding QUERY. `deps_digest` is the local rm_hs_deps_digest(D, F). Replaces a pending
 * query with the same request_id and drops its cached answers (requery). With RMHS_MAX_PENDING entries the oldest
 * started query is replaced. Returns 0 or RMHS_ERR_ARG. */
int rm_hs_state_begin_query(RmHsState *st, uint32_t request_id, const uint8_t deps_digest[16], uint64_t now_ms);

/* Drop a pending query and its cached answers (timeout/abort/requery). Returns true when something was removed. */
bool rm_hs_state_clear_query(RmHsState *st, uint32_t request_id);

/* Look up a fresh cached answer (stored age < RMHS_ANSWER_TTL_MS) for the exact key. Copies it into `out` when
 * non-NULL. The caller combines per-peer verdicts with rm_hs_worst_verdict. */
bool rm_hs_state_lookup_answer(const RmHsState *st, uint32_t request_id, uint64_t peer_instance,
                               const uint8_t mapping_digest[16], const uint8_t deps_digest[16], uint64_t now_ms,
                               RmHsCachedAnswer *out);

/* Peer left the hub: drop it and invalidate its cached answers. Returns true when a peer entry was removed. */
bool rm_hs_state_remove_peer(RmHsState *st, uint32_t ip, uint64_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* RM_MOD_HANDSHAKE_H */
