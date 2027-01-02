// B4-min handshake host layer: HELLO exchange, QUERY/ANSWER responder and requester gate state machine on top of
// mod_handshake.c + mod_handshake_deps.c. No OS/network/clock/environment/file/heap calls; all effects go through
// RmHsHostOps. See mod_handshake_host.h.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "mod_handshake_host.h"

/* ---- report binding (process-wide compatibility-report accessor; no effect on handshake logic) --------------- */

static const RmHsHost *g_report_host;
static RmHsHostLockFn g_report_lock, g_report_unlock;
static void *g_report_lock_ctx;

/* ---- formatting helpers -------------------------------------------------------------------------------------- */

typedef struct HsBuf {
    char *out;
    size_t cap;
    size_t len;
} HsBuf;

static void hb_putc(HsBuf *b, char c) {
    if (b->out && b->cap && b->len + 1 < b->cap) b->out[b->len] = c;
    b->len++;
}

static void hb_puts(HsBuf *b, const char *s) {
    if (!s) return;
    for (; *s; s++) hb_putc(b, *s);
}

static void hb_json_str(HsBuf *b, const char *s) {
    hb_putc(b, '"');
    if (s) {
        for (; *s; s++) {
            unsigned char c = (unsigned char)*s;
            if (c == '"' || c == '\\') {
                hb_putc(b, '\\');
                hb_putc(b, (char)c);
            } else if (c >= 0x20u && c < 0x7fu) {
                hb_putc(b, (char)c);
            } else {
                hb_putc(b, ' ');
            }
        }
    }
    hb_putc(b, '"');
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 2, 3)))
#endif
static void hb_printf(HsBuf *b, const char *fmt, ...) {
    char tmp[256];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if ((size_t)n < sizeof tmp) {
        for (size_t i = 0; i < (size_t)n; i++) hb_putc(b, tmp[i]);
        return;
    }
    for (size_t i = 0; i + 1 < sizeof tmp; i++) hb_putc(b, tmp[i]);
    b->len += (size_t)n - (sizeof tmp - 1);
}

static size_t hb_finish(HsBuf *b) {
    if (b->out && b->cap) b->out[b->len < b->cap ? b->len : b->cap - 1] = 0;
    return b->len;
}

static const char *hs_hexdigits = "0123456789abcdef";

static void hs_hex16(char out[33], const uint8_t d[16]) {
    for (int i = 0; i < 16; i++) {
        out[2 * i] = hs_hexdigits[d[i] >> 4];
        out[2 * i + 1] = hs_hexdigits[d[i] & 15];
    }
    out[32] = 0;
}

static void hs_fmt_ip(char out[16], uint32_t ip) {
    snprintf(out, 16, "%u.%u.%u.%u", (unsigned)((ip >> 24) & 255u), (unsigned)((ip >> 16) & 255u),
             (unsigned)((ip >> 8) & 255u), (unsigned)(ip & 255u));
}

static const char *hs_lag_name(uint8_t lag) {
    switch (lag) {
    case RMHS_LAG_ON: return "on";
    case RMHS_LAG_OFF: return "off";
    default: return "unknown";
    }
}

static const char *hs_mode_name(uint8_t mode) {
    switch (mode) {
    case RMHS_MODE_DEPART: return "depart";
    case RMHS_MODE_JOIN: return "join";
    case RMHS_MODE_MIDJOIN: return "midjoin";
    default: return "unknown";
    }
}

/* ---- small helpers ------------------------------------------------------------------------------------------- */

static bool hs_formats_valid(uint8_t content_fmt, uint8_t wid_ver, uint8_t save_ver, uint8_t icon_bits) {
    if (content_fmt != 1 && content_fmt != 2) return false;
    if (wid_ver < 1 || wid_ver > 3) return false;
    if (save_ver < 1 || save_ver > 4) return false;
    if (icon_bits != 8 && icon_bits != 16) return false;
    return true;
}

static void hs_log(RmHsHost *h, const char *line) {
    if (h && h->ops && h->ops->log && line) h->ops->log(h->ctx, line);
}

static bool hs_log_due(bool *seen, uint64_t *last, uint64_t now) {
    if (*seen && now >= *last && now - *last < RM_HS_HOST_LOG_INTERVAL_MS) return false;
    *seen = true;
    *last = now;
    return true;
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 2, 3)))
#endif
static void hs_log_detail(RmHsHost *h, const char *fmt, ...) {
    char line[384];
    va_list ap;
    int n;
    if (!h || !h->detail_log || !h->ops || !h->ops->log || !fmt) return;
    memcpy(line, "detail: ", 8);
    va_start(ap, fmt);
    n = vsnprintf(line + 8, sizeof line - 8, fmt, ap);
    va_end(ap);
    if (n < 0) line[8] = '\0';
    hs_log(h, line);
}

static void hs_fmt_reasons(const uint8_t *reasons, uint8_t count, char *out, size_t cap) {
    size_t len = 0;
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!reasons || count == 0) {
        snprintf(out, cap, "-");
        return;
    }
    for (uint8_t i = 0; i < count && i < RMHS_MAX_REASONS; i++) {
        int w = snprintf(out + len, cap - len, "%s%s", i ? "," : "", rm_hs_reason_name(reasons[i]));
        if (w < 0) break;
        if ((size_t)w >= cap - len) {
            len = cap - 1;
            break;
        }
        len += (size_t)w;
    }
}

static void hs_detail_query_tx(RmHsHost *h, const RmHsHostGate *g, int len, uint32_t to_ip, bool ok, bool retry) {
    char to[16];
    if (to_ip)
        hs_fmt_ip(to, to_ip);
    else
        snprintf(to, sizeof to, "broadcast");
    hs_log_detail(h, "tx=query req=%u mode=%s quest=%u deps=%u flags=0x%02x to=%s len=%d ok=%u retry=%u",
                  (unsigned)g->request_id, hs_mode_name(g->mode), (unsigned)g->quest_id, (unsigned)g->dep_count,
                  (unsigned)(g->need_resolved ? RMHS_QUERY_FLAG_NEED_RESOLVED : 0u), to, len, ok ? 1u : 0u,
                  retry ? 1u : 0u);
}

static bool hs_sent_equal(const RmHsHostSent *a, const RmHsHostSent *b) {
    return a->ip == b->ip && a->mapping_version == b->mapping_version &&
           memcmp(a->mapping_digest, b->mapping_digest, 16) == 0 && a->abi_actual == b->abi_actual &&
           a->abi_min == b->abi_min && a->abi_max == b->abi_max && a->content_fmt == b->content_fmt &&
           a->wid_ver == b->wid_ver && a->save_ver == b->save_ver && a->icon_bits == b->icon_bits &&
           a->lag_comp == b->lag_comp;
}

static void hs_read_current(RmHsHost *h, RmHsHostSent *out, bool *out_mapping_avail) {
    uint32_t mver = 0;
    uint8_t mdig[16] = {0};
    bool mavail = false;
    uint8_t lag = RMHS_LAG_UNKNOWN;
    memset(out, 0, sizeof *out);
    if (h->ops->identity) h->ops->identity(h->ctx, &mver, mdig, &mavail);
    if (!mavail) {
        mver = 0;
        memset(mdig, 0, sizeof mdig);
    }
    if (out_mapping_avail) *out_mapping_avail = mavail;
    if (h->ops->lag_comp) lag = h->ops->lag_comp(h->ctx);
    if (lag != RMHS_LAG_ON && lag != RMHS_LAG_OFF) lag = RMHS_LAG_UNKNOWN;
    out->ip = h->online_ip;
    out->mapping_version = mver;
    memcpy(out->mapping_digest, mdig, sizeof out->mapping_digest);
    out->abi_actual = h->abi_actual;
    out->abi_min = h->abi_min;
    out->abi_max = h->abi_max;
    out->content_fmt = h->content_fmt;
    out->wid_ver = h->wid_ver;
    out->save_ver = h->save_ver;
    out->icon_bits = h->icon_bits;
    out->lag_comp = lag;
}

