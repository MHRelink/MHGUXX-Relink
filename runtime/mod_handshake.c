// Minimal multiplayer handshake core (B4-min): pure-C wire format, offline evaluation and deterministic cache state
// machine. Protocol library only: no OS/network/clock/game/UI dependency, no heap, no global mutable state. Design and
// frozen byte layout: docs/RUNTIME-MODS-ABI-V18-HANDSHAKE.md (§3.3 wire format, §4 evaluation rules); implementation
// notes and test coverage: docs/evidence/2026-12-31-abi-v18-b4min-core.md. This file is NOT wired into LDN/UDP/vsock,
// the game thread, F1/UI or compatibility.json; B4-min's gate is not met by this library alone.
#include "mod_handshake.h"

/* ---- small helpers ------------------------------------------------------------------------------- */

static uint64_t age_ms(uint64_t now_ms, uint64_t then_ms) {
    return now_ms >= then_ms ? now_ms - then_ms : 0u;
}

static bool within_ttl(uint64_t now_ms, uint64_t then_ms, uint64_t ttl_ms) {
    return age_ms(now_ms, then_ms) < ttl_ms;
}

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t rd64(const uint8_t *p) {
    return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}

static void wr16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static void wr64(uint8_t *p, uint64_t v) {
    wr32(p, (uint32_t)(v & 0xffffffffu));
    wr32(p + 4, (uint32_t)(v >> 32));
}

static bool key_char_ok(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
           c == ':' || c == '/' || c == '-';
}

/* Length of a valid NUL-terminated key (0 = empty key, valid for unkeyed deps). False when malformed/too long. */
static bool key_str_len(const char *key, size_t *len_out) {
    size_t i;
    for (i = 0; i <= RMHS_KEY_MAX; i++) {
        unsigned char c = (unsigned char)key[i];
        if (c == 0) {
            if (len_out)
                *len_out = i;
            return true;
        }
        if (i == RMHS_KEY_MAX)
            return false;
        if (!key_char_ok(c))
            return false;
    }
    return false;
}

static bool key_bytes_valid(const uint8_t *b, size_t n) {
    size_t i;
    if (n == 0 || n > RMHS_KEY_MAX)
        return false;
    for (i = 0; i < n; i++) {
        if (!key_char_ok(b[i]))
            return false;
    }
    return true;
}

static int dep_check(const RmHsDep *d) {
    size_t n = 0;
    if (!d)
        return RMHS_ERR_ARG;
    if (d->category < RMHS_CAT_QUEST || d->category > RMHS_CAT_REWARD)
        return RMHS_ERR_ARG;
    if (d->flags & (uint8_t)~RMHS_DEP_FLAGS_KNOWN)
        return RMHS_ERR_ARG;
    if ((d->flags & RMHS_DEP_REQUIRED) && (d->flags & RMHS_DEP_COSMETIC))
        return RMHS_ERR_ARG;
    if (d->key[0] != 0) {
        if (!key_str_len(d->key, &n) || n == 0)
            return RMHS_ERR_ARG;
    } else if (d->flags & RMHS_DEP_KEY_RESOLVED) {
        return RMHS_ERR_ARG;
    }
    if (d->id == 0 && d->key[0] == 0)
        return RMHS_ERR_ARG;
    return RMHS_ERR_OK;
}

static int result_check(const RmHsResult *r) {
    size_t n = 0;
    if (!r)
        return RMHS_ERR_ARG;
    if (r->category < RMHS_CAT_QUEST || r->category > RMHS_CAT_REWARD)
        return RMHS_ERR_ARG;
    if (r->flags & (uint8_t)~RMHS_DEP_FLAGS_KNOWN)
        return RMHS_ERR_ARG;
    if ((r->flags & RMHS_DEP_REQUIRED) && (r->flags & RMHS_DEP_COSMETIC))
        return RMHS_ERR_ARG;
    if (r->reason > RMHS_REASON_ADVISORY)
        return RMHS_ERR_ARG;
    if (r->key[0] != 0) {
        if (!key_str_len(r->key, &n) || n == 0)
            return RMHS_ERR_ARG;
    } else if (r->flags & RMHS_DEP_KEY_RESOLVED) {
        return RMHS_ERR_ARG;
    }
    if (r->id == 0 && r->key[0] == 0)
        return RMHS_ERR_ARG;
    return RMHS_ERR_OK;
}

static uint16_t reason_bits(uint8_t r) {
    return (r >= RMHS_REASON_MISSING && r <= RMHS_REASON_ADVISORY) ? (uint16_t)(1u << r) : 0u;
}

static uint8_t bits_count(uint16_t mask) {
    uint8_t n = 0;
    while (mask) {
        n = (uint8_t)(n + (uint16_t)(mask & 1u));
        mask = (uint16_t)(mask >> 1);
    }
    return n;
}

/* Expand a reason bitmask (bits 1..8) into the canonical unique ascending list. */
static void bits_fill(uint16_t mask, uint8_t *out, uint8_t *count) {
    uint8_t r, n = 0;
    for (r = RMHS_REASON_MISSING; r <= RMHS_REASON_ADVISORY; r++) {
        if (mask & (1u << r))
            out[n++] = r;
    }
    *count = n;
}

static bool reason_in_list(uint8_t r, const uint8_t *list, uint8_t n) {
    uint8_t i;
    for (i = 0; i < n; i++) {
        if (list[i] == r)
            return true;
    }
    return false;
}

/* ---- switch / validation helpers ----------------------------------------------------------------- */

bool rm_hs_enabled_from_env(const char *value) {
    if (value && value[0] == '0' && value[1] == '\0')
        return false;
    return true;
}

bool rm_hs_detail_log_from_env(const char *value) {
    return value && value[0] == '1' && value[1] == '\0';
}

uint16_t rm_hs_port_from_env(const char *value, uint16_t default_port) {
    unsigned long v = 0;
    size_t i;
    if (!value || !value[0])
        return default_port;
    for (i = 0; value[i] != '\0'; i++) {
        if (value[i] < '0' || value[i] > '9')
            return default_port;
        v = v * 10ul + (unsigned long)(value[i] - '0');
        if (v > 65535ul)
            return default_port;
    }
    if (v < 1024ul || v > 65535ul)
        return default_port;
    /* Do not collide with existing Relink virtual UDP sidecar / crossplay ports. */
    if (v == 47318ul || v == 47319ul || v == 47321ul || v == 47322ul || v == 47350ul)
        return default_port;
    return (uint16_t)v;
}

bool rm_hs_aux_from_env(const char *value) {
    return value && value[0] == '1' && value[1] == '\0';
}

int rm_hs_aux_wrap(uint32_t src_ip, const uint8_t *frame, size_t frame_len, uint8_t *out, size_t out_cap,
                   size_t *out_len) {
    if (!src_ip || !frame || !out || !out_len)
        return RMHS_ERR_ARG;
    if (frame_len < RMHS_HEADER_SIZE || frame_len > RMHS_MAX_FRAME)
        return RMHS_ERR_ARG;
    if (out_cap < RMHS_AUX_HEAD + frame_len)
        return RMHS_ERR_BOUNDS;
    out[0] = (uint8_t)RMHS_AUX_MAGIC;
    out[1] = (uint8_t)RMHS_AUX_VERSION;
    out[2] = 0;
    out[3] = 0;
    wr32(out + 4, src_ip);
    memcpy(out + RMHS_AUX_HEAD, frame, frame_len);
    *out_len = RMHS_AUX_HEAD + frame_len;
    return RMHS_ERR_OK;
}

int rm_hs_aux_unwrap(const uint8_t *aux, size_t aux_len, uint32_t *out_src_ip, const uint8_t **out_frame,
                     size_t *out_len) {
    uint32_t src_ip;
    if (!aux || !out_src_ip || !out_frame || !out_len)
        return RMHS_ERR_ARG;
    if (aux_len < RMHS_AUX_HEAD + RMHS_HEADER_SIZE || aux_len > RMHS_AUX_MAX_FRAME)
        return RMHS_ERR_MALFORMED;
    if (aux[0] != RMHS_AUX_MAGIC || aux[1] != RMHS_AUX_VERSION || aux[2] != 0 || aux[3] != 0)
        return RMHS_ERR_MALFORMED;
    src_ip = rd32(aux + 4);
    if (!src_ip)
        return RMHS_ERR_MALFORMED;
    *out_src_ip = src_ip;
    *out_frame = aux + RMHS_AUX_HEAD;
    *out_len = aux_len - RMHS_AUX_HEAD;
    return RMHS_ERR_OK;
}

bool rm_hs_key_valid(const char *key) {
    size_t n = 0;
    if (!key || key[0] == 0)
        return false;
    return key_str_len(key, &n) && n > 0;
}

bool rm_hs_format_needs_v2(const RmHsFormatReq *fmt) {
    if (!fmt)
        return false;
    return fmt->content_v2 || fmt->wid_min > 2u || fmt->save_min > 3u || fmt->icon_min > 8u;
}

