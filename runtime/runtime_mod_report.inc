// Private Runtime Mods compatibility report, included once by runtime_mod.c. Only F1 writes
// a file. Nothing here is an SDK entry point or a source of dispatch decisions.
//
// Schema history:
//   1: format, launcher, platform, game, api, native_abi, hook_stats, modules, registrations, claims, conflicts.
//   2 (B1.2, additive; same file and explicit export): host, module declared/actual ABI + capabilities +
//      registration + reason + identity count, hook_order, identity (unkeyed claims + numeric conflicts),
//      resources (static subset), formats (static current formats), handshake: null. Every schema-1 key
//      keeps its name, order and meaning.
// B4-min wiring slice 1 (2026-12-31): handshake is null while no host is bound (headless/unit reports and after
// handshake_shutdown); otherwise it is the deterministic host object from mod_handshake_host.c (enabled false with
// empty peers when MHGU_RM_HANDSHAKE=0, or enabled true with fresh HELLO peers). Schema stays 2 (additive value only).
// Text policy: mod-supplied strings are limited to validated machine tokens (report_token / content notes).
// No paths, logs, settings, user data, free-form error text, raw bytes or absolute addresses are written.
#include "mod_handshake_host.h"

typedef struct RmContentNote {
    uint32_t kind, id;
    char bank[64];
} RmContentNote;

// Order matches the bundled adapter's host::Registration, not SDK claim kinds.
static const char *const note_names[] = {
    NULL, "style", "item", "quest", "map", "species", "weapon_icon", "motion_bank"
};

void rm_host_content_note(uint32_t kind, uint32_t id, const char *bank, size_t len) {
    RmKnown *k = registering;
    if (!k || k->notes_incomplete || !kind || kind >= sizeof note_names / sizeof *note_names) return;
    RmContentNote note = {.kind = kind, .id = id};
    if (kind == 7) {
        // Only a GU logical name, never an OS path, filename or raw JSON.
        if (!bank || len < 12 || len >= sizeof note.bank || memcmp(bank, "player\\mot\\", 11)) goto incomplete;
        for (size_t i = 0; i < len; ++i) {
            unsigned char c = bank[i];
            if (c == '\\') {
                if (i + 1 == len || bank[i+1] == '\\') goto incomplete;
                note.bank[i] = '/';
            } else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                       (c >= '0' && c <= '9') || c == '-' || c == '_') note.bank[i] = c;
            else goto incomplete;
        }
    }
    if (k->nnotes == k->cap_notes) {
        // Bound extra diagnostic storage. A failure must not reject valid content.
        if (k->cap_notes >= 65536) goto incomplete;
        unsigned cap = k->cap_notes ? k->cap_notes * 2 : 8;
        RmContentNote *p = realloc(k->notes, cap * sizeof *p);
        if (!p) goto incomplete;
        k->notes = p;
        k->cap_notes = cap;
    }
    k->notes[k->nnotes++] = note;
    return;
incomplete:
    k->notes_incomplete = true;
}

// The only text supplied by mods in the report is validated machine identity.
// Do not add labels, paths, settings, user data or free-form errors here.
static const char *report_token(const char *s) {
    if (!s) return "";
    for (const unsigned char *p = (const unsigned char *)s; *p;) {
        if (*p < 0x80) {
            if (!(isalnum(*p) || *p == '-' || *p == '_' || *p == '.' || *p == '+')) return "";
            p++;
        } else {
            int n = utf8_multibyte_len(p);
            if (!n) return "";
            p += n;
        }
    }
    return s;
}

// Escape/quote a string for JSON. report_token() and the fixed enums already exclude quotes and control
// bytes; this remains defense-in-depth for all new schema-2 strings so the file cannot become invalid JSON.
static void report_json_string(FILE *f, const char *s) {
    fputc('"', f);
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; ++p) {
        switch (*p) {
        case '"': fputs("\\\"", f); break;
        case '\\': fputs("\\\\", f); break;
        case '\b': fputs("\\b", f); break;
        case '\f': fputs("\\f", f); break;
        case '\n': fputs("\\n", f); break;
        case '\r': fputs("\\r", f); break;
        case '\t': fputs("\\t", f); break;
        default:
            if (*p < 0x20) fprintf(f, "\\u%04x", (unsigned)*p);
            else fputc(*p, f);
        }
    }
    fputc('"', f);
}

static const char *report_platform(void) {
#if defined(__ANDROID__)
    return "android";
#elif defined(MHGU_OHOS)
    return "ohos";
#elif defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
    return "macos";
#elif defined(__linux__)
    return "linux";
#else
    return "other";
#endif
}

// Portable location: main/sdk text-relative offset; false for heap/anonymous patches.
static bool report_locate(uint32_t addr, uint32_t size, const char **region, uint32_t *offset) {
    // Heap/anonymous patches are valid, but have no portable main offset.
    for (int i = 0; i < 2; i++) {
        const Module *m = &g_modules[i];
        uint32_t start = m->base + m->text_off;
        uint64_t end = (uint64_t)m->base + m->size;
        if (!m->size) end = (uint64_t)start + m->text_size;
        if (m->base && addr >= start && (uint64_t)addr + size <= end) {
            if (region) *region = i ? "sdk" : "main";
            if (offset) *offset = addr - start;
            return true;
        }
    }
    return false;
}

static void report_location(FILE *f, uint32_t addr, uint32_t size) {
    const char *region = NULL;
    uint32_t offset = 0;
    if (report_locate(addr, size, &region, &offset)) fprintf(f, "\"region\":\"%s\",\"offset\":\"0x%x\"", region, offset);
    else fputs("\"region\":\"other\",\"offset\":null", f);
}

// ---- schema 2 identity/resources snapshot -------------------------------------------------------------
// Captured once before modules are written so module identity.claims, identity.entries and resources.claims
// agree. Entries/conflicts are sorted by canonical key so the report does not depend on insertion artifacts;
// load order still shows in conflict owners (inherent to first-claim-wins).
typedef struct {
    const RmMod *owner;
    uint8_t kind;
    uint32_t id;
} ReportClaimRow;

typedef struct {
    int slot;  // content_kind() value
    uint32_t id;
    char owners[2][64];  // earlier/first then later/acting; copied so unloaded mapping owners survive
    int nowners;
    int reserved;        // content-claim conflict caused by a mapping reservation (adds reserved/key to top-level row)
    char key[RM_IDENTITY_KEY_MAX + 1];
} ReportClaimConflict;

typedef struct {
    uint8_t kind;
    uint32_t id;
    char key[RM_IDENTITY_KEY_MAX + 1];
    char owners[4][64];  // existing mapping owner(s), then acting mod; deduplicated
    int nowners;
} ReportIdentityConflict;

typedef struct {
    char source[160];      // "<owner>/<kind>/<id>" of declaring content_meta
    char severity[16];     // "required" or "optional"
    char category[32];     // category/kind token from declaration
    char key[RM_IDENTITY_KEY_MAX + 1];  // full logical key, or "" if numeric-only
    uint32_t id;           // numeric id/guest_id/legacy_id, or 0 if key-only
    char reason[16];       // "missing" | "disabled" | "orphan" | "conflict" | "ambiguous"
} ReportUnresolvedRef;