static void hs_build_hello_from(const RmHsHost *h, const RmHsHostSent *cur, RmHsHello *out) {
    memset(out, 0, sizeof *out);
    out->instance = h->instance;
    out->ip = cur->ip;
    out->mapping_version = cur->mapping_version;
    memcpy(out->mapping_digest, cur->mapping_digest, sizeof out->mapping_digest);
    out->abi_actual = cur->abi_actual;
    out->abi_min = cur->abi_min;
    out->abi_max = cur->abi_max;
    out->content_fmt = cur->content_fmt;
    out->wid_ver = cur->wid_ver;
    out->save_ver = cur->save_ver;
    out->icon_bits = cur->icon_bits;
    out->supports_v2 = false; /* B2 format v2 stays off: header flags bit0 = 0 */
    out->lag_comp = cur->lag_comp;
}

static bool hs_send_to(RmHsHost *h, uint32_t to_ip, const uint8_t *frame, size_t len) {
    if (to_ip != 0 && h->ops->send_unicast) return h->ops->send_unicast(h->ctx, to_ip, frame, len);
    return h->ops->send_broadcast(h->ctx, frame, len);
}

static size_t hs_clear_peers(RmHsHost *h, uint64_t now) {
    RmHsPeer list[RMHS_MAX_PEERS];
    size_t n = rm_hs_state_peers(&h->state, now, list, RMHS_MAX_PEERS);
    size_t removed = 0;
    rm_hs_state_expire(&h->state, now);
    for (size_t i = 0; i < n; i++)
        if (rm_hs_state_remove_peer(&h->state, list[i].ip, now)) removed++;
    return removed;
}

static const char *hs_cat_name(uint8_t cat) {
    switch (cat) {
    case RMHS_CAT_QUEST: return "quest";
    case RMHS_CAT_MAP: return "map";
    case RMHS_CAT_SPECIES: return "species";
    case RMHS_CAT_EQUIPMENT: return "equipment";
    case RMHS_CAT_REWARD: return "reward";
    case RMHS_CAT_BEHAVIOR: return "behavior";
    default: return "item";
    }
}

static void hs_append_issue_text(HsBuf *b, const RmHsGateIssue *it) {
    char target[RMHS_KEY_MAX + 32];
    if (it->key[0]) snprintf(target, sizeof target, "%s", it->key);
    else if (it->id != 0) snprintf(target, sizeof target, "#%u", (unsigned)it->id);
    else snprintf(target, sizeof target, "quest");

    if (it->peer_ip != 0) {
        char ip[16];
        hs_fmt_ip(ip, it->peer_ip);
        hb_printf(b, "[%s] ", ip);
    } else {
        hb_puts(b, "[local] ");
    }

    switch (it->reason) {
    case RMHS_REASON_MISSING:
        hb_printf(b, "missing %s %s", hs_cat_name(it->category), target);
        break;
    case RMHS_REASON_SAME_ID_DIFF_CONTENT:
        if (it->peer_id != 0)
            hb_printf(b, "same id diff content %s %s (local=#%u, peer=#%u)", hs_cat_name(it->category), target,
                      (unsigned)it->id, (unsigned)it->peer_id);
        else
            hb_printf(b, "same id diff content %s %s", hs_cat_name(it->category), target);
        break;
    case RMHS_REASON_FORMAT_UNSUPPORTED:
        if (it->category != 0)
            hb_printf(b, "lacks v2 format for %s %s", hs_cat_name(it->category), target);
        else
            hb_puts(b, "lacks required v2 format support");
        break;
    case RMHS_REASON_BEHAVIOR_MISMATCH:
        hb_printf(b, "behavior mismatch %s %s", hs_cat_name(it->category), target);
        break;
    case RMHS_REASON_MAPPING_CONFLICT:
        if (it->peer_id != 0)
            hb_printf(b, "mapping conflict %s %s (local=#%u, peer=#%u)", hs_cat_name(it->category), target,
                      (unsigned)it->id, (unsigned)it->peer_id);
        else
            hb_printf(b, "mapping conflict %s %s", hs_cat_name(it->category), target);
        break;
    case RMHS_REASON_NO_HANDSHAKE:
        hb_puts(b, "no handshake (legacy/timeout); quest requires v2");
        break;
    case RMHS_REASON_COSMETIC:
        hb_printf(b, "cosmetic fallback %s %s", hs_cat_name(it->category), target);
        break;
    case RMHS_REASON_ADVISORY:
        if (it->category != 0)
            hb_printf(b, "advisory %s %s", hs_cat_name(it->category), target);
        else
            hb_puts(b, "hit-settlement/lag advisory");
        break;
    default:
        hb_printf(b, "%s %s %s", rm_hs_reason_name(it->reason), hs_cat_name(it->category), target);
        break;
    }
}

static void hs_collect_gate_issues(RmHsHostGate *g) {
    g->issue_count = 0;
    g->issue_total = 0;
    g->detail[0] = 0;
    if (g->agg.verdict == RMHS_OK) return;

    {
        size_t np = g->agg.peer_count;
        if (np > RMHS_MAX_PEERS) np = RMHS_MAX_PEERS;
        for (size_t pi = 0; pi < np; pi++) {
            const RmHsPeerEval *pe = &g->agg.peers[pi];
            uint32_t ip = g->self_blocked ? 0u : (pi < g->target_count ? g->target_ips[pi] : 0u);
            size_t added_for_peer = 0;
            size_t nr = pe->result_count;
            if (nr > RMHS_MAX_DEPS) nr = RMHS_MAX_DEPS;
            for (size_t ri = 0; ri < nr; ri++) {
                const RmHsResult *r = &pe->results[ri];
                if (r->reason == RMHS_REASON_NONE) continue;
                added_for_peer++;
                if (g->issue_total < 255u) g->issue_total++;
                if (g->issue_count < RM_HS_GATE_MAX_ISSUES) {
                    RmHsGateIssue *it = &g->issues[g->issue_count++];
                    memset(it, 0, sizeof *it);
                    it->peer_ip = ip;
                    it->category = r->category;
                    it->flags = r->flags;
                    it->reason = r->reason;
                    it->id = r->id;
                    it->peer_id = r->peer_id;
                    snprintf(it->key, sizeof it->key, "%s", r->key);
                }
            }
            /* Include peer-level reasons (e.g. NO_HANDSHAKE, FORMAT_UNSUPPORTED, ADVISORY on DEGRADE) not already
             * captured by per-dep results. */
            if (added_for_peer == 0 || pe->verdict != RMHS_OK) {
                size_t nrs = pe->reason_count;
                if (nrs > RMHS_MAX_REASONS) nrs = RMHS_MAX_REASONS;
                for (size_t k = 0; k < nrs; k++) {
                    uint8_t reason = pe->reasons[k];
                    bool dup = false;
                    if (reason == RMHS_REASON_NONE) continue;
                    if (reason == RMHS_REASON_ADVISORY && pe->verdict == RMHS_OK) continue;
                    for (size_t e = 0; e < g->issue_count; e++) {
                        if (g->issues[e].peer_ip == ip && g->issues[e].reason == reason) {
                            dup = true;
                            break;
                        }
                    }
                    if (dup) continue;
                    if (g->issue_total < 255u) g->issue_total++;
                    if (g->issue_count < RM_HS_GATE_MAX_ISSUES) {
                        RmHsGateIssue *it = &g->issues[g->issue_count++];
                        memset(it, 0, sizeof *it);
                        it->peer_ip = ip;
                        it->reason = reason;
                    }
                }
            }
        }
        /* Defensive fallback if self-block carried no per-dep or peer-level reasons. */
        if (g->self_blocked && g->issue_count == 0) {
            RmHsGateIssue *it = &g->issues[g->issue_count++];
            memset(it, 0, sizeof *it);
            it->peer_ip = 0;
            it->reason = g->agg.reason_count > 0 ? g->agg.reasons[0] : RMHS_REASON_FORMAT_UNSUPPORTED;
            g->issue_total = 1;
        }
    }

    HsBuf b = {g->detail, sizeof g->detail, 0};
    bool has_no_hs = false;
    bool self_only_format = g->self_blocked && g->issue_count > 0;
    for (size_t i = 0; i < g->issue_count; i++) {
        if (i > 0) hb_puts(&b, "; ");
        hs_append_issue_text(&b, &g->issues[i]);
        if (g->issues[i].reason == RMHS_REASON_NO_HANDSHAKE) has_no_hs = true;
        if (g->issues[i].reason != RMHS_REASON_FORMAT_UNSUPPORTED) self_only_format = false;
    }
    if (g->issue_total > g->issue_count)
        hb_printf(&b, "; +%u more", (unsigned)(g->issue_total - g->issue_count));
    if (b.len == 0) hb_puts(&b, g->summary);
    if (g->agg.verdict == RMHS_BLOCK) {
        if (self_only_format)
            hb_puts(&b, ". Use a v1-compatible quest/loadout.");
        else if (has_no_hs)
            hb_puts(&b, ". Use a v1-compatible quest or update both clients.");
        else
            hb_puts(&b, ". Align the listed mod(s) or choose a v1-compatible quest.");
    } else if (g->agg.verdict == RMHS_DEGRADE) {
        hb_puts(&b, ". Optional behavior may degrade; you may continue.");
    }
    (void)hb_finish(&b);
}

