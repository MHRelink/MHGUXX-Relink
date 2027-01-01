// B1.2b content identity mapping (runtime/runtime_mod.c includes this once, before runtime_mod_report.inc).
//
// Contract: docs/RUNTIME-MODS-ABI-V18-IDENTITY.md §2 / §4 and docs/RUNTIME-MODS-API.md §5.3.3. No public ABI or export
// changes: a logical key is declared in the existing content_meta JSON (`"logical_key":"<local>"`), the mapping lives
// in <runtime_mods>/.identity/mapping.json, and the report is additive schema-2 data.
//
// - Full key = <actual RmMod.id>/<canonical kind>/<local>; owner always comes from the host, never from JSON.
// - Mapping entry: owner, kind, id, key, legacy_ids, aliases, status(active|disabled|orphan), content_hash.
// - Mapping file: {"schema":1,"mapping_version":N,"digest":"sha256:<32hex>","entries":[...]} (compact, fixed order).
//   digest = first 16 bytes of SHA-256 over the canonical compact entries array only (entries sorted by kind,id;
//   aliases/legacy_ids sorted; no spaces). Absent file = empty mapping, version 0, digest of "[]"; no file is created
//   until the first keyed bind. Load errors never overwrite the file and make the mapping unavailable.
// - Every mapping entry's id + legacy_ids is reserved for its kind (any status). Explicit claims by another owner are
//   rejected (numeric content-claim conflict, reserved); claims/auto-allocation skip reserved IDs (auto skips even the
//   owner's own reserved IDs). Binding happens only in rm_host_content_meta_set.
// - Logical-key conflicts (id<->key mismatches, legacy reservation) record RM_CONFLICT_IDENTITY and leave the mapping
//   unchanged; the error starts with "identity conflict: ". B1.2b never creates legacy_ids, never deletes/rewrites
//   entries for status, and never merges across ends (see docs for the explicit limitations).
//
// All mapping reads/writes go through identity_mu. Mapping operations may take identity_mu -> conflict_mu (conflict
// logging) and report snapshots take report_mu, conflict_mu, identity_mu separately; there is no reverse nesting.

#define RM_IDENTITY_MAX_OWNERS 4

// ---- growable text buffer (canonical entries, mapping file) ---------------------------------------------------------
typedef struct {
    char *p;
    size_t len, cap;
    int oom;
} RmBuf;

static void rmbuf_reserve(RmBuf *b, size_t extra) {
    if (b->oom || b->len + extra + 1 <= b->cap) return;
    size_t nc = b->cap ? b->cap : 128;
    while (nc < b->len + extra + 1) nc *= 2;
    char *np = realloc(b->p, nc);
    if (!np) { b->oom = 1; return; }
    b->p = np;
    b->cap = nc;
}
static void rmbuf_add(RmBuf *b, const char *s, size_t n) {
    rmbuf_reserve(b, n);
    if (b->oom) return;
    if (n) memcpy(b->p + b->len, s, n);
    b->len += n;
    b->p[b->len] = 0;
}
static void rmbuf_str(RmBuf *b, const char *s) { rmbuf_add(b, s ? s : "", s ? strlen(s) : 0); }
static void rmbuf_c(RmBuf *b, char c) { rmbuf_add(b, &c, 1); }
static void rmbuf_free(RmBuf *b) { free(b->p); memset(b, 0, sizeof *b); }
// Same escaping policy as the report: quote/backslash/control bytes escaped, everything else emitted verbatim.
static void rmbuf_json_string(RmBuf *b, const char *s) {
    rmbuf_c(b, '"');
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; ++p) {
        switch (*p) {
        case '"': rmbuf_str(b, "\\\""); break;
        case '\\': rmbuf_str(b, "\\\\"); break;
        case '\b': rmbuf_str(b, "\\b"); break;
        case '\f': rmbuf_str(b, "\\f"); break;
        case '\n': rmbuf_str(b, "\\n"); break;
        case '\r': rmbuf_str(b, "\\r"); break;
        case '\t': rmbuf_str(b, "\\t"); break;
        default:
            if (*p < 0x20) {
                char u[8];
                snprintf(u, sizeof u, "\\u%04x", (unsigned)*p);
                rmbuf_str(b, u);
            } else rmbuf_c(b, (char)*p);
        }
    }
    rmbuf_c(b, '"');
}

// ---- minimal JSON DOM (strict syntax, bounded depth/size; used for content_meta declarations and mapping.json) ----
enum { RJ_NULL, RJ_BOOL, RJ_NUM, RJ_STR, RJ_ARR, RJ_OBJ };
typedef struct RJson RJson;
struct RJson {
    int type;
    int boolean;
    int is_int;       // RJ_NUM written as an integer that fits int64 (no '.', 'e', leading zeros)
    int64_t num;
    char *str;        // RJ_STR: decoded UTF-8-ish bytes, NUL-terminated (embedded NUL rejected)
    RJson **items;    // RJ_ARR
    int n;
    char **keys;      // RJ_OBJ (duplicate keys rejected)
    RJson **vals;
    int nkeys;
};
typedef struct RJsonChunk {
    struct RJsonChunk *next;
    size_t used, cap;
    unsigned char data[];
} RJsonChunk;
typedef struct {
    RJsonChunk *head;
    size_t total;
} RJsonPool;
typedef struct RJsonLink {
    RJson *v;
    char *key;
    struct RJsonLink *next;
} RJsonLink;
typedef struct {
    const char *s;
    size_t len, pos;
    int depth, err, nodes;
    RJsonPool *pool;
} RJsonParse;

#define RJ_MAX_DEPTH 24
#define RJ_MAX_NODES 131072
#define RJ_POOL_MAX (32u * 1024u * 1024u)

static void *rj_pool_alloc(RJsonPool *pool, size_t n, int zero) {
    if (!n) n = 1;
    n = (n + 7u) & ~(size_t)7u;
    if (pool->total + n > RJ_POOL_MAX) return NULL;
    RJsonChunk *c = pool->head;
    if (!c || c->cap - c->used < n) {
        size_t cap = n > 8192u ? n : 8192u;
        c = malloc(sizeof *c + cap);
        if (!c) return NULL;
        c->next = pool->head;
        c->used = 0;
        c->cap = cap;
        pool->head = c;
    }
    void *r = c->data + c->used;
    c->used += n;
    pool->total += n;
    if (zero) memset(r, 0, n);
    return r;
}
static void rj_pool_free(RJsonPool *pool) {
    while (pool->head) {
        RJsonChunk *n = pool->head->next;
        free(pool->head);
        pool->head = n;
    }
    pool->total = 0;
}