bool rm_hs_hello_supports_v2(const RmHsHello *hello) {
    if (!hello)
        return false;
    return hello->supports_v2 && hello->content_fmt >= 2u;
}

const char *rm_hs_verdict_name(uint8_t verdict) {
    switch (verdict) {
    case RMHS_OK:
        return "OK";
    case RMHS_DEGRADE:
        return "DEGRADE";
    case RMHS_BLOCK:
        return "BLOCK";
    default:
        return "?";
    }
}

const char *rm_hs_reason_name(uint8_t reason) {
    switch (reason) {
    case RMHS_REASON_NONE:
        return "none";
    case RMHS_REASON_MISSING:
        return "missing";
    case RMHS_REASON_SAME_ID_DIFF_CONTENT:
        return "same_id_diff_content";
    case RMHS_REASON_FORMAT_UNSUPPORTED:
        return "format_unsupported";
    case RMHS_REASON_BEHAVIOR_MISMATCH:
        return "behavior_mismatch";
    case RMHS_REASON_MAPPING_CONFLICT:
        return "mapping_conflict";
    case RMHS_REASON_NO_HANDSHAKE:
        return "no_handshake";
    case RMHS_REASON_COSMETIC:
        return "cosmetic";
    case RMHS_REASON_ADVISORY:
        return "advisory";
    default:
        return "?";
    }
}

const char *rm_hs_category_name(uint8_t cat) {
    switch (cat) {
    case RMHS_CAT_QUEST:
        return "quest";
    case RMHS_CAT_SPECIES:
        return "species";
    case RMHS_CAT_MAP:
        return "map";
    case RMHS_CAT_BEHAVIOR:
        return "behavior";
    case RMHS_CAT_EQUIPMENT:
        return "equipment";
    case RMHS_CAT_REWARD:
        return "reward";
    default:
        return "?";
    }
}

/* ---- wire format: header and items ----------------------------------------------------------------- */

static void put_header(uint8_t *out, uint8_t type, uint16_t flags, uint16_t payload_len) {
    out[0] = 'R';
    out[1] = 'M';
    out[2] = 'H';
    out[3] = 'S';
    out[4] = (uint8_t)RMHS_VERSION;
    out[5] = type;
    wr16(out + 6, flags);
    wr16(out + 8, payload_len);
    wr16(out + 10, 0);
}

int rm_hs_header_parse(const uint8_t *buf, size_t len, RmHsHeader *out) {
    uint16_t flags;
    uint16_t payload_len;
    if (!buf || !out)
        return RMHS_ERR_ARG;
    if (len < RMHS_HEADER_SIZE)
        return RMHS_ERR_MALFORMED;
    if (buf[0] != 'R' || buf[1] != 'M' || buf[2] != 'H' || buf[3] != 'S')
        return RMHS_ERR_MALFORMED;
    if (buf[4] != (uint8_t)RMHS_VERSION)
        return RMHS_ERR_MALFORMED;
    if (buf[5] < RMHS_HELLO || buf[5] > RMHS_ANSWER)
        return RMHS_ERR_MALFORMED;
    flags = rd16(buf + 6);
    if (flags & (uint16_t)~RMHS_HDR_FLAGS_KNOWN)
        return RMHS_ERR_MALFORMED;
    payload_len = rd16(buf + 8);
    if (payload_len > RMHS_MAX_PAYLOAD)
        return RMHS_ERR_MALFORMED;
    if (rd16(buf + 10) != 0)
        return RMHS_ERR_MALFORMED;
    if (len != (size_t)RMHS_HEADER_SIZE + (size_t)payload_len)
        return RMHS_ERR_MALFORMED;
    out->type = buf[5];
    out->flags = flags;
    out->payload_len = payload_len;
    return RMHS_ERR_OK;
}

/* Parse one dependency item at *pos (< end). Returns 0 or RMHS_ERR_MALFORMED. */
static int dep_parse_wire(const uint8_t *p, size_t end, size_t *pos, RmHsDep *d) {
    size_t at = *pos;
    uint16_t klen;
    if (end < at || end - at < 12)
        return RMHS_ERR_MALFORMED;
    memset(d, 0, sizeof *d);
    d->category = p[at];
    d->flags = p[at + 1];
    klen = rd16(p + at + 2);
    d->id = rd32(p + at + 4);
    d->version_or_hash = rd32(p + at + 8);
    at += 12;
    if (klen > RMHS_KEY_MAX || (size_t)klen > end - at)
        return RMHS_ERR_MALFORMED;
    if (klen > 0) {
        if (!key_bytes_valid(p + at, klen))
            return RMHS_ERR_MALFORMED;
        memcpy(d->key, p + at, klen);
        d->key[klen] = 0;
        at += klen;
    }
    if (dep_check(d) != RMHS_ERR_OK)
        return RMHS_ERR_MALFORMED;
    *pos = at;
    return RMHS_ERR_OK;
}

static int dep_write_wire(uint8_t *out, const RmHsDep *d) {
    size_t n = 0;
    if (d->key[0] != 0)
        (void)key_str_len(d->key, &n);
    out[0] = d->category;
    out[1] = d->flags;
    wr16(out + 2, (uint16_t)n);
    wr32(out + 4, d->id);
    wr32(out + 8, d->version_or_hash);
    if (n > 0)
        memcpy(out + 12, d->key, n);
    return (int)(12u + n);
}

static int result_write_wire(uint8_t *out, const RmHsResult *r) {
    size_t n = 0;
    if (r->key[0] != 0)
        (void)key_str_len(r->key, &n);
    out[0] = r->category;
    out[1] = r->flags;
    out[2] = r->reason;
    out[3] = (uint8_t)n;
    wr32(out + 4, r->id);
    wr32(out + 8, r->peer_id);
    wr32(out + 12, r->peer_version_or_hash);
    if (n > 0)
        memcpy(out + 16, r->key, n);
    return (int)(16u + n);
}

/* ---- HELLO --------------------------------------------------------------------------------------- */

int rm_hs_encode_hello(uint8_t *out, size_t cap, const RmHsHello *hello) {
    size_t payload = 40;
    size_t total;
    uint8_t *p;
    if (!out || !hello)
        return RMHS_ERR_ARG;
    if (hello->lag_comp != RMHS_LAG_UNKNOWN && hello->lag_comp != RMHS_LAG_ON && hello->lag_comp != RMHS_LAG_OFF)
        return RMHS_ERR_ARG;
    if (hello->lag_comp != RMHS_LAG_UNKNOWN)
        payload += 5; /* TLV header 4 + u8 value */
    total = RMHS_HEADER_SIZE + payload;
    if (total > RMHS_MAX_FRAME || cap < total)
        return RMHS_ERR_BOUNDS;
    put_header(out, RMHS_HELLO, hello->supports_v2 ? (uint16_t)RMHS_HDR_FLAG_CONTENT_V2 : (uint16_t)0,
               (uint16_t)payload);
    p = out + RMHS_HEADER_SIZE;
    wr64(p + 0, hello->instance);
    wr32(p + 8, hello->ip);
    wr32(p + 12, hello->mapping_version);
    memcpy(p + 16, hello->mapping_digest, 16);
    p[32] = hello->abi_actual;
    p[33] = hello->abi_min;
    p[34] = hello->abi_max;
    p[35] = hello->content_fmt;
    p[36] = hello->wid_ver;
    p[37] = hello->save_ver;
    p[38] = hello->icon_bits;
    p[39] = 0; /* reserved */
    if (hello->lag_comp != RMHS_LAG_UNKNOWN) {
        p[40] = (uint8_t)RMHS_TLV_LAG_COMP;
        p[41] = 0; /* TLV flags reserved */
        wr16(p + 42, 1);
        p[44] = hello->lag_comp;
    }
    return (int)total;
}

int rm_hs_decode_hello(const uint8_t *frame, size_t len, RmHsHello *out) {
    RmHsHeader hd;
    const uint8_t *p;
    size_t pos;
    bool seen_lag = false;
    int rc;
    if (!out)
        return RMHS_ERR_ARG;
    memset(out, 0, sizeof *out);
    if (!frame)
        return RMHS_ERR_ARG;
    rc = rm_hs_header_parse(frame, len, &hd);
    if (rc != RMHS_ERR_OK)
        return rc;
    if (hd.type != RMHS_HELLO || hd.payload_len < 40)
        return RMHS_ERR_MALFORMED;
    p = frame + RMHS_HEADER_SIZE;
    out->instance = rd64(p + 0);
    out->ip = rd32(p + 8);
    out->mapping_version = rd32(p + 12);
    memcpy(out->mapping_digest, p + 16, 16);
    out->abi_actual = p[32];
    out->abi_min = p[33];
    out->abi_max = p[34];
    out->content_fmt = p[35];
    out->wid_ver = p[36];
    out->save_ver = p[37];
    out->icon_bits = p[38];
    if (p[39] != 0)
        return RMHS_ERR_MALFORMED;
    out->supports_v2 = (hd.flags & RMHS_HDR_FLAG_CONTENT_V2) != 0;
    out->lag_comp = RMHS_LAG_UNKNOWN;
    pos = 40;
    while (pos < hd.payload_len) {
        uint8_t t, fl;
        uint16_t l;
        if (hd.payload_len - pos < 4)
            return RMHS_ERR_MALFORMED;
        t = p[pos];
        fl = p[pos + 1];
        l = rd16(p + pos + 2);
        if ((size_t)l > hd.payload_len - pos - 4)
            return RMHS_ERR_MALFORMED;
        if (t == (uint8_t)RMHS_TLV_LAG_COMP) {
            uint8_t v;
            if (fl != 0 || l != 1 || seen_lag)
                return RMHS_ERR_MALFORMED;
            v = p[pos + 4];
            if (v != RMHS_LAG_ON && v != RMHS_LAG_OFF)
                return RMHS_ERR_MALFORMED;
            out->lag_comp = v;
            seen_lag = true;
        }
        pos += 4 + (size_t)l;
    }
    return RMHS_ERR_OK;
}