typedef struct {
    ReportClaimRow *claims;
    size_t nclaims;
    ReportClaimConflict *conflicts;      // numeric content-claim conflicts (class "numeric")
    size_t nconflicts;
    ReportIdentityConflict *iconflicts;  // logical-key conflicts (class "identity"); only when mapping_ok
    size_t niconflicts;
    RmIdentityEntry *entries;            // mapping entries snapshot; only when mapping_ok
    size_t nentries;
    ReportUnresolvedRef *unresolved;     // W8 read-only content_meta.online reference diagnostics
    size_t nunresolved;
    int mapping_ok;
    int64_t mapping_version;
    char digest[RM_IDENTITY_HASH_LEN + 1];
} ReportIdentity;

static const char *report_identity_effective_status(const RmIdentityEntry *e);

static int report_claim_cmp(const void *a, const void *b) {
    const ReportClaimRow *x = a, *y = b;
    int c = strcmp(kind_name_of_claim(x->kind), kind_name_of_claim(y->kind));
    if (c) return c;
    if (x->id != y->id) return x->id < y->id ? -1 : 1;
    c = strcmp(x->owner ? x->owner->id : "", y->owner ? y->owner->id : "");
    if (c) return c;
    return x->kind < y->kind ? -1 : x->kind > y->kind ? 1 : 0;
}

static int report_conflict_cmp(const void *a, const void *b) {
    const ReportClaimConflict *x = a, *y = b;
    int c = strcmp(kind_name_of_claim(x->slot), kind_name_of_claim(y->slot));
    if (c) return c;
    if (x->id != y->id) return x->id < y->id ? -1 : 1;
    int n = x->nowners < y->nowners ? x->nowners : y->nowners;
    for (int i = 0; i < n; ++i) {
        c = strcmp(x->owners[i], y->owners[i]);
        if (c) return c;
    }
    return x->nowners < y->nowners ? -1 : x->nowners > y->nowners ? 1 : 0;
}

static int report_iconflict_cmp(const void *a, const void *b) {
    const ReportIdentityConflict *x = a, *y = b;
    int c = strcmp(kind_name_of_claim(x->kind), kind_name_of_claim(y->kind));
    if (c) return c;
    if (x->id != y->id) return x->id < y->id ? -1 : 1;
    c = strcmp(x->key, y->key);
    if (c) return c;
    int n = x->nowners < y->nowners ? x->nowners : y->nowners;
    for (int i = 0; i < n; ++i) {
        c = strcmp(x->owners[i], y->owners[i]);
        if (c) return c;
    }
    return x->nowners < y->nowners ? -1 : x->nowners > y->nowners ? 1 : 0;
}

static int report_unresolved_cmp(const void *a, const void *b) {
    const ReportUnresolvedRef *x = a, *y = b;
    int c = strcmp(x->source, y->source);
    if (c) return c;
    c = strcmp(x->severity, y->severity);
    if (c) return c;
    c = strcmp(x->category, y->category);
    if (c) return c;
    c = strcmp(x->key, y->key);
    if (c) return c;
    if (x->id != y->id) return x->id < y->id ? -1 : 1;
    return strcmp(x->reason, y->reason);
}

static uint8_t report_ref_kind(const char *cat) {
    if (!cat || !*cat) return 0;
    uint32_t lo = 0, hi = 0;
    int k = content_kind(cat, &lo, &hi);
    if (k > 0) return (uint8_t)k;
    if (!strcmp(cat, "armor")) return 6;
    if (!strcmp(cat, "skill")) return 7;
    if (!strcmp(cat, "reward")) return 5;
    return 0;
}

static int report_entry_matches_key(const RmIdentityEntry *e, const char *key) {
    if (!strcmp(e->key, key)) return 1;
    for (int j = 0; j < e->naliases; ++j)
        if (!strcmp(e->aliases[j], key)) return 1;
    return 0;
}

static int report_entry_matches_id(const RmIdentityEntry *e, uint32_t id) {
    if (e->id == id) return 1;
    for (int j = 0; j < e->nlegacy; ++j)
        if (e->legacy_ids[j] == id) return 1;
    return 0;
}

static void report_push_unresolved(ReportUnresolvedRef **arr, size_t *n, size_t *cap,
                                   const char *source, const char *severity, const char *category,
                                   const char *key, uint32_t id, const char *reason) {
    if (*n >= 512) return;  // bounded report size
    if (*n == *cap) {
        size_t nc = *cap ? (*cap * 2) : 16;
        ReportUnresolvedRef *na = realloc(*arr, nc * sizeof *na);
        if (!na) return;
        *arr = na;
        *cap = nc;
    }
    ReportUnresolvedRef *r = &(*arr)[(*n)++];
    memset(r, 0, sizeof *r);
    snprintf(r->source, sizeof r->source, "%s", source ? source : "");
    snprintf(r->severity, sizeof r->severity, "%s", severity ? severity : "required");
    snprintf(r->category, sizeof r->category, "%s", category ? category : "");
    if (key && *key) snprintf(r->key, sizeof r->key, "%s", key);
    r->id = id;
    snprintf(r->reason, sizeof r->reason, "%s", reason ? reason : "missing");
}