static void rj_ws(RJsonParse *p) {
    while (p->pos < p->len) {
        char c = p->s[p->pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') p->pos++;
        else break;
    }
}
static int rj_hex4(RJsonParse *p, unsigned *out) {
    if (p->pos + 4 > p->len) return 0;
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char c = p->s[p->pos + (size_t)i];
        unsigned d;
        if (c >= '0' && c <= '9') d = (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (unsigned)(c - 'A' + 10);
        else return 0;
        v = (v << 4) | d;
    }
    p->pos += 4;
    *out = v;
    return 1;
}
static int rj_parse_string(RJsonParse *p, char **out) {
    if (p->pos >= p->len || p->s[p->pos] != '"') return 0;
    p->pos++;
    // Escapes only shrink or keep the byte count (a \uXXXX escape is 6 raw bytes for at most 4 decoded bytes), so the
    // remaining raw bytes + NUL bound the decoded string.
    size_t cap = p->len - p->pos + 1;
    char *buf = rj_pool_alloc(p->pool, cap, 0);
    if (!buf) { p->err = 1; return 0; }
    size_t w = 0;
    while (p->pos < p->len) {
        unsigned char c = (unsigned char)p->s[p->pos++];
        if (c == '"') {
            buf[w] = 0;
            *out = buf;
            return 1;
        }
        if (c < 0x20) { p->err = 1; return 0; }
        if (c != '\\') {
            buf[w++] = (char)c;
            continue;
        }
        if (p->pos >= p->len) { p->err = 1; return 0; }
        char e = p->s[p->pos++];
        switch (e) {
        case '"': buf[w++] = '"'; break;
        case '\\': buf[w++] = '\\'; break;
        case '/': buf[w++] = '/'; break;
        case 'b': buf[w++] = '\b'; break;
        case 'f': buf[w++] = '\f'; break;
        case 'n': buf[w++] = '\n'; break;
        case 'r': buf[w++] = '\r'; break;
        case 't': buf[w++] = '\t'; break;
        case 'u': {
            unsigned cp = 0;
            if (!rj_hex4(p, &cp)) { p->err = 1; return 0; }
            if (cp >= 0xD800 && cp <= 0xDBFF) {
                if (p->pos + 2 > p->len || p->s[p->pos] != '\\' || p->s[p->pos + 1] != 'u') { p->err = 1; return 0; }
                p->pos += 2;
                unsigned lo = 0;
                if (!rj_hex4(p, &lo) || lo < 0xDC00 || lo > 0xDFFF) { p->err = 1; return 0; }
                cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
            } else if (cp >= 0xDC00 && cp <= 0xDFFF) { p->err = 1; return 0; }
            if (cp == 0) { p->err = 1; return 0; }  // decoded NUL cannot be represented in a C string
            if (cp < 0x80u) buf[w++] = (char)cp;
            else if (cp < 0x800u) {
                buf[w++] = (char)(0xC0u | (cp >> 6));
                buf[w++] = (char)(0x80u | (cp & 0x3Fu));
            } else if (cp < 0x10000u) {
                buf[w++] = (char)(0xE0u | (cp >> 12));
                buf[w++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
                buf[w++] = (char)(0x80u | (cp & 0x3Fu));
            } else {
                buf[w++] = (char)(0xF0u | (cp >> 18));
                buf[w++] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
                buf[w++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
                buf[w++] = (char)(0x80u | (cp & 0x3Fu));
            }
            break;
        }
        default: p->err = 1; return 0;
        }
    }
    p->err = 1;
    return 0;
}
static int rj_parse_number(RJsonParse *p, RJson *v) {
    size_t start = p->pos;
    int neg = 0;
    if (p->s[p->pos] == '-') { neg = 1; p->pos++; }
    if (p->pos >= p->len) return 0;
    if (p->s[p->pos] == '0') {
        p->pos++;
        if (p->pos < p->len && p->s[p->pos] >= '0' && p->s[p->pos] <= '9') return 0;
    } else if (p->s[p->pos] >= '1' && p->s[p->pos] <= '9') {
        while (p->pos < p->len && p->s[p->pos] >= '0' && p->s[p->pos] <= '9') p->pos++;
    } else return 0;
    int is_int = 1;
    if (p->pos < p->len && p->s[p->pos] == '.') {
        is_int = 0;
        p->pos++;
        if (p->pos >= p->len || p->s[p->pos] < '0' || p->s[p->pos] > '9') return 0;
        while (p->pos < p->len && p->s[p->pos] >= '0' && p->s[p->pos] <= '9') p->pos++;
    }
    if (p->pos < p->len && (p->s[p->pos] == 'e' || p->s[p->pos] == 'E')) {
        is_int = 0;
        p->pos++;
        if (p->pos < p->len && (p->s[p->pos] == '+' || p->s[p->pos] == '-')) p->pos++;
        if (p->pos >= p->len || p->s[p->pos] < '0' || p->s[p->pos] > '9') return 0;
        while (p->pos < p->len && p->s[p->pos] >= '0' && p->s[p->pos] <= '9') p->pos++;
    }
    v->type = RJ_NUM;
    v->is_int = 0;
    if (is_int) {
        uint64_t acc = 0;
        int overflow = 0;
        for (size_t i = start + (size_t)neg; i < p->pos; i++) {
            unsigned d = (unsigned)(p->s[i] - '0');
            if (acc > (UINT64_MAX - d) / 10u) { overflow = 1; break; }
            acc = acc * 10u + d;
        }
        uint64_t limit = neg ? (uint64_t)INT64_MAX + 1u : (uint64_t)INT64_MAX;
        if (!overflow && acc <= limit) {
            v->is_int = 1;
            if (neg) v->num = acc == (uint64_t)INT64_MAX + 1u ? INT64_MIN : -(int64_t)acc;
            else v->num = (int64_t)acc;
        }
    }
    return 1;
}
static int rj_parse_value(RJsonParse *p, RJson **out) {
    if (p->depth >= RJ_MAX_DEPTH || p->nodes >= RJ_MAX_NODES) { p->err = 1; return 0; }
    rj_ws(p);
    if (p->pos >= p->len) { p->err = 1; return 0; }
    RJson *v = rj_pool_alloc(p->pool, sizeof *v, 1);
    if (!v) { p->err = 1; return 0; }
    p->nodes++;
    char c = p->s[p->pos];
    if (c == '{' || c == '[') {
        int obj = c == '{';
        p->pos++;
        p->depth++;
        RJsonLink *head = NULL, *tail = NULL;
        int n = 0;
        rj_ws(p);
        if (p->pos < p->len && p->s[p->pos] == (obj ? '}' : ']')) p->pos++;
        else {
            for (;;) {
                rj_ws(p);
                char *key = NULL;
                if (obj) {
                    if (!rj_parse_string(p, &key)) { p->err = 1; return 0; }
                    for (RJsonLink *l = head; l; l = l->next)
                        if (!strcmp(l->key, key)) { p->err = 1; return 0; }
                    rj_ws(p);
                    if (p->pos >= p->len || p->s[p->pos] != ':') { p->err = 1; return 0; }
                    p->pos++;
                }
                RJson *val = NULL;
                if (!rj_parse_value(p, &val)) return 0;
                RJsonLink *l = rj_pool_alloc(p->pool, sizeof *l, 1);
                if (!l) { p->err = 1; return 0; }
                l->v = val;
                l->key = key;
                l->next = NULL;
                if (tail) tail->next = l;
                else head = l;
                tail = l;
                n++;
                rj_ws(p);
                if (p->pos < p->len && p->s[p->pos] == ',') { p->pos++; continue; }
                if (p->pos < p->len && p->s[p->pos] == (obj ? '}' : ']')) { p->pos++; break; }
                p->err = 1;
                return 0;
            }
        }
        p->depth--;
        v->type = obj ? RJ_OBJ : RJ_ARR;
        if (obj) {
            v->nkeys = n;
            if (n) {
                v->keys = rj_pool_alloc(p->pool, (size_t)n * sizeof *v->keys, 0);
                v->vals = rj_pool_alloc(p->pool, (size_t)n * sizeof *v->vals, 0);
                if (!v->keys || !v->vals) { p->err = 1; return 0; }
                int i = 0;
                for (RJsonLink *l = head; l; l = l->next, i++) { v->keys[i] = l->key; v->vals[i] = l->v; }
            }
        } else {
            v->n = n;
            if (n) {
                v->items = rj_pool_alloc(p->pool, (size_t)n * sizeof *v->items, 0);
                if (!v->items) { p->err = 1; return 0; }
                int i = 0;
                for (RJsonLink *l = head; l; l = l->next, i++) v->items[i] = l->v;
            }
        }
        *out = v;
        return 1;
    }
    if (c == '"') {
        v->type = RJ_STR;
        if (!rj_parse_string(p, &v->str)) return 0;
        *out = v;
        return 1;
    }
    if (c == 't' || c == 'f' || c == 'n') {
        static const struct { const char *word; int type; int boolean; } lits[] = {
            {"true", RJ_BOOL, 1}, {"false", RJ_BOOL, 0}, {"null", RJ_NULL, 0},
        };
        for (size_t i = 0; i < sizeof lits / sizeof *lits; i++) {
            size_t wl = strlen(lits[i].word);
            if (p->pos + wl <= p->len && !memcmp(p->s + p->pos, lits[i].word, wl)) {
                p->pos += wl;
                v->type = lits[i].type;
                v->boolean = lits[i].boolean;
                *out = v;
                return 1;
            }
        }
        p->err = 1;
        return 0;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        if (!rj_parse_number(p, v)) { p->err = 1; return 0; }
        *out = v;
        return 1;
    }
    p->err = 1;
    return 0;
}
static RJson *rj_parse(const char *s, size_t len, RJsonPool *pool, size_t *err_pos) {
    RJsonParse p = {s, len, 0, 0, 0, 0, pool};
    RJson *root = NULL;
    if (!rj_parse_value(&p, &root)) {
        if (err_pos) *err_pos = p.pos;
        return NULL;
    }
    rj_ws(&p);
    if (p.pos != p.len) {
        if (err_pos) *err_pos = p.pos;
        return NULL;
    }
    return root;
}
static RJson *rj_get(const RJson *o, const char *key) {
    if (!o || o->type != RJ_OBJ) return NULL;
    for (int i = 0; i < o->nkeys; i++)
        if (!strcmp(o->keys[i], key)) return o->vals[i];
    return NULL;
}
static int rj_is_int(const RJson *v, int64_t *out) {
    if (!v || v->type != RJ_NUM || !v->is_int) return 0;
    if (out) *out = v->num;
    return 1;
}
static int rj_is_u32(const RJson *v, uint32_t *out) {
    int64_t n = 0;
    if (!rj_is_int(v, &n) || n < 0 || n > (int64_t)0xffffffffu) return 0;
    if (out) *out = (uint32_t)n;
    return 1;
}

// ---- hashing / limits ----------------------------------------------------------------------------------------------
static void identity_hash_short(const void *data, size_t len, char out[RM_IDENTITY_HASH_LEN + 1]) {
    Sha256 s;
    char hex[65];
    sha256_init(&s);
    if (len) sha256_update(&s, data, len);
    sha256_hex(&s, hex);
    memcpy(out, "sha256:", 7);
    memcpy(out + 7, hex, 32);
    out[RM_IDENTITY_HASH_LEN] = 0;
}
static const char *identity_status_name(int status) {
    switch (status) {
    case RM_IDENTITY_STATUS_ACTIVE: return "active";
    case RM_IDENTITY_STATUS_DISABLED: return "disabled";
    case RM_IDENTITY_STATUS_ORPHAN: return "orphan";
    default: return "?";
    }
}
static int identity_owner_ok(const char *s) {
    return name_ok(s);
}
static int identity_local_ok(const char *s) {
    if (!s) return 0;
    size_t n = strlen(s);
    if (n < 1 || n > RM_IDENTITY_LOCAL_MAX) return 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' ||
              c == '_' || c == ':' || c == '-'))
            return 0;
    }
    return 1;
}
static int identity_hash_ok(const char *s) {
    if (!s || strlen(s) != RM_IDENTITY_HASH_LEN || memcmp(s, "sha256:", 7) != 0) return 0;
    for (int i = 7; i < RM_IDENTITY_HASH_LEN; i++)
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f'))) return 0;
    return 1;
}
static int identity_cmp_cstr(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }
static int identity_cmp_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y ? 1 : 0;
}
static int identity_numeric_string(const char *s) {
    if (!s || !*s) return 0;
    const char *p = s;
    if (*p == '+' || *p == '-') p++;
    if (!*p) return 0;
    for (; *p; p++)
        if (*p < '0' || *p > '9') return 0;
    return 1;
}