/* ---- QUERY --------------------------------------------------------------------------------------- */

int rm_hs_encode_query(uint8_t *out, size_t cap, const RmHsQuery *query) {
    size_t payload = 10;
    size_t total, pos, i;
    if (!out || !query)
        return RMHS_ERR_ARG;
    if (query->mode > RMHS_MODE_MIDJOIN)
        return RMHS_ERR_ARG;
    if (query->flags & (uint8_t)~RMHS_QUERY_FLAGS_KNOWN)
        return RMHS_ERR_ARG;
    if (query->dep_count > RMHS_MAX_DEPS)
        return RMHS_ERR_ARG;
    for (i = 0; i < query->dep_count; i++) {
        size_t n = 0;
        if (dep_check(&query->deps[i]) != RMHS_ERR_OK)
            return RMHS_ERR_ARG;
        if (query->deps[i].key[0] != 0)
            (void)key_str_len(query->deps[i].key, &n);
        if (payload + 12u + n > RMHS_MAX_PAYLOAD)
            return RMHS_ERR_BOUNDS;
        payload += 12u + n;
    }
    total = RMHS_HEADER_SIZE + payload;
    if (cap < total)
        return RMHS_ERR_BOUNDS;
    put_header(out, RMHS_QUERY, query->supports_v2 ? (uint16_t)RMHS_HDR_FLAG_CONTENT_V2 : (uint16_t)0,
               (uint16_t)payload);
    wr32(out + 12, query->request_id);
    out[16] = query->mode;
    out[17] = query->flags;
    wr16(out + 18, 0);
    out[20] = query->dep_count;
    out[21] = 0;
    pos = 22;
    for (i = 0; i < query->dep_count; i++)
        pos += (size_t)dep_write_wire(out + pos, &query->deps[i]);
    return (int)total;
}

int rm_hs_decode_query(const uint8_t *frame, size_t len, RmHsQuery *out) {
    RmHsHeader hd;
    const uint8_t *p;
    size_t pos, i;
    int rc;
    if (!out)
        return RMHS_ERR_ARG;
    memset(out, 0, sizeof *out);
    if (!frame)
        return RMHS_ERR_ARG;
    rc = rm_hs_header_parse(frame, len, &hd);
    if (rc != RMHS_ERR_OK)
        return rc;
    if (hd.type != RMHS_QUERY || hd.payload_len < 10)
        return RMHS_ERR_MALFORMED;
    p = frame + RMHS_HEADER_SIZE;
    out->request_id = rd32(p + 0);
    out->mode = p[4];
    out->flags = p[5];
    out->supports_v2 = (hd.flags & RMHS_HDR_FLAG_CONTENT_V2) != 0;
    if (rd16(p + 6) != 0 || p[9] != 0)
        return RMHS_ERR_MALFORMED;
    if (out->mode > RMHS_MODE_MIDJOIN)
        return RMHS_ERR_MALFORMED;
    if (out->flags & (uint8_t)~RMHS_QUERY_FLAGS_KNOWN)
        return RMHS_ERR_MALFORMED;
    out->dep_count = p[8];
    if (out->dep_count > RMHS_MAX_DEPS)
        return RMHS_ERR_MALFORMED;
    pos = 10;
    for (i = 0; i < out->dep_count; i++) {
        rc = dep_parse_wire(p, hd.payload_len, &pos, &out->deps[i]);
        if (rc != RMHS_ERR_OK)
            return rc;
    }
    /* QUERY defines no TLVs: skip any well-formed TLV (forward compatibility), reject broken framing. */
    while (pos < hd.payload_len) {
        uint16_t l;
        if (hd.payload_len - pos < 4)
            return RMHS_ERR_MALFORMED;
        l = rd16(p + pos + 2);
        if ((size_t)l > hd.payload_len - pos - 4)
            return RMHS_ERR_MALFORMED;
        pos += 4 + (size_t)l;
    }
    return RMHS_ERR_OK;
}

/* ---- ANSWER -------------------------------------------------------------------------------------- */

static uint16_t answer_reason_mask(const RmHsAnswer *a, int *bad) {
    uint16_t mask = 0;
    uint8_t i;
    *bad = 0;
    if (a->reason_count > RMHS_MAX_REASONS) {
        *bad = 1;
        return 0;
    }
    for (i = 0; i < a->reason_count; i++) {
        uint8_t r = a->reasons[i];
        if (r < RMHS_REASON_MISSING || r > RMHS_REASON_ADVISORY) {
            *bad = 1;
            return 0;
        }
        mask |= reason_bits(r);
    }
    return mask;
}

int rm_hs_encode_answer(uint8_t *out, size_t cap, const RmHsAnswer *answer) {
    size_t payload, total, pos, i;
    uint16_t rmask;
    uint8_t rcount;
    int bad = 0;
    if (!out || !answer)
        return RMHS_ERR_ARG;
    if (answer->verdict > RMHS_BLOCK)
        return RMHS_ERR_ARG;
    if (answer->result_count > RMHS_MAX_DEPS || answer->resolved_count > RMHS_MAX_DEPS)
        return RMHS_ERR_ARG;
    rmask = answer_reason_mask(answer, &bad);
    if (bad)
        return RMHS_ERR_ARG;
    rcount = bits_count(rmask);
    payload = 36u + (size_t)rcount;
    for (i = 0; i < answer->result_count; i++) {
        size_t n = 0;
        if (result_check(&answer->results[i]) != RMHS_ERR_OK)
            return RMHS_ERR_ARG;
        if (answer->results[i].key[0] != 0)
            (void)key_str_len(answer->results[i].key, &n);
        if (payload + 16u + n > RMHS_MAX_PAYLOAD)
            return RMHS_ERR_BOUNDS;
        payload += 16u + n;
    }
    if (answer->resolved_count > 0) {
        payload += 5u; /* TLV header 4 + u8 count */
        for (i = 0; i < answer->resolved_count; i++) {
            size_t n = 0;
            if (dep_check(&answer->resolved[i]) != RMHS_ERR_OK)
                return RMHS_ERR_ARG;
            if (answer->resolved[i].key[0] != 0)
                (void)key_str_len(answer->resolved[i].key, &n);
            if (payload + 12u + n > RMHS_MAX_PAYLOAD)
                return RMHS_ERR_BOUNDS;
            payload += 12u + n;
        }
    }
    total = RMHS_HEADER_SIZE + payload;
    if (cap < total)
        return RMHS_ERR_BOUNDS;
    put_header(out, RMHS_ANSWER, answer->supports_v2 ? (uint16_t)RMHS_HDR_FLAG_CONTENT_V2 : (uint16_t)0,
               (uint16_t)payload);
    pos = RMHS_HEADER_SIZE;
    wr32(out + pos, answer->request_id);
    out[pos + 4] = answer->verdict;
    out[pos + 5] = answer->result_count;
    out[pos + 6] = rcount;
    out[pos + 7] = 0;
    wr64(out + pos + 8, answer->responder_instance);
    wr32(out + pos + 16, answer->mapping_version);
    memcpy(out + pos + 20, answer->mapping_digest, 16);
    pos += 36;
    for (i = 0; i < answer->result_count; i++)
        pos += (size_t)result_write_wire(out + pos, &answer->results[i]);
    for (i = 1; i <= RMHS_REASON_ADVISORY; i++) {
        if (rmask & (1u << i))
            out[pos++] = (uint8_t)i;
    }
    if (answer->resolved_count > 0) {
        size_t tlv_len = 1;
        for (i = 0; i < answer->resolved_count; i++) {
            size_t n = 0;
            if (answer->resolved[i].key[0] != 0)
                (void)key_str_len(answer->resolved[i].key, &n);
            tlv_len += 12u + n;
        }
        out[pos] = (uint8_t)RMHS_TLV_RESOLVED_DEPS;
        out[pos + 1] = 0;
        wr16(out + pos + 2, (uint16_t)tlv_len);
        out[pos + 4] = answer->resolved_count;
        pos += 5;
        for (i = 0; i < answer->resolved_count; i++)
            pos += (size_t)dep_write_wire(out + pos, &answer->resolved[i]);
    }
    return (int)total;
}