static void report_scan_ref_array(const ReportIdentity *id, const char *source, const char *severity,
                                  const RJson *arr, ReportUnresolvedRef **out, size_t *nout, size_t *cap) {
    if (!arr || arr->type != RJ_ARR) return;
    for (int i = 0; i < arr->n; ++i) {
        const RJson *it = arr->items[i];
        if (!it || it->type != RJ_OBJ) continue;
        const RJson *catv = rj_get(it, "category");
        if (!catv || catv->type != RJ_STR) catv = rj_get(it, "kind");
        const char *cat = (catv && catv->type == RJ_STR && catv->str) ? catv->str : "";
        const RJson *keyv = rj_get(it, "key");
        const char *key = (keyv && keyv->type == RJ_STR && keyv->str && keyv->str[0]) ? keyv->str : "";
        uint32_t rid = 0;
        const RJson *idv = rj_get(it, "id");
        if (!idv || !rj_is_u32(idv, &rid)) {
            idv = rj_get(it, "guest_id");
            if (!idv || !rj_is_u32(idv, &rid)) {
                idv = rj_get(it, "legacy_id");
                if (idv) rj_is_u32(idv, &rid);
            }
        }
        if (!key[0] && rid == 0) continue;
        if (!strcmp(cat, "behavior") && !key[0]) continue;  // behavior tags without logical key are not content IDs

        if (key[0]) {
            const RmIdentityEntry *found = NULL;
            if (id->mapping_ok) {
                for (size_t e = 0; e < id->nentries; ++e) {
                    if (report_entry_matches_key(&id->entries[e], key)) {
                        found = &id->entries[e];
                        break;
                    }
                }
            }
            if (!found) {
                report_push_unresolved(out, nout, cap, source, severity, cat, key, rid, "missing");
                continue;
            }
            const char *st = report_identity_effective_status(found);
            if (!strcmp(st, "disabled") || !strcmp(st, "orphan")) {
                report_push_unresolved(out, nout, cap, source, severity, cat, key, rid, st);
                continue;
            }
            if (rid > 0 && !report_entry_matches_id(found, rid)) {
                report_push_unresolved(out, nout, cap, source, severity, cat, key, rid, "conflict");
                continue;
            }
            continue;  // resolved active logical key
        }

        // Numeric-only reference: resolve only when kind is known and match is unique.
        uint8_t k = report_ref_kind(cat);
        if (!k) continue;
        int live_match = 0;
        for (size_t ci = 0; ci < id->nclaims; ++ci) {
            if (id->claims[ci].kind == k && id->claims[ci].id == rid) {
                live_match = 1;
                break;
            }
        }
        if (live_match) continue;
        int map_matches = 0;
        const RmIdentityEntry *matched = NULL;
        if (id->mapping_ok) {
            for (size_t e = 0; e < id->nentries; ++e) {
                if (id->entries[e].kind == k && report_entry_matches_id(&id->entries[e], rid)) {
                    map_matches++;
                    matched = &id->entries[e];
                }
            }
        }
        if (map_matches == 0) {
            report_push_unresolved(out, nout, cap, source, severity, cat, "", rid, "missing");
        } else if (map_matches > 1) {
            report_push_unresolved(out, nout, cap, source, severity, cat, "", rid, "ambiguous");
        } else {
            const char *st = report_identity_effective_status(matched);
            if (!strcmp(st, "disabled") || !strcmp(st, "orphan"))
                report_push_unresolved(out, nout, cap, source, severity, cat, "", rid, st);
        }
    }
}

static bool report_identity_snapshot(ReportIdentity *out) {
    memset(out, 0, sizeof *out);
    pthread_mutex_lock(&report_mu);
    int nclaims = H->nclaims;
    ReportClaimRow *claims = calloc(nclaims ? (size_t)nclaims : 1, sizeof *claims);
    char **meta_jsons = nclaims ? calloc((size_t)nclaims, sizeof *meta_jsons) : NULL;
    char (*meta_srcs)[160] = nclaims ? calloc((size_t)nclaims, sizeof *meta_srcs) : NULL;
    if (!claims || (nclaims && (!meta_jsons || !meta_srcs))) {
        pthread_mutex_unlock(&report_mu);
        free(claims);
        free(meta_jsons);
        free(meta_srcs);
        return false;
    }
    for (int i = 0; i < nclaims; ++i) {
        const RmClaim *c = &H->claims[i];
        claims[i] = (ReportClaimRow){c->owner, c->kind, (uint32_t)c->id};
        if (c->json && c->json[0]) {
            meta_jsons[i] = strdup(c->json);
            snprintf(meta_srcs[i], sizeof meta_srcs[i], "%s/%s/%u",
                     c->owner ? c->owner->id : "", kind_name_of_claim(c->kind), (unsigned)c->id);
        }
    }
    pthread_mutex_unlock(&report_mu);
    out->claims = claims;
    out->nclaims = (size_t)nclaims;
    if (out->nclaims > 1) qsort(out->claims, out->nclaims, sizeof *out->claims, report_claim_cmp);

    // Mapping state is snapshotted under identity_mu; entries are plain fixed-size records (plain memcpy).
    pthread_mutex_lock(&identity_mu);
    out->mapping_ok = H->identity_ok ? 1 : 0;
    if (out->mapping_ok) {
        out->mapping_version = H->identity_version;
        memcpy(out->digest, H->identity_digest, sizeof out->digest);
        out->nentries = (size_t)H->nidentity;
        if (out->nentries) {
            out->entries = malloc(out->nentries * sizeof *out->entries);
            if (!out->entries) {
                pthread_mutex_unlock(&identity_mu);
                for (int i = 0; i < nclaims; ++i) free(meta_jsons[i]);
                free(meta_jsons);
                free(meta_srcs);
                free(out->claims);
                memset(out, 0, sizeof *out);
                return false;
            }
            memcpy(out->entries, H->identity_entries, out->nentries * sizeof *out->entries);
        }
    }
    pthread_mutex_unlock(&identity_mu);

    // W8 read-only reference resolution over snapshotted content_meta.online declarations (never mutates mapping).
    ReportUnresolvedRef *unres = NULL;
    size_t nunres = 0, unres_cap = 0;
    for (int i = 0; i < nclaims; ++i) {
        if (!meta_jsons || !meta_jsons[i]) continue;
        RJsonPool pool = {0};
        size_t epos = 0;
        RJson *root = rj_parse(meta_jsons[i], strlen(meta_jsons[i]), &pool, &epos);
        if (root && root->type == RJ_OBJ) {
            const RJson *online = rj_get(root, "online");
            if (online && online->type == RJ_OBJ) {
                report_scan_ref_array(out, meta_srcs[i], "required", rj_get(online, "requires"), &unres, &nunres, &unres_cap);
                report_scan_ref_array(out, meta_srcs[i], "optional", rj_get(online, "optional"), &unres, &nunres, &unres_cap);
            }
        }
        rj_pool_free(&pool);
        free(meta_jsons[i]);
    }
    free(meta_jsons);
    free(meta_srcs);
    if (nunres > 1) {
        qsort(unres, nunres, sizeof *unres, report_unresolved_cmp);
        size_t u = 1;
        for (size_t i = 1; i < nunres; ++i) {
            if (report_unresolved_cmp(&unres[i], &unres[u - 1]) != 0) unres[u++] = unres[i];
        }
        nunres = u;
    }
    out->unresolved = unres;
    out->nunresolved = nunres;

    pthread_mutex_lock(&conflict_mu);
    int nconf = H->nconflicts;
    size_t cap = 0, icap = 0;
    for (int i = 0; i < nconf; ++i) {
        const RmConflict *c = H->conflicts[i];
        if (c->active && c->kind == RM_CONFLICT_CONTENT_CLAIM) ++cap;
        if (c->active && c->kind == RM_CONFLICT_IDENTITY && out->mapping_ok) ++icap;
    }
    ReportClaimConflict *conflicts = cap ? calloc(cap, sizeof *conflicts) : NULL;
    ReportIdentityConflict *iconflicts = icap ? calloc(icap, sizeof *iconflicts) : NULL;
    if ((cap && !conflicts) || (icap && !iconflicts)) {
        pthread_mutex_unlock(&conflict_mu);
        free(out->claims);
        free(out->entries);
        free(conflicts);
        free(iconflicts);
        memset(out, 0, sizeof *out);
        return false;
    }
    size_t w = 0, iw = 0;
    for (int i = 0; i < nconf; ++i) {
        const RmConflict *c = H->conflicts[i];
        if (!c->active) continue;
        if (c->kind == RM_CONFLICT_CONTENT_CLAIM && w < cap) {
            ReportClaimConflict *r = &conflicts[w++];
            memset(r, 0, sizeof *r);
            r->slot = c->slot;
            r->id = (uint32_t)c->addr;
            if (c->nowner_ids > 0) {
                for (int j = 0; j < c->nowner_ids && r->nowners < 2; ++j)
                    snprintf(r->owners[r->nowners++], sizeof r->owners[0], "%s", c->owner_ids[j]);
                r->reserved = c->identity_key[0] != 0;
                if (r->reserved) snprintf(r->key, sizeof r->key, "%s", c->identity_key);
            } else {
                if (c->earlier) snprintf(r->owners[r->nowners++], sizeof r->owners[0], "%s", c->earlier->id);
                if (c->later) snprintf(r->owners[r->nowners++], sizeof r->owners[0], "%s", c->later->id);
            }
        } else if (c->kind == RM_CONFLICT_IDENTITY && iw < icap) {
            ReportIdentityConflict *r = &iconflicts[iw++];
            memset(r, 0, sizeof *r);
            r->kind = (uint8_t)c->slot;
            r->id = (uint32_t)c->addr;
            snprintf(r->key, sizeof r->key, "%s", c->identity_key);
            if (c->nowner_ids > 0) {
                for (int j = 0; j < c->nowner_ids && r->nowners < 4; ++j)
                    snprintf(r->owners[r->nowners++], sizeof r->owners[0], "%s", c->owner_ids[j]);
            } else {
                if (c->earlier) snprintf(r->owners[r->nowners++], sizeof r->owners[0], "%s", c->earlier->id);
                if (c->later) snprintf(r->owners[r->nowners++], sizeof r->owners[0], "%s", c->later->id);
            }
        }
    }
    pthread_mutex_unlock(&conflict_mu);
    out->conflicts = conflicts;
    out->nconflicts = w;
    if (out->nconflicts > 1) qsort(out->conflicts, out->nconflicts, sizeof *out->conflicts, report_conflict_cmp);
    out->iconflicts = iconflicts;
    out->niconflicts = iw;
    if (out->niconflicts > 1) qsort(out->iconflicts, out->niconflicts, sizeof *out->iconflicts, report_iconflict_cmp);
    return true;
}