static void hs_fill_gate_result(const RmHsHostGate *g, RmHsGateResult *out) {
    if (!out) return;
    memset(out, 0, sizeof *out);
    out->state = g->state;
    out->mode = g->mode;
    out->verdict = g->agg.verdict;
    out->peer_count = g->agg.peer_count;
    out->quest_id = g->quest_id;
    out->request_id = g->request_id;
    out->timed_out = g->timed_out;
    out->self_blocked = g->self_blocked;
    out->reason_count = g->agg.reason_count;
    if (out->reason_count > RMHS_MAX_REASONS) out->reason_count = RMHS_MAX_REASONS;
    for (size_t i = 0; i < out->reason_count; i++) out->reasons[i] = g->agg.reasons[i];
    snprintf(out->summary, sizeof out->summary, "%s", g->summary);
    out->issue_count = g->issue_count;
    if (out->issue_count > RM_HS_GATE_MAX_ISSUES) out->issue_count = RM_HS_GATE_MAX_ISSUES;
    out->issue_total = g->issue_total;
    for (size_t i = 0; i < out->issue_count; i++) out->issues[i] = g->issues[i];
    snprintf(out->detail, sizeof out->detail, "%s", g->detail);
}

static void hs_gate_finalize(RmHsHost *h, const char *log_prefix) {
    RmHsHostGate *g = &h->gate;
    if (g->target_count > 0) {
        RmHsPeerEval tmp[RMHS_MAX_PEERS];
        size_t n = g->target_count > RMHS_MAX_PEERS ? RMHS_MAX_PEERS : g->target_count;
        for (size_t i = 0; i < n; i++) tmp[i] = g->agg.peers[i];
        (void)rm_hs_aggregate(tmp, n, &g->agg);
    }
    (void)rm_hs_format_aggregate_summary(&g->agg, g->summary, sizeof g->summary);
    hs_collect_gate_issues(g);
    g->state = RMHS_GATE_DONE;
    if (g->request_id != 0) (void)rm_hs_state_clear_query(&h->state, g->request_id);
    hs_fill_gate_result(g, &h->last_gate);
    h->has_last_gate = true;
    {
        char line[320];
        snprintf(line, sizeof line, "%s: mode=%s quest=%u %s", log_prefix ? log_prefix : "gate done",
                 hs_mode_name(g->mode), (unsigned)g->quest_id, g->summary);
        hs_log(h, line);
    }
    {
        char reasons[160];
        hs_fmt_reasons(g->agg.reasons, g->agg.reason_count, reasons, sizeof reasons);
        hs_log_detail(h, "gate final req=%u mode=%s quest=%u verdict=%s peers=%u self_blocked=%u timed_out=%u reasons=%s",
                      (unsigned)g->request_id, hs_mode_name(g->mode), (unsigned)g->quest_id,
                      rm_hs_verdict_name(g->agg.verdict), (unsigned)g->agg.peer_count, g->self_blocked ? 1u : 0u,
                      g->timed_out ? 1u : 0u, reasons);
    }
}

static void hs_make_eval_opts(RmHsHost *h, bool hit_settlement, RmHsEvalOptions *opts) {
    RmHsHostSent cur;
    bool mavail = false;
    hs_read_current(h, &cur, &mavail);
    rm_hs_eval_options_init(opts);
    opts->enabled = h->enabled;
    opts->local_lag_comp = cur.lag_comp != RMHS_LAG_OFF;
    opts->hit_settlement = hit_settlement;
    opts->local_mapping_known = mavail;
    opts->local_mapping_version = cur.mapping_version;
    memcpy(opts->local_mapping_digest, cur.mapping_digest, 16);
}

static bool hs_send_gate_query(RmHsHost *h, bool only_unanswered) {
    RmHsHostGate *g = &h->gate;
    RmHsQuery q;
    uint8_t frame[RMHS_MAX_FRAME];
    int flen;
    bool any_ok = false;

    memset(&q, 0, sizeof q);
    q.request_id = g->request_id;
    q.mode = g->mode;
    q.flags = g->need_resolved ? (uint8_t)RMHS_QUERY_FLAG_NEED_RESOLVED : 0u;
    q.supports_v2 = false;
    q.dep_count = (uint8_t)g->dep_count;
    for (size_t i = 0; i < g->dep_count; i++) q.deps[i] = g->deps[i];
    flen = rm_hs_encode_query(frame, sizeof frame, &q);
    if (flen <= 0) {
        h->send_fail++;
        return false;
    }
    if (g->target_count == 1) {
        if (!only_unanswered || !g->answered[0]) {
            bool ok = hs_send_to(h, g->target_ips[0], frame, (size_t)flen);
            hs_detail_query_tx(h, g, flen, h->ops->send_unicast ? g->target_ips[0] : 0, ok, only_unanswered);
            if (ok) {
                h->query_tx++;
                any_ok = true;
            } else {
                h->send_fail++;
            }
        }
    } else if (h->ops->send_unicast) {
        for (size_t i = 0; i < g->target_count; i++) {
            bool ok;
            if (only_unanswered && g->answered[i]) continue;
            ok = h->ops->send_unicast(h->ctx, g->target_ips[i], frame, (size_t)flen);
            hs_detail_query_tx(h, g, flen, g->target_ips[i], ok, only_unanswered);
            if (ok) {
                h->query_tx++;
                any_ok = true;
            } else {
                h->send_fail++;
            }
        }
    } else {
        bool ok = h->ops->send_broadcast(h->ctx, frame, (size_t)flen);
        hs_detail_query_tx(h, g, flen, 0, ok, only_unanswered);
        if (ok) {
            h->query_tx++;
            any_ok = true;
        } else {
            h->send_fail++;
        }
    }
    return any_ok;
}

/* ---- lifecycle ----------------------------------------------------------------------------------------------- */