int rm_hs_decode_answer(const uint8_t *frame, size_t len, RmHsAnswer *out) {
    RmHsHeader hd;
    const uint8_t *p;
    size_t pos, i;
    bool seen_resolved = false;
    int rc;
    if (!out)
        return RMHS_ERR_ARG;
    memset(out, 0, sizeof *out);
    if (!frame)
        return RMHS_ERR_ARG;
    rc = rm_hs_header_parse(frame, len, &hd);
    if (rc != RMHS_ERR_OK)
        return rc;
    if (hd.type != RMHS_ANSWER || hd.payload_len < 36)
        return RMHS_ERR_MALFORMED;
    p = frame + RMHS_HEADER_SIZE;
    out->request_id = rd32(p + 0);
    out->verdict = p[4];
    out->supports_v2 = (hd.flags & RMHS_HDR_FLAG_CONTENT_V2) != 0;
    out->result_count = p[5];
    out->reason_count = p[6];
    if (p[7] != 0)
        return RMHS_ERR_MALFORMED;
    if (out->verdict > RMHS_BLOCK)
        return RMHS_ERR_MALFORMED;
    if (out->result_count > RMHS_MAX_DEPS || out->reason_count > RMHS_MAX_REASONS)
        return RMHS_ERR_MALFORMED;
    out->responder_instance = rd64(p + 8);
    out->mapping_version = rd32(p + 16);
    memcpy(out->mapping_digest, p + 20, 16);
    pos = 36;
    for (i = 0; i < out->result_count; i++) {
        RmHsResult *r = &out->results[i];
        size_t klen;
        if (hd.payload_len - pos < 16)
            return RMHS_ERR_MALFORMED;
        r->category = p[pos];
        r->flags = p[pos + 1];
        r->reason = p[pos + 2];
        klen = p[pos + 3];
        r->id = rd32(p + pos + 4);
        r->peer_id = rd32(p + pos + 8);
        r->peer_version_or_hash = rd32(p + pos + 12);
        pos += 16;
        if (klen > RMHS_KEY_MAX || klen > hd.payload_len - pos)
            return RMHS_ERR_MALFORMED;
        if (klen > 0) {
            if (!key_bytes_valid(p + pos, klen))
                return RMHS_ERR_MALFORMED;
            memcpy(r->key, p + pos, klen);
            r->key[klen] = 0;
            pos += klen;
        }
        if (result_check(r) != RMHS_ERR_OK)
            return RMHS_ERR_MALFORMED;
    }
    for (i = 0; i < out->reason_count; i++) {
        uint8_t r;
        if (pos >= hd.payload_len)
            return RMHS_ERR_MALFORMED;
        r = p[pos++];
        if (r < RMHS_REASON_MISSING || r > RMHS_REASON_ADVISORY)
            return RMHS_ERR_MALFORMED;
        if (i > 0 && r <= out->reasons[i - 1])
            return RMHS_ERR_MALFORMED; /* unique + strictly ascending */
        out->reasons[i] = r;
    }
    while (pos < hd.payload_len) {
        uint8_t t, fl;
        uint16_t l;
        if (hd.payload_len - pos < 4)
            return RMHS_ERR_MALFORMED;
        t = p[pos];
        fl = p[pos + 1];
        l = rd16(p + pos + 2);
        if ((size_t)l > hd.payload_len - pos - 4)
            return RMHS_ERR_MALFORMED;
        if (t == (uint8_t)RMHS_TLV_RESOLVED_DEPS) {
            size_t qpos, qend;
            uint8_t count;
            if (fl != 0 || seen_resolved || l < 1)
                return RMHS_ERR_MALFORMED;
            seen_resolved = true;
            count = p[pos + 4];
            if (count > RMHS_MAX_DEPS)
                return RMHS_ERR_MALFORMED;
            qpos = pos + 5;
            qend = pos + 4 + (size_t)l;
            for (i = 0; i < count; i++) {
                rc = dep_parse_wire(p, qend, &qpos, &out->resolved[i]);
                if (rc != RMHS_ERR_OK)
                    return rc;
            }
            if (qpos != qend)
                return RMHS_ERR_MALFORMED; /* trailing bytes inside the TLV */
            out->resolved_count = count;
        }
        pos += 4 + (size_t)l;
    }
    return RMHS_ERR_OK;
}

/* ---- offline evaluation -------------------------------------------------------------------------- */

void rm_hs_eval_options_init(RmHsEvalOptions *opts) {
    if (!opts)
        return;
    memset(opts, 0, sizeof *opts);
    opts->enabled = true;
    opts->local_lag_comp = true;
}

static bool format_gate_ok(const RmHsFormatReq *fmt, const RmHsHello *hello) {
    if (fmt->content_v2 && !rm_hs_hello_supports_v2(hello))
        return false;
    if (fmt->wid_min != 0 && hello->wid_ver < fmt->wid_min)
        return false;
    if (fmt->save_min != 0 && hello->save_ver < fmt->save_min)
        return false;
    if (fmt->icon_min != 0 && hello->icon_bits < fmt->icon_min)
        return false;
    return true;
}

static uint8_t item_severity(uint8_t reason, uint8_t flags) {
    bool required = (flags & RMHS_DEP_REQUIRED) != 0;
    switch (reason) {
    case RMHS_REASON_NONE:
    case RMHS_REASON_ADVISORY:
        return RMHS_OK;
    case RMHS_REASON_MISSING:
        return required ? RMHS_BLOCK : RMHS_DEGRADE;
    case RMHS_REASON_SAME_ID_DIFF_CONTENT:
    case RMHS_REASON_BEHAVIOR_MISMATCH:
        return required ? RMHS_BLOCK : RMHS_DEGRADE;
    case RMHS_REASON_COSMETIC:
        return RMHS_DEGRADE;
    case RMHS_REASON_FORMAT_UNSUPPORTED:
    case RMHS_REASON_NO_HANDSHAKE:
    case RMHS_REASON_MAPPING_CONFLICT:
        return RMHS_BLOCK;
    default:
        return RMHS_BLOCK;
    }
}

static uint8_t worst_of(uint8_t a, uint8_t b) {
    return a > b ? a : b;
}