static void report_identity_free(ReportIdentity *s) {
    free(s->claims);
    free(s->conflicts);
    free(s->iconflicts);
    free(s->entries);
    free(s->unresolved);
    memset(s, 0, sizeof *s);
}

static unsigned report_mod_claim_count(const ReportIdentity *id, const RmMod *mod) {
    unsigned n = 0;
    for (size_t i = 0; i < id->nclaims; ++i)
        if (id->claims[i].owner == mod) ++n;
    return n;
}

static bool report_capability_satisfied(const RmCapabilityReq *req) {
    uint32_t supported = 0, version = 0, flags = 0;
    capability_lookup(req->id, &supported, &version, &flags);
    return supported && version >= req->min_version;
}

static bool report_missing_required(const RmKnown *k) {
    for (int i = 0; i < k->nrequires_caps; ++i)
        if (!report_capability_satisfied(&k->requires_caps[i])) return true;
    return false;
}

static void report_capability_reqs(FILE *f, const RmCapabilityReq *list, int count) {
    fputc('[', f);
    for (int i = 0; i < count; ++i)
        fprintf(f, "%s{\"id\":%u,\"min\":%u}", i ? "," : "", (unsigned)list[i].id, (unsigned)list[i].min_version);
    fputc(']', f);
}

static void report_host(FILE *f) {
    static const uint32_t capability_ids[] = {
        RM_CAP_LIFECYCLE_V1, RM_CAP_ENVIRONMENT_V1, RM_CAP_CONTENT32_V1,
        RM_CAP_ICON16_V1, RM_CAP_RENDER_EFFECTS_V1, RM_CAP_CONTENT32_CATALOG_V1,
    };
    fprintf(f, "\"api\":%d,\"native_abi\":%d,\"abi_min\":%d,\"abi_max\":%d,\"platform\":", RM_API_VERSION,
            RM_NATIVE_API_VERSION, RM_NATIVE_ABI_MIN, RM_NATIVE_ABI_MAX);
    report_json_string(f, report_platform());
    fputs(",\"game\":", f);
    report_json_string(f, RM_GAME_VERSION);
    fprintf(f, ",\"effects\":%s,\"capabilities\":[", host_effects_export_available() ? "true" : "false");
    for (size_t i = 0; i < sizeof capability_ids / sizeof *capability_ids; ++i) {
        uint32_t supported = 0, version = 0, flags = 0;
        capability_lookup(capability_ids[i], &supported, &version, &flags);
        fprintf(f, "%s{\"id\":%u,\"supported\":%u,\"version\":%u,\"flags\":%u}", i ? "," : "",
                (unsigned)capability_ids[i], (unsigned)supported, (unsigned)version, (unsigned)flags);
    }
    fputc(']', f);
}