// Canonical kind names only (aliases like "weapon"/"item_id" are accepted by content_kind for old APIs but are not
// valid kind tokens in mapping.json or keys).
static int identity_kind_slot(const char *name, uint32_t *lo, uint32_t *hi) {
    if (!name) return 0;
    uint32_t l = 0, h = 0;
    int k = content_kind(name, &l, &h);
    if (!k || strcmp(kind_name_of_claim(k), name) != 0) return 0;
    if (lo) *lo = l;
    if (hi) *hi = h;
    return k;
}

// ---- in-memory mapping helpers -------------------------------------------------------------------------------------
static int identity_entry_cmp(const void *a, const void *b) {
    const RmIdentityEntry *x = a, *y = b;
    int c = strcmp(kind_name_of_claim(x->kind), kind_name_of_claim(y->kind));
    if (c) return c;
    if (x->id != y->id) return x->id < y->id ? -1 : 1;
    return strcmp(x->owner, y->owner);
}
static void identity_sort_entries(RmIdentityEntry *e, int n) {
    if (n > 1) qsort(e, (size_t)n, sizeof *e, identity_entry_cmp);
}
static RmIdentityEntry *identity_find_id_locked(uint8_t k, uint32_t id) {
    for (int i = 0; i < H->nidentity; i++)
        if (H->identity_entries[i].kind == k && H->identity_entries[i].id == id) return &H->identity_entries[i];
    return NULL;
}
static RmIdentityEntry *identity_find_key_locked(const char *key) {
    for (int i = 0; i < H->nidentity; i++)
        if (!strcmp(H->identity_entries[i].key, key)) return &H->identity_entries[i];
    return NULL;
}
// Any primary or legacy id reserves its kind for its owner. At most one hit exists (validated on load).
static int identity_reserved_locked(uint8_t k, uint32_t id, char *owner, size_t owner_sz, char *key, size_t key_sz,
                                    int *legacy) {
    for (int i = 0; i < H->nidentity; i++) {
        const RmIdentityEntry *e = &H->identity_entries[i];
        if (e->kind != k) continue;
        int hit = e->id == id;
        if (!hit)
            for (int j = 0; j < e->nlegacy; j++)
                if (e->legacy_ids[j] == id) { hit = 1; if (legacy) *legacy = 1; break; }
        if (!hit) continue;
        if (owner && owner_sz) snprintf(owner, owner_sz, "%s", e->owner);
        if (key && key_sz) snprintf(key, key_sz, "%s", e->key);
        return 1;
    }
    return 0;
}
static int identity_id_reserved(uint8_t k, uint32_t id) {
    if (!H->identity_ok) return 0;
    pthread_mutex_lock(&identity_mu);
    int r = H->identity_ok ? identity_reserved_locked(k, id, NULL, 0, NULL, 0, NULL) : 0;
    pthread_mutex_unlock(&identity_mu);
    return r;
}
static int identity_reserved(uint8_t k, uint32_t id, char owner[RM_IDENTITY_OWNER_LEN], char key[RM_IDENTITY_KEY_MAX + 1],
                             int *legacy) {
    if (owner) owner[0] = 0;
    if (key) key[0] = 0;
    if (legacy) *legacy = 0;
    if (!H->identity_ok) return 0;
    pthread_mutex_lock(&identity_mu);
    int r = H->identity_ok ? identity_reserved_locked(k, id, owner, owner ? RM_IDENTITY_OWNER_LEN : 0, key,
                                                      key ? RM_IDENTITY_KEY_MAX + 1 : 0, legacy)
                           : 0;
    pthread_mutex_unlock(&identity_mu);
    return r;
}

static RmIdentityEntry *identity_push_locked(void) {
    if (H->nidentity == H->cap_identity) {
        int nc = H->cap_identity ? H->cap_identity * 2 : 8;
        RmIdentityEntry *p = realloc(H->identity_entries, (size_t)nc * sizeof *p);
        if (!p) return NULL;
        H->identity_entries = p;
        H->cap_identity = nc;
    }
    RmIdentityEntry *e = &H->identity_entries[H->nidentity];
    memset(e, 0, sizeof *e);
    H->nidentity++;
    return e;
}

// Snapshot/rollback helper: a pending change is applied to H, then saved; on any failure the snapshot is restored
// (entries, version, digest), so no half-applied mapping survives and the old file stays untouched.
typedef struct {
    int64_t version;
    char digest[RM_IDENTITY_HASH_LEN + 1];
    RmIdentityEntry *entries;
    int n;
} RmIdentitySnapshot;
static int identity_snapshot_take(RmIdentitySnapshot *s) {
    memset(s, 0, sizeof *s);
    s->version = H->identity_version;
    memcpy(s->digest, H->identity_digest, sizeof s->digest);
    s->n = H->nidentity;
    if (s->n) {
        s->entries = malloc((size_t)s->n * sizeof *s->entries);
        if (!s->entries) return -1;
        memcpy(s->entries, H->identity_entries, (size_t)s->n * sizeof *s->entries);
    }
    return 0;
}
static void identity_snapshot_discard(RmIdentitySnapshot *s) {
    free(s->entries);
    memset(s, 0, sizeof *s);
}
static void identity_snapshot_restore(RmIdentitySnapshot *s) {
    free(H->identity_entries);
    H->identity_entries = s->entries;
    H->cap_identity = H->nidentity = s->n;
    s->entries = NULL;
    s->n = 0;
    H->identity_version = s->version;
    memcpy(H->identity_digest, s->digest, sizeof H->identity_digest);
}

// ---- canonical entries, digest, file emission ----------------------------------------------------------------------
// Fixed field order: owner, kind, key, id, legacy_ids, aliases, status, content_hash. No whitespace. Arrays sorted.
static void identity_canonical_entries(const RmIdentityEntry *e, int n, RmBuf *b) {
    rmbuf_c(b, '[');
    for (int i = 0; i < n; i++) {
        if (i) rmbuf_c(b, ',');
        rmbuf_str(b, "{\"owner\":");
        rmbuf_json_string(b, e[i].owner);
        rmbuf_str(b, ",\"kind\":");
        rmbuf_json_string(b, kind_name_of_claim(e[i].kind));
        rmbuf_str(b, ",\"key\":");
        rmbuf_json_string(b, e[i].key);
        char num[32];
        snprintf(num, sizeof num, ",\"id\":%u,\"legacy_ids\":[", (unsigned)e[i].id);
        rmbuf_str(b, num);
        for (int j = 0; j < e[i].nlegacy; j++) {
            char ln[16];
            snprintf(ln, sizeof ln, "%s%u", j ? "," : "", (unsigned)e[i].legacy_ids[j]);
            rmbuf_str(b, ln);
        }
        rmbuf_str(b, "],\"aliases\":[");
        for (int j = 0; j < e[i].naliases; j++) {
            if (j) rmbuf_c(b, ',');
            rmbuf_json_string(b, e[i].aliases[j]);
        }
        rmbuf_str(b, "],\"status\":");
        rmbuf_json_string(b, identity_status_name(e[i].status));
        rmbuf_str(b, ",\"content_hash\":");
        rmbuf_json_string(b, e[i].content_hash);
        rmbuf_c(b, '}');
    }
    rmbuf_c(b, ']');
}

// Atomically writes a canonical mapping file (`mapping.json` or `mapping.json.bak`) from the given entries/version.
// On success copies computed digest into `digest_out` (if non-NULL). Caller holds identity_mu.
static int identity_write_file_locked(const char *filename, const RmIdentityEntry *entries, int nentries,
                                      int64_t version, char digest_out[RM_IDENTITY_HASH_LEN + 1]) {
    RmBuf canon = {0}, file = {0};
    identity_canonical_entries(entries, nentries, &canon);
    if (canon.oom) {
        rmbuf_free(&canon);
        set_error("identity: mapping save failed: out of memory");
        return -1;
    }
    char digest[RM_IDENTITY_HASH_LEN + 1];
    identity_hash_short(canon.p ? canon.p : "", canon.len, digest);
    char head[160];
    snprintf(head, sizeof head, "{\"schema\":%d,\"mapping_version\":%lld,\"digest\":\"%s\",\"entries\":", RM_IDENTITY_SCHEMA,
             (long long)version, digest);
    rmbuf_str(&file, head);
    rmbuf_add(&file, canon.p ? canon.p : "", canon.len);
    rmbuf_str(&file, "}\n");
    if (file.oom) {
        rmbuf_free(&canon);
        rmbuf_free(&file);
        set_error("identity: mapping save failed: out of memory");
        return -1;
    }
    char idir[PATH_MAX], tmp[PATH_MAX], dst[PATH_MAX];
    int n1 = snprintf(idir, sizeof idir, "%s/.identity", H->dir);
    int n2 = snprintf(tmp, sizeof tmp, "%s/.identity/%s.tmp", H->dir, filename);
    int n3 = snprintf(dst, sizeof dst, "%s/.identity/%s", H->dir, filename);
    if (n1 < 0 || n2 < 0 || n3 < 0 || (size_t)n1 >= sizeof idir || (size_t)n2 >= sizeof tmp || (size_t)n3 >= sizeof dst) {
        rmbuf_free(&canon);
        rmbuf_free(&file);
        set_error("identity: mapping save failed: path too long");
        return -1;
    }
    if (rm_mkdir(idir) != 0 && errno != EEXIST) {
        int e = errno;
        rmbuf_free(&canon);
        rmbuf_free(&file);
        set_error("identity: mapping save failed: cannot create .identity: %s", strerror(e));
        return -1;
    }
    FILE *f = fopen(tmp, "wb");
    if (!f) {
        int e = errno;
        rmbuf_free(&canon);
        rmbuf_free(&file);
        set_error("identity: mapping save failed: cannot create %s.tmp: %s", filename, strerror(e));
        return -1;
    }
    size_t wrote = fwrite(file.p ? file.p : "", 1, file.len, f);
    int bad = wrote != file.len || fflush(f) != 0 || ferror(f);
    if (fclose(f) != 0) bad = 1;
    rmbuf_free(&canon);
    rmbuf_free(&file);
    if (bad) {
        remove(tmp);
        set_error("identity: mapping save failed: write %s.tmp failed", filename);
        return -1;
    }
    if (rm_replace_file(tmp, dst) != 0) {
        int e = errno;
        remove(tmp);
        set_error("identity: mapping save failed: cannot replace %s: %s", filename, strerror(e));
        return -1;
    }
    if (digest_out) memcpy(digest_out, digest, RM_IDENTITY_HASH_LEN + 1);
    return 0;
}