int rm_hs_host_init(RmHsHost *h, const RmHsHostOps *ops, void *ctx, const RmHsHostConfig *cfg) {
    if (!h || !ops || !cfg) return RMHS_ERR_ARG;
    if (!ops->net_up || !ops->own_ip || !ops->now_ms || !ops->send_broadcast) return RMHS_ERR_ARG;
    if (!hs_formats_valid(cfg->content_fmt, cfg->wid_ver, cfg->save_ver, cfg->icon_bits)) return RMHS_ERR_ARG;
    memset(h, 0, sizeof *h);
    h->ops = ops;
    h->ctx = ctx;
    h->enabled = rm_hs_enabled_from_env(cfg->env_value);
    h->detail_log = cfg->detail_log;
    h->instance = cfg->instance ? cfg->instance : 1u;
    h->abi_actual = cfg->abi_actual;
    h->abi_min = cfg->abi_min;
    h->abi_max = cfg->abi_max;
    h->content_fmt = cfg->content_fmt;
    h->wid_ver = cfg->wid_ver;
    h->save_ver = cfg->save_ver;
    h->icon_bits = cfg->icon_bits;
    rm_hs_state_init(&h->state, h->enabled, h->instance, 0);
    h->initialized = true;
    return RMHS_ERR_OK;
}

void rm_hs_host_shutdown(RmHsHost *h) {
    if (!h) return;
    memset(h, 0, sizeof *h);
}

int rm_hs_host_set_formats(RmHsHost *h, uint8_t content_fmt, uint8_t wid_ver, uint8_t save_ver, uint8_t icon_bits) {
    if (!h || !h->initialized) return RMHS_ERR_ARG;
    if (!hs_formats_valid(content_fmt, wid_ver, save_ver, icon_bits)) return RMHS_ERR_ARG;
    h->content_fmt = content_fmt;
    h->wid_ver = wid_ver;
    h->save_ver = save_ver;
    h->icon_bits = icon_bits;
    return RMHS_ERR_OK;
}

/* ---- requester gate API -------------------------------------------------------------------------------------- */

int rm_hs_host_gate_begin(RmHsHost *h, uint8_t mode, const RmHsTaskInfo *task, uint32_t target_ip) {
    RmHsOnline online;
    bool have_online = false;
    RmHsProvider provs[RM_HS_HOST_MAX_PROVIDERS];
    RmHsProviderSet pset;
    RmHsBuildDiag diag;
    RmHsHostGate *g;
    uint64_t now;
    uint32_t own_ip;
    bool up;
    int rc;

    if (!h || !h->initialized || !h->ops) return RMHS_ERR_ARG;
    if (mode > RMHS_MODE_MIDJOIN) return RMHS_ERR_ARG;

    rm_hs_host_gate_cancel(h);
    g = &h->gate;
    memset(g, 0, sizeof *g);
    g->mode = mode;
    g->quest_id = task ? task->quest_id : 0u;

    now = h->ops->now_ms(h->ctx);
    up = h->ops->net_up(h->ctx);
    own_ip = h->ops->own_ip(h->ctx);
    if (up && own_ip != 0) h->online_ip = own_ip;

    /* Snapshot local providers and quest online declaration (if any). */
    memset(&online, 0, sizeof online);
    if (g->quest_id != 0 && h->ops->quest_online) have_online = h->ops->quest_online(h->ctx, g->quest_id, &online);
    pset.items = provs;
    pset.count = h->ops->providers ? h->ops->providers(h->ctx, provs, RM_HS_HOST_MAX_PROVIDERS) : 0;
    if (pset.count > RM_HS_HOST_MAX_PROVIDERS) pset.count = RM_HS_HOST_MAX_PROVIDERS;

    rc = rm_hs_build_deps(have_online ? &online : NULL, task, &pset, g->deps, RMHS_MAX_DEPS, &g->dep_count, &diag);
    if (rc != RMHS_ERR_OK) return rc;
    rc = rm_hs_build_format(have_online ? &online : NULL, g->deps, g->dep_count, &pset, &g->fmt);
    if (rc != RMHS_ERR_OK) return rc;
    g->hit_settlement = rm_hs_online_hit_settlement(have_online ? &online : NULL, g->deps, g->dep_count);
    g->need_resolved = (mode != RMHS_MODE_DEPART && !have_online && g->quest_id != 0);

    /* Collect target peer IPs (offline -> 0 targets). */
    if (up && own_ip != 0) {
        if (target_ip != 0 && target_ip != own_ip) {
            g->target_ips[0] = target_ip;
            g->target_count = 1;
        } else if (h->ops->participants) {
            uint32_t raw[RMHS_MAX_PEERS];
            size_t n = h->ops->participants(h->ctx, raw, RMHS_MAX_PEERS);
            if (n > RMHS_MAX_PEERS) n = RMHS_MAX_PEERS;
            for (size_t i = 0; i < n; i++) {
                if (raw[i] == 0 || raw[i] == own_ip) continue;
                bool dup = false;
                for (size_t j = 0; j < g->target_count; j++)
                    if (g->target_ips[j] == raw[i]) dup = true;
                if (!dup && g->target_count < RMHS_MAX_PEERS) g->target_ips[g->target_count++] = raw[i];
            }
        } else {
            RmHsPeer peers[RMHS_MAX_PEERS];
            size_t n = rm_hs_state_peers(&h->state, now, peers, RMHS_MAX_PEERS);
            for (size_t i = 0; i < n && g->target_count < RMHS_MAX_PEERS; i++)
                if (peers[i].ip != 0 && peers[i].ip != own_ip) g->target_ips[g->target_count++] = peers[i].ip;
        }
    }

    {
        char tip[16];
        if (target_ip)
            hs_fmt_ip(tip, target_ip);
        else
            snprintf(tip, sizeof tip, "auto");
        hs_log_detail(h, "gate begin mode=%s quest=%u target=%s targets=%u need_resolved=%u deps=%u online=%u",
                      hs_mode_name(g->mode), (unsigned)g->quest_id, tip, (unsigned)g->target_count,
                      g->need_resolved ? 1u : 0u, (unsigned)g->dep_count, (up && own_ip != 0) ? 1u : 0u);
    }

    /* T12: offline / solo (0 peers) -> immediate OK, zero packets, zero wait. */
    if (g->target_count == 0) {
        (void)rm_hs_aggregate(NULL, 0, &g->agg);
        hs_gate_finalize(h, "gate offline/solo");
        return RMHS_ERR_OK;
    }

    /* T16: disabled switch -> evaluate every target peer as legacy immediately, zero packets. */
    if (!h->enabled) {
        RmHsEvalOptions opts;
        hs_make_eval_opts(h, g->hit_settlement, &opts);
        opts.enabled = false;
        for (size_t i = 0; i < g->target_count; i++) {
            (void)rm_hs_eval_with_answer(g->deps, g->dep_count, &g->fmt, &opts, NULL, NULL, &g->agg.peers[i]);
            g->answered[i] = true;
        }
        hs_gate_finalize(h, "gate disabled");
        return RMHS_ERR_OK;
    }

    /* Local self-check:
     * 1. If F requires format v2 while our own HELLO cannot do v2, block immediately.
     * 2. If the quest explicitly declares online.requires and a required dependency with explicit identity
     *    (logical key or content_version) is already missing/mismatched/conflicting locally, block immediately
     *    instead of letting the initiator depart asymmetrically (issue #85, Akumi-xu). */
    {
        RmHsHostSent cur;
        RmHsHello local_hello;
        RmHsPeerEval self_ev;
        hs_read_current(h, &cur, NULL);
        hs_build_hello_from(h, &cur, &local_hello);
        if (rm_hs_eval_self(g->deps, g->dep_count, &g->fmt, &local_hello, &pset, &self_ev) == RMHS_ERR_OK &&
            self_ev.verdict == RMHS_BLOCK) {
            bool block_local = rm_hs_format_needs_v2(&g->fmt);
            if (!block_local && have_online && online.present) {
                for (size_t i = 0; i < self_ev.result_count && i < g->dep_count; i++) {
                    const RmHsResult *dr = &self_ev.results[i];
                    const RmHsDep *dep = &g->deps[i];
                    if (!(dep->flags & RMHS_DEP_REQUIRED)) continue;
                    if (dep->key[0] == '\0' && dep->version_or_hash == 0) continue;
                    if (dr->reason == RMHS_REASON_MISSING || dr->reason == RMHS_REASON_SAME_ID_DIFF_CONTENT ||
                        dr->reason == RMHS_REASON_MAPPING_CONFLICT) {
                        block_local = true;
                        break;
                    }
                }
            }
            if (block_local) {
                g->self_blocked = true;
                g->target_count = 1;
                g->target_ips[0] = 0u;
                g->agg.peers[0] = self_ev;
                g->answered[0] = true;
                hs_gate_finalize(h, "gate self-block");
                return RMHS_ERR_OK;
            }
        }
    }

    /* Begin pending QUERY against target peers. */
    h->next_request_id++;
    if (h->next_request_id == 0) h->next_request_id = 1;
    g->request_id = h->next_request_id;
    g->started_ms = now;
    rm_hs_deps_digest(g->deps, g->dep_count, &g->fmt, g->deps_digest);
    (void)rm_hs_state_begin_query(&h->state, g->request_id, g->deps_digest, now);
    g->state = RMHS_GATE_PENDING;
    hs_log_detail(h, "gate pending req=%u targets=%u started_ms=%llu", (unsigned)g->request_id,
                  (unsigned)g->target_count, (unsigned long long)now);
    (void)hs_send_gate_query(h, false);
    return RMHS_ERR_OK;
}