static void report_modules(FILE *f, const ReportIdentity *ident) {
    static const char *const batches[] = {"none", "pending", "registered", "rejected", "unavailable"};
    for (int i = 0; i < H->nknown; ++i) {
        const RmKnown *k = H->known[i];
        const RmMod *mod = NULL;
        int order = 0;
        for (int j = 0; j < H->nmods; ++j) {
            const RmMod *m = H->mods[j];
            if (!m->active) continue;
            ++order;
            if (!strcmp(m->id, k->id)) { mod = m; break; }
        }
        // Never use draft F1 order or next-startup enabled state.
        const char *state = mod ? "loaded" : !k->boot_enabled ? "disabled" : "failed";
        int batch = atomic_load(&k->batch);
        fprintf(f, "%s\n{\"id\":\"%s\",\"version\":\"%s\",\"kind\":\"%s\",\"state\":\"%s\",\"batch\":\"%s\"",
                i ? "," : "", report_token(k->id), report_token(k->version), report_token(k->kind), state, batches[batch]);
        if (mod) {
            pthread_mutex_lock(&report_mu);
            int disabled = mod->hooks_disabled;
            pthread_mutex_unlock(&report_mu);
            fprintf(f, ",\"order\":%d,\"hooks_disabled\":%s", order, disabled ? "true" : "false");
            if (mod->is_native) fprintf(f, ",\"native_abi\":%u", mod->native_abi_version);
        }
        if (batch == BATCH_REGISTERED || batch == BATCH_REJECTED || batch == BATCH_UNAVAILABLE) {
            fprintf(f, ",\"accepted_batches\":%u,\"batch_rc\":%u,\"notes_incomplete\":%s,\"content\":[",
                    k->accepted_batches, k->batch_rc, k->notes_incomplete ? "true" : "false");
            for (unsigned j = 0; j < k->nnotes; ++j) {
                const RmContentNote *n = &k->notes[j];
                fprintf(f, "%s{\"type\":\"%s\",\"id\":%u", j ? "," : "", note_names[n->kind], n->id);
                if (*n->bank) fprintf(f, ",\"path\":\"%s\"", n->bank);
                fputc('}', f);
            }
            fputc(']', f);
        }
        // Schema 2 additions follow all schema-1 fields so existing prefixes are unchanged.
        fputs(",\"declared_abi\":", f);
        if (!k->declared_abi_min && !k->declared_abi_max) fputs("null", f);
        else {
            uint32_t amin = k->declared_abi_min ? k->declared_abi_min : k->declared_abi_max;
            uint32_t amax = k->declared_abi_max ? k->declared_abi_max : k->declared_abi_min;
            fprintf(f, "{\"min\":%u,\"max\":%u}", (unsigned)amin, (unsigned)amax);
        }
        if (mod && mod->is_native) fprintf(f, ",\"actual_abi\":%u", mod->native_abi_version);
        else fputs(",\"actual_abi\":null", f);
        fputs(",\"capabilities\":{\"required\":", f);
        report_capability_reqs(f, k->requires_caps, k->nrequires_caps);
        fputs(",\"optional\":", f);
        report_capability_reqs(f, k->optional_caps, k->noptional_caps);
        fputs(",\"missing\":[", f);
        bool comma = false;
        for (int pass = 0; pass < 2; ++pass) {
            const RmCapabilityReq *list = pass ? k->optional_caps : k->requires_caps;
            int count = pass ? k->noptional_caps : k->nrequires_caps;
            for (int c = 0; c < count; ++c) {
                if (report_capability_satisfied(&list[c])) continue;
                // A requirement may be declared in both lists: list each unmet (id, min) once.
                bool dup = false;
                for (int q = 0; q < c && !dup; ++q)
                    if (list[q].id == list[c].id && list[q].min_version == list[c].min_version) dup = true;
                for (int q = 0; pass && q < k->nrequires_caps && !dup; ++q)
                    if (k->requires_caps[q].id == list[c].id && k->requires_caps[q].min_version == list[c].min_version) dup = true;
                if (dup) continue;
                fprintf(f, "%s{\"id\":%u,\"min\":%u}", comma ? "," : "", (unsigned)list[c].id,
                        (unsigned)list[c].min_version);
                comma = true;
            }
        }
        fputs("]},", f);
        // registration: batch state (same as schema-1 batch), accepted batch count, rejected (0/1), last rc.
        fprintf(f, "\"registration\":{\"batch\":\"%s\",\"accepted\":%u,\"rejected\":%u,\"rc\":%u}", batches[batch],
                k->accepted_batches, batch == BATCH_REJECTED ? 1u : 0u, k->batch_rc);
        // Safe machine reason code only: never the free-form diagnostics/log text.
        const char *reason = NULL;
        if (batch == BATCH_REJECTED) reason = "content_rejected";
        else if (batch == BATCH_UNAVAILABLE) reason = "content_unavailable";
        else if (!mod && k->boot_enabled) reason = report_missing_required(k) ? "missing_capabilities" : "load_failed";
        if (reason) {
            fputs(",\"reason\":", f);
            report_json_string(f, reason);
        }
        fprintf(f, ",\"identity\":{\"claims\":%u}", mod ? report_mod_claim_count(ident, mod) : 0u);
        fputc('}', f);
    }
}

typedef struct {
    const RmMod *owner;
    const char *kind;
    uint32_t addr, size, style;
    int phase, priority, handle;
    uint64_t seq;
    const RmHookStats *stats;
} ReportSite;

static void report_statistics(FILE *f, const RmHookStats *s) {
    if (!s) return;
    const RmHook *by = __atomic_load_n(&s->last_blocker, __ATOMIC_RELAXED);
#define RM_SAMPLE(field) ((unsigned long long)__atomic_load_n(&s->field, __ATOMIC_RELAXED))
    fprintf(f, ",\"stats\":{\"calls\":%llu,\"next\":%llu,\"skip\":%llu,\"no_next\":%llu,\"errors\":%llu,\"missed\":%llu",
            RM_SAMPLE(calls), RM_SAMPLE(next), RM_SAMPLE(skip), RM_SAMPLE(no_next), RM_SAMPLE(errors), RM_SAMPLE(missed));
#undef RM_SAMPLE
    if (by) fprintf(f, ",\"last\":{\"owner\":\"%s\",\"handle\":%d}", report_token(by->mod->id), by->slot+1);
    fputc('}', f);
}

// Copy metadata while the vectors are stable. No file I/O, callbacks or
// statistics polling under the lock. Owners and counters survive hook removal.
static bool report_registrations(FILE *f) {
    static const char *const phases[] = {"exclusive", "before", "around", "after", "replace"};
    pthread_mutex_lock(&report_mu);
    size_t n = 0, cap = (size_t)H->nhooks + H->ninsns + H->npatches;
    ReportSite *rows = calloc(cap ? cap : 1, sizeof *rows);
    int nclaims = H->nclaims;
    RmClaim *claims = calloc(nclaims ? nclaims : 1, sizeof *claims);
    if (!rows || !claims) {
        pthread_mutex_unlock(&report_mu);
        free(rows);
        free(claims);
        return false;
    }
    for (int i = 0; i < H->nhooks; ++i) {
        const RmHook *h = H->hooks[i];
        if (h->active) rows[n++] = (ReportSite){h->mod, "hook", h->addr, 4, h->style_filter,
                                                h->phase, h->priority, i+1, h->seq, h->stats};
    }
    for (int i = 0; i < H->ninsns; ++i) {
        const RmInsnHook *h = H->insns[i];
        if (h->active) rows[n++] = (ReportSite){h->mod, "insn", h->addr, 4, 0, h->phase, h->priority, i+1, h->seq, NULL};
    }
    for (int i = 0; i < H->npatches; ++i) {
        const RmPatch *p = H->patches[i];
        if (p->active) rows[n++] = (ReportSite){p->mod, "patch", p->addr, p->len, 0, 0, 0, i+1, p->seq, NULL};
    }
    for (int i = 0; i < nclaims; ++i) {
        const RmClaim *c = &H->claims[i];
        claims[i] = (RmClaim){c->owner, c->kind, c->id, NULL};
    }
    pthread_mutex_unlock(&report_mu);
    for (size_t i = 0; i < n; ++i) {
        const ReportSite *r = &rows[i];
        fprintf(f, "%s\n{\"owner\":\"%s\",\"kind\":\"%s\",\"handle\":%d,\"seq\":%llu,",
                i ? "," : "", report_token(r->owner->id), r->kind, r->handle, (unsigned long long)r->seq);
        report_location(f, r->addr, r->size);
        fprintf(f, ",\"phase\":\"%s\",\"priority\":%d,\"size\":%u", phases[r->phase], r->priority, r->size);
        if (r->style) fprintf(f, ",\"scope\":\"style:%u:r%u\"", r->style >> 2, r->style & 3);
        report_statistics(f, r->stats);
        fputc('}', f);
    }
    free(rows);
    fputs("],\n\"claims\":[", f);
    for (int i = 0; i < nclaims; ++i) {
        const RmClaim *c = &claims[i];
        fprintf(f, "%s\n{\"owner\":\"%s\",\"type\":\"%s\",\"id\":%u}", i ? "," : "",
                report_token(c->owner->id), kind_name_of_claim(c->kind), (unsigned)c->id);
    }
    free(claims);
    return true;
}