// Atomically writes mapping.json from the in-memory state (caller already bumped version; entries sorted). On success
// updates H->identity_digest; on failure the old file is untouched and an error is set/logged. Caller holds identity_mu.
static int identity_save_locked(void) {
    char digest[RM_IDENTITY_HASH_LEN + 1];
    if (identity_write_file_locked("mapping.json", H->identity_entries, H->nidentity, H->identity_version, digest) != 0)
        return -1;
    memcpy(H->identity_digest, digest, sizeof H->identity_digest);
    return 0;
}

// ---- load + strict validation --------------------------------------------------------------------------------------
static void identity_unavailable(const char *msg) {
    free(H->identity_entries);
    H->identity_entries = NULL;
    H->nidentity = H->cap_identity = 0;
    H->identity_ok = 0;
    H->identity_version = 0;
    H->identity_digest[0] = 0;
    snprintf(H->identity_unavailable, sizeof H->identity_unavailable, "%s", msg ? msg : "unavailable");
    LOG("[rm] identity: mapping unavailable: %s\n", H->identity_unavailable);
}

typedef struct {
    uint8_t kind;
    uint32_t id;
} IdentityResv;
static int identity_resv_cmp(const void *a, const void *b) {
    const IdentityResv *x = a, *y = b;
    if (x->kind != y->kind) return x->kind < y->kind ? -1 : 1;
    return x->id < y->id ? -1 : x->id > y->id ? 1 : 0;
}

static int identity_parse_entry(const RJson *o, RmIdentityEntry *e, char *err, size_t errsz) {
    static const char *const fields[] = {"owner", "kind", "key", "id", "legacy_ids", "aliases", "status", "content_hash"};
    if (!o || o->type != RJ_OBJ) { snprintf(err, errsz, "entry is not an object"); return 0; }
    for (size_t i = 0; i < sizeof fields / sizeof *fields; i++)
        if (!rj_get(o, fields[i])) { snprintf(err, errsz, "entry missing field '%s'", fields[i]); return 0; }
    if (o->nkeys != (int)(sizeof fields / sizeof *fields)) { snprintf(err, errsz, "entry has unknown fields"); return 0; }
    const RJson *v = rj_get(o, "owner");
    if (v->type != RJ_STR || !identity_owner_ok(v->str)) { snprintf(err, errsz, "invalid owner"); return 0; }
    snprintf(e->owner, sizeof e->owner, "%s", v->str);
    v = rj_get(o, "kind");
    uint32_t lo = 0, hi = 0;
    int k = v->type == RJ_STR ? identity_kind_slot(v->str, &lo, &hi) : 0;
    if (!k) { snprintf(err, errsz, "invalid kind"); return 0; }
    e->kind = (uint8_t)k;
    v = rj_get(o, "key");
    if (v->type != RJ_STR) { snprintf(err, errsz, "invalid key"); return 0; }
    size_t klen = strlen(v->str);
    char prefix[RM_IDENTITY_KEY_MAX + 1];
    int pn = snprintf(prefix, sizeof prefix, "%s/%s/", e->owner, kind_name_of_claim(e->kind));
    if (klen < 1 || klen > RM_IDENTITY_KEY_MAX || pn < 0 || (size_t)pn >= sizeof prefix ||
        strncmp(v->str, prefix, (size_t)pn) != 0 || !identity_local_ok(v->str + pn)) {
        snprintf(err, errsz, "invalid key");
        return 0;
    }
    snprintf(e->key, sizeof e->key, "%s", v->str);
    if (!rj_is_u32(rj_get(o, "id"), &e->id) || e->id < lo || e->id > hi) {
        snprintf(err, errsz, "invalid id");
        return 0;
    }
    v = rj_get(o, "legacy_ids");
    if (v->type != RJ_ARR) { snprintf(err, errsz, "legacy_ids is not an array"); return 0; }
    if (v->n > RM_IDENTITY_LEGACY_MAX) { snprintf(err, errsz, "too many legacy_ids (max %d)", RM_IDENTITY_LEGACY_MAX); return 0; }
    e->nlegacy = 0;
    for (int i = 0; i < v->n; i++) {
        uint32_t lid = 0;
        if (!rj_is_u32(v->items[i], &lid) || lid < lo || lid > hi || lid == e->id) {
            snprintf(err, errsz, "invalid legacy id");
            return 0;
        }
        for (int j = 0; j < e->nlegacy; j++)
            if (e->legacy_ids[j] == lid) { snprintf(err, errsz, "duplicate legacy id"); return 0; }
        e->legacy_ids[e->nlegacy++] = lid;
    }
    if (e->nlegacy > 1) qsort(e->legacy_ids, (size_t)e->nlegacy, sizeof e->legacy_ids[0], identity_cmp_u32);
    v = rj_get(o, "aliases");
    if (v->type != RJ_ARR) { snprintf(err, errsz, "aliases is not an array"); return 0; }
    if (v->n > RM_IDENTITY_ALIAS_MAX) { snprintf(err, errsz, "too many aliases (max %d)", RM_IDENTITY_ALIAS_MAX); return 0; }
    e->naliases = 0;
    for (int i = 0; i < v->n; i++) {
        const RJson *it = v->items[i];
        size_t al = it->type == RJ_STR ? strlen(it->str) : 0;
        if (it->type != RJ_STR || al < 1 || al > RM_IDENTITY_ALIAS_LEN) { snprintf(err, errsz, "invalid alias"); return 0; }
        for (int j = 0; j < e->naliases; j++)
            if (!strcmp(e->aliases[j], it->str)) { snprintf(err, errsz, "duplicate alias"); return 0; }
        snprintf(e->aliases[e->naliases++], sizeof e->aliases[0], "%s", it->str);
    }
    if (e->naliases > 1) qsort(e->aliases, (size_t)e->naliases, sizeof e->aliases[0], identity_cmp_cstr);
    v = rj_get(o, "status");
    if (v->type != RJ_STR) { snprintf(err, errsz, "invalid status"); return 0; }
    if (!strcmp(v->str, "active")) e->status = RM_IDENTITY_STATUS_ACTIVE;
    else if (!strcmp(v->str, "disabled")) e->status = RM_IDENTITY_STATUS_DISABLED;
    else if (!strcmp(v->str, "orphan")) e->status = RM_IDENTITY_STATUS_ORPHAN;
    else { snprintf(err, errsz, "invalid status"); return 0; }
    v = rj_get(o, "content_hash");
    if (v->type != RJ_STR || !identity_hash_ok(v->str)) { snprintf(err, errsz, "invalid content_hash"); return 0; }
    snprintf(e->content_hash, sizeof e->content_hash, "%s", v->str);
    return 1;
}