int rm_hs_host_gate_poll(const RmHsHost *h, RmHsGateResult *out) {
    if (!h || !h->initialized) {
        if (out) memset(out, 0, sizeof *out);
        return RMHS_GATE_IDLE;
    }
    if (out) hs_fill_gate_result(&h->gate, out);
    return (int)h->gate.state;
}

void rm_hs_host_gate_cancel(RmHsHost *h) {
    if (!h || !h->initialized) return;
    if (h->gate.state == RMHS_GATE_PENDING) hs_log_detail(h, "gate cancel req=%u", (unsigned)h->gate.request_id);
    if (h->gate.state == RMHS_GATE_PENDING && h->gate.request_id != 0)
        (void)rm_hs_state_clear_query(&h->state, h->gate.request_id);
    memset(&h->gate, 0, sizeof h->gate);
    h->gate.state = RMHS_GATE_IDLE;
}

/* ---- tick: HELLO cadence, offline clearing, gate retry & timeout --------------------------------------------- */

void rm_hs_host_tick(RmHsHost *h) {
    uint64_t now;
    bool up;
    uint32_t own_ip;
    if (!h || !h->initialized || !h->ops) return;
    if (!h->enabled) return;
    now = h->ops->now_ms(h->ctx);
    up = h->ops->net_up(h->ctx);
    own_ip = h->ops->own_ip(h->ctx);
    h->state.local_ip = own_ip;
    h->state.local_instance = h->instance;

    if (!up || own_ip == 0) {
        if (h->gate.state == RMHS_GATE_PENDING) rm_hs_host_gate_cancel(h);
        if (h->was_online) {
            hs_clear_peers(h, now);
            hs_log(h, "network down: paused (no HELLO sent)");
        } else {
            (void)hs_clear_peers(h, now);
        }
        h->was_online = false;
        h->online_ip = 0;
        h->hello_sent = false;
        h->last_hello_ms = 0;
        return;
    }

    if (!h->was_online) {
        h->was_online = true;
        h->online_ip = own_ip;
        h->hello_sent = false;
    } else if (own_ip != h->online_ip) {
        if (h->gate.state == RMHS_GATE_PENDING) rm_hs_host_gate_cancel(h);
        if (h->online_ip != 0) (void)hs_clear_peers(h, now);
        h->online_ip = own_ip;
        h->hello_sent = false;
    }

    {
        uint32_t expired_before = h->state.stats.peers_expired;
        rm_hs_state_expire(&h->state, now);
        if (h->state.stats.peers_expired != expired_before &&
            hs_log_due(&h->expire_log_seen, &h->expire_log_ms, now)) {
            char line[80];
            snprintf(line, sizeof line, "%u peer(s) expired (ttl=%ums)",
                     (unsigned)(h->state.stats.peers_expired - expired_before), (unsigned)RMHS_HELLO_TTL_MS);
            hs_log(h, line);
        }
    }

    /* Advance pending gate: retry at RM_HS_GATE_RETRY_MS, finalize unanswered peers as legacy at TIMEOUT. */
    if (h->gate.state == RMHS_GATE_PENDING) {
        RmHsHostGate *g = &h->gate;
        uint64_t elapsed = now >= g->started_ms ? now - g->started_ms : 0;
        if (elapsed >= RM_HS_GATE_TIMEOUT_MS) {
            RmHsEvalOptions opts;
            unsigned unanswered = 0;
            for (size_t i = 0; i < g->target_count; i++)
                if (!g->answered[i]) unanswered++;
            hs_log_detail(h, "gate timeout req=%u elapsed_ms=%llu unanswered=%u", (unsigned)g->request_id,
                          (unsigned long long)elapsed, unanswered);
            hs_make_eval_opts(h, g->hit_settlement, &opts);
            g->timed_out = true;
            for (size_t i = 0; i < g->target_count; i++) {
                if (!g->answered[i]) {
                    (void)rm_hs_eval_with_answer(g->deps, g->dep_count, &g->fmt, &opts, NULL, NULL, &g->agg.peers[i]);
                    g->answered[i] = true;
                }
            }
            hs_gate_finalize(h, "gate timeout");
        } else if (!g->retried && elapsed >= RM_HS_GATE_RETRY_MS) {
            g->retried = true;
            hs_log_detail(h, "gate retry req=%u elapsed_ms=%llu", (unsigned)g->request_id, (unsigned long long)elapsed);
            (void)hs_send_gate_query(h, true);
        }
    }

    {
        RmHsHostSent cur;
        bool changed, due;
        RmHsHello hello;
        uint8_t frame[RMHS_MAX_FRAME];
        int flen;
        bool ok;
        hs_read_current(h, &cur, NULL);
        changed = h->hello_sent && !hs_sent_equal(&h->sent, &cur);
        due = !h->hello_sent || changed || now < h->last_hello_ms ||
              now - h->last_hello_ms >= RM_HS_HOST_HELLO_INTERVAL_MS;
        if (!due) return;

        hs_build_hello_from(h, &cur, &hello);
        flen = rm_hs_encode_hello(frame, sizeof frame, &hello);
        if (flen <= 0) {
            h->send_fail++;
            hs_log_detail(h, "tx=hello len=0 ok=0 reason=encode rc=%d", flen);
            if (hs_log_due(&h->send_fail_log_seen, &h->send_fail_log_ms, now)) {
                char line[96];
                snprintf(line, sizeof line, "hello encode failed (%d); will retry", flen);
                hs_log(h, line);
            }
            return;
        }
        ok = h->ops->send_broadcast(h->ctx, frame, (size_t)flen);
        if (!ok) {
            h->send_fail++;
            hs_log_detail(h, "tx=hello len=%d ok=0 reason=send", flen);
            if (hs_log_due(&h->send_fail_log_seen, &h->send_fail_log_ms, now))
                hs_log(h, "hello send failed; will retry");
            return;
        }
        {
            bool first_or_changed = !h->hello_sent || changed;
            const char *why = !h->hello_sent ? "first" : (changed ? "changed" : "periodic");
            char ip[16], dg[33];
            hs_fmt_ip(ip, cur.ip);
            hs_hex16(dg, cur.mapping_digest);
            hs_log_detail(h, "tx=hello reason=%s ip=%s instance=0x%016llx len=%d mapping=v%u digest=%s "
                             "abi=%u/%u/%u formats=%u/%u/%u/%u lag=%s",
                          why, ip, (unsigned long long)h->instance, flen, (unsigned)cur.mapping_version, dg,
                          (unsigned)cur.abi_actual, (unsigned)cur.abi_min, (unsigned)cur.abi_max,
                          (unsigned)cur.content_fmt, (unsigned)cur.wid_ver, (unsigned)cur.save_ver,
                          (unsigned)cur.icon_bits, hs_lag_name(cur.lag_comp));
            h->hello_tx++;
            h->hello_sent = true;
            h->last_hello_ms = now;
            h->sent = cur;
            if (first_or_changed && hs_log_due(&h->hello_log_seen, &h->hello_log_ms, now)) {
                char line[192];
                snprintf(line, sizeof line, "hello sent: ip=%s mapping=v%u digest=%s formats=%u/%u/%u/%u lag=%s", ip,
                         (unsigned)cur.mapping_version, dg, (unsigned)cur.content_fmt, (unsigned)cur.wid_ver,
                         (unsigned)cur.save_ver, (unsigned)cur.icon_bits, hs_lag_name(cur.lag_comp));
                hs_log(h, line);
            }
        }
    }
}