static void report_conflicts(FILE *f) {
    static const char *const names[] = {"", "replace_multiple", "replace_detour", "short_circuit",
                                        "patch_bytes", "hook_write", "content_claim", "identity"};
    pthread_mutex_lock(&conflict_mu);
    int n = H->nconflicts;
    pthread_mutex_unlock(&conflict_mu);
    bool comma = false;
    for (int i = 0; i < n; ++i) {
        pthread_mutex_lock(&conflict_mu);
        const RmConflict *c = H->conflicts[i];
        if (!c) { pthread_mutex_unlock(&conflict_mu); continue; }
        int active = c->active, kind = c->kind, slot = c->slot, nowners = c->nowner_ids;
        uint32_t addr = c->addr;
        uint64_t count = c->occurrences;
        const char *ep = c->earlier ? c->earlier->id : NULL, *lp = c->later ? c->later->id : NULL;
        char earlier[64] = "", owner[64] = "", owners[4][64], key[RM_IDENTITY_KEY_MAX + 1] = "";
        int has_earlier = 0, has_owner = 0;
        if (ep) { snprintf(earlier, sizeof earlier, "%s", ep); has_earlier = 1; }
        if (lp) { snprintf(owner, sizeof owner, "%s", lp); has_owner = 1; }
        for (int j = 0; j < nowners && j < 4; ++j) snprintf(owners[j], sizeof owners[0], "%s", c->owner_ids[j]);
        snprintf(key, sizeof key, "%s", c->identity_key);
        pthread_mutex_unlock(&conflict_mu);
        if (!active) continue;
        // Reserved content claims and identity conflicts carry owner names (mapping owners may not be loaded) and
        // the mapping/requested key; first owner = existing/reserved side, last owner = acting mod.
        if ((kind == RM_CONFLICT_IDENTITY || (kind == RM_CONFLICT_CONTENT_CLAIM && nowners > 0)) && nowners > 0) {
            snprintf(earlier, sizeof earlier, "%s", owners[0]);
            snprintf(owner, sizeof owner, "%s", owners[nowners - 1]);
            has_earlier = has_owner = 1;
        }
        fprintf(f, "%s\n{\"kind\":\"%s\"", comma ? "," : "", names[kind]);
        comma = true;
        if (has_earlier) fprintf(f, ",\"earlier\":\"%s\"", report_token(earlier));
        if (has_owner) fprintf(f, ",\"owner\":\"%s\"", report_token(owner));
        if (kind == RM_CONFLICT_CONTENT_CLAIM) {
            fprintf(f, ",\"type\":\"%s\",\"id\":%u", kind_name_of_claim(slot), addr);
            if (nowners > 0 && key[0]) {
                fputs(",\"reserved\":true,\"key\":", f);
                report_json_string(f, key);
            }
        } else if (kind == RM_CONFLICT_IDENTITY) {
            fprintf(f, ",\"type\":\"%s\",\"id\":%u,\"class\":\"identity\",\"key\":", kind_name_of_claim(slot), addr);
            report_json_string(f, key);
            fputs(",\"owners\":[", f);
            for (int j = 0; j < nowners && j < 4; ++j) {
                if (j) fputc(',', f);
                fprintf(f, "\"%s\"", report_token(owners[j]));
            }
            fputc(']', f);
        } else {
            fputc(',', f);
            report_location(f, addr, 1);
        }
        if (kind == RM_CONFLICT_HOOK_WRITE)
            fprintf(f, ",\"slot\":\"%s\",\"occurrences\":%llu", call_slot_name(slot), (unsigned long long)count);
        if (kind == RM_CONFLICT_SHORT_CIRCUIT) fprintf(f, ",\"handle\":%d", slot);
        fputc('}', f);
    }
}

// Ordered observable registrations (function hooks, instruction hooks, patches), sorted by registration seq.
// This is a compact ordering view derived from the same active set as `registrations`; it does not include
// stage hooks, events, settings or raw writes. `target` is null when there is no main/sdk text-relative address.
typedef struct {
    uint64_t seq;
    const RmMod *owner;
    const char *kind;
    uint32_t addr, size;
    int phase, priority, handle;
} ReportOrderSite;

static int report_order_cmp(const void *a, const void *b) {
    const ReportOrderSite *x = a, *y = b;
    if (x->seq != y->seq) return x->seq < y->seq ? -1 : 1;
    return x->handle < y->handle ? -1 : x->handle > y->handle ? 1 : 0;
}

static bool report_hook_order(FILE *f) {
    static const char *const phases[] = {"exclusive", "before", "around", "after", "replace"};
    pthread_mutex_lock(&report_mu);
    size_t n = 0, cap = (size_t)H->nhooks + H->ninsns + H->npatches;
    ReportOrderSite *rows = calloc(cap ? cap : 1, sizeof *rows);
    if (!rows) {
        pthread_mutex_unlock(&report_mu);
        fputs(",\n\"hook_order\":[]", f);
        return false;
    }
    for (int i = 0; i < H->nhooks; ++i) {
        const RmHook *h = H->hooks[i];
        if (h->active)
            rows[n++] = (ReportOrderSite){h->seq, h->mod, "hook", h->addr, 4, h->phase, h->priority, i + 1};
    }
    for (int i = 0; i < H->ninsns; ++i) {
        const RmInsnHook *h = H->insns[i];
        if (h->active)
            rows[n++] = (ReportOrderSite){h->seq, h->mod, "insn", h->addr, 4, h->phase, h->priority, i + 1};
    }
    for (int i = 0; i < H->npatches; ++i) {
        const RmPatch *p = H->patches[i];
        if (p->active)
            rows[n++] = (ReportOrderSite){p->seq, p->mod, "patch", p->addr, (uint32_t)p->len, 0, 0, i + 1};
    }
    pthread_mutex_unlock(&report_mu);
    if (n > 1) qsort(rows, n, sizeof *rows, report_order_cmp);
    fputs(",\n\"hook_order\":[", f);
    for (size_t i = 0; i < n; ++i) {
        const ReportOrderSite *r = &rows[i];
        fprintf(f, "%s\n{\"seq\":%llu,\"owner\":", i ? "," : "", (unsigned long long)r->seq);
        report_json_string(f, report_token(r->owner ? r->owner->id : ""));
        const char *region = NULL;
        uint32_t offset = 0;
        if (report_locate(r->addr, r->size, &region, &offset))
            fprintf(f, ",\"target\":{\"region\":\"%s\",\"offset\":\"0x%x\"}", region, offset);
        else fputs(",\"target\":null", f);
        fputs(",\"kind\":", f);
        report_json_string(f, r->kind);
        fprintf(f, ",\"priority\":%d,\"phase\":\"%s\",\"size\":%u}", r->priority, phases[r->phase], r->size);
    }
    fputs("]", f);
    free(rows);
    return true;
}