// Strictly parse + validate a mapping JSON file. Returns 1 on success (caller owns *out_entries), 0 on error.
// When missing_ok is 1, ENOENT yields 1 with empty entries, version 0, and digest of "[]".
static int identity_parse_file(const char *path, int missing_ok, RmIdentityEntry **out_entries, int *out_n,
                               int64_t *out_ver, char out_digest[RM_IDENTITY_HASH_LEN + 1], char *err, size_t errsz) {
    *out_entries = NULL;
    *out_n = 0;
    *out_ver = 0;
    out_digest[0] = 0;
    err[0] = 0;
    FILE *f = fopen(path, "rb");
    if (!f) {
        if (missing_ok && errno == ENOENT) {
            identity_hash_short("[]", 2, out_digest);
            return 1;
        }
        snprintf(err, errsz, "cannot read mapping.json: %s", strerror(errno));
        return 0;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz < 0 || (unsigned long)sz > RM_IDENTITY_FILE_MAX) {
        fclose(f);
        snprintf(err, errsz, "%s", sz < 0 ? "cannot size mapping.json" : "mapping.json too large");
        return 0;
    }
    rewind(f);
    char *data = malloc((size_t)sz + 1);
    if (!data) {
        fclose(f);
        snprintf(err, errsz, "out of memory");
        return 0;
    }
    size_t rd = fread(data, 1, (size_t)sz, f);
    int rerr = ferror(f);
    fclose(f);
    if (rerr || rd != (size_t)sz) {
        free(data);
        snprintf(err, errsz, "cannot read mapping.json");
        return 0;
    }
    data[rd] = 0;

    RmIdentityEntry *out = NULL;
    int nout = 0, capout = 0;
    RJsonPool pool = {0};
    RJson *root = NULL;
    size_t epos = 0;
    IdentityResv *resv = NULL;
    const char **keys = NULL;
    size_t nresv = 0, capresv = 0;
    int64_t version = 0;
    char digest[RM_IDENTITY_HASH_LEN + 1] = "";
    RmBuf canon = {0};
    int ok = 0;

    root = rj_parse(data, rd, &pool, &epos);
    if (!root) {
        snprintf(err, errsz, "invalid JSON at byte %zu", epos);
        goto parse_done;
    }
    if (root->type != RJ_OBJ) {
        snprintf(err, errsz, "root is not an object");
        goto parse_done;
    }
    {
        static const char *const fields[] = {"schema", "mapping_version", "digest", "entries"};
        for (size_t i = 0; i < sizeof fields / sizeof *fields; i++)
            if (!rj_get(root, fields[i])) { snprintf(err, errsz, "missing field '%s'", fields[i]); goto parse_done; }
        if (root->nkeys != (int)(sizeof fields / sizeof *fields)) { snprintf(err, errsz, "unknown top-level fields"); goto parse_done; }
    }
    {
        int64_t schema = 0;
        if (!rj_is_int(rj_get(root, "schema"), &schema) || schema != RM_IDENTITY_SCHEMA) {
            snprintf(err, errsz, "unsupported schema");
            goto parse_done;
        }
        if (!rj_is_int(rj_get(root, "mapping_version"), &version) || version < 0) {
            snprintf(err, errsz, "invalid mapping_version");
            goto parse_done;
        }
        const RJson *dv = rj_get(root, "digest");
        if (dv->type != RJ_STR || !identity_hash_ok(dv->str)) { snprintf(err, errsz, "invalid digest"); goto parse_done; }
        snprintf(digest, sizeof digest, "%s", dv->str);
        const RJson *ev = rj_get(root, "entries");
        if (ev->type != RJ_ARR) { snprintf(err, errsz, "entries is not an array"); goto parse_done; }
        if (ev->n > 65536) { snprintf(err, errsz, "too many entries"); goto parse_done; }
        for (int i = 0; i < ev->n; i++) {
            if (nout == capout) {
                int nc = capout ? capout * 2 : 8;
                RmIdentityEntry *np = realloc(out, (size_t)nc * sizeof *np);
                if (!np) { snprintf(err, errsz, "out of memory"); goto parse_done; }
                out = np;
                capout = nc;
            }
            memset(&out[nout], 0, sizeof out[nout]);
            char eerr[160];
            if (!identity_parse_entry(ev->items[i], &out[nout], eerr, sizeof eerr)) {
                snprintf(err, errsz, "entry %d: %s", i, eerr);
                goto parse_done;
            }
            nout++;
        }
    }
    identity_sort_entries(out, nout);
    for (int i = 1; i < nout; i++)
        if (out[i].kind == out[i - 1].kind && out[i].id == out[i - 1].id) {
            snprintf(err, errsz, "duplicate (kind,id): %s 0x%x", kind_name_of_claim(out[i].kind), out[i].id);
            goto parse_done;
        }
    if (nout) {
        keys = malloc((size_t)nout * sizeof *keys);
        if (!keys) { snprintf(err, errsz, "out of memory"); goto parse_done; }
        for (int i = 0; i < nout; i++) keys[i] = out[i].key;
        qsort(keys, (size_t)nout, sizeof *keys, identity_cmp_cstr);
        for (int i = 1; i < nout; i++)
            if (!strcmp(keys[i], keys[i - 1])) { snprintf(err, errsz, "duplicate key: %s", keys[i]); goto parse_done; }
    }
    for (int i = 0; i < nout; i++) {
        if (nresv + 1 + (size_t)out[i].nlegacy > capresv) {
            size_t nc = capresv ? capresv * 2 : 16;
            while (nc < nresv + 1 + (size_t)out[i].nlegacy) nc *= 2;
            IdentityResv *np = realloc(resv, nc * sizeof *np);
            if (!np) { snprintf(err, errsz, "out of memory"); goto parse_done; }
            resv = np;
            capresv = nc;
        }
        resv[nresv++] = (IdentityResv){out[i].kind, out[i].id};
        for (int j = 0; j < out[i].nlegacy; j++) resv[nresv++] = (IdentityResv){out[i].kind, out[i].legacy_ids[j]};
    }
    if (nresv > 1) qsort(resv, nresv, sizeof *resv, identity_resv_cmp);
    for (size_t i = 1; i < nresv; i++)
        if (resv[i].kind == resv[i - 1].kind && resv[i].id == resv[i - 1].id) {
            snprintf(err, errsz, "content id %s 0x%x is reserved by more than one mapping entry",
                     kind_name_of_claim(resv[i].kind), resv[i].id);
            goto parse_done;
        }
    identity_canonical_entries(out, nout, &canon);
    if (canon.oom) { snprintf(err, errsz, "out of memory"); goto parse_done; }
    {
        char computed[RM_IDENTITY_HASH_LEN + 1];
        identity_hash_short(canon.p ? canon.p : "", canon.len, computed);
        if (strcmp(computed, digest) != 0) {
            snprintf(err, errsz, "digest mismatch (file %.39s, computed %s)", digest, computed);
            goto parse_done;
        }
    }
    ok = 1;

parse_done:
    if (ok) {
        *out_entries = out;
        *out_n = nout;
        *out_ver = version;
        memcpy(out_digest, digest, RM_IDENTITY_HASH_LEN + 1);
    } else {
        free(out);
    }
    free(resv);
    free(keys);
    rmbuf_free(&canon);
    rj_pool_free(&pool);
    free(data);
    return ok;
}

// Parse + validate mapping.json. On any failure: identity_unavailable(reason), file untouched, zero entries.
static void identity_load(void) {
    pthread_mutex_lock(&identity_mu);
    free(H->identity_entries);
    H->identity_entries = NULL;
    H->nidentity = H->cap_identity = 0;
    H->identity_ok = 0;
    H->identity_version = 0;
    H->identity_digest[0] = 0;
    H->identity_unavailable[0] = 0;
    if (!H->dir[0]) {
        pthread_mutex_unlock(&identity_mu);
        return;
    }
    char path[PATH_MAX];
    int pn = snprintf(path, sizeof path, "%s/.identity/mapping.json", H->dir);
    if (pn < 0 || (size_t)pn >= sizeof path) {
        identity_unavailable("mapping path too long");
        pthread_mutex_unlock(&identity_mu);
        return;
    }
    RmIdentityEntry *out = NULL;
    int nout = 0;
    int64_t version = 0;
    char digest[RM_IDENTITY_HASH_LEN + 1] = "";
    char err[192] = "";
    if (!identity_parse_file(path, 1, &out, &nout, &version, digest, err, sizeof err)) {
        identity_unavailable(err);
    } else {
        H->identity_entries = out;
        H->nidentity = H->cap_identity = nout;
        H->identity_version = version;
        memcpy(H->identity_digest, digest, sizeof H->identity_digest);
        H->identity_ok = 1;
        H->identity_unavailable[0] = 0;
        if (nout || version) LOG("[rm] identity: mapping v%lld: %d entries (digest %s)\n", (long long)version, nout, digest);
    }
    pthread_mutex_unlock(&identity_mu);
}

// ---- content_meta declaration parsing ------------------------------------------------------------------------------
static void identity_alias_add(char aliases[RM_IDENTITY_ALIAS_MAX][RM_IDENTITY_ALIAS_LEN + 1], int *n, int *bad,
                               int *too_many, const char *alias) {
    size_t len = alias ? strlen(alias) : 0;
    if (len < 1 || len > RM_IDENTITY_ALIAS_LEN) { *bad = 1; return; }
    for (int i = 0; i < *n; i++)
        if (!strcmp(aliases[i], alias)) return;  // dedup
    if (*n >= RM_IDENTITY_ALIAS_MAX) { *too_many = 1; return; }
    snprintf(aliases[(*n)++], RM_IDENTITY_ALIAS_LEN + 1, "%s", alias);
}