/* ---- receive: HELLO, QUERY responder, ANSWER gate consumer --------------------------------------------------- */

static const char *hs_drop_name(int rc) {
    switch (rc) {
    case RMHS_INGEST_DROP_RATE_LIMIT: return "rate-limited";
    case RMHS_INGEST_DROP_MALFORMED: return "malformed";
    case RMHS_INGEST_DROP_SPOOFED: return "spoofed";
    case RMHS_INGEST_DROP_STALE: return "stale";
    default: return "invalid";
    }
}

static void hs_handle_query(RmHsHost *h, uint32_t from_ip, const RmHsQuery *q, uint64_t now) {
    RmHsProvider provs[RM_HS_HOST_MAX_PROVIDERS];
    RmHsProviderSet pset;
    RmHsHostSent cur;
    RmHsHello local_hello;
    RmHsPeerEval ev;
    RmHsAnswer ans;
    uint8_t frame[RMHS_MAX_FRAME];
    int flen;
    char from[16];
    hs_fmt_ip(from, from_ip);

    pset.items = provs;
    pset.count = h->ops->providers ? h->ops->providers(h->ctx, provs, RM_HS_HOST_MAX_PROVIDERS) : 0;
    if (pset.count > RM_HS_HOST_MAX_PROVIDERS) pset.count = RM_HS_HOST_MAX_PROVIDERS;
    hs_read_current(h, &cur, NULL);
    hs_build_hello_from(h, &cur, &local_hello);

    /* Answerer evaluates requester's D against local providers with fmt=NULL and lag/mapping-diff off. */
    if (rm_hs_eval_self(q->deps, q->dep_count, NULL, &local_hello, &pset, &ev) != RMHS_ERR_OK) {
        hs_log_detail(h, "rx=query from=%s req=%u mode=%s deps=%u answer=0 why=eval", from,
                      (unsigned)q->request_id, hs_mode_name(q->mode), (unsigned)q->dep_count);
        return;
    }
    if (rm_hs_answer_from_eval(&ev, q->request_id, h->instance, cur.mapping_version, cur.mapping_digest, false, &ans) !=
        RMHS_ERR_OK) {
        hs_log_detail(h, "rx=query from=%s req=%u mode=%s deps=%u answer=0 why=encode", from,
                      (unsigned)q->request_id, hs_mode_name(q->mode), (unsigned)q->dep_count);
        return;
    }

    /* Optional NEED_RESOLVED backfill (for join/midjoin when requester only had quest_id). */
    if ((q->flags & RMHS_QUERY_FLAG_NEED_RESOLVED) && q->dep_count > 0 && q->deps[0].category == RMHS_CAT_QUEST &&
        q->deps[0].id != 0 && h->ops->quest_online) {
        RmHsOnline qon;
        if (h->ops->quest_online(h->ctx, q->deps[0].id, &qon) && qon.present) {
            RmHsTaskInfo ti;
            size_t rcnt = 0;
            memset(&ti, 0, sizeof ti);
            ti.quest_id = q->deps[0].id;
            if (rm_hs_build_deps(&qon, &ti, &pset, ans.resolved, RMHS_MAX_DEPS, &rcnt, NULL) == RMHS_ERR_OK)
                ans.resolved_count = (uint8_t)rcnt;
        }
    }

    flen = rm_hs_encode_answer(frame, sizeof frame, &ans);
    if (flen == RMHS_ERR_BOUNDS && ans.resolved_count > 0) {
        ans.resolved_count = 0; /* keep ANSWER within 1024 B wire cap */
        flen = rm_hs_encode_answer(frame, sizeof frame, &ans);
    }
    if (flen <= 0) {
        h->send_fail++;
        hs_log_detail(h, "rx=query from=%s req=%u mode=%s deps=%u answer=0 why=encode rc=%d", from,
                      (unsigned)q->request_id, hs_mode_name(q->mode), (unsigned)q->dep_count, flen);
        return;
    }
    if (!hs_send_to(h, from_ip, frame, (size_t)flen)) {
        h->send_fail++;
        hs_log_detail(h, "rx=query from=%s req=%u mode=%s deps=%u answer=0 why=send", from,
                      (unsigned)q->request_id, hs_mode_name(q->mode), (unsigned)q->dep_count);
        return;
    }
    h->answer_tx++;
    hs_log_detail(h, "rx=query from=%s req=%u mode=%s deps=%u flags=0x%02x verdict=%s resolved=%u answer=1 len=%d",
                  from, (unsigned)q->request_id, hs_mode_name(q->mode), (unsigned)q->dep_count,
                  (unsigned)q->flags, rm_hs_verdict_name(ans.verdict), (unsigned)ans.resolved_count, flen);
    if (hs_log_due(&h->query_log_seen, &h->query_log_ms, now)) {
        char line[160];
        snprintf(line, sizeof line, "query answered: req=%u from=%s deps=%u verdict=%s", (unsigned)q->request_id, from,
                 (unsigned)q->dep_count, rm_hs_verdict_name(ans.verdict));
        hs_log(h, line);
    }
}