// Report view of mapping entries + unkeyed claims. Mapping rows use the stored `owner` and the effective status:
// stored active -> active when the owner is loaded, disabled when the owner is known but disabled for this boot,
// otherwise orphan; stored disabled/orphan are kept verbatim (no boot-time rewrite of mapping.json).
static const char *report_identity_effective_status(const RmIdentityEntry *e) {
    if (e->status != RM_IDENTITY_STATUS_ACTIVE) return identity_status_name(e->status);
    for (int i = 0; i < H->nmods; ++i) {
        const RmMod *m = H->mods[i];
        if (m && m->active && !strcmp(m->id, e->owner)) return "active";
    }
    for (int i = 0; i < H->nknown; ++i) {
        const RmKnown *k = H->known[i];
        if (k && !strcmp(k->id, e->owner)) return !k->boot_enabled ? "disabled" : "orphan";
    }
    return "orphan";
}

typedef struct {
    int mapped;
    uint8_t kind;
    uint32_t id;
    char owner[64];
    const RmIdentityEntry *entry;
    const ReportClaimRow *claim;
} ReportIdentityRow;

// An active claim is covered by the mapping when its (kind,id) is an entry's primary id or legacy id (same kind);
// covered claims are represented by the mapping row instead of an unkeyed row.
static int report_identity_claim_covered(const ReportIdentity *id, uint8_t kind, uint32_t cid) {
    for (size_t i = 0; i < id->nentries; ++i) {
        const RmIdentityEntry *e = &id->entries[i];
        if (e->kind != kind) continue;
        if (e->id == cid) return 1;
        for (int j = 0; j < e->nlegacy; ++j)
            if (e->legacy_ids[j] == cid) return 1;
    }
    return 0;
}

static int report_identity_row_cmp(const void *a, const void *b) {
    const ReportIdentityRow *x = a, *y = b;
    int c = strcmp(kind_name_of_claim(x->kind), kind_name_of_claim(y->kind));
    if (c) return c;
    if (x->id != y->id) return x->id < y->id ? -1 : 1;
    c = strcmp(x->owner, y->owner);
    if (c) return c;
    return x->mapped == y->mapped ? 0 : x->mapped ? -1 : 1;
}

// Schema 2 identity (B1.2b): mapping version/digest/implemented, mapped entries + uncovered unkeyed claims, numeric
// content-claim conflicts followed by logical-key identity conflicts, unresolved: []. When the mapping is
// unavailable, implement false / version 0 / digest "" / unkeyed entries only / numeric conflicts only.
// Top-level `claims` and `resources.claims` remain live-claim counts (mapping entries with no live claim are not
// claims); `modules[].identity.claims` is unchanged.
static void report_identity(FILE *f, const ReportIdentity *id) {
    fputs(",\n\"identity\":{", f);
    if (id->mapping_ok) {
        fprintf(f, "\"mapping_version\":%lld,\"digest\":", (long long)id->mapping_version);
        report_json_string(f, id->digest);
        fputs(",\"implemented\":true", f);
    } else {
        fputs("\"mapping_version\":0,\"digest\":\"\",\"implemented\":false", f);
    }
    size_t maxrows = id->nentries + id->nclaims;
    ReportIdentityRow *rows = maxrows ? calloc(maxrows, sizeof *rows) : NULL;
    if (maxrows && !rows) {
        fputs(",\n\"entries\":[],\n\"conflicts\":[],\n\"unresolved\":[]}", f);
        return;
    }
    size_t nrows = 0;
    if (id->mapping_ok) {
        for (size_t i = 0; i < id->nentries; ++i) {
            const RmIdentityEntry *e = &id->entries[i];
            rows[nrows].mapped = 1;
            rows[nrows].kind = e->kind;
            rows[nrows].id = e->id;
            snprintf(rows[nrows].owner, sizeof rows[nrows].owner, "%s", e->owner);
            rows[nrows].entry = e;
            nrows++;
        }
    }
    for (size_t i = 0; i < id->nclaims; ++i) {
        const ReportClaimRow *c = &id->claims[i];
        if (id->mapping_ok && report_identity_claim_covered(id, c->kind, c->id)) continue;
        rows[nrows].mapped = 0;
        rows[nrows].kind = c->kind;
        rows[nrows].id = c->id;
        snprintf(rows[nrows].owner, sizeof rows[nrows].owner, "%s", c->owner ? c->owner->id : "");
        rows[nrows].claim = c;
        nrows++;
    }
    if (nrows > 1) qsort(rows, nrows, sizeof *rows, report_identity_row_cmp);
    fputs(",\n\"entries\":[", f);
    for (size_t i = 0; i < nrows; ++i) {
        const ReportIdentityRow *r = &rows[i];
        fputs(i ? ",\n" : "\n", f);
        fputs("{\"owner\":", f);
        report_json_string(f, report_token(r->owner));
        fputs(",\"kind\":", f);
        report_json_string(f, kind_name_of_claim(r->kind));
        fprintf(f, ",\"id\":%u", (unsigned)r->id);
        if (r->mapped) {
            const RmIdentityEntry *e = r->entry;
            fputs(",\"key\":", f);
            report_json_string(f, e->key);
            fputs(",\"status\":", f);
            report_json_string(f, report_identity_effective_status(e));
            fputs(",\"aliases\":[", f);
            for (int j = 0; j < e->naliases; ++j) {
                if (j) fputc(',', f);
                report_json_string(f, e->aliases[j]);
            }
            fputs("],\"legacy_ids\":[", f);
            for (int j = 0; j < e->nlegacy; ++j) fprintf(f, "%s%u", j ? "," : "", (unsigned)e->legacy_ids[j]);
            fputs("],\"content_hash\":", f);
            report_json_string(f, e->content_hash);
            fputc('}', f);
        } else {
            fputs(",\"key\":null,\"status\":\"unkeyed\"}", f);
        }
    }
    fputs("],\n\"conflicts\":[", f);
    bool comma = false;
    for (size_t i = 0; i < id->nconflicts; ++i) {
        const ReportClaimConflict *c = &id->conflicts[i];
        fputs(comma ? ",\n" : "\n", f);
        comma = true;
        fputs("{\"class\":\"numeric\",\"kind\":", f);
        report_json_string(f, kind_name_of_claim(c->slot));
        fprintf(f, ",\"id\":%u,\"owners\":[", (unsigned)c->id);
        for (int j = 0; j < c->nowners; ++j) {
            if (j) fputc(',', f);
            report_json_string(f, report_token(c->owners[j]));
        }
        fputs("]}", f);
    }
    for (size_t i = 0; i < id->niconflicts; ++i) {
        const ReportIdentityConflict *c = &id->iconflicts[i];
        fputs(comma ? ",\n" : "\n", f);
        comma = true;
        fputs("{\"class\":\"identity\",\"kind\":", f);
        report_json_string(f, kind_name_of_claim(c->kind));
        fprintf(f, ",\"id\":%u,\"key\":", (unsigned)c->id);
        report_json_string(f, c->key);
        fputs(",\"owners\":[", f);
        for (int j = 0; j < c->nowners; ++j) {
            if (j) fputc(',', f);
            report_json_string(f, report_token(c->owners[j]));
        }
        fputs("]}", f);
    }
    fputs("],\n\"unresolved\":[", f);
    for (size_t i = 0; i < id->nunresolved; ++i) {
        const ReportUnresolvedRef *u = &id->unresolved[i];
        fputs(i ? ",\n" : "\n", f);
        fputs("{\"source\":", f);
        report_json_string(f, u->source);
        fputs(",\"scope\":\"content_meta.online\",\"severity\":", f);
        report_json_string(f, u->severity);
        fputs(",\"category\":", f);
        report_json_string(f, u->category);
        fputs(",\"key\":", f);
        if (u->key[0]) report_json_string(f, u->key);
        else fputs("null", f);
        fprintf(f, ",\"id\":%u,\"reason\":", (unsigned)u->id);
        report_json_string(f, u->reason);
        fputc('}', f);
    }
    fputs("]}", f);
    free(rows);
}