// 0 = parsed (keyed when decl->has_key, otherwise unkeyed/legacy); -1 = invalid keyed declaration (error set).
// A meta that is not a JSON object (private/non-JSON) is unkeyed and never errors. Unkeyed alias extraction is
// best-effort: aliases_ok=0 means "leave existing mapping aliases unchanged"; keyed declarations are strict.
static int identity_parse_decl(RmMod *mod, uint8_t k, const char *json, size_t len, RmIdentityDecl *decl) {
    memset(decl, 0, sizeof *decl);
    identity_hash_short(json, len, decl->content_hash);
    RJsonPool pool = {0};
    size_t epos = 0;
    RJson *root = rj_parse(json, len, &pool, &epos);
    if (!root || root->type != RJ_OBJ) {
        rj_pool_free(&pool);
        decl->aliases_ok = 0;
        return 0;
    }
    const RJson *lk = rj_get(root, "logical_key");
    const RJson *av = rj_get(root, "aliases");
    const RJson *iv = rj_get(root, "id");
    int bad = 0, too_many = 0;
    if (!lk) {
        // Unkeyed/legacy: aliases/id may still update an existing mapping entry for (kind,id), but never create one.
        if (av) {
            if (av->type != RJ_ARR) bad = 1;
            else for (int i = 0; i < av->n && !bad && !too_many; i++) {
                const RJson *it = av->items[i];
                if (it->type != RJ_STR) { bad = 1; break; }
                identity_alias_add(decl->aliases, &decl->naliases, &bad, &too_many, it->str);
            }
        }
        if (!bad && !too_many && iv && iv->type == RJ_STR && !identity_numeric_string(iv->str))
            identity_alias_add(decl->aliases, &decl->naliases, &bad, &too_many, iv->str);
        if (bad || too_many) {
            decl->naliases = 0;
            decl->aliases_ok = 0;
        } else {
            if (decl->naliases > 1) qsort(decl->aliases, (size_t)decl->naliases, sizeof decl->aliases[0], identity_cmp_cstr);
            decl->aliases_ok = 1;
        }
        rj_pool_free(&pool);
        return 0;
    }
    if (lk->type != RJ_STR) {
        rj_pool_free(&pool);
        set_error("identity: logical_key must be a string");
        return -1;
    }
    if (!identity_local_ok(lk->str)) {
        rj_pool_free(&pool);
        set_error("identity: logical_key must match [A-Za-z0-9._:-]{1,64}");
        return -1;
    }
    char key[RM_IDENTITY_KEY_MAX + 1];
    int kn = snprintf(key, sizeof key, "%s/%s/%s", mod->id, kind_name_of_claim(k), lk->str);
    if (kn < 0 || (size_t)kn > RM_IDENTITY_KEY_MAX) {
        rj_pool_free(&pool);
        set_error("identity: logical_key too long (full key must be <= 128 bytes)");
        return -1;
    }
    if (av) {
        if (av->type != RJ_ARR) {
            rj_pool_free(&pool);
            set_error("identity: aliases must be an array of strings");
            return -1;
        }
        for (int i = 0; i < av->n; i++) {
            const RJson *it = av->items[i];
            if (it->type != RJ_STR) {
                rj_pool_free(&pool);
                set_error("identity: aliases must be an array of strings");
                return -1;
            }
            identity_alias_add(decl->aliases, &decl->naliases, &bad, &too_many, it->str);
            if (bad) {
                rj_pool_free(&pool);
                set_error("identity: alias must be 1..128 bytes");
                return -1;
            }
            if (too_many) {
                rj_pool_free(&pool);
                set_error("identity: too many aliases (max %d)", RM_IDENTITY_ALIAS_MAX);
                return -1;
            }
        }
    }
    if (iv && iv->type == RJ_STR && !identity_numeric_string(iv->str)) {
        identity_alias_add(decl->aliases, &decl->naliases, &bad, &too_many, iv->str);
        if (bad) {
            rj_pool_free(&pool);
            set_error("identity: alias from string id must be 1..128 bytes");
            return -1;
        }
        if (too_many) {
            rj_pool_free(&pool);
            set_error("identity: too many aliases (max %d)", RM_IDENTITY_ALIAS_MAX);
            return -1;
        }
    }
    if (decl->naliases > 1) qsort(decl->aliases, (size_t)decl->naliases, sizeof decl->aliases[0], identity_cmp_cstr);
    memcpy(decl->key, key, (size_t)kn + 1);
    decl->has_key = 1;
    decl->aliases_ok = 1;
    rj_pool_free(&pool);
    return 0;
}

// ---- conflict attribution ------------------------------------------------------------------------------------------
static RmMod *active_mod_by_id(const char *id) {
    if (!id || !*id) return NULL;
    for (int i = 0; i < H->nmods; i++) {
        RmMod *m = H->mods[i];
        if (m && m->active && !strcmp(m->id, id)) return m;
    }
    return NULL;
}

// Record a conflict with owner names stored independently of RmMod pointers (a mapping owner may be disabled,
// uninstalled or otherwise absent). `existing_owner` is the mapping/legacy owner; `acting` is the rejected mod.
// owner_ids = [existing_owner, acting] deduplicated; top-level report rows and identity.conflicts use these names.
static void record_attributed_conflict(int ckind, const char *detail, uint32_t addr, int slot, const char *existing_owner,
                                       RmMod *acting, const char *key) {
    pthread_mutex_lock(&conflict_mu);
    RmConflict *c = append_conflict_locked(ckind, detail);
    if (c) {
        c->addr = addr;
        c->slot = slot;
        c->earlier = existing_owner ? active_mod_by_id(existing_owner) : NULL;
        c->later = acting;
        c->nowner_ids = 0;
        if (existing_owner && c->nowner_ids < RM_IDENTITY_MAX_OWNERS)
            snprintf(c->owner_ids[c->nowner_ids++], sizeof c->owner_ids[0], "%s", existing_owner);
        const char *act = acting ? acting->id : NULL;
        if (act && (!existing_owner || strcmp(existing_owner, act)) && c->nowner_ids < RM_IDENTITY_MAX_OWNERS)
            snprintf(c->owner_ids[c->nowner_ids++], sizeof c->owner_ids[0], "%s", act);
        else if (!existing_owner && act && c->nowner_ids < RM_IDENTITY_MAX_OWNERS)
            snprintf(c->owner_ids[c->nowner_ids++], sizeof c->owner_ids[0], "%s", act);
        if (key) snprintf(c->identity_key, sizeof c->identity_key, "%s", key);
    }
    pthread_mutex_unlock(&conflict_mu);
    if (c) LOG("[rm] conflict: %s\n", c->detail);
}

// ---- binding (called only by rm_host_content_meta_set after claim ownership was checked) --------------------------
static int identity_aliases_equal(const RmIdentityEntry *e, const RmIdentityDecl *d) {
    if (e->naliases != d->naliases) return 0;
    for (int i = 0; i < d->naliases; i++)
        if (strcmp(e->aliases[i], d->aliases[i])) return 0;
    return 1;
}

// Returns 0 ok (mapping updated/unchanged), -1 error/conflict (error set, mapping rolled back/unchanged).
static int identity_apply_meta(RmMod *mod, uint8_t k, uint32_t id, const RmIdentityDecl *decl) {
    pthread_mutex_lock(&identity_mu);
    if (!H->identity_ok) {
        if (decl->has_key) {
            set_error("identity: mapping unavailable: %s",
                      H->identity_unavailable[0] ? H->identity_unavailable : "mapping.json not loaded");
            pthread_mutex_unlock(&identity_mu);
            return -1;
        }
        // Unkeyed/legacy path with unavailable mapping: old content_meta behavior, no mapping access.
        pthread_mutex_unlock(&identity_mu);
        return 0;
    }
    int rc = 0;
    RmIdentitySnapshot snap;
    memset(&snap, 0, sizeof snap);
    int have_snap = 0;

    if (decl->has_key) {
        RmIdentityEntry *by_id = identity_find_id_locked(k, id);
        RmIdentityEntry *by_key = identity_find_key_locked(decl->key);
        if (by_id && !strcmp(by_id->owner, mod->id) && !strcmp(by_id->key, decl->key)) {
            // Same entry: idempotent, or update aliases/content_hash when the local content changed.
            int aliases_same = identity_aliases_equal(by_id, decl);
            int hash_same = !strcmp(by_id->content_hash, decl->content_hash);
            if (aliases_same && hash_same) {
                rc = 0;
                goto done;
            }
            if (identity_snapshot_take(&snap) != 0) {
                set_error("identity: out of memory");
                rc = -1;
                goto done;
            }
            have_snap = 1;
            if (H->identity_version >= INT64_MAX) {
                set_error("identity: mapping_version overflow");
                rc = -1;
                goto rollback;
            }
            if (decl->aliases_ok) {
                by_id->naliases = decl->naliases;
                for (int i = 0; i < decl->naliases; i++)
                    snprintf(by_id->aliases[i], sizeof by_id->aliases[i], "%s", decl->aliases[i]);
            }
            snprintf(by_id->content_hash, sizeof by_id->content_hash, "%s", decl->content_hash);
            H->identity_version++;
            if (identity_save_locked() != 0) {
                rc = -1;
                goto rollback;
            }
            identity_snapshot_discard(&snap);
            have_snap = 0;
            rc = 0;
            goto done;
        }
        if (by_id) {
            // (kind,id) already mapped to a different owner and/or key. Never remap silently.
            char d[320];
            snprintf(d, sizeof d,
                     "identity conflict: content %s 0x%x is mapped to key %s by owner %s; %s cannot bind key %s",
                     kind_name_of_claim(k), (unsigned)id, by_id->key, by_id->owner, mod->id, decl->key);
            record_attributed_conflict(RM_CONFLICT_IDENTITY, d, id, k, by_id->owner, mod, decl->key);
            set_error("identity conflict: content %s 0x%x is mapped to key %s (owner %s); cannot bind key %s",
                      kind_name_of_claim(k), (unsigned)id, by_id->key, by_id->owner, decl->key);
            rc = -1;
            goto done;
        }
        if (by_key) {
            // (owner,kind,key) already mapped to a different id (same owner: key format embeds the host owner).
            char d[320];
            snprintf(d, sizeof d,
                     "identity conflict: key %s is already mapped to content %s 0x%x (owner %s); %s cannot bind %s 0x%x",
                     decl->key, kind_name_of_claim(by_key->kind), (unsigned)by_key->id, by_key->owner, mod->id,
                     kind_name_of_claim(k), (unsigned)id);
            record_attributed_conflict(RM_CONFLICT_IDENTITY, d, id, k, by_key->owner, mod, decl->key);
            set_error("identity conflict: key %s is already mapped to %s 0x%x; cannot bind %s 0x%x", decl->key,
                      kind_name_of_claim(by_key->kind), (unsigned)by_key->id, kind_name_of_claim(k), (unsigned)id);
            rc = -1;
            goto done;
        }
        for (int i = 0; i < H->nidentity; i++) {
            RmIdentityEntry *e = &H->identity_entries[i];
            if (e->kind != k) continue;
            int hit = 0;
            for (int j = 0; j < e->nlegacy; j++)
                if (e->legacy_ids[j] == id) { hit = 1; break; }
            if (!hit) continue;
            // The id is reserved as another entry's legacy alias: a new key cannot take it.
            char d[320];
            snprintf(d, sizeof d,
                     "identity conflict: content %s 0x%x is reserved by mapping legacy_ids of key %s (owner %s); "
                     "%s cannot bind key %s",
                     kind_name_of_claim(k), (unsigned)id, e->key, e->owner, mod->id, decl->key);
            record_attributed_conflict(RM_CONFLICT_IDENTITY, d, id, k, e->owner, mod, decl->key);
            set_error("identity conflict: content %s 0x%x is reserved by mapping legacy_ids of key %s (owner %s); "
                      "cannot bind key %s",
                      kind_name_of_claim(k), (unsigned)id, e->key, e->owner, decl->key);
            rc = -1;
            goto done;
        }
        // New key: check id reservation (legacy handled above; primary would have matched by_id) and create.
        if (identity_snapshot_take(&snap) != 0) {
            set_error("identity: out of memory");
            rc = -1;
            goto done;
        }
        have_snap = 1;
        if (H->identity_version >= INT64_MAX) {
            set_error("identity: mapping_version overflow");
            rc = -1;
            goto rollback;
        }
        RmIdentityEntry *e = identity_push_locked();
        if (!e) {
            set_error("identity: out of memory");
            rc = -1;
            goto rollback;
        }
        snprintf(e->owner, sizeof e->owner, "%s", mod->id);
        e->kind = k;
        e->id = id;
        snprintf(e->key, sizeof e->key, "%s", decl->key);
        e->nlegacy = 0;
        e->naliases = decl->naliases;
        for (int i = 0; i < decl->naliases; i++)
            snprintf(e->aliases[i], sizeof e->aliases[i], "%s", decl->aliases[i]);
        e->status = RM_IDENTITY_STATUS_ACTIVE;
        snprintf(e->content_hash, sizeof e->content_hash, "%s", decl->content_hash);
        identity_sort_entries(H->identity_entries, H->nidentity);
        H->identity_version++;
        if (identity_save_locked() != 0) {
            rc = -1;
            goto rollback;
        }
        identity_snapshot_discard(&snap);
        have_snap = 0;
        rc = 0;
        goto done;
    }

    // No logical_key. If (kind,id) already maps to this owner, keep key/status and update content_hash/aliases.
    // Without an entry this is the old unkeyed path: no mapping and no file are created.
    {
        RmIdentityEntry *by_id = identity_find_id_locked(k, id);
        if (!by_id || strcmp(by_id->owner, mod->id) != 0) {
            rc = 0;
            goto done;
        }
        int aliases_same = decl->aliases_ok ? identity_aliases_equal(by_id, decl) : 1;
        int hash_same = !strcmp(by_id->content_hash, decl->content_hash);
        if (aliases_same && hash_same) {
            rc = 0;
            goto done;
        }
        if (identity_snapshot_take(&snap) != 0) {
            set_error("identity: out of memory");
            rc = -1;
            goto done;
        }
        have_snap = 1;
        if (H->identity_version >= INT64_MAX) {
            set_error("identity: mapping_version overflow");
            rc = -1;
            goto rollback;
        }
        if (decl->aliases_ok) {
            by_id->naliases = decl->naliases;
            for (int i = 0; i < decl->naliases; i++)
                snprintf(by_id->aliases[i], sizeof by_id->aliases[i], "%s", decl->aliases[i]);
        }
        snprintf(by_id->content_hash, sizeof by_id->content_hash, "%s", decl->content_hash);
        H->identity_version++;
        if (identity_save_locked() != 0) {
            rc = -1;
            goto rollback;
        }
        identity_snapshot_discard(&snap);
        have_snap = 0;
        rc = 0;
        goto done;
    }

rollback:
    if (have_snap) {
        identity_snapshot_restore(&snap);
        have_snap = 0;
    }
done:
    if (have_snap) identity_snapshot_discard(&snap);
    pthread_mutex_unlock(&identity_mu);
    return rc;
}