static void hs_handle_answer(RmHsHost *h, uint32_t from_ip, const RmHsAnswer *ans, uint64_t now) {
    RmHsHostGate *g = &h->gate;
    const RmHsPeer *peer;
    size_t slot = RMHS_MAX_PEERS;
    RmHsEvalOptions opts;
    RmHsPeerEval ev;
    char from[16];
    hs_fmt_ip(from, from_ip);

    h->answer_rx++;
    if (g->state != RMHS_GATE_PENDING) {
        hs_log_detail(h, "rx=answer from=%s req=%u accepted=0 why=no-gate", from, (unsigned)ans->request_id);
        return;
    }
    if (ans->request_id != g->request_id) {
        hs_log_detail(h, "rx=answer from=%s req=%u accepted=0 why=wrong-req expect=%u", from,
                      (unsigned)ans->request_id, (unsigned)g->request_id);
        return;
    }
    for (size_t i = 0; i < g->target_count; i++) {
        if (g->target_ips[i] == from_ip) {
            slot = i;
            break;
        }
    }
    if (slot >= g->target_count) {
        hs_log_detail(h, "rx=answer from=%s req=%u accepted=0 why=not-target", from, (unsigned)ans->request_id);
        return;
    }
    if (g->answered[slot]) {
        hs_log_detail(h, "rx=answer from=%s req=%u accepted=0 why=duplicate", from, (unsigned)ans->request_id);
        return;
    }
    peer = rm_hs_state_peer(&h->state, from_ip, now);
    if (!peer) {
        hs_log_detail(h, "rx=answer from=%s req=%u accepted=0 why=no-hello", from, (unsigned)ans->request_id);
        return;
    }
    hs_make_eval_opts(h, g->hit_settlement, &opts);
    if (rm_hs_eval_with_answer(g->deps, g->dep_count, &g->fmt, &opts, &peer->hello, ans, &ev) != RMHS_ERR_OK) {
        hs_log_detail(h, "rx=answer from=%s req=%u accepted=0 why=eval", from, (unsigned)ans->request_id);
        return;
    }

    /* If host backfilled resolved_deps (join/midjoin), self-check them against our local providers/HELLO too. */
    if (g->need_resolved && ans->resolved_count > 0) {
        RmHsProvider provs[RM_HS_HOST_MAX_PROVIDERS];
        RmHsProviderSet pset;
        RmHsHostSent cur;
        RmHsHello local_hello;
        RmHsFormatReq rfmt;
        RmHsPeerEval sev;
        pset.items = provs;
        pset.count = h->ops->providers ? h->ops->providers(h->ctx, provs, RM_HS_HOST_MAX_PROVIDERS) : 0;
        if (pset.count > RM_HS_HOST_MAX_PROVIDERS) pset.count = RM_HS_HOST_MAX_PROVIDERS;
        hs_read_current(h, &cur, NULL);
        hs_build_hello_from(h, &cur, &local_hello);
        memset(&rfmt, 0, sizeof rfmt);
        if (rm_hs_build_format(NULL, ans->resolved, ans->resolved_count, &pset, &rfmt) == RMHS_ERR_OK &&
            rm_hs_eval_self(ans->resolved, ans->resolved_count, &rfmt, &local_hello, &pset, &sev) == RMHS_ERR_OK &&
            sev.verdict > ev.verdict) {
            ev = sev;
        }
    }

    g->agg.peers[slot] = ev;
    g->answered[slot] = true;
    {
        char reasons[160];
        hs_fmt_reasons(ev.reasons, ev.reason_count, reasons, sizeof reasons);
        hs_log_detail(h, "rx=answer from=%s req=%u accepted=1 verdict=%s reasons=%s resolved=%u", from,
                      (unsigned)ans->request_id, rm_hs_verdict_name(ev.verdict), reasons,
                      (unsigned)ans->resolved_count);
    }

    for (size_t i = 0; i < g->target_count; i++)
        if (!g->answered[i]) return;
    hs_gate_finalize(h, "gate done");
}

void rm_hs_host_receive(RmHsHost *h, uint32_t from_ip, const uint8_t *data, size_t len) {
    uint64_t now;
    uint32_t own;
    RmHsStats before;
    RmHsEvent ev;
    int rc;
    if (!h || !h->initialized || !h->ops) return;
    now = h->ops->now_ms(h->ctx);
    if (!h->enabled) {
        char from[16];
        hs_fmt_ip(from, from_ip);
        hs_log_detail(h, "drop from=%s len=%zu reason=disabled", from, len);
        (void)rm_hs_state_ingest(&h->state, data, len, from_ip, now, NULL);
        return;
    }
    own = h->ops->own_ip(h->ctx);
    if (!h->ops->net_up(h->ctx) || own == 0) {
        char from[16];
        hs_fmt_ip(from, from_ip);
        h->dropped_offline++;
        hs_log_detail(h, "drop from=%s len=%zu reason=offline", from, len);
        return;
    }
    h->online_ip = own;
    h->state.local_ip = own;
    before = h->state.stats;
    rc = rm_hs_state_ingest(&h->state, data, len, from_ip, now, &ev);
    if (rc == RMHS_INGEST_HELLO) {
        const RmHsHello *hh = &ev.u.hello;
        bool dup = h->state.stats.hello_duplicate != before.hello_duplicate;
        bool updated = h->state.stats.hello_updated != before.hello_updated;
        char from[16], ip[16], dg[33], line[224];
        hs_fmt_ip(from, from_ip);
        hs_fmt_ip(ip, hh->ip);
        hs_hex16(dg, hh->mapping_digest);
        hs_log_detail(h, "rx=hello from=%s ip=%s instance=0x%016llx duplicate=%u updated=%u len=%zu mapping=v%u "
                         "digest=%s abi=%u/%u/%u formats=%u/%u/%u/%u lag=%s",
                      from, ip, (unsigned long long)hh->instance, dup ? 1u : 0u, updated ? 1u : 0u, len,
                      (unsigned)hh->mapping_version, dg, (unsigned)hh->abi_actual, (unsigned)hh->abi_min,
                      (unsigned)hh->abi_max, (unsigned)hh->content_fmt, (unsigned)hh->wid_ver,
                      (unsigned)hh->save_ver, (unsigned)hh->icon_bits, hs_lag_name(hh->lag_comp));
        if (!dup) {
            snprintf(line, sizeof line,
                     "peer %s %s: instance=0x%016llx mapping=v%u digest=%s abi=%u/%u/%u formats=%u/%u/%u/%u lag=%s", ip,
                     updated ? "updated" : "hello", (unsigned long long)hh->instance, (unsigned)hh->mapping_version, dg,
                     (unsigned)hh->abi_actual, (unsigned)hh->abi_min, (unsigned)hh->abi_max,
                     (unsigned)hh->content_fmt, (unsigned)hh->wid_ver, (unsigned)hh->save_ver,
                     (unsigned)hh->icon_bits, hs_lag_name(hh->lag_comp));
            hs_log(h, line);
        }
        return;
    }
    if (rc == RMHS_INGEST_QUERY) {
        hs_handle_query(h, from_ip, &ev.u.query, now);
        return;
    }
    if (rc == RMHS_INGEST_ANSWER) {
        hs_handle_answer(h, from_ip, &ev.u.answer, now);
        return;
    }
    if (rc < 0 && rc != RMHS_INGEST_DROP_SELF && rc != RMHS_INGEST_DROP_DISABLED) {
        char from[16];
        hs_fmt_ip(from, from_ip);
        hs_log_detail(h, "drop from=%s len=%zu reason=%s", from, len, hs_drop_name(rc));
        if (hs_log_due(&h->drop_log_seen, &h->drop_log_ms, now)) {
            char line[160];
            snprintf(line, sizeof line,
                     "inbound datagram dropped (%s); malformed=%llu rate_limited=%llu spoofed=%llu stale=%llu",
                     hs_drop_name(rc), (unsigned long long)h->state.stats.dropped_malformed,
                     (unsigned long long)h->state.stats.dropped_rate_limit,
                     (unsigned long long)h->state.stats.dropped_spoofed,
                     (unsigned long long)h->state.stats.dropped_stale);
            hs_log(h, line);
        }
    }
}

/* ---- accessors ------------------------------------------------------------------------------------------------ */

bool rm_hs_host_initialized(const RmHsHost *h) { return h && h->initialized; }

bool rm_hs_host_enabled(const RmHsHost *h) { return h && h->initialized && h->enabled; }

uint64_t rm_hs_host_instance(const RmHsHost *h) { return h ? h->instance : 0; }

size_t rm_hs_host_peer_count(const RmHsHost *h) {
    if (!h || !h->initialized || !h->ops || !h->ops->now_ms) return 0;
    return rm_hs_state_peer_count(&h->state, h->ops->now_ms(h->ctx));
}

const RmHsState *rm_hs_host_state(const RmHsHost *h) { return h ? &h->state : NULL; }

void rm_hs_host_stats(const RmHsHost *h, RmHsHostStats *out) {
    if (!out) return;
    memset(out, 0, sizeof *out);
    if (!h) return;
    out->hello_tx = h->hello_tx;
    out->hello_rx = h->state.stats.hello_rx;
    out->malformed = h->state.stats.dropped_malformed;
    out->drops = (uint64_t)h->state.stats.dropped_disabled + h->state.stats.dropped_self +
                 h->state.stats.dropped_rate_limit + h->state.stats.dropped_malformed +
                 h->state.stats.dropped_spoofed + h->state.stats.dropped_stale + h->dropped_offline;
    out->send_fail = h->send_fail;
    out->dropped_offline = h->dropped_offline;
    out->query_tx = h->query_tx;
    out->answer_tx = h->answer_tx;
    out->answer_rx = h->answer_rx;
}