// U32: live effects owners grouped by module id (the native mod whose init/shutdown/callback opened the F21
// client). Untagged or unknown tags are grouped last as null. Sorted by owner string for deterministic output.
static void report_effects_owners(FILE *f) {
    int n = rm_effects_owner_snapshot(NULL, 0);
    if (n <= 0) {
        fputs("[]", f);
        return;
    }
    void **tags = calloc((size_t)n, sizeof *tags);
    struct FxRow {
        const char *id;
        int count;
    } *rows = calloc((size_t)n + 1, sizeof *rows);
    int got = (tags && rows) ? rm_effects_owner_snapshot(tags, n) : 0;
    if (got < 0) got = 0;
    if (got > n) got = n;
    int nrows = 0;
    for (int i = 0; i < got; ++i) {
        const char *owner = NULL;
        if (tags[i])
            for (int j = 0; j < H->nmods; ++j)
                if ((void *)H->mods[j] == tags[i]) {
                    owner = H->mods[j]->id;
                    break;
                }
        int k = 0;
        for (; k < nrows; ++k)
            if (rows[k].id == owner || (rows[k].id && owner && !strcmp(rows[k].id, owner))) break;
        if (k == nrows) rows[nrows++] = (struct FxRow){owner, 0};
        rows[k].count++;
    }
    for (int i = 1; i < nrows; ++i) {
        struct FxRow row = rows[i];
        int j = i;
        while (j > 0 && (rows[j - 1].id == NULL || (row.id && strcmp(row.id, rows[j - 1].id) < 0))) {
            rows[j] = rows[j - 1];
            --j;
        }
        rows[j] = row;
    }
    fputc('[', f);
    for (int i = 0; i < nrows; ++i) {
        if (i) fputc(',', f);
        fputs("{\"owner\":", f);
        if (rows[i].id) report_json_string(f, rows[i].id);
        else fputs("null", f);
        fprintf(f, ",\"count\":%d}", rows[i].count);
    }
    fputc(']', f);
    free(rows);
    free(tags);
}

// Static subset of host resources: counts of live registrations/claims/instances/stage hooks/guest arena spans
// and pending content batches. effects_owners lists live F21 client owners grouped by module id (U32; [] when the
// host has no effects module or no open owner); ldn_sockets is not exposed by the host net layer yet and stays
// empty. No paths, handles or payloads are exported.
static void report_resources(FILE *f, const ReportIdentity *id) {
    int pending = 0;
    for (int i = 0; i < H->nmods; ++i) {
        const RmMod *m = H->mods[i];
        if (m->active && !m->failed && !m->rollback_done) pending += m->batch_count;
    }
    fputs(",\n\"resources\":{\"effects_owners\":", f);
    report_effects_owners(f);
    fprintf(f, ",\"guest_blocks\":%d,\"ldn_sockets\":[],\"claims\":%u,"
               "\"instances\":%d,\"stage_hooks\":%d,\"content_batches\":%d}",
            H->nguest_blocks, (unsigned)id->nclaims, H->ninstances, stage_hook_count(), pending);
}

// B4-min handshake section (schema 2 additive; deterministic). Uses the process-wide report binding from
// mod_handshake_host.c: null while no host is initialized (headless/unit tests and after handshake_shutdown),
// otherwise the host object (enabled:false/peers:[] when MHGU_RM_HANDSHAKE=0, or enabled:true with fresh HELLO
// peers). The bound lock callbacks make the snapshot consistent with the adapter's tick/receive mutex.
static bool report_handshake(FILE *f) {
    char json[RM_HS_HOST_REPORT_MAX];
    size_t n = rm_hs_host_report_json(json, sizeof json);
    if (n >= sizeof json) {
        fputs("null", f);
        return false;
    }
    fputs(json, f);
    return true;
}

static int export_compat_report(void) {
    if (!H->initialized || !H->active || H->shutting_down) return 0;
    char dest[PATH_MAX], tmp[PATH_MAX];
    int len = snprintf(dest, sizeof dest, "%s/" RM_COMPAT_FILE, H->dir);
    if (len < 0 || (size_t)len + sizeof ".tmp" > sizeof tmp) return 0;
    memcpy(tmp, dest, len);
    memcpy(tmp + len, ".tmp", sizeof ".tmp");
    FILE *f = fopen(tmp, "wbx");
    if (!f) return 0;
    ReportIdentity identity;
    bool ok = report_identity_snapshot(&identity);
    if (!ok) memset(&identity, 0, sizeof identity);
    fprintf(f, "{\n\"format\":\"mhguxx-rm-compat\",\"schema\":2,\"launcher\":\"%s\",\"platform\":\"%s\","
               "\"game\":\"%s\",\"api\":%d,\"native_abi\":%d,\"hook_stats\":%s,\n\"host\":{",
            report_token(H->port_version), report_platform(), RM_GAME_VERSION, RM_API_VERSION,
            RM_NATIVE_API_VERSION, H->trace_hooks ? "true" : "false");
    report_host(f);
    fputs("},\n\"modules\":[", f);
    report_modules(f, &identity);
    fputs("],\n\"registrations\":[", f);
    ok = report_registrations(f) && ok;
    fputs("],\n\"conflicts\":[", f);
    report_conflicts(f);
    fputc(']', f);
    ok = report_hook_order(f) && ok;
    report_identity(f, &identity);
    report_resources(f, &identity);
    fputs(",\n\"formats\":{\"content\":1,\"wid\":2},\n\"handshake\":", f);
    ok = report_handshake(f) && ok;
    fputs("\n}\n", f);
    report_identity_free(&identity);
    if (ferror(f)) ok = false;
    if (fclose(f) || !ok || rm_replace_file(tmp, dest)) {
        remove(tmp);
        return 0;
    }
    LOG("[rm] wrote " RM_COMPAT_FILE "\n");
    return 1;
}