// ---- B4-min handshake identity snapshot ----------------------------------------------------------------------------
// Read-only view of the mapping version/digest for HELLO. Kept in the identity layer so the mapping remains the single
// source of truth; it never modifies the mapping, entries or file. The 16-byte digest is the first 16 bytes of the
// SHA-256 hex string stored in "sha256:<32 lowercase hex>" (the same 16 bytes already shortened for mapping.json).
// Unavailable mapping (or a malformed stored digest) yields available=false with version 0 + all-zero digest.
static int identity_hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

void runtime_mods_identity_snapshot(uint32_t *out_version, uint8_t out_digest[16], bool *out_available) {
    uint32_t ver = 0;
    uint8_t dig[16] = {0};
    bool avail = false;
    pthread_mutex_lock(&identity_mu);
    if (H->identity_ok && identity_hash_ok(H->identity_digest)) {
        uint8_t tmp[16];
        int ok = 1;
        for (int i = 0; i < 16; i++) {
            int hi = identity_hexval(H->identity_digest[7 + 2 * i]);
            int lo = identity_hexval(H->identity_digest[7 + 2 * i + 1]);
            if (hi < 0 || lo < 0) {
                ok = 0;
                break;
            }
            tmp[i] = (uint8_t)((hi << 4) | lo);
        }
        if (ok) {
            avail = true;
            memcpy(dig, tmp, sizeof dig);
            if (H->identity_version < 0) ver = 0;
            else if ((uint64_t)H->identity_version > 0xffffffffu) ver = 0xffffffffu;
            else ver = (uint32_t)H->identity_version;
        }
    }
    pthread_mutex_unlock(&identity_mu);
    if (out_version) *out_version = ver;
    if (out_digest) memcpy(out_digest, dig, sizeof dig);
    if (out_available) *out_available = avail;
}

// ---- B4-min handshake provider & quest online snapshots (Slice 2b) -------------------------------------------------
// Map content_kind() (1..13) to canonical handshake wire category + RMHS_KIND_*.
static bool hs_claim_kind_map(uint8_t claim_kind, uint8_t *out_cat, uint8_t *out_kind) {
    switch (claim_kind) {
    case 1: *out_cat = RMHS_CAT_EQUIPMENT; *out_kind = RMHS_KIND_WEAPON_PIECE; return true;
    case 2: *out_cat = RMHS_CAT_EQUIPMENT; *out_kind = RMHS_KIND_ICON_SLOT; return true;
    case 3: *out_cat = RMHS_CAT_EQUIPMENT; *out_kind = RMHS_KIND_STYLE_ID; return true;
    case 4: *out_cat = RMHS_CAT_EQUIPMENT; *out_kind = RMHS_KIND_MODEL_ID; return true;
    case 5: *out_cat = RMHS_CAT_REWARD;    *out_kind = RMHS_KIND_ITEM; return true;
    case 6: *out_cat = RMHS_CAT_EQUIPMENT; *out_kind = RMHS_KIND_EQUIPMENT; return true;
    case 7: *out_cat = RMHS_CAT_EQUIPMENT; *out_kind = RMHS_KIND_TRAIT; return true;
    case 8: *out_cat = RMHS_CAT_SPECIES;   *out_kind = RMHS_KIND_MONSTER; return true;
    case 9: *out_cat = RMHS_CAT_QUEST;     *out_kind = RMHS_KIND_QUEST; return true;
    case 10: *out_cat = RMHS_CAT_MAP;      *out_kind = RMHS_KIND_MAP; return true;
    case 11: *out_cat = RMHS_CAT_REWARD;   *out_kind = RMHS_KIND_RECIPE; return true;
    case 12: *out_cat = RMHS_CAT_EQUIPMENT;*out_kind = RMHS_KIND_WEAPON_TYPE; return true;
    case 13: *out_cat = RMHS_CAT_REWARD;   *out_kind = RMHS_KIND_CUSTOM; return true;
    default: return false;
    }
}

size_t runtime_mods_handshake_providers(RmHsProvider *out, size_t cap) {
    size_t count = 0;
    if (!out || cap == 0 || !H) return 0;

    /* 1. Snapshot active claims and parse their optional top-level `online` declarations under report_mu. */
    pthread_mutex_lock(&report_mu);
    for (int i = 0; i < H->nclaims && count < cap; i++) {
        const RmClaim *c = &H->claims[i];
        uint8_t cat = 0, kind = RMHS_KIND_NONE;
        RmHsOnline on;
        bool has_on = false;
        if (!c->owner || !hs_claim_kind_map(c->kind, &cat, &kind)) continue;
        memset(&on, 0, sizeof on);
        if (c->json && rm_hs_online_parse(c->json, &on) == RMHS_ERR_OK && on.present) has_on = true;

        RmHsProvider *p = &out[count++];
        memset(p, 0, sizeof *p);
        p->category = cat;
        p->kind = kind;
        p->status = RMHS_PROVIDER_ACTIVE;
        p->catalog_id = c->id;
        snprintf(p->owner, sizeof p->owner, "%s", c->owner->id);
        if (has_on) {
            p->guest_id = on.guest_id;
            p->version = on.version;
            p->formats = on.formats;
            for (uint8_t j = 0; j < on.provides_count && count < cap; j++) {
                RmHsProvider *bp = &out[count++];
                memset(bp, 0, sizeof *bp);
                bp->category = RMHS_CAT_BEHAVIOR;
                bp->kind = RMHS_KIND_NONE;
                bp->status = RMHS_PROVIDER_ACTIVE;
                bp->version = on.provides[j].version;
                snprintf(bp->key, sizeof bp->key, "%s", on.provides[j].key);
                snprintf(bp->owner, sizeof bp->owner, "%s", c->owner->id);
            }
        }
    }
    pthread_mutex_unlock(&report_mu);

    /* 2. Enrich content providers with logical keys and legacy_ids from the B1.2b identity mapping under identity_mu. */
    pthread_mutex_lock(&identity_mu);
    if (H->identity_ok && H->identity_entries) {
        for (size_t i = 0; i < count; i++) {
            RmHsProvider *p = &out[i];
            if (p->category == RMHS_CAT_BEHAVIOR || p->catalog_id == 0) continue;
            for (int j = 0; j < H->nidentity; j++) {
                const RmIdentityEntry *e = &H->identity_entries[j];
                uint8_t ecat = 0, ekind = RMHS_KIND_NONE;
                if (!hs_claim_kind_map(e->kind, &ecat, &ekind)) continue;
                if (ekind != p->kind || e->id != p->catalog_id) continue;
                snprintf(p->key, sizeof p->key, "%s", e->key);
                p->legacy_count = 0;
                for (int k = 0; k < e->nlegacy && p->legacy_count < RMHS_MAX_LEGACY_IDS; k++)
                    p->legacy_ids[p->legacy_count++] = e->legacy_ids[k];
                if (e->status == RM_IDENTITY_STATUS_DISABLED) p->status = RMHS_PROVIDER_DISABLED;
                else if (e->status == RM_IDENTITY_STATUS_ORPHAN) p->status = RMHS_PROVIDER_ORPHAN;
                break;
            }
        }
    }
    pthread_mutex_unlock(&identity_mu);
    return count;
}