/* ---- compatibility.json.handshake ---------------------------------------------------------------------------- */

static int hs_peer_cmp(const RmHsPeer *a, const RmHsPeer *b) {
    if (a->ip != b->ip) return a->ip < b->ip ? -1 : 1;
    if (a->instance != b->instance) return a->instance < b->instance ? -1 : 1;
    return 0;
}

size_t rm_hs_host_format_report_json(const RmHsHost *h, char *out, size_t cap) {
    HsBuf b = {out, cap, 0};
    RmHsPeer peers[RMHS_MAX_PEERS];
    RmHsHostStats st;
    uint64_t now = 0;
    size_t n;
    if (!h || !h->initialized) {
        hb_puts(&b, "null");
        return hb_finish(&b);
    }
    if (h->ops && h->ops->now_ms) now = h->ops->now_ms(h->ctx);
    n = rm_hs_state_peers(&h->state, now, peers, RMHS_MAX_PEERS);
    for (size_t i = 1; i < n; i++) {
        RmHsPeer key = peers[i];
        size_t j = i;
        while (j > 0 && hs_peer_cmp(&peers[j - 1], &key) > 0) {
            peers[j] = peers[j - 1];
            j--;
        }
        peers[j] = key;
    }
    rm_hs_host_stats(h, &st);
    hb_puts(&b, "{\"enabled\":");
    hb_puts(&b, h->enabled ? "true" : "false");
    hb_printf(&b, ",\"protocol\":%u,\"instance\":\"0x%016llx\",\"peers\":[", (unsigned)RM_HS_HOST_PROTOCOL,
              (unsigned long long)h->instance);
    for (size_t i = 0; i < n; i++) {
        const RmHsPeer *p = &peers[i];
        const RmHsHello *hh = &p->hello;
        uint64_t age = now >= p->seen_ms ? now - p->seen_ms : 0;
        char dg[33];
        hs_hex16(dg, hh->mapping_digest);
        if (i) hb_putc(&b, ',');
        hb_puts(&b, "{\"ip\":\"");
        hb_printf(&b, "%u.%u.%u.%u", (unsigned)((p->ip >> 24) & 255u), (unsigned)((p->ip >> 16) & 255u),
                  (unsigned)((p->ip >> 8) & 255u), (unsigned)(p->ip & 255u));
        hb_printf(&b, "\",\"instance\":\"0x%016llx\",\"mapping_version\":%u,\"mapping_digest\":\"%s\"",
                  (unsigned long long)p->instance, (unsigned)hh->mapping_version, dg);
        hb_printf(&b,
                  ",\"abi_actual\":%u,\"abi_min\":%u,\"abi_max\":%u,\"formats\":{\"content\":%u,\"wid\":%u,"
                  "\"save\":%u,\"icon\":%u},\"lag_comp\":\"%s\",\"age_ms\":%llu}",
                  (unsigned)hh->abi_actual, (unsigned)hh->abi_min, (unsigned)hh->abi_max, (unsigned)hh->content_fmt,
                  (unsigned)hh->wid_ver, (unsigned)hh->save_ver, (unsigned)hh->icon_bits, hs_lag_name(hh->lag_comp),
                  (unsigned long long)age);
    }
    hb_printf(&b, "],\"stats\":{\"hello_tx\":%llu,\"hello_rx\":%llu,\"drops\":%llu,\"malformed\":%llu}",
              (unsigned long long)st.hello_tx, (unsigned long long)st.hello_rx, (unsigned long long)st.drops,
              (unsigned long long)st.malformed);
    if (h->has_last_gate) {
        const RmHsGateResult *lg = &h->last_gate;
        hb_printf(&b, ",\"last_gate\":{\"quest\":%u,\"mode\":\"%s\",\"verdict\":\"%s\",\"peers\":%u,\"timed_out\":%s,\"summary\":",
                  (unsigned)lg->quest_id, hs_mode_name(lg->mode), rm_hs_verdict_name(lg->verdict),
                  (unsigned)lg->peer_count, lg->timed_out ? "true" : "false");
        hb_json_str(&b, lg->summary);
        hb_putc(&b, '}');
    }
    hb_putc(&b, '}');
    return hb_finish(&b);
}

void rm_hs_host_report_bind(const RmHsHost *host, RmHsHostLockFn lock, RmHsHostLockFn unlock, void *lock_ctx) {
    g_report_host = host;
    g_report_lock = lock;
    g_report_unlock = unlock;
    g_report_lock_ctx = lock_ctx;
}

size_t rm_hs_host_report_json(char *out, size_t cap) {
    const RmHsHost *host = g_report_host;
    RmHsHostLockFn lock = g_report_lock, unlock = g_report_unlock;
    void *lctx = g_report_lock_ctx;
    size_t n;
    if (!host) {
        HsBuf b = {out, cap, 0};
        hb_puts(&b, "null");
        return hb_finish(&b);
    }
    if (lock) lock(lctx);
    n = rm_hs_host_format_report_json(host, out, cap);
    if (unlock) unlock(lctx);
    return n;
}

bool rm_hs_host_ui_snapshot_from(const RmHsHost *h, RmHsUiSnapshot *out) {
    RmHsPeer peers[RMHS_MAX_PEERS];
    uint64_t now = 0;
    size_t n;
    if (!out) return false;
    memset(out, 0, sizeof *out);
    if (!h || !h->initialized) return false;
    if (h->ops && h->ops->now_ms) now = h->ops->now_ms(h->ctx);
    n = rm_hs_state_peers(&h->state, now, peers, RMHS_MAX_PEERS);
    for (size_t i = 1; i < n; i++) {
        RmHsPeer key = peers[i];
        size_t j = i;
        while (j > 0 && hs_peer_cmp(&peers[j - 1], &key) > 0) {
            peers[j] = peers[j - 1];
            j--;
        }
        peers[j] = key;
    }
    out->available = true;
    out->enabled = h->enabled;
    out->detail_log = h->detail_log;
    out->instance = h->instance;
    out->peer_count = (uint8_t)n;
    for (size_t i = 0; i < n; i++) {
        const RmHsPeer *p = &peers[i];
        const RmHsHello *hh = &p->hello;
        uint64_t age = now >= p->seen_ms ? now - p->seen_ms : 0;
        RmHsUiPeer *up = &out->peers[i];
        up->ip = p->ip;
        up->mapping_version = hh->mapping_version;
        up->age_ms = age > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)age;
        up->abi_actual = hh->abi_actual;
        up->abi_min = hh->abi_min;
        up->abi_max = hh->abi_max;
        up->content_fmt = hh->content_fmt;
        up->wid_ver = hh->wid_ver;
        up->save_ver = hh->save_ver;
        up->icon_bits = hh->icon_bits;
        up->lag_comp = hh->lag_comp;
        up->supports_v2 = hh->supports_v2;
    }
    rm_hs_host_stats(h, &out->stats);
    out->has_last_gate = h->has_last_gate;
    if (h->has_last_gate) out->last_gate = h->last_gate;
    return true;
}

bool rm_hs_host_ui_snapshot(RmHsUiSnapshot *out) {
    const RmHsHost *host = g_report_host;
    RmHsHostLockFn lock = g_report_lock, unlock = g_report_unlock;
    void *lctx = g_report_lock_ctx;
    bool ok;
    if (!out) return false;
    memset(out, 0, sizeof *out);
    if (!host) return false;
    if (lock) lock(lctx);
    ok = rm_hs_host_ui_snapshot_from(host, out);
    if (unlock) unlock(lctx);
    return ok;
}