int rm_hs_eval_peer(const RmHsDep *deps, size_t dep_count, const RmHsFormatReq *fmt, const RmHsEvalOptions *opts,
                    const RmHsPeerInput *peer, RmHsPeerEval *out) {
    RmHsEvalOptions default_opts;
    RmHsFormatReq default_fmt;
    const RmHsEvalOptions *o;
    const RmHsFormatReq *f;
    uint16_t rmask = 0;
    uint8_t verdict = RMHS_OK;
    bool legacy, needs_v2;
    size_t i;
    if (!out || !peer)
        return RMHS_ERR_ARG;
    memset(out, 0, sizeof *out);
    if (dep_count > RMHS_MAX_DEPS)
        return RMHS_ERR_ARG;
    if (dep_count > 0 && !deps)
        return RMHS_ERR_ARG;
    for (i = 0; i < dep_count; i++) {
        if (dep_check(&deps[i]) != RMHS_ERR_OK)
            return RMHS_ERR_ARG;
    }
    if (opts) {
        o = opts;
    } else {
        rm_hs_eval_options_init(&default_opts);
        o = &default_opts;
    }
    if (fmt) {
        f = fmt;
    } else {
        memset(&default_fmt, 0, sizeof default_fmt);
        f = &default_fmt;
    }
    if (peer->has_hello && peer->hello.lag_comp > RMHS_LAG_OFF)
        return RMHS_ERR_ARG;
    legacy = !o->enabled || !peer->has_hello;
    needs_v2 = rm_hs_format_needs_v2(f);

    /* Echo the local dependency set into results[]. */
    out->result_count = (uint8_t)dep_count;
    for (i = 0; i < dep_count; i++) {
        RmHsResult *r = &out->results[i];
        r->category = deps[i].category;
        r->flags = deps[i].flags;
        r->id = deps[i].id;
        if (deps[i].key[0] != 0) {
            size_t n = 0;
            (void)key_str_len(deps[i].key, &n);
            memcpy(r->key, deps[i].key, n + 1);
        }
        r->reason = RMHS_REASON_NONE;
    }

    if (legacy) {
        /* No valid HELLO (or the switch is off): old combination only. Any v2 need is a hard block; otherwise the
         * old v1 path is allowed with an advisory (the peer's content could not be verified). */
        uint8_t reason = needs_v2 ? RMHS_REASON_NO_HANDSHAKE : RMHS_REASON_ADVISORY;
        for (i = 0; i < dep_count; i++)
            out->results[i].reason = reason;
        rmask = reason_bits(reason);
        verdict = needs_v2 ? RMHS_BLOCK : RMHS_OK;
        bits_fill(rmask, out->reasons, &out->reason_count);
        out->verdict = verdict;
        return RMHS_ERR_OK;
    }

    if (!format_gate_ok(f, &peer->hello)) {
        /* Format gate before content matching: never treat v2 content as usable unless the peer declared it. */
        for (i = 0; i < dep_count; i++)
            out->results[i].reason = RMHS_REASON_FORMAT_UNSUPPORTED;
        rmask = reason_bits(RMHS_REASON_FORMAT_UNSUPPORTED);
        bits_fill(rmask, out->reasons, &out->reason_count);
        out->verdict = RMHS_BLOCK;
        return RMHS_ERR_OK;
    }

    for (i = 0; i < dep_count; i++) {
        const RmHsDep *d = &deps[i];
        RmHsResult *r = &out->results[i];
        RmHsPeerDep pd;
        uint8_t reason;
        bool found, keyed;
        memset(&pd, 0, sizeof pd);
        found = peer->lookup ? peer->lookup(peer->lookup_ctx, d, &pd) : false;
        keyed = d->key[0] != 0;
        if (!found) {
            /* Opaque unkeyed v1 numeric dep (no key, unknown content version/hash): cannot verify same-number/
             * same-content, so the old combination is allowed with an advisory. Otherwise: required blocks
             * (MISSING), optional/cosmetic degrades as COSMETIC. */
            if (d->key[0] == 0 && d->version_or_hash == 0)
                reason = RMHS_REASON_ADVISORY;
            else
                reason = (d->flags & RMHS_DEP_REQUIRED) ? RMHS_REASON_MISSING : RMHS_REASON_COSMETIC;
        } else {
            r->peer_id = pd.id;
            r->peer_version_or_hash = pd.version_or_hash;
            if (pd.mapping_conflict || (pd.category != 0 && pd.category != d->category)) {
                reason = RMHS_REASON_MAPPING_CONFLICT;
            } else if (keyed) {
                if (!pd.key_known || pd.key[0] == 0) {
                    reason = RMHS_REASON_MAPPING_CONFLICT; /* key resolves to an unknown owner/mapping */
                } else if (strcmp(pd.key, d->key) != 0) {
                    if (d->id != 0 && pd.id == d->id)
                        reason = RMHS_REASON_SAME_ID_DIFF_CONTENT;
                    else
                        reason = RMHS_REASON_MAPPING_CONFLICT;
                } else if (d->version_or_hash == 0 || pd.version_or_hash == 0) {
                    reason = RMHS_REASON_ADVISORY; /* same key, content version/hash unknown on a side */
                } else if (d->version_or_hash != pd.version_or_hash) {
                    if (d->category == RMHS_CAT_BEHAVIOR)
                        reason = RMHS_REASON_BEHAVIOR_MISMATCH;
                    else if (d->flags & RMHS_DEP_COSMETIC)
                        reason = RMHS_REASON_COSMETIC;
                    else
                        reason = RMHS_REASON_SAME_ID_DIFF_CONTENT;
                } else {
                    reason = RMHS_REASON_NONE;
                }
            } else if (d->version_or_hash == 0) {
                /* Unkeyed v1 numeric dep: cannot verify same-number/same-content; allow + advisory. Same id with a
                 * different key/content is only detectable when the callback flags mapping_conflict. */
                if (pd.id != 0 && pd.id != d->id)
                    reason = RMHS_REASON_MAPPING_CONFLICT;
                else
                    reason = RMHS_REASON_ADVISORY;
            } else if (pd.id != d->id) {
                reason = RMHS_REASON_MAPPING_CONFLICT;
            } else if (pd.version_or_hash == 0) {
                reason = RMHS_REASON_ADVISORY;
            } else if (pd.version_or_hash != d->version_or_hash) {
                if (d->category == RMHS_CAT_BEHAVIOR)
                    reason = RMHS_REASON_BEHAVIOR_MISMATCH;
                else if (d->flags & RMHS_DEP_COSMETIC)
                    reason = RMHS_REASON_COSMETIC;
                else
                    reason = RMHS_REASON_SAME_ID_DIFF_CONTENT;
            } else {
                reason = RMHS_REASON_NONE;
            }
        }
        r->reason = reason;
        rmask |= reason_bits(reason);
        verdict = worst_of(verdict, item_severity(reason, d->flags));
    }

    if (o->hit_settlement && !o->local_lag_comp && peer->hello.lag_comp == RMHS_LAG_OFF) {
        /* Both sides report LagCompensation off on a hit/settlement task: known risk, advisory degrade only. */
        rmask |= reason_bits(RMHS_REASON_ADVISORY);
        verdict = worst_of(verdict, RMHS_DEGRADE);
    }
    if (o->local_mapping_known && (o->local_mapping_version != peer->hello.mapping_version ||
                                   memcmp(o->local_mapping_digest, peer->hello.mapping_digest, 16) != 0)) {
        /* Mapping version/digest difference alone never blocks; per-item results decide. */
        rmask |= reason_bits(RMHS_REASON_ADVISORY);
    }
    bits_fill(rmask, out->reasons, &out->reason_count);
    out->verdict = verdict;
    return RMHS_ERR_OK;
}

static void aggregate_combine(RmHsAggregate *out, uint8_t peer_count) {
    uint16_t rmask = 0;
    uint8_t verdict = RMHS_OK;
    uint8_t i, j;
    for (i = 0; i < peer_count; i++) {
        verdict = worst_of(verdict, out->peers[i].verdict);
        for (j = 0; j < out->peers[i].reason_count; j++)
            rmask |= reason_bits(out->peers[i].reasons[j]);
    }
    bits_fill(rmask, out->reasons, &out->reason_count);
    out->verdict = verdict;
    out->peer_count = peer_count;
}

int rm_hs_eval_peers(const RmHsDep *deps, size_t dep_count, const RmHsFormatReq *fmt, const RmHsEvalOptions *opts,
                     const RmHsPeerInput *peers, size_t peer_count, RmHsAggregate *out) {
    size_t i;
    int rc;
    if (!out)
        return RMHS_ERR_ARG;
    memset(out, 0, sizeof *out);
    if (peer_count > RMHS_MAX_PEERS)
        return RMHS_ERR_ARG;
    if (peer_count > 0 && !peers)
        return RMHS_ERR_ARG;
    if (dep_count > RMHS_MAX_DEPS)
        return RMHS_ERR_ARG;
    if (dep_count > 0 && !deps)
        return RMHS_ERR_ARG;
    for (i = 0; i < dep_count; i++) {
        if (dep_check(&deps[i]) != RMHS_ERR_OK)
            return RMHS_ERR_ARG;
    }
    for (i = 0; i < peer_count; i++) {
        if (!peers)
            return RMHS_ERR_ARG;
        rc = rm_hs_eval_peer(deps, dep_count, fmt, opts, &peers[i], &out->peers[i]);
        if (rc != RMHS_ERR_OK)
            return rc;
    }
    aggregate_combine(out, (uint8_t)peer_count);
    return RMHS_ERR_OK;
}

int rm_hs_aggregate(const RmHsPeerEval *evals, size_t count, RmHsAggregate *out) {
    size_t i;
    if (!out)
        return RMHS_ERR_ARG;
    memset(out, 0, sizeof *out);
    if (count > RMHS_MAX_PEERS)
        return RMHS_ERR_ARG;
    if (count > 0 && !evals)
        return RMHS_ERR_ARG;
    for (i = 0; i < count; i++)
        out->peers[i] = evals[i];
    aggregate_combine(out, (uint8_t)count);
    return RMHS_ERR_OK;
}

uint8_t rm_hs_worst_verdict(const uint8_t *verdicts, size_t count) {
    uint8_t worst = RMHS_OK;
    size_t i;
    if (!verdicts)
        return RMHS_OK;
    for (i = 0; i < count; i++) {
        if (verdicts[i] > RMHS_BLOCK)
            return RMHS_BLOCK;
        worst = worst_of(worst, verdicts[i]);
    }
    return worst;
}

int rm_hs_answer_from_eval(const RmHsPeerEval *ev, uint32_t request_id, uint64_t responder_instance,
                           uint32_t mapping_version, const uint8_t mapping_digest[16], bool responder_supports_v2,
                           RmHsAnswer *out) {
    size_t i;
    if (!ev || !mapping_digest || !out)
        return RMHS_ERR_ARG;
    if (ev->verdict > RMHS_BLOCK || ev->result_count > RMHS_MAX_DEPS || ev->reason_count > RMHS_MAX_REASONS)
        return RMHS_ERR_ARG;
    memset(out, 0, sizeof *out);
    out->request_id = request_id;
    out->verdict = ev->verdict;
    out->supports_v2 = responder_supports_v2;
    out->result_count = ev->result_count;
    out->reason_count = ev->reason_count;
    out->resolved_count = 0;
    out->responder_instance = responder_instance;
    out->mapping_version = mapping_version;
    memcpy(out->mapping_digest, mapping_digest, 16);
    for (i = 0; i < ev->result_count; i++)
        out->results[i] = ev->results[i];
    for (i = 0; i < ev->reason_count; i++)
        out->reasons[i] = ev->reasons[i];
    return RMHS_ERR_OK;
}

/* ---- summaries ----------------------------------------------------------------------------------- */