bool runtime_mods_handshake_quest_online(uint32_t quest_id, RmHsOnline *out) {
    bool found = false;
    if (!out || quest_id == 0 || !H) return false;
    memset(out, 0, sizeof *out);
    pthread_mutex_lock(&report_mu);
    for (int i = 0; i < H->nclaims; i++) {
        const RmClaim *c = &H->claims[i];
        RmHsOnline on;
        if (c->kind != 9 || !c->json) continue; /* kind 9 == quest */
        if (rm_hs_online_parse(c->json, &on) == RMHS_ERR_OK && on.present &&
            (on.guest_id == quest_id || (on.guest_id == 0 && c->id == quest_id))) {
            *out = on;
            found = true;
            break;
        }
    }
    pthread_mutex_unlock(&report_mu);
    return found;
}

// ---- W8: F1 identity summary, explicit backup/restore, and explicit orphan cleanup ---------------------------------
static uint8_t identity_effective_status_locked(const RmIdentityEntry *e) {
    if (e->status != RM_IDENTITY_STATUS_ACTIVE) return e->status;
    for (int i = 0; i < H->nmods; ++i) {
        const RmMod *m = H->mods[i];
        if (m && m->active && !strcmp(m->id, e->owner)) return RM_IDENTITY_STATUS_ACTIVE;
    }
    for (int i = 0; i < H->nknown; ++i) {
        const RmKnown *k = H->known[i];
        if (k && !strcmp(k->id, e->owner)) return !k->boot_enabled ? RM_IDENTITY_STATUS_DISABLED : RM_IDENTITY_STATUS_ORPHAN;
    }
    return RM_IDENTITY_STATUS_ORPHAN;
}

static int identity_backup_exists(void) {
    if (!H->dir[0]) return 0;
    char bak[PATH_MAX];
    int n = snprintf(bak, sizeof bak, "%s/.identity/mapping.json.bak", H->dir);
    if (n < 0 || (size_t)n >= sizeof bak) return 0;
    struct stat st;
    return stat(bak, &st) == 0 && S_ISREG(st.st_mode);
}

static void identity_ui_summary(RmIdentityUiSummary *out) {
    memset(out, 0, sizeof *out);
    if (!H || !H->dir[0]) {
        out->ok = 1;
        return;
    }
    pthread_mutex_lock(&identity_mu);
    out->ok = H->identity_ok;
    out->version = H->identity_version;
    out->total = H->nidentity;
    snprintf(out->digest, sizeof out->digest, "%s", H->identity_digest);
    snprintf(out->unavailable, sizeof out->unavailable, "%s", H->identity_unavailable);
    for (int i = 0; i < H->nidentity; i++) {
        uint8_t st = identity_effective_status_locked(&H->identity_entries[i]);
        if (st == RM_IDENTITY_STATUS_ACTIVE) out->active++;
        else if (st == RM_IDENTITY_STATUS_DISABLED) out->disabled++;
        else out->orphan++;
    }
    out->has_backup = identity_backup_exists();
    pthread_mutex_unlock(&identity_mu);
}

static int identity_backup_save(char *msg, size_t msgsz) {
    pthread_mutex_lock(&identity_mu);
    if (!H->identity_ok) {
        snprintf(msg, msgsz, "backup skipped: identity mapping unavailable");
        pthread_mutex_unlock(&identity_mu);
        return -1;
    }
    char digest[RM_IDENTITY_HASH_LEN + 1] = "";
    if (identity_write_file_locked("mapping.json.bak", H->identity_entries, H->nidentity, H->identity_version, digest) != 0) {
        snprintf(msg, msgsz, "%.180s", H->last_error);
        pthread_mutex_unlock(&identity_mu);
        return -1;
    }
    snprintf(msg, msgsz, "backed up v%lld (%d entries) to mapping.json.bak", (long long)H->identity_version, H->nidentity);
    pthread_mutex_unlock(&identity_mu);
    return 0;
}

static int identity_prune_orphans(int *pruned_out, char *msg, size_t msgsz) {
    if (pruned_out) *pruned_out = 0;
    pthread_mutex_lock(&identity_mu);
    if (!H->identity_ok) {
        snprintf(msg, msgsz, "orphan cleanup skipped: identity mapping unavailable");
        pthread_mutex_unlock(&identity_mu);
        return -1;
    }
    int nkeep = 0, norphan = 0;
    for (int i = 0; i < H->nidentity; i++) {
        if (identity_effective_status_locked(&H->identity_entries[i]) == RM_IDENTITY_STATUS_ORPHAN) norphan++;
        else nkeep++;
    }
    if (!norphan) {
        snprintf(msg, msgsz, "no orphan entries to clean");
        pthread_mutex_unlock(&identity_mu);
        return 0;
    }
    // Always back up the pre-cleanup mapping before modifying mapping.json.
    if (identity_write_file_locked("mapping.json.bak", H->identity_entries, H->nidentity, H->identity_version, NULL) != 0) {
        snprintf(msg, msgsz, "backup failed before cleanup: %.140s", H->last_error);
        pthread_mutex_unlock(&identity_mu);
        return -1;
    }
    RmIdentityEntry *kept = nkeep > 0 ? calloc((size_t)nkeep, sizeof *kept) : NULL;
    if (nkeep > 0 && !kept) {
        snprintf(msg, msgsz, "orphan cleanup failed: out of memory");
        pthread_mutex_unlock(&identity_mu);
        return -1;
    }
    int w = 0;
    for (int i = 0; i < H->nidentity; i++) {
        if (identity_effective_status_locked(&H->identity_entries[i]) != RM_IDENTITY_STATUS_ORPHAN)
            kept[w++] = H->identity_entries[i];
    }
    RmIdentityEntry *old_entries = H->identity_entries;
    int old_n = H->nidentity, old_cap = H->cap_identity;
    int64_t old_ver = H->identity_version;
    H->identity_entries = kept;
    H->nidentity = H->cap_identity = nkeep;
    H->identity_version = old_ver + 1;
    if (identity_save_locked() != 0) {
        // Roll back in-memory state cleanly on disk save failure.
        free(kept);
        H->identity_entries = old_entries;
        H->nidentity = old_n;
        H->cap_identity = old_cap;
        H->identity_version = old_ver;
        snprintf(msg, msgsz, "%.180s", H->last_error);
        pthread_mutex_unlock(&identity_mu);
        return -1;
    }
    free(old_entries);
    if (pruned_out) *pruned_out = norphan;
    snprintf(msg, msgsz, "cleaned %d orphan entry(s); mapping now v%lld (%d kept; backup in mapping.json.bak)",
             norphan, (long long)H->identity_version, nkeep);
    pthread_mutex_unlock(&identity_mu);
    return 0;
}

static int identity_restore_backup(char *msg, size_t msgsz) {
    pthread_mutex_lock(&identity_mu);
    if (!H->dir[0]) {
        snprintf(msg, msgsz, "restore failed: no runtime_mods directory");
        pthread_mutex_unlock(&identity_mu);
        return -1;
    }
    char bak[PATH_MAX];
    int n = snprintf(bak, sizeof bak, "%s/.identity/mapping.json.bak", H->dir);
    if (n < 0 || (size_t)n >= sizeof bak) {
        snprintf(msg, msgsz, "restore failed: backup path too long");
        pthread_mutex_unlock(&identity_mu);
        return -1;
    }
    RmIdentityEntry *entries = NULL;
    int nentries = 0;
    int64_t version = 0;
    char digest[RM_IDENTITY_HASH_LEN + 1] = "";
    char err[192] = "";
    if (!identity_parse_file(bak, 0, &entries, &nentries, &version, digest, err, sizeof err)) {
        snprintf(msg, msgsz, "invalid backup: %.160s", err);
        pthread_mutex_unlock(&identity_mu);
        return -1;
    }
    char saved_digest[RM_IDENTITY_HASH_LEN + 1] = "";
    if (identity_write_file_locked("mapping.json", entries, nentries, version, saved_digest) != 0) {
        free(entries);
        snprintf(msg, msgsz, "%.180s", H->last_error);
        pthread_mutex_unlock(&identity_mu);
        return -1;
    }
    free(H->identity_entries);
    H->identity_entries = entries;
    H->nidentity = H->cap_identity = nentries;
    H->identity_version = version;
    memcpy(H->identity_digest, saved_digest, sizeof H->identity_digest);
    H->identity_ok = 1;
    H->identity_unavailable[0] = 0;
    snprintf(msg, msgsz, "restored mapping v%lld (%d entries) from mapping.json.bak", (long long)version, nentries);
    pthread_mutex_unlock(&identity_mu);
    return 0;
}