typedef struct SumBuf {
    char *out;
    size_t cap;
    size_t len;
} SumBuf;

static void sb_putc(SumBuf *b, char c) {
    if (b->out && b->len + 1 < b->cap)
        b->out[b->len] = c;
    b->len++;
}

static void sb_puts(SumBuf *b, const char *s) {
    while (*s)
        sb_putc(b, *s++);
}

static void sb_put_u32(SumBuf *b, uint32_t v) {
    char tmp[10];
    int n = 0;
    if (v == 0) {
        sb_putc(b, '0');
        return;
    }
    while (v > 0) {
        tmp[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    }
    while (n > 0)
        sb_putc(b, tmp[--n]);
}

static void sb_item(SumBuf *b, uint8_t category, uint32_t id, const char *key) {
    sb_puts(b, rm_hs_category_name(category));
    sb_putc(b, ':');
    if (key && key[0])
        sb_puts(b, key);
    else
        sb_put_u32(b, id);
}

static void sb_finish(SumBuf *b) {
    if (b->out && b->cap > 0) {
        size_t at = b->len < b->cap ? b->len : b->cap - 1;
        b->out[at] = 0;
    }
}

static bool same_result_identity(const RmHsResult *a, const RmHsResult *b) {
    return a->reason == b->reason && a->category == b->category && a->id == b->id && strcmp(a->key, b->key) == 0;
}

size_t rm_hs_format_peer_summary(const RmHsPeerEval *ev, char *out, size_t cap) {
    SumBuf b;
    uint8_t r;
    b.out = out;
    b.cap = cap;
    b.len = 0;
    if (!ev) {
        sb_finish(&b);
        return b.len;
    }
    sb_puts(&b, "verdict=");
    sb_puts(&b, rm_hs_verdict_name(ev->verdict));
    for (r = RMHS_REASON_MISSING; r <= RMHS_REASON_ADVISORY; r++) {
        bool started = false;
        uint8_t i;
        for (i = 0; i < ev->result_count; i++) {
            uint8_t j;
            bool dup = false;
            if (ev->results[i].reason != r)
                continue;
            for (j = 0; j < i; j++) {
                if (same_result_identity(&ev->results[j], &ev->results[i])) {
                    dup = true;
                    break;
                }
            }
            if (dup)
                continue;
            if (!started) {
                sb_putc(&b, ' ');
                sb_puts(&b, rm_hs_reason_name(r));
                sb_putc(&b, '=');
                started = true;
            } else {
                sb_putc(&b, ',');
            }
            sb_item(&b, ev->results[i].category, ev->results[i].id, ev->results[i].key);
        }
        if (!started && reason_in_list(r, ev->reasons, ev->reason_count)) {
            sb_putc(&b, ' ');
            sb_puts(&b, rm_hs_reason_name(r));
        }
    }
    sb_finish(&b);
    return b.len;
}

size_t rm_hs_format_aggregate_summary(const RmHsAggregate *agg, char *out, size_t cap) {
    SumBuf b;
    uint8_t r, p;
    b.out = out;
    b.cap = cap;
    b.len = 0;
    if (!agg) {
        sb_finish(&b);
        return b.len;
    }
    sb_puts(&b, "verdict=");
    sb_puts(&b, rm_hs_verdict_name(agg->verdict));
    sb_puts(&b, " peers=");
    sb_put_u32(&b, agg->peer_count);
    for (r = RMHS_REASON_MISSING; r <= RMHS_REASON_ADVISORY; r++) {
        bool started = false;
        for (p = 0; p < agg->peer_count; p++) {
            uint8_t i;
            for (i = 0; i < agg->peers[p].result_count; i++) {
                const RmHsResult *cand = &agg->peers[p].results[i];
                bool dup = false;
                uint8_t pp;
                if (cand->reason != r)
                    continue;
                for (pp = 0; pp < p && !dup; pp++) {
                    uint8_t j;
                    for (j = 0; j < agg->peers[pp].result_count; j++) {
                        if (same_result_identity(&agg->peers[pp].results[j], cand)) {
                            dup = true;
                            break;
                        }
                    }
                }
                if (!dup) {
                    uint8_t j;
                    for (j = 0; j < i; j++) {
                        if (same_result_identity(&agg->peers[p].results[j], cand)) {
                            dup = true;
                            break;
                        }
                    }
                }
                if (dup)
                    continue;
                if (!started) {
                    sb_putc(&b, ' ');
                    sb_puts(&b, rm_hs_reason_name(r));
                    sb_putc(&b, '=');
                    started = true;
                } else {
                    sb_putc(&b, ',');
                }
                sb_item(&b, cand->category, cand->id, cand->key);
            }
        }
        if (!started && reason_in_list(r, agg->reasons, agg->reason_count)) {
            sb_putc(&b, ' ');
            sb_puts(&b, rm_hs_reason_name(r));
        }
    }
    sb_finish(&b);
    return b.len;
}

/* ---- dependencies/format digest ------------------------------------------------------------------ */

static uint64_t fnv1a_byte(uint64_t h, uint8_t b) {
    h ^= (uint64_t)b;
    h *= 1099511628211ULL;
    return h;
}

static uint64_t fnv1a_u32(uint64_t h, uint32_t v) {
    int i;
    for (i = 0; i < 4; i++)
        h = fnv1a_byte(h, (uint8_t)((v >> (8 * i)) & 0xffu));
    return h;
}

static uint64_t fnv1a_bytes(uint64_t h, const uint8_t *p, size_t n) {
    size_t i;
    for (i = 0; i < n; i++)
        h = fnv1a_byte(h, p[i]);
    return h;
}

void rm_hs_deps_digest(const RmHsDep *deps, size_t dep_count, const RmHsFormatReq *fmt, uint8_t out[16]) {
    uint64_t h1 = 1469598103934665603ULL;
    uint64_t h2 = 0xcbf29ce484222325ULL;
    RmHsFormatReq zero;
    size_t i;
    if (!out)
        return;
    if (!deps)
        dep_count = 0;
    if (!fmt) {
        memset(&zero, 0, sizeof zero);
        fmt = &zero;
    }
    if (dep_count > RMHS_MAX_DEPS)
        dep_count = RMHS_MAX_DEPS;
    h1 = fnv1a_u32(h1, (uint32_t)dep_count);
    h2 = fnv1a_u32(h2, (uint32_t)dep_count);
    for (i = 0; i < dep_count; i++) {
        const RmHsDep *d = &deps[i];
        size_t n = 0, j;
        uint8_t buf[8];
        if (d->key[0] != 0)
            (void)key_str_len(d->key, &n);
        buf[0] = d->category;
        buf[1] = d->flags;
        buf[2] = (uint8_t)(n & 0xffu);
        buf[3] = (uint8_t)((n >> 8) & 0xffu);
        h1 = fnv1a_bytes(h1, buf, 4);
        h2 = fnv1a_bytes(h2, buf, 4);
        wr32(buf, d->id);
        h1 = fnv1a_bytes(h1, buf, 4);
        wr32(buf, d->version_or_hash);
        h2 = fnv1a_bytes(h2, buf, 4);
        h1 = fnv1a_bytes(h1, buf, 4);
        h2 = fnv1a_bytes(h2, (const uint8_t *)d->key, n);
        for (j = 0; j < n; j++)
            h1 = fnv1a_byte(h1, (uint8_t)d->key[j]);
    }
    h1 = fnv1a_byte(h1, fmt->content_v2 ? 1u : 0u);
    h1 = fnv1a_byte(h1, fmt->wid_min);
    h1 = fnv1a_byte(h1, fmt->save_min);
    h1 = fnv1a_byte(h1, fmt->icon_min);
    h2 = fnv1a_byte(h2, fmt->content_v2 ? 1u : 0u);
    h2 = fnv1a_byte(h2, fmt->wid_min);
    h2 = fnv1a_byte(h2, fmt->save_min);
    h2 = fnv1a_byte(h2, fmt->icon_min);
    h2 ^= h1;
    wr64(out, h1);
    wr64(out + 8, h2);
}

/* ---- state machine ------------------------------------------------------------------------------- */

static void invalidate_answers(RmHsState *st, uint64_t instance, uint32_t ip) {
    size_t i;
    for (i = 0; i < RMHS_MAX_ANSWERS; i++) {
        RmHsCachedAnswer *a = &st->answers[i];
        if (!a->used)
            continue;
        if (a->peer_instance == instance || a->peer_ip == ip) {
            memset(a, 0, sizeof *a);
            st->stats.answers_invalidated++;
        }
    }
}

static bool clear_request(RmHsState *st, uint32_t request_id) {
    size_t i;
    bool removed = false;
    for (i = 0; i < RMHS_MAX_PENDING; i++) {
        if (st->pending[i].used && st->pending[i].request_id == request_id) {
            memset(&st->pending[i], 0, sizeof st->pending[i]);
            removed = true;
        }
    }
    for (i = 0; i < RMHS_MAX_ANSWERS; i++) {
        if (st->answers[i].used && st->answers[i].request_id == request_id) {
            memset(&st->answers[i], 0, sizeof st->answers[i]);
            st->stats.answers_invalidated++;
            removed = true;
        }
    }
    return removed;
}

void rm_hs_state_init(RmHsState *st, bool enabled, uint64_t local_instance, uint32_t local_ip) {
    if (!st)
        return;
    memset(st, 0, sizeof *st);
    st->enabled = enabled;
    st->local_instance = local_instance;
    st->local_ip = local_ip;
}

void rm_hs_state_reset_stats(RmHsState *st) {
    if (!st)
        return;
    memset(&st->stats, 0, sizeof st->stats);
}

void rm_hs_state_expire(RmHsState *st, uint64_t now_ms) {
    size_t i;
    if (!st)
        return;
    for (i = 0; i < RMHS_MAX_PEERS; i++) {
        RmHsPeer *p = &st->peers[i];
        if (!p->used)
            continue;
        if (!within_ttl(now_ms, p->seen_ms, RMHS_HELLO_TTL_MS)) {
            invalidate_answers(st, p->instance, p->ip);
            memset(p, 0, sizeof *p);
            st->stats.peers_expired++;
        }
    }
    for (i = 0; i < RMHS_MAX_PENDING; i++) {
        RmHsPendingQuery *q = &st->pending[i];
        if (q->used && !within_ttl(now_ms, q->started_ms, RMHS_ANSWER_TTL_MS))
            memset(q, 0, sizeof *q);
    }
    for (i = 0; i < RMHS_MAX_ANSWERS; i++) {
        RmHsCachedAnswer *a = &st->answers[i];
        if (a->used && !within_ttl(now_ms, a->stored_ms, RMHS_ANSWER_TTL_MS)) {
            memset(a, 0, sizeof *a);
            st->stats.answers_expired++;
        }
    }
}

const RmHsPeer *rm_hs_state_peer(const RmHsState *st, uint32_t ip, uint64_t now_ms) {
    size_t i;
    if (!st)
        return NULL;
    for (i = 0; i < RMHS_MAX_PEERS; i++) {
        const RmHsPeer *p = &st->peers[i];
        if (p->used && p->ip == ip && within_ttl(now_ms, p->seen_ms, RMHS_HELLO_TTL_MS))
            return p;
    }
    return NULL;
}

size_t rm_hs_state_peer_count(const RmHsState *st, uint64_t now_ms) {
    size_t i, n = 0;
    if (!st)
        return 0;
    for (i = 0; i < RMHS_MAX_PEERS; i++) {
        if (st->peers[i].used && within_ttl(now_ms, st->peers[i].seen_ms, RMHS_HELLO_TTL_MS))
            n++;
    }
    return n;
}

size_t rm_hs_state_peers(const RmHsState *st, uint64_t now_ms, RmHsPeer *out, size_t cap) {
    size_t i, n = 0;
    if (!st || !out)
        return 0;
    for (i = 0; i < RMHS_MAX_PEERS && n < cap; i++) {
        if (st->peers[i].used && within_ttl(now_ms, st->peers[i].seen_ms, RMHS_HELLO_TTL_MS))
            out[n++] = st->peers[i];
    }
    return n;
}

static bool hello_same(const RmHsHello *a, const RmHsHello *b) {
    return a->instance == b->instance && a->ip == b->ip && a->mapping_version == b->mapping_version &&
           memcmp(a->mapping_digest, b->mapping_digest, 16) == 0 && a->abi_actual == b->abi_actual &&
           a->abi_min == b->abi_min && a->abi_max == b->abi_max && a->content_fmt == b->content_fmt &&
           a->wid_ver == b->wid_ver && a->save_ver == b->save_ver && a->icon_bits == b->icon_bits &&
           a->supports_v2 == b->supports_v2 && a->lag_comp == b->lag_comp;
}

static bool rate_take(RmHsState *st, uint64_t now_ms) {
    RmHsRateLimit *rl = &st->rate;
    if (!rl->started) {
        rl->started = true;
        rl->tokens = RMHS_RATE_BURST;
        rl->last_ms = now_ms;
    }
    if (now_ms >= rl->last_ms) {
        uint64_t elapsed = now_ms - rl->last_ms;
        uint64_t add;
        if (elapsed > 600000u)
            elapsed = 600000u; /* cap the refill horizon so huge/odd timestamps cannot overflow */
        add = elapsed * RMHS_RATE_PER_SEC / 1000u;
        if (add > 0) {
            uint64_t total = (uint64_t)rl->tokens + add;
            if (total >= RMHS_RATE_BURST) {
                rl->tokens = RMHS_RATE_BURST;
                rl->last_ms = now_ms;
            } else {
                rl->tokens = (uint32_t)total;
                rl->last_ms += add * 1000u / RMHS_RATE_PER_SEC;
            }
        }
    }
    if (rl->tokens == 0)
        return false;
    rl->tokens--;
    return true;
}

static void event_drop(RmHsEvent *e, int code) {
    e->kind = RMHS_EVT_DROP;
    e->result = code;
}

static void event_deliver(RmHsEvent *e, int code, uint8_t kind) {
    e->kind = kind;
    e->result = code;
}

int rm_hs_state_ingest(RmHsState *st, const uint8_t *pkt, size_t len, uint32_t from_ip, uint64_t now_ms,
                       RmHsEvent *ev) {
    RmHsEvent local_ev;
    RmHsEvent *e;
    RmHsHeader hd;
    int rc;
    if (!st)
        return RMHS_ERR_ARG;
    e = ev ? ev : &local_ev;
    memset(e, 0, sizeof *e);
    e->from_ip = from_ip;
    e->now_ms = now_ms;
    if (!st->enabled) {
        st->stats.dropped_disabled++;
        event_drop(e, RMHS_INGEST_DROP_DISABLED);
        return e->result;
    }
    rm_hs_state_expire(st, now_ms);
    if (st->local_ip != 0 && from_ip == st->local_ip) {
        st->stats.dropped_self++;
        event_drop(e, RMHS_INGEST_DROP_SELF);
        return e->result;
    }
    if (!rate_take(st, now_ms)) {
        st->stats.dropped_rate_limit++;
        event_drop(e, RMHS_INGEST_DROP_RATE_LIMIT);
        return e->result;
    }
    if (!pkt || len == 0) {
        st->stats.dropped_malformed++;
        event_drop(e, RMHS_INGEST_DROP_MALFORMED);
        return e->result;
    }
    rc = rm_hs_header_parse(pkt, len, &hd);
    if (rc != RMHS_ERR_OK) {
        st->stats.dropped_malformed++;
        event_drop(e, RMHS_INGEST_DROP_MALFORMED);
        return e->result;
    }

    if (hd.type == RMHS_HELLO) {
        RmHsHello *h = &e->u.hello;
        RmHsPeer *by_ip = NULL, *by_inst = NULL, *slot = NULL;
        size_t i;
        rc = rm_hs_decode_hello(pkt, len, h);
        if (rc != RMHS_ERR_OK) {
            memset(h, 0, sizeof *h);
            st->stats.dropped_malformed++;
            event_drop(e, RMHS_INGEST_DROP_MALFORMED);
            return e->result;
        }
        if (h->ip != from_ip) {
            memset(h, 0, sizeof *h);
            st->stats.dropped_spoofed++;
            event_drop(e, RMHS_INGEST_DROP_SPOOFED);
            return e->result;
        }
        if ((st->local_ip != 0 && h->ip == st->local_ip) ||
            (st->local_instance != 0 && h->instance == st->local_instance)) {
            memset(h, 0, sizeof *h);
            st->stats.dropped_self++;
            event_drop(e, RMHS_INGEST_DROP_SELF);
            return e->result;
        }
        for (i = 0; i < RMHS_MAX_PEERS; i++) {
            RmHsPeer *p = &st->peers[i];
            if (!p->used)
                continue;
            if (p->ip == from_ip && !by_ip)
                by_ip = p;
            if (p->instance == h->instance && !by_inst)
                by_inst = p;
        }
        if (by_ip && by_inst && by_ip != by_inst) {
            /* The same instance moved to this ip while an old-ip entry exists: drop the old entry. */
            invalidate_answers(st, by_inst->instance, by_inst->ip);
            memset(by_inst, 0, sizeof *by_inst);
        }
        slot = by_ip ? by_ip : by_inst;
        if (slot) {
            bool changed = !hello_same(&slot->hello, h) || slot->ip != from_ip;
            bool instance_changed = slot->instance != h->instance;
            if (changed) {
                invalidate_answers(st, slot->instance, slot->ip);
                invalidate_answers(st, h->instance, h->ip);
                st->stats.hello_updated++;
            } else {
                st->stats.hello_duplicate++;
            }
            slot->hello = *h;
            slot->ip = from_ip;
            slot->instance = h->instance;
            slot->seen_ms = now_ms;
            slot->hello_count = instance_changed ? 1u : slot->hello_count + 1u;
            st->stats.hello_rx++;
        } else {
            RmHsPeer *free_slot = NULL;
            size_t oldest = 0;
            for (i = 0; i < RMHS_MAX_PEERS; i++) {
                if (!st->peers[i].used) {
                    free_slot = &st->peers[i];
                    break;
                }
            }
            if (!free_slot) {
                for (i = 1; i < RMHS_MAX_PEERS; i++) {
                    if (st->peers[i].seen_ms < st->peers[oldest].seen_ms)
                        oldest = i;
                }
                free_slot = &st->peers[oldest];
                invalidate_answers(st, free_slot->instance, free_slot->ip);
                memset(free_slot, 0, sizeof *free_slot);
                st->stats.peers_evicted++;
            }
            free_slot->used = true;
            free_slot->ip = from_ip;
            free_slot->instance = h->instance;
            free_slot->hello = *h;
            free_slot->seen_ms = now_ms;
            free_slot->hello_count = 1;
            st->stats.hello_rx++;
        }
        event_deliver(e, RMHS_INGEST_HELLO, RMHS_EVT_HELLO);
        return e->result;
    }

    if (hd.type == RMHS_QUERY) {
        RmHsQuery *q = &e->u.query;
        rc = rm_hs_decode_query(pkt, len, q);
        if (rc != RMHS_ERR_OK) {
            memset(q, 0, sizeof *q);
            st->stats.dropped_malformed++;
            event_drop(e, RMHS_INGEST_DROP_MALFORMED);
            return e->result;
        }
        st->stats.query_rx++;
        event_deliver(e, RMHS_INGEST_QUERY, RMHS_EVT_QUERY);
        return e->result;
    }

    /* ANSWER */
    {
        RmHsAnswer *a = &e->u.answer;
        RmHsPeer *peer = NULL;
        RmHsPendingQuery *pq = NULL;
        RmHsCachedAnswer *ca = NULL;
        size_t i;
        rc = rm_hs_decode_answer(pkt, len, a);
        if (rc != RMHS_ERR_OK) {
            memset(a, 0, sizeof *a);
            st->stats.dropped_malformed++;
            event_drop(e, RMHS_INGEST_DROP_MALFORMED);
            return e->result;
        }
        if (st->local_instance != 0 && a->responder_instance == st->local_instance) {
            memset(a, 0, sizeof *a);
            st->stats.dropped_self++;
            event_drop(e, RMHS_INGEST_DROP_SELF);
            return e->result;
        }
        for (i = 0; i < RMHS_MAX_PEERS; i++) {
            RmHsPeer *p = &st->peers[i];
            if (p->used && p->ip == from_ip) {
                peer = p;
                break;
            }
        }
        if (!peer || !within_ttl(now_ms, peer->seen_ms, RMHS_HELLO_TTL_MS) ||
            peer->instance != a->responder_instance ||
            memcmp(peer->hello.mapping_digest, a->mapping_digest, 16) != 0) {
            memset(a, 0, sizeof *a);
            st->stats.dropped_stale++;
            event_drop(e, RMHS_INGEST_DROP_STALE);
            return e->result;
        }
        for (i = 0; i < RMHS_MAX_PENDING; i++) {
            RmHsPendingQuery *q = &st->pending[i];
            if (q->used && q->request_id == a->request_id && within_ttl(now_ms, q->started_ms, RMHS_ANSWER_TTL_MS)) {
                pq = q;
                break;
            }
        }
        if (!pq) {
            memset(a, 0, sizeof *a);
            st->stats.dropped_stale++;
            event_drop(e, RMHS_INGEST_DROP_STALE);
            return e->result;
        }
        for (i = 0; i < RMHS_MAX_ANSWERS; i++) {
            RmHsCachedAnswer *c = &st->answers[i];
            if (c->used && c->request_id == a->request_id && c->peer_instance == a->responder_instance &&
                memcmp(c->mapping_digest, a->mapping_digest, 16) == 0 &&
                memcmp(c->deps_digest, pq->deps_digest, 16) == 0) {
                ca = c;
                break;
            }
        }
        if (!ca) {
            for (i = 0; i < RMHS_MAX_ANSWERS; i++) {
                if (!st->answers[i].used) {
                    ca = &st->answers[i];
                    break;
                }
            }
        }
        if (!ca) {
            size_t oldest = 0;
            for (i = 1; i < RMHS_MAX_ANSWERS; i++) {
                if (st->answers[i].stored_ms < st->answers[oldest].stored_ms)
                    oldest = i;
            }
            ca = &st->answers[oldest];
        }
        memset(ca, 0, sizeof *ca);
        ca->used = true;
        ca->request_id = a->request_id;
        ca->peer_ip = from_ip;
        ca->peer_instance = a->responder_instance;
        memcpy(ca->mapping_digest, a->mapping_digest, 16);
        memcpy(ca->deps_digest, pq->deps_digest, 16);
        ca->verdict = a->verdict;
        ca->reason_count = a->reason_count;
        if (a->reason_count > 0)
            memcpy(ca->reasons, a->reasons, a->reason_count);
        ca->stored_ms = now_ms;
        st->stats.answer_rx++;
        st->stats.answer_cached++;
        e->answer_cached = true;
        e->cached = *ca;
        event_deliver(e, RMHS_INGEST_ANSWER, RMHS_EVT_ANSWER);
        return e->result;
    }
}

int rm_hs_state_begin_query(RmHsState *st, uint32_t request_id, const uint8_t deps_digest[16], uint64_t now_ms) {
    RmHsPendingQuery *pq = NULL;
    size_t i;
    if (!st || !deps_digest)
        return RMHS_ERR_ARG;
    rm_hs_state_expire(st, now_ms);
    /* Requery: a new/refreshed QUERY invalidates cached answers for this request_id. */
    for (i = 0; i < RMHS_MAX_ANSWERS; i++) {
        if (st->answers[i].used && st->answers[i].request_id == request_id) {
            memset(&st->answers[i], 0, sizeof st->answers[i]);
            st->stats.answers_invalidated++;
        }
    }
    for (i = 0; i < RMHS_MAX_PENDING; i++) {
        if (st->pending[i].used && st->pending[i].request_id == request_id) {
            pq = &st->pending[i];
            break;
        }
    }
    if (!pq) {
        for (i = 0; i < RMHS_MAX_PENDING; i++) {
            if (!st->pending[i].used) {
                pq = &st->pending[i];
                break;
            }
        }
    }
    if (!pq) {
        size_t oldest = 0;
        for (i = 1; i < RMHS_MAX_PENDING; i++) {
            if (st->pending[i].started_ms < st->pending[oldest].started_ms)
                oldest = i;
        }
        pq = &st->pending[oldest];
    }
    memset(pq, 0, sizeof *pq);
    pq->used = true;
    pq->request_id = request_id;
    memcpy(pq->deps_digest, deps_digest, 16);
    pq->started_ms = now_ms;
    return RMHS_ERR_OK;
}

bool rm_hs_state_clear_query(RmHsState *st, uint32_t request_id) {
    if (!st)
        return false;
    return clear_request(st, request_id);
}

bool rm_hs_state_lookup_answer(const RmHsState *st, uint32_t request_id, uint64_t peer_instance,
                               const uint8_t mapping_digest[16], const uint8_t deps_digest[16], uint64_t now_ms,
                               RmHsCachedAnswer *out) {
    size_t i;
    if (!st || !mapping_digest || !deps_digest)
        return false;
    for (i = 0; i < RMHS_MAX_ANSWERS; i++) {
        const RmHsCachedAnswer *a = &st->answers[i];
        const RmHsPeer *p;
        bool peer_fresh = false;
        if (!a->used)
            continue;
        if (a->request_id != request_id || a->peer_instance != peer_instance)
            continue;
        if (memcmp(a->mapping_digest, mapping_digest, 16) != 0 || memcmp(a->deps_digest, deps_digest, 16) != 0)
            continue;
        if (!within_ttl(now_ms, a->stored_ms, RMHS_ANSWER_TTL_MS))
            continue;
        /* The peer must still be present with a fresh HELLO for this instance: a peer that left or whose HELLO
         * expired must not keep feeding cached answers (expire/removal invalidate eagerly; this also covers a
         * caller that only looks up without expiring). */
        for (p = st->peers; p < st->peers + RMHS_MAX_PEERS; p++) {
            if (p->used && p->ip == a->peer_ip && p->instance == a->peer_instance &&
                within_ttl(now_ms, p->seen_ms, RMHS_HELLO_TTL_MS)) {
                peer_fresh = true;
                break;
            }
        }
        if (!peer_fresh)
            continue;
        if (out)
            *out = *a;
        return true;
    }
    return false;
}

bool rm_hs_state_remove_peer(RmHsState *st, uint32_t ip, uint64_t now_ms) {
    size_t i;
    if (!st)
        return false;
    rm_hs_state_expire(st, now_ms);
    for (i = 0; i < RMHS_MAX_PEERS; i++) {
        RmHsPeer *p = &st->peers[i];
        if (p->used && p->ip == ip) {
            invalidate_answers(st, p->instance, p->ip);
            memset(p, 0, sizeof *p);
            return true;
        }
    }
    return false;
}
