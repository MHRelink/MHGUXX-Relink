// Host-only checks of the B4-min handshake core (runtime/mod_handshake.c): frozen wire format, offline dependency
// evaluation (T1-T13/T15/T16 equivalents), peer/answer cache state machine. No game files, network, sockets, UI,
// runtime harness or clock: time is passed in explicitly. Valgrind-clean by construction (no heap, no globals).
//
// Build/run: `make test-handshake` (clang -std=c99 -O2 -g -Wall -Wextra -Werror, links only runtime/mod_handshake.c).
#include <stdio.h>
#include <string.h>

#include "../runtime/mod_handshake.h"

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
        printf("FAIL %s:%d: %s = \"%s\" (want \"%s\")\n", __FILE__, line, expr, got ? got : "(null)", want);
    }
}

static void check_mem(int line, const char *expr, const void *got, const void *want, size_t n) {
    checks++;
    if (memcmp(got, want, n) != 0) {
        failures++;
        printf("FAIL %s:%d: %s differs (%zu bytes)\n", __FILE__, line, expr, n);
    }
}

#define CHECK(cond) check_cond(__LINE__, (cond) ? 1 : 0, #cond)
#define CHECK_EQ(got, want) check_int(__LINE__, #got, (long)(got), (long)(want))
#define CHECK_U64(got, want) check_u64(__LINE__, #got, (unsigned long long)(got), (unsigned long long)(want))
#define CHECK_STR(got, want) check_str(__LINE__, #got, (got), (want))
#define CHECK_MEM(got, want, n) check_mem(__LINE__, #got, (got), (want), (n))

/* ---- helpers ------------------------------------------------------------------------------------- */

static const uint32_t LOCAL_IP = 0x0A0000F1u;  /* 10.0.0.241 */
static const uint32_t PEER_IP = 0x0A0000F2u;
static const uint32_t PEER2_IP = 0x0A0000F3u;
static const uint32_t PEER3_IP = 0x0A0000F4u;
static const uint64_t LOCAL_INST = 0x1111111111111111ULL;
static const uint64_t PEER_INST = 0x2222222222222222ULL;
static const uint64_t PEER2_INST = 0x3333333333333333ULL;
static const uint64_t PEER3_INST = 0x4444444444444444ULL;

static void copy_str(char *dst, size_t cap, const char *src) {
    size_t n = strlen(src);
    if (n >= cap)
        n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
}

static RmHsDep dep_make(uint8_t cat, uint8_t flags, uint32_t id, uint32_t ver, const char *key) {
    RmHsDep d;
    memset(&d, 0, sizeof d);
    d.category = cat;
    d.flags = flags;
    d.id = id;
    d.version_or_hash = ver;
    if (key)
        copy_str(d.key, sizeof d.key, key);
    return d;
}

/* A default current-v1 HELLO: content 1, WID2, save V3, 8-bit icons, ABI 18/13/18, mapping v7, digest 00..0f. */
static RmHsHello hello_make(uint64_t instance, uint32_t ip, int v2, uint8_t lag_comp) {
    RmHsHello h;
    int i;
    memset(&h, 0, sizeof h);
    h.instance = instance;
    h.ip = ip;
    h.mapping_version = 7;
    for (i = 0; i < 16; i++)
        h.mapping_digest[i] = (uint8_t)i;
    h.abi_actual = 18;
    h.abi_min = 13;
    h.abi_max = 18;
    h.content_fmt = (uint8_t)(v2 ? 2 : 1);
    h.wid_ver = (uint8_t)(v2 ? 3 : 2);
    h.save_ver = (uint8_t)(v2 ? 4 : 3);
    h.icon_bits = (uint8_t)(v2 ? 16 : 8);
    h.supports_v2 = v2 != 0;
    h.lag_comp = lag_comp;
    return h;
}

static RmHsFormatReq fmt_v1(void) {
    RmHsFormatReq f;
    memset(&f, 0, sizeof f);
    return f;
}

/* B2/v2 requirements: content format v2, WID3, save v4, u16 icons. */
static RmHsFormatReq fmt_v2(void) {
    RmHsFormatReq f;
    memset(&f, 0, sizeof f);
    f.content_v2 = true;
    f.wid_min = 3;
    f.save_min = 4;
    f.icon_min = 16;
    return f;
}

static void fill_digest(uint8_t d[16], uint8_t first) {
    int i;
    for (i = 0; i < 16; i++)
        d[i] = (uint8_t)(first + i);
}

/* Fake peer content/mapping: what the peer is observed to provide for a local dependency. */
typedef struct FakeItem {
    uint8_t category;
    uint32_t id;
    uint32_t version_or_hash;
    char key[RMHS_KEY_MAX + 1];
    char owner[RMHS_OWNER_MAX + 1];
    int mapping_conflict;
} FakeItem;

typedef struct FakePeer {
    FakeItem items[16];
    int count;
    int lookups;
    int force_first; /* return items[0] for every lookup (to exercise id/kind mismatches) */
} FakePeer;

static void fake_init(FakePeer *fp) {
    memset(fp, 0, sizeof *fp);
}

static FakeItem *fake_add(FakePeer *fp, uint8_t cat, uint32_t id, uint32_t ver, const char *key, const char *owner) {
    FakeItem *it;
    if (fp->count >= 16)
        return NULL;
    it = &fp->items[fp->count++];
    memset(it, 0, sizeof *it);
    it->category = cat;
    it->id = id;
    it->version_or_hash = ver;
    if (key)
        copy_str(it->key, sizeof it->key, key);
    if (owner)
        copy_str(it->owner, sizeof it->owner, owner);
    return it;
}

static const FakeItem *fake_find(const FakePeer *fp, const RmHsDep *dep) {
    int i;
    if (fp->force_first && fp->count > 0)
        return &fp->items[0];
    if (dep->key[0]) {
        for (i = 0; i < fp->count; i++) {
            if (fp->items[i].category == dep->category && strcmp(fp->items[i].key, dep->key) == 0)
                return &fp->items[i];
        }
        if (dep->id != 0) {
            for (i = 0; i < fp->count; i++) {
                if (fp->items[i].category == dep->category && fp->items[i].id == dep->id)
                    return &fp->items[i];
            }
        }
        return NULL;
    }
    for (i = 0; i < fp->count; i++) {
        if (fp->items[i].category == dep->category && fp->items[i].id == dep->id)
            return &fp->items[i];
    }
    return NULL;
}

static bool fake_lookup(void *ctx, const RmHsDep *dep, RmHsPeerDep *out) {
    FakePeer *fp = (FakePeer *)ctx;
    const FakeItem *it;
    fp->lookups++;
    memset(out, 0, sizeof *out);
    it = fake_find(fp, dep);
    if (!it)
        return false;
    out->category = it->category;
    out->key_known = it->key[0] != 0;
    out->mapping_conflict = it->mapping_conflict != 0;
    out->id = it->id;
    out->version_or_hash = it->version_or_hash;
    copy_str(out->key, sizeof out->key, it->key);
    copy_str(out->owner, sizeof out->owner, it->owner);
    return true;
}

static RmHsPeerInput peer_legacy(void) {
    RmHsPeerInput p;
    memset(&p, 0, sizeof p);
    p.has_hello = false;
    return p;
}

static RmHsPeerInput peer_with_hello(const RmHsHello *h, FakePeer *fp) {
    RmHsPeerInput p;
    memset(&p, 0, sizeof p);
    p.has_hello = true;
    p.hello = *h;
    p.lookup = fp ? fake_lookup : NULL;
    p.lookup_ctx = fp;
    return p;
}

/* Raw little-endian builders for malformed-frame tests. */
static void w8(uint8_t *b, size_t *p, uint8_t v) {
    b[(*p)++] = v;
}
static void w16l(uint8_t *b, size_t *p, uint16_t v) {
    b[(*p)++] = (uint8_t)(v & 0xffu);
    b[(*p)++] = (uint8_t)((v >> 8) & 0xffu);
}
static void w32l(uint8_t *b, size_t *p, uint32_t v) {
    int i;
    for (i = 0; i < 4; i++)
        b[(*p)++] = (uint8_t)((v >> (8 * i)) & 0xffu);
}
static void w64l(uint8_t *b, size_t *p, uint64_t v) {
    w32l(b, p, (uint32_t)(v & 0xffffffffu));
    w32l(b, p, (uint32_t)(v >> 32));
}
static void wbytes(uint8_t *b, size_t *p, const void *s, size_t n) {
    memcpy(b + *p, s, n);
    *p += n;
}
/* Build a frame around a raw payload: header magic/version 1/type/flags/payload_len/reserved 0. */
static size_t frame_build(uint8_t *buf, uint8_t type, uint16_t flags, const uint8_t *payload, size_t plen) {
    buf[0] = 'R';
    buf[1] = 'M';
    buf[2] = 'H';
    buf[3] = 'S';
    buf[4] = 1;
    buf[5] = type;
    buf[6] = (uint8_t)(flags & 0xffu);
    buf[7] = (uint8_t)((flags >> 8) & 0xffu);
    buf[8] = (uint8_t)(plen & 0xffu);
    buf[9] = (uint8_t)((plen >> 8) & 0xffu);
    buf[10] = 0;
    buf[11] = 0;
    if (plen > 0 && payload)
        memcpy(buf + 12, payload, plen);
    return 12 + plen;
}

/* Build a raw HELLO payload of 40 fixed bytes + given tail TLV bytes. */
static size_t hello_payload_build(uint8_t *p, uint64_t instance, uint32_t ip, const uint8_t *tail, size_t tail_len) {
    size_t off = 0;
    int i;
    w64l(p, &off, instance);
    w32l(p, &off, ip);
    w32l(p, &off, 7);
    for (i = 0; i < 16; i++)
        w8(p, &off, (uint8_t)i);
    w8(p, &off, 18);
    w8(p, &off, 13);
    w8(p, &off, 18);
    w8(p, &off, 1);
    w8(p, &off, 2);
    w8(p, &off, 3);
    w8(p, &off, 8);
    w8(p, &off, 0);
    if (tail && tail_len > 0)
        wbytes(p, &off, tail, tail_len);
    return off;
}

/* ---- 1. switch, key rules and small format helpers ----------------------------------------------- */

static void test_switch_and_helpers(void) {
    RmHsFormatReq f;
    RmHsHello h;

    /* Rollback switch: only exactly "0" disables; default (missing/empty/anything else) enabled. */
    CHECK_EQ(rm_hs_enabled_from_env(NULL), 1);
    CHECK_EQ(rm_hs_enabled_from_env(""), 1);
    CHECK_EQ(rm_hs_enabled_from_env("1"), 1);
    CHECK_EQ(rm_hs_enabled_from_env("0"), 0);
    CHECK_EQ(rm_hs_enabled_from_env("00"), 1);
    CHECK_EQ(rm_hs_enabled_from_env(" 0"), 1);
    CHECK_EQ(rm_hs_enabled_from_env("off"), 1);
    CHECK_EQ(rm_hs_enabled_from_env("false"), 1);

    /* Detail log (opt-in): only exactly "1" turns it on; default/anything else is off. */
    CHECK_EQ(rm_hs_detail_log_from_env(NULL), 0);
    CHECK_EQ(rm_hs_detail_log_from_env(""), 0);
    CHECK_EQ(rm_hs_detail_log_from_env("0"), 0);
    CHECK_EQ(rm_hs_detail_log_from_env("1"), 1);
    CHECK_EQ(rm_hs_detail_log_from_env("01"), 0);
    CHECK_EQ(rm_hs_detail_log_from_env(" 1"), 0);
    CHECK_EQ(rm_hs_detail_log_from_env("true"), 0);
    CHECK_EQ(rm_hs_detail_log_from_env("on"), 0);

    /* Port config (MHGU_RM_HANDSHAKE_PORT): strict decimal 1024..65535, rejecting reserved Relink ports. */
    CHECK_EQ(rm_hs_port_from_env(NULL, 47360), 47360);
    CHECK_EQ(rm_hs_port_from_env("", 47360), 47360);
    CHECK_EQ(rm_hs_port_from_env("47361", 47360), 47361);
    CHECK_EQ(rm_hs_port_from_env("1024", 47360), 1024);
    CHECK_EQ(rm_hs_port_from_env("65535", 47360), 65535);
    CHECK_EQ(rm_hs_port_from_env("0", 47360), 47360);
    CHECK_EQ(rm_hs_port_from_env("1023", 47360), 47360);
    CHECK_EQ(rm_hs_port_from_env("65536", 47360), 47360);
    CHECK_EQ(rm_hs_port_from_env(" 47361", 47360), 47360);
    CHECK_EQ(rm_hs_port_from_env("47361x", 47360), 47360);
    CHECK_EQ(rm_hs_port_from_env("-1", 47360), 47360);
    CHECK_EQ(rm_hs_port_from_env("47318", 47360), 47360);
    CHECK_EQ(rm_hs_port_from_env("47319", 47360), 47360);
    CHECK_EQ(rm_hs_port_from_env("47321", 47360), 47360);
    CHECK_EQ(rm_hs_port_from_env("47322", 47360), 47360);
    CHECK_EQ(rm_hs_port_from_env("47350", 47360), 47360);

    /* Key charset: [A-Za-z0-9._:/-]{1,128}. */
    CHECK(rm_hs_key_valid("a"));
    CHECK(rm_hs_key_valid("akumi/map/sleeping-bird"));
    CHECK(rm_hs_key_valid("protocol/gsp1"));
    CHECK(rm_hs_key_valid("anjanath-lab/reward/scale"));
    CHECK(rm_hs_key_valid("A0._:/-"));
    CHECK(!rm_hs_key_valid(NULL));
    CHECK(!rm_hs_key_valid(""));
    CHECK(!rm_hs_key_valid("bad key"));
    CHECK(!rm_hs_key_valid("a\\b"));
    CHECK(!rm_hs_key_valid("a#b"));
    CHECK(!rm_hs_key_valid("a+b"));
    CHECK(!rm_hs_key_valid("caf\xc3\xa9")); /* UTF-8 bytes are outside the ASCII key charset */
    {
        char k128[RMHS_KEY_MAX + 1];
        char k129[RMHS_KEY_MAX + 2];
        memset(k128, 'a', RMHS_KEY_MAX);
        k128[RMHS_KEY_MAX] = 0;
        memset(k129, 'a', RMHS_KEY_MAX + 1);
        k129[RMHS_KEY_MAX + 1] = 0;
        CHECK(rm_hs_key_valid(k128));
        CHECK(!rm_hs_key_valid(k129));
    }

    /* Format requirement helper: v2 = content v2 / WID3 / save v4 / u16 icons; WID2 + save3 + icons8 are v1. */
    memset(&f, 0, sizeof f);
    CHECK(!rm_hs_format_needs_v2(NULL));
    CHECK(!rm_hs_format_needs_v2(&f));
    f.content_v2 = true;
    CHECK(rm_hs_format_needs_v2(&f));
    memset(&f, 0, sizeof f);
    f.wid_min = 2;
    CHECK(!rm_hs_format_needs_v2(&f));
    f.wid_min = 3;
    CHECK(rm_hs_format_needs_v2(&f));
    memset(&f, 0, sizeof f);
    f.save_min = 3;
    CHECK(!rm_hs_format_needs_v2(&f));
    f.save_min = 4;
    CHECK(rm_hs_format_needs_v2(&f));
    memset(&f, 0, sizeof f);
    f.icon_min = 8;
    CHECK(!rm_hs_format_needs_v2(&f));
    f.icon_min = 16;
    CHECK(rm_hs_format_needs_v2(&f));

    /* v2 capability needs both signals (header flag AND content_fmt >= 2). */
    memset(&h, 0, sizeof h);
    CHECK(!rm_hs_hello_supports_v2(NULL));
    CHECK(!rm_hs_hello_supports_v2(&h));
    h.supports_v2 = true;
    h.content_fmt = 1;
    CHECK(!rm_hs_hello_supports_v2(&h)); /* contradictory: conservative no */
    h.supports_v2 = false;
    h.content_fmt = 2;
    CHECK(!rm_hs_hello_supports_v2(&h)); /* contradiction: conservative no */
    h.supports_v2 = true;
    h.content_fmt = 2;
    CHECK(rm_hs_hello_supports_v2(&h));

    /* Names. */
    CHECK_STR(rm_hs_verdict_name(RMHS_OK), "OK");
    CHECK_STR(rm_hs_verdict_name(RMHS_DEGRADE), "DEGRADE");
    CHECK_STR(rm_hs_verdict_name(RMHS_BLOCK), "BLOCK");
    CHECK_STR(rm_hs_verdict_name(9), "?");
    CHECK_STR(rm_hs_reason_name(RMHS_REASON_NONE), "none");
    CHECK_STR(rm_hs_reason_name(RMHS_REASON_MISSING), "missing");
    CHECK_STR(rm_hs_reason_name(RMHS_REASON_SAME_ID_DIFF_CONTENT), "same_id_diff_content");
    CHECK_STR(rm_hs_reason_name(RMHS_REASON_FORMAT_UNSUPPORTED), "format_unsupported");
    CHECK_STR(rm_hs_reason_name(RMHS_REASON_BEHAVIOR_MISMATCH), "behavior_mismatch");
    CHECK_STR(rm_hs_reason_name(RMHS_REASON_MAPPING_CONFLICT), "mapping_conflict");
    CHECK_STR(rm_hs_reason_name(RMHS_REASON_NO_HANDSHAKE), "no_handshake");
    CHECK_STR(rm_hs_reason_name(RMHS_REASON_COSMETIC), "cosmetic");
    CHECK_STR(rm_hs_reason_name(RMHS_REASON_ADVISORY), "advisory");
    CHECK_STR(rm_hs_reason_name(99), "?");
    CHECK_STR(rm_hs_category_name(RMHS_CAT_QUEST), "quest");
    CHECK_STR(rm_hs_category_name(RMHS_CAT_SPECIES), "species");
    CHECK_STR(rm_hs_category_name(RMHS_CAT_MAP), "map");
    CHECK_STR(rm_hs_category_name(RMHS_CAT_BEHAVIOR), "behavior");
    CHECK_STR(rm_hs_category_name(RMHS_CAT_EQUIPMENT), "equipment");
    CHECK_STR(rm_hs_category_name(RMHS_CAT_REWARD), "reward");
    CHECK_STR(rm_hs_category_name(0), "?");
}

/* ---- 2. golden HELLO bytes, endianness, TLV handling --------------------------------------------- */

static void test_golden_hello(void) {
    RmHsHello h;
    RmHsHello d;
    uint8_t out[RMHS_MAX_FRAME];
    int n;

    /* Minimal HELLO: header 12 B + 40 B payload, no TLVs. Every multibyte field is little endian. */
    memset(&h, 0, sizeof h);
    h.instance = 0x1122334455667788ULL;
    h.ip = 0xC0A8010Au;
    h.mapping_version = 7;
    {
        int i;
        for (i = 0; i < 16; i++)
            h.mapping_digest[i] = (uint8_t)i;
    }
    h.abi_actual = 18;
    h.abi_min = 13;
    h.abi_max = 18;
    h.content_fmt = 1;
    h.wid_ver = 2;
    h.save_ver = 3;
    h.icon_bits = 8;
    h.supports_v2 = true;
    h.lag_comp = RMHS_LAG_UNKNOWN;

    n = rm_hs_encode_hello(out, sizeof out, &h);
    CHECK_EQ(n, 52);
    {
        static const uint8_t golden[52] = {
            /* header */
            'R',  'M',  'H',  'S',  0x01, 0x01, 0x01, 0x00, 0x28, 0x00, 0x00, 0x00,
            /* instance 0x1122334455667788 LE */
            0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,
            /* ip 192.168.1.10 LE */
            0x0A, 0x01, 0xA8, 0xC0,
            /* mapping_version 7 */
            0x07, 0x00, 0x00, 0x00,
            /* mapping_digest 00..0f */
            0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F,
            /* abi actual/min/max, content_fmt, wid_ver, save_ver, icon_bits, reserved */
            0x12, 0x0D, 0x12, 0x01, 0x02, 0x03, 0x08, 0x00,
        };
        CHECK_MEM(out, golden, sizeof golden);
    }
    /* Decode roundtrip. */
    memset(&d, 0xAA, sizeof d);
    CHECK_EQ(rm_hs_decode_hello(out, (size_t)n, &d), RMHS_ERR_OK);
    CHECK_U64(d.instance, 0x1122334455667788ULL);
    CHECK_EQ(d.ip, 0xC0A8010Au);
    CHECK_EQ(d.mapping_version, 7);
    CHECK_MEM(d.mapping_digest, h.mapping_digest, 16);
    CHECK_EQ(d.abi_actual, 18);
    CHECK_EQ(d.abi_min, 13);
    CHECK_EQ(d.abi_max, 18);
    CHECK_EQ(d.content_fmt, 1);
    CHECK_EQ(d.wid_ver, 2);
    CHECK_EQ(d.save_ver, 3);
    CHECK_EQ(d.icon_bits, 8);
    CHECK_EQ(d.supports_v2, 1);
    CHECK_EQ(d.lag_comp, RMHS_LAG_UNKNOWN);

    /* LAG_COMP TLV: header flags 0 (no v2), payload 45, TLV 01 00 01 00 02 (off). */
    h.supports_v2 = false;
    h.lag_comp = RMHS_LAG_OFF;
    n = rm_hs_encode_hello(out, sizeof out, &h);
    CHECK_EQ(n, 57);
    {
        static const uint8_t tail[5] = {0x01, 0x00, 0x01, 0x00, 0x02};
        static const uint8_t hdr[12] = {'R', 'M', 'H', 'S', 0x01, 0x01, 0x00, 0x00, 0x2D, 0x00, 0x00, 0x00};
        CHECK_MEM(out, hdr, sizeof hdr);
        CHECK_MEM(out + 52, tail, sizeof tail);
    }
    memset(&d, 0, sizeof d);
    CHECK_EQ(rm_hs_decode_hello(out, (size_t)n, &d), RMHS_ERR_OK);
    CHECK_EQ(d.supports_v2, 0);
    CHECK_EQ(d.lag_comp, RMHS_LAG_OFF);

    /* LAG ON value 1. */
    h.lag_comp = RMHS_LAG_ON;
    n = rm_hs_encode_hello(out, sizeof out, &h);
    CHECK_EQ(n, 57);
    CHECK_EQ(out[56], 0x01);
    CHECK_EQ(rm_hs_decode_hello(out, (size_t)n, &d), RMHS_ERR_OK);
    CHECK_EQ(d.lag_comp, RMHS_LAG_ON);

    /* Cap/bounds: exact fit works, one byte short fails BOUNDS; bad lag value is ARG. */
    CHECK_EQ(rm_hs_encode_hello(out, 56, &h), RMHS_ERR_BOUNDS);
    CHECK_EQ(rm_hs_encode_hello(out, 57, &h), 57);
    h.lag_comp = 3;
    CHECK_EQ(rm_hs_encode_hello(out, sizeof out, &h), RMHS_ERR_ARG);
    CHECK_EQ(rm_hs_encode_hello(NULL, sizeof out, &h), RMHS_ERR_ARG);
    CHECK_EQ(rm_hs_encode_hello(out, sizeof out, NULL), RMHS_ERR_ARG);
}

static void test_hello_unknown_tlv_and_reject(void) {
    uint8_t payload[200];
    uint8_t frame[RMHS_MAX_FRAME + 32];
    RmHsHello d;
    size_t plen, flen;
    uint8_t tail[64];
    size_t tlen;

    /* Unknown TLVs before/after LAG_COMP are skipped; type 2 in HELLO is unknown too (len 0 payload). */
    tlen = 0;
    w8(tail, &tlen, 0x7A); /* unknown type */
    w8(tail, &tlen, 0x05); /* unknown flags: ignored for unknown TLV */
    w16l(tail, &tlen, 3);
    w8(tail, &tlen, 0xAA);
    w8(tail, &tlen, 0xBB);
    w8(tail, &tlen, 0xCC);
    w8(tail, &tlen, 0x01); /* LAG_COMP */
    w8(tail, &tlen, 0x00);
    w16l(tail, &tlen, 1);
    w8(tail, &tlen, 0x02); /* off */
    w8(tail, &tlen, 0x02); /* RESOLVED_DEPS: unknown in HELLO, skipped even though empty */
    w8(tail, &tlen, 0x00);
    w16l(tail, &tlen, 0);
    plen = hello_payload_build(payload, 0x0102030405060708ULL, PEER_IP, tail, tlen);
    flen = frame_build(frame, RMHS_HELLO, 0, payload, plen);
    memset(&d, 0, sizeof d);
    CHECK_EQ(rm_hs_decode_hello(frame, flen, &d), RMHS_ERR_OK);
    CHECK_EQ(d.lag_comp, RMHS_LAG_OFF);
    CHECK_EQ(d.supports_v2, 0);

    /* Truncated TLV header (3 bytes left). */
    tlen = 0;
    w8(tail, &tlen, 0x7A);
    w8(tail, &tlen, 0x00);
    w8(tail, &tlen, 0x01);
    plen = hello_payload_build(payload, 1, PEER_IP, tail, tlen);
    flen = frame_build(frame, RMHS_HELLO, 0, payload, plen);
    CHECK_EQ(rm_hs_decode_hello(frame, flen, &d), RMHS_ERR_MALFORMED);

    /* TLV length beyond payload. */
    tlen = 0;
    w8(tail, &tlen, 0x7A);
    w8(tail, &tlen, 0x00);
    w16l(tail, &tlen, 4);
    w8(tail, &tlen, 0xAA);
    plen = hello_payload_build(payload, 1, PEER_IP, tail, tlen);
    flen = frame_build(frame, RMHS_HELLO, 0, payload, plen);
    CHECK_EQ(rm_hs_decode_hello(frame, flen, &d), RMHS_ERR_MALFORMED);

    /* LAG_COMP wrong length / bad value / reserved flags / duplicate. */
    tlen = 0;
    w8(tail, &tlen, 0x01);
    w8(tail, &tlen, 0x00);
    w16l(tail, &tlen, 2);
    w8(tail, &tlen, 0x02);
    w8(tail, &tlen, 0x00);
    plen = hello_payload_build(payload, 1, PEER_IP, tail, tlen);
    flen = frame_build(frame, RMHS_HELLO, 0, payload, plen);
    CHECK_EQ(rm_hs_decode_hello(frame, flen, &d), RMHS_ERR_MALFORMED);

    tlen = 0;
    w8(tail, &tlen, 0x01);
    w8(tail, &tlen, 0x00);
    w16l(tail, &tlen, 1);
    w8(tail, &tlen, 0x00); /* value 0 invalid in a present TLV */
    plen = hello_payload_build(payload, 1, PEER_IP, tail, tlen);
    flen = frame_build(frame, RMHS_HELLO, 0, payload, plen);
    CHECK_EQ(rm_hs_decode_hello(frame, flen, &d), RMHS_ERR_MALFORMED);

    tlen = 0;
    w8(tail, &tlen, 0x01);
    w8(tail, &tlen, 0x00);
    w16l(tail, &tlen, 1);
    w8(tail, &tlen, 0x03); /* value 3 invalid */
    plen = hello_payload_build(payload, 1, PEER_IP, tail, tlen);
    flen = frame_build(frame, RMHS_HELLO, 0, payload, plen);
    CHECK_EQ(rm_hs_decode_hello(frame, flen, &d), RMHS_ERR_MALFORMED);

    tlen = 0;
    w8(tail, &tlen, 0x01);
    w8(tail, &tlen, 0x01); /* flags reserved != 0 on known TLV */
    w16l(tail, &tlen, 1);
    w8(tail, &tlen, 0x02);
    plen = hello_payload_build(payload, 1, PEER_IP, tail, tlen);
    flen = frame_build(frame, RMHS_HELLO, 0, payload, plen);
    CHECK_EQ(rm_hs_decode_hello(frame, flen, &d), RMHS_ERR_MALFORMED);

    tlen = 0;
    w8(tail, &tlen, 0x01);
    w8(tail, &tlen, 0x00);
    w16l(tail, &tlen, 1);
    w8(tail, &tlen, 0x02);
    w8(tail, &tlen, 0x01);
    w8(tail, &tlen, 0x00);
    w16l(tail, &tlen, 1);
    w8(tail, &tlen, 0x01);
    plen = hello_payload_build(payload, 1, PEER_IP, tail, tlen);
    flen = frame_build(frame, RMHS_HELLO, 0, payload, plen);
    CHECK_EQ(rm_hs_decode_hello(frame, flen, &d), RMHS_ERR_MALFORMED);

    /* Reserved payload byte 39 must be 0. */
    tlen = 0;
    plen = hello_payload_build(payload, 1, PEER_IP, NULL, 0);
    payload[39] = 1;
    flen = frame_build(frame, RMHS_HELLO, 0, payload, plen);
    CHECK_EQ(rm_hs_decode_hello(frame, flen, &d), RMHS_ERR_MALFORMED);
    payload[39] = 0;

    /* Payload too short: 39 bytes. */
    plen = hello_payload_build(payload, 1, PEER_IP, NULL, 0);
    flen = frame_build(frame, RMHS_HELLO, 0, payload, plen - 1);
    CHECK_EQ(rm_hs_decode_hello(frame, flen, &d), RMHS_ERR_MALFORMED);

    /* 12-byte header only (payload_len 0) is too short for HELLO. */
    flen = frame_build(frame, RMHS_HELLO, 0, NULL, 0);
    CHECK_EQ(rm_hs_decode_hello(frame, flen, &d), RMHS_ERR_MALFORMED);

    /* Common header violations reject both directions of every message. */
    plen = hello_payload_build(payload, 1, PEER_IP, NULL, 0);
    flen = frame_build(frame, RMHS_HELLO, 0, payload, plen);
    CHECK_EQ(rm_hs_decode_hello(frame, flen, &d), RMHS_ERR_OK);
    frame[0] = 'X';
    CHECK_EQ(rm_hs_decode_hello(frame, flen, &d), RMHS_ERR_MALFORMED);
    frame[0] = 'R';
    frame[4] = 2; /* unknown version */
    CHECK_EQ(rm_hs_decode_hello(frame, flen, &d), RMHS_ERR_MALFORMED);
    frame[4] = 1;
    frame[5] = 0; /* unknown type */
    CHECK_EQ(rm_hs_decode_hello(frame, flen, &d), RMHS_ERR_MALFORMED);
    frame[5] = 4;
    CHECK_EQ(rm_hs_decode_hello(frame, flen, &d), RMHS_ERR_MALFORMED);
    frame[5] = RMHS_HELLO;
    frame[7] = 0x02; /* reserved header flag bit1 */
    CHECK_EQ(rm_hs_decode_hello(frame, flen, &d), RMHS_ERR_MALFORMED);
    frame[7] = 0x00;
    frame[10] = 1; /* reserved word */
    CHECK_EQ(rm_hs_decode_hello(frame, flen, &d), RMHS_ERR_MALFORMED);
    frame[10] = 0;
    frame[8] = (uint8_t)(frame[8] - 1); /* payload_len mismatch: shorter than frame */
    CHECK_EQ(rm_hs_decode_hello(frame, flen, &d), RMHS_ERR_MALFORMED);
    frame[8] = (uint8_t)(plen + 1); /* payload_len mismatch: longer than frame */
    CHECK_EQ(rm_hs_decode_hello(frame, flen, &d), RMHS_ERR_MALFORMED);
    frame[8] = (uint8_t)plen;
    CHECK_EQ(rm_hs_decode_hello(frame, flen - 1, &d), RMHS_ERR_MALFORMED); /* truncated frame */
    frame[flen] = 0;
    CHECK_EQ(rm_hs_decode_hello(frame, flen + 1, &d), RMHS_ERR_MALFORMED); /* trailing byte */
    CHECK_EQ(rm_hs_decode_hello(NULL, flen, &d), RMHS_ERR_ARG);
    CHECK_EQ(rm_hs_decode_hello(frame, flen, NULL), RMHS_ERR_ARG);

    /* Frame/payload over the 1024 B ceiling. */
    {
        uint8_t big[RMHS_MAX_FRAME + 8];
        memset(big, 0, sizeof big);
        big[0] = 'R';
        big[1] = 'M';
        big[2] = 'H';
        big[3] = 'S';
        big[4] = 1;
        big[5] = RMHS_HELLO;
        big[8] = (uint8_t)(1013 & 0xff);
        big[9] = (uint8_t)(1013 >> 8);
        CHECK_EQ(rm_hs_header_parse(big, 1025, &(RmHsHeader){0}), RMHS_ERR_MALFORMED);
        big[8] = (uint8_t)(1012 & 0xff);
        big[9] = (uint8_t)(1012 >> 8);
        CHECK_EQ(rm_hs_header_parse(big, 1024, &(RmHsHeader){0}), RMHS_ERR_OK);
        CHECK_EQ(rm_hs_header_parse(big, 1025, &(RmHsHeader){0}), RMHS_ERR_MALFORMED);
        CHECK_EQ(rm_hs_header_parse(big, 1024, NULL), RMHS_ERR_ARG);
        CHECK_EQ(rm_hs_header_parse(NULL, 1024, &(RmHsHeader){0}), RMHS_ERR_ARG);
        CHECK_EQ(rm_hs_header_parse(big, 11, &(RmHsHeader){0}), RMHS_ERR_MALFORMED);
    }
}

/* ---- 3. QUERY wire format ------------------------------------------------------------------------ */

static void test_query_roundtrip_and_golden(void) {
    RmHsQuery q;
    RmHsQuery dq;
    uint8_t out[RMHS_MAX_FRAME];
    int n;

    /* Golden QUERY: request 0x01020304, mode join, need_resolved, v1 (no v2 flag); dep0 = keyed required map 78,
     * dep1 = unkeyed required quest 10000001. */
    memset(&q, 0, sizeof q);
    q.request_id = 0x01020304u;
    q.mode = RMHS_MODE_JOIN;
    q.flags = RMHS_QUERY_FLAG_NEED_RESOLVED;
    q.supports_v2 = false;
    q.dep_count = 2;
    q.deps[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 78, 0x0000002Au, "akumi/map/78");
    q.deps[1] = dep_make(RMHS_CAT_QUEST, RMHS_DEP_REQUIRED, 10000001u, 0, NULL);
    n = rm_hs_encode_query(out, sizeof out, &q);
    CHECK_EQ(n, 58);
    {
        static const uint8_t golden[58] = {
            /* header: type 2, flags 0, payload 46 (0x2e) */
            'R',  'M',  'H',  'S',  0x01, 0x02, 0x00, 0x00, 0x2E, 0x00, 0x00, 0x00,
            /* request_id 0x01020304 LE */
            0x04, 0x03, 0x02, 0x01,
            /* mode join(1), flags need_resolved(1), reserved u16 0 */
            0x01, 0x01, 0x00, 0x00,
            /* dep_count 2, reserved 0 */
            0x02, 0x00,
            /* dep0: cat map(3), flags required|key_resolved(5), key_len 12, id 78, ver 42, key */
            0x03, 0x05, 0x0C, 0x00, 0x4E, 0x00, 0x00, 0x00, 0x2A, 0x00, 0x00, 0x00,
            'a',  'k',  'u',  'm',  'i',  '/',  'm',  'a',  'p',  '/',  '7',  '8',
            /* dep1: cat quest(1), flags required(1), key_len 0, id 10000001 (0x00989681), ver 0 */
            0x01, 0x01, 0x00, 0x00, 0x81, 0x96, 0x98, 0x00, 0x00, 0x00, 0x00, 0x00,
        };
        CHECK_MEM(out, golden, sizeof golden);
    }
    memset(&dq, 0xAA, sizeof dq);
    CHECK_EQ(rm_hs_decode_query(out, (size_t)n, &dq), RMHS_ERR_OK);
    CHECK_EQ(dq.request_id, 0x01020304u);
    CHECK_EQ(dq.mode, RMHS_MODE_JOIN);
    CHECK_EQ(dq.flags, RMHS_QUERY_FLAG_NEED_RESOLVED);
    CHECK_EQ(dq.supports_v2, 0);
    CHECK_EQ(dq.dep_count, 2);
    CHECK_EQ(dq.deps[0].category, RMHS_CAT_MAP);
    CHECK_EQ(dq.deps[0].flags, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED);
    CHECK_EQ(dq.deps[0].id, 78);
    CHECK_EQ(dq.deps[0].version_or_hash, 0x2Au);
    CHECK_STR(dq.deps[0].key, "akumi/map/78");
    CHECK_EQ(dq.deps[1].category, RMHS_CAT_QUEST);
    CHECK_EQ(dq.deps[1].id, 10000001u);
    CHECK_EQ(dq.deps[1].key[0], 0);
    CHECK_EQ(dq.deps[1].version_or_hash, 0);

    /* Full-featured roundtrip: v2 flag, every category, all flag kinds, 128-byte key, mode midjoin, 0 deps. */
    memset(&q, 0, sizeof q);
    q.request_id = 0xDEADBEEFu;
    q.mode = RMHS_MODE_MIDJOIN;
    q.flags = 0;
    q.supports_v2 = true;
    q.dep_count = 6;
    q.deps[0] = dep_make(RMHS_CAT_QUEST, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 10000001u, 0x11111111u,
                         "quest/owner/q1");
    q.deps[1] = dep_make(RMHS_CAT_SPECIES, RMHS_DEP_KEY_RESOLVED, 0, 0x22222222u, "owner/species/s1");
    q.deps[2] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED, 78, 0, NULL);
    q.deps[3] = dep_make(RMHS_CAT_BEHAVIOR, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 0, 2, "protocol/gsp1");
    q.deps[4] = dep_make(RMHS_CAT_EQUIPMENT, RMHS_DEP_COSMETIC | RMHS_DEP_KEY_RESOLVED, 3510, 0x44444444u,
                         "anjanath-lab/equipment/armor");
    q.deps[5] = dep_make(RMHS_CAT_REWARD, RMHS_DEP_COSMETIC, 3180, 0x55555555u, NULL);
    {
        char k128[RMHS_KEY_MAX + 1];
        memset(k128, 'k', RMHS_KEY_MAX);
        k128[RMHS_KEY_MAX] = 0;
        /* 128-byte key fits in its own frame (payload = 10 + 12 + 128 = 150). */
        memset(&dq, 0, sizeof dq);
        dq = q;
        dq.dep_count = 1;
        dq.deps[0] = dep_make(RMHS_CAT_EQUIPMENT, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 0, 7, k128);
        n = rm_hs_encode_query(out, sizeof out, &dq);
        CHECK_EQ(n, 12 + 10 + 12 + 128);
        CHECK_EQ(out[9], 0); /* payload_len 150 = 0x96 */
        CHECK_EQ(out[8], 0x96);
        memset(&dq, 0, sizeof dq);
        CHECK_EQ(rm_hs_decode_query(out, (size_t)n, &dq), RMHS_ERR_OK);
        CHECK_EQ(dq.dep_count, 1);
        CHECK_EQ(strlen(dq.deps[0].key), RMHS_KEY_MAX);
    }
    n = rm_hs_encode_query(out, sizeof out, &q);
    CHECK(n > 0);
    memset(&dq, 0, sizeof dq);
    CHECK_EQ(rm_hs_decode_query(out, (size_t)n, &dq), RMHS_ERR_OK);
    CHECK_EQ(dq.request_id, 0xDEADBEEFu);
    CHECK_EQ(dq.mode, RMHS_MODE_MIDJOIN);
    CHECK_EQ(dq.supports_v2, 1);
    CHECK_EQ(dq.dep_count, 6);
    CHECK_STR(dq.deps[0].key, "quest/owner/q1");
    CHECK_EQ(dq.deps[1].id, 0);
    CHECK_STR(dq.deps[1].key, "owner/species/s1");
    CHECK_EQ(dq.deps[3].version_or_hash, 2);
    CHECK_EQ(dq.deps[4].flags, RMHS_DEP_COSMETIC | RMHS_DEP_KEY_RESOLVED);
    CHECK_EQ(dq.deps[5].category, RMHS_CAT_REWARD);

    /* Deterministic encoding: same input -> identical bytes. */
    {
        uint8_t out2[RMHS_MAX_FRAME];
        int n2 = rm_hs_encode_query(out2, sizeof out2, &q);
        CHECK_EQ(n2, n);
        CHECK_MEM(out, out2, (size_t)n);
    }

    /* 0 deps: 22-byte frame. Unknown trailing TLV is skipped (payload_len includes it). */
    memset(&q, 0, sizeof q);
    q.request_id = 9;
    q.mode = RMHS_MODE_DEPART;
    n = rm_hs_encode_query(out, sizeof out, &q);
    CHECK_EQ(n, 22);
    CHECK_EQ(rm_hs_decode_query(out, (size_t)n, &dq), RMHS_ERR_OK);
    CHECK_EQ(dq.dep_count, 0);
    {
        uint8_t raw[64];
        size_t plen;
        uint8_t payload[32];
        size_t off = 0;
        w32l(payload, &off, 9);
        w8(payload, &off, 0);
        w8(payload, &off, 0);
        w16l(payload, &off, 0);
        w8(payload, &off, 0);
        w8(payload, &off, 0);
        w8(payload, &off, 0x55); /* unknown TLV */
        w8(payload, &off, 0x01);
        w16l(payload, &off, 2);
        w8(payload, &off, 0xAA);
        w8(payload, &off, 0xBB);
        plen = off;
        {
            size_t flen = frame_build(raw, RMHS_QUERY, 0, payload, plen);
            CHECK_EQ(rm_hs_decode_query(raw, flen, &dq), RMHS_ERR_OK);
            CHECK_EQ(dq.request_id, 9);
            CHECK_EQ(dq.dep_count, 0);
            /* Truncated TLV tail (1 byte) is rejected. */
            CHECK_EQ(rm_hs_decode_query(raw, flen - 1, &dq), RMHS_ERR_MALFORMED);
            /* A non-TLV trailing byte is rejected. */
            payload[plen] = 0;
            {
                size_t flen2 = frame_build(raw, RMHS_QUERY, 0, payload, plen + 1);
                CHECK_EQ(rm_hs_decode_query(raw, flen2, &dq), RMHS_ERR_MALFORMED);
            }
        }
    }
}

static void test_query_reject(void) {
    uint8_t payload[256];
    uint8_t frame[RMHS_MAX_FRAME + 32];
    RmHsQuery dq;
    size_t off, plen, flen;

    /* Helper: start from a minimal header-only query payload (10 B). */
#define Q_BASE()                                                                                                       \
    do {                                                                                                               \
        off = 0;                                                                                                       \
        w32l(payload, &off, 7);                                                                                        \
        w8(payload, &off, 0);                                                                                          \
        w8(payload, &off, 0);                                                                                          \
        w16l(payload, &off, 0);                                                                                        \
        w8(payload, &off, 0);                                                                                          \
        w8(payload, &off, 0);                                                                                          \
    } while (0)
#define Q_DECODE(p, n)                                                                                                 \
    do {                                                                                                               \
        plen = (n);                                                                                                    \
        flen = frame_build(frame, RMHS_QUERY, 0, payload, plen);                                                       \
        check_int(__LINE__, "decode", rm_hs_decode_query(frame, flen, &dq), RMHS_ERR_MALFORMED);                       \
    } while (0)

    /* Payload shorter than the 10-byte prefix. */
    Q_BASE();
    Q_DECODE(payload, 9);

    /* mode 3, need_resolved flags with a reserved bit, reserved u16 nonzero, reserved trailing byte nonzero. */
    Q_BASE();
    payload[4] = 3;
    Q_DECODE(payload, 10);
    Q_BASE();
    payload[5] = 0x02;
    Q_DECODE(payload, 10);
    Q_BASE();
    payload[6] = 1;
    Q_DECODE(payload, 10);
    Q_BASE();
    payload[9] = 1;
    Q_DECODE(payload, 10);
    /* dep_count > 64. */
    Q_BASE();
    payload[8] = 65;
    Q_DECODE(payload, 10);
    /* dep_count 1 without item bytes. */
    Q_BASE();
    payload[8] = 1;
    Q_DECODE(payload, 10);

    /* Item-level malformed cases: base query + one 12-byte item header. */
#define Q_ONE_ITEM()                                                                                                   \
    do {                                                                                                               \
        size_t item_at = 10;                                                                                           \
        Q_BASE();                                                                                                      \
        payload[8] = 1;                                                                                                \
        w8(payload, &off, RMHS_CAT_MAP);                                                                               \
        w8(payload, &off, RMHS_DEP_REQUIRED);                                                                          \
        w16l(payload, &off, 0);                                                                                        \
        w32l(payload, &off, 78);                                                                                       \
        w32l(payload, &off, 42);                                                                                       \
        (void)item_at;                                                                                                 \
    } while (0)

    Q_ONE_ITEM();
    Q_DECODE(payload, 21); /* item header truncated (11 of 12) */

    Q_ONE_ITEM();
    payload[10] = 0; /* category 0 */
    Q_DECODE(payload, 22);
    Q_ONE_ITEM();
    payload[10] = 7; /* category 7 */
    Q_DECODE(payload, 22);
    Q_ONE_ITEM();
    payload[11] = 0x08; /* reserved dep flag */
    Q_DECODE(payload, 22);
    Q_ONE_ITEM();
    payload[11] = RMHS_DEP_REQUIRED | RMHS_DEP_COSMETIC; /* contradictory */
    Q_DECODE(payload, 22);
    Q_ONE_ITEM();
    payload[11] = RMHS_DEP_KEY_RESOLVED; /* key-resolved without a key */
    Q_DECODE(payload, 22);
    Q_ONE_ITEM();
    payload[12] = 129; /* key_len 129 > 128 */
    payload[13] = 0;
    Q_DECODE(payload, 35);

    /* key_len 1 with an invalid key byte: space, NUL, high byte. */
    {
        size_t k;
        for (k = 0; k < 3; k++) {
            Q_BASE();
            payload[8] = 1;
            w8(payload, &off, RMHS_CAT_MAP);
            w8(payload, &off, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED);
            w16l(payload, &off, 1);
            w32l(payload, &off, 78);
            w32l(payload, &off, 42);
            w8(payload, &off, k == 0 ? (uint8_t)' ' : (k == 1 ? 0x00u : 0x80u));
            Q_DECODE(payload, off);
        }
    }

    /* id 0 + no key: nothing identifies the item. */
    Q_BASE();
    payload[8] = 1;
    w8(payload, &off, RMHS_CAT_MAP);
    w8(payload, &off, RMHS_DEP_REQUIRED);
    w16l(payload, &off, 0);
    w32l(payload, &off, 0);
    w32l(payload, &off, 0);
    Q_DECODE(payload, off);

    /* Broken TLV tail: 3 bytes; TLV length beyond payload; trailing 1 byte. */
    Q_BASE();
    w8(payload, &off, 0x55);
    w8(payload, &off, 0x00);
    w8(payload, &off, 0x01);
    Q_DECODE(payload, off);

    Q_BASE();
    w8(payload, &off, 0x55);
    w8(payload, &off, 0x00);
    w16l(payload, &off, 4);
    w8(payload, &off, 0xAA);
    Q_DECODE(payload, off);

    Q_BASE();
    w8(payload, &off, 0x00);
    Q_DECODE(payload, off);

    /* Frame-level: wrong type (HELLO / ANSWER header for a QUERY decode) and non-QUERY payloads. */
    {
        RmHsHello h = hello_make(PEER_INST, PEER_IP, 0, RMHS_LAG_UNKNOWN);
        uint8_t hbuf[RMHS_MAX_FRAME];
        int hn = rm_hs_encode_hello(hbuf, sizeof hbuf, &h);
        CHECK(hn > 0);
        check_int(__LINE__, "decode", rm_hs_decode_query(hbuf, (size_t)hn, &dq), RMHS_ERR_MALFORMED);
    }
    CHECK_EQ(rm_hs_decode_query(NULL, 22, &dq), RMHS_ERR_ARG);
    CHECK_EQ(rm_hs_decode_query(frame, 22, NULL), RMHS_ERR_ARG);

#undef Q_BASE
#undef Q_DECODE
#undef Q_ONE_ITEM

    /* Encoder argument errors and bounds (single-pass, no truncation). */
    {
        RmHsQuery q;
        uint8_t out[RMHS_MAX_FRAME];
        int n;
        memset(&q, 0, sizeof q);
        q.request_id = 1;
        q.mode = RMHS_MODE_DEPART;
        CHECK_EQ(rm_hs_encode_query(NULL, sizeof out, &q), RMHS_ERR_ARG);
        CHECK_EQ(rm_hs_encode_query(out, sizeof out, NULL), RMHS_ERR_ARG);
        q.mode = 3;
        CHECK_EQ(rm_hs_encode_query(out, sizeof out, &q), RMHS_ERR_ARG);
        q.mode = 0;
        q.flags = 0x02;
        CHECK_EQ(rm_hs_encode_query(out, sizeof out, &q), RMHS_ERR_ARG);
        q.flags = 0;
        q.dep_count = 65;
        CHECK_EQ(rm_hs_encode_query(out, sizeof out, &q), RMHS_ERR_ARG);
        q.dep_count = 1;
        q.deps[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED, 78, 0, NULL);
        CHECK_EQ(rm_hs_encode_query(out, 33, &q), RMHS_ERR_BOUNDS); /* 34 needed: 12+10+12 */
        CHECK_EQ(rm_hs_encode_query(out, 34, &q), 34);
        q.deps[0].category = 0;
        CHECK_EQ(rm_hs_encode_query(out, sizeof out, &q), RMHS_ERR_ARG);
        q.deps[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_COSMETIC, 78, 0, NULL);
        CHECK_EQ(rm_hs_encode_query(out, sizeof out, &q), RMHS_ERR_ARG);
        q.deps[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_KEY_RESOLVED, 78, 0, NULL);
        CHECK_EQ(rm_hs_encode_query(out, sizeof out, &q), RMHS_ERR_ARG);
        q.deps[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED, 0, 0, NULL);
        CHECK_EQ(rm_hs_encode_query(out, sizeof out, &q), RMHS_ERR_ARG);
        q.deps[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED, 78, 0, "bad key");
        CHECK_EQ(rm_hs_encode_query(out, sizeof out, &q), RMHS_ERR_ARG);

        /* Max deps: 64 keyless items fit (payload 10 + 64*12 = 778); a 65th is rejected. */
        memset(&q, 0, sizeof q);
        q.request_id = 5;
        q.dep_count = RMHS_MAX_DEPS;
        {
            size_t i;
            for (i = 0; i < RMHS_MAX_DEPS; i++)
                q.deps[i] = dep_make((uint8_t)((i % 6) + 1), RMHS_DEP_REQUIRED, (uint32_t)(i + 1), (uint32_t)i, NULL);
        }
        n = rm_hs_encode_query(out, sizeof out, &q);
        CHECK_EQ(n, 12 + 10 + (int)RMHS_MAX_DEPS * 12);
        CHECK_EQ(out[8], (uint8_t)((778) & 0xff));
        CHECK_EQ(out[9], (uint8_t)((778) >> 8));
        {
            RmHsQuery dq2;
            CHECK_EQ(rm_hs_decode_query(out, (size_t)n, &dq2), RMHS_ERR_OK);
            CHECK_EQ(dq2.dep_count, RMHS_MAX_DEPS);
            CHECK_EQ(dq2.deps[63].id, 64);
        }
        /* Adding keys on top of 64 items exceeds 1012 B: BOUNDS, not a truncated frame. */
        {
            char k128[RMHS_KEY_MAX + 1];
            size_t j;
            memset(k128, 'q', RMHS_KEY_MAX);
            k128[RMHS_KEY_MAX] = 0;
            for (j = 0; j < RMHS_MAX_DEPS; j++)
                q.deps[j] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, (uint32_t)(j + 1), 0, k128);
            CHECK_EQ(rm_hs_encode_query(out, sizeof out, &q), RMHS_ERR_BOUNDS);
        }
    }
}

/* ---- 4. ANSWER wire format ----------------------------------------------------------------------- */

static RmHsAnswer answer_base(uint32_t request_id, uint64_t responder_instance, const uint8_t digest[16]) {
    RmHsAnswer a;
    memset(&a, 0, sizeof a);
    a.request_id = request_id;
    a.verdict = RMHS_OK;
    a.responder_instance = responder_instance;
    a.mapping_version = 7;
    memcpy(a.mapping_digest, digest, 16);
    return a;
}

static void test_answer_roundtrip_and_layout(void) {
    RmHsAnswer a;
    RmHsAnswer da;
    uint8_t out[RMHS_MAX_FRAME];
    uint8_t md[16];
    int n;
    fill_digest(md, 0x00);

    /* BLOCK answer with two results (missing keyed map, same-id-diff-content reward) + resolved_deps TLV. */
    a = answer_base(0x0A0B0C0Du, 0x0102030405060708ULL, md);
    a.verdict = RMHS_BLOCK;
    a.supports_v2 = true;
    a.result_count = 2;
    a.results[0].category = RMHS_CAT_MAP;
    a.results[0].flags = RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED;
    a.results[0].reason = RMHS_REASON_MISSING;
    a.results[0].id = 78;
    copy_str(a.results[0].key, sizeof a.results[0].key, "akumi/map/78");
    a.results[1].category = RMHS_CAT_REWARD;
    a.results[1].flags = RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED;
    a.results[1].reason = RMHS_REASON_SAME_ID_DIFF_CONTENT;
    a.results[1].id = 3180;
    a.results[1].peer_id = 3180;
    a.results[1].peer_version_or_hash = 0xBBBBu;
    copy_str(a.results[1].key, sizeof a.results[1].key, "anjanath-lab/reward/scale");
    a.reason_count = 2;
    a.reasons[0] = RMHS_REASON_MISSING;
    a.reasons[1] = RMHS_REASON_SAME_ID_DIFF_CONTENT;
    a.resolved_count = 1;
    a.resolved[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 78, 0x2Au, "akumi/map/78");

    n = rm_hs_encode_answer(out, sizeof out, &a);
    /* payload = 36 + (16+12) + (16+25) + 2 reasons + (4+1+12+12 resolved) = 136; frame = 148. */
    CHECK_EQ(n, 148);
    CHECK_EQ(out[5], RMHS_ANSWER);
    CHECK_EQ(out[6], 0x01); /* header flags: supports content format v2 */
    CHECK_EQ(out[8], 136);
    CHECK_EQ(out[9], 0);
    CHECK_MEM(out + 12, "\r\x0c\x0b\x0a", 4); /* request_id LE */
    CHECK_EQ(out[16], 2);                     /* verdict BLOCK */
    CHECK_EQ(out[17], 2);                     /* result count */
    CHECK_EQ(out[18], 2);                     /* reason count */
    CHECK_EQ(out[19], 0);                     /* reserved */
    CHECK_MEM(out + 20, "\x08\x07\x06\x05\x04\x03\x02\x01", 8); /* responder instance LE */
    CHECK_EQ(out[28], 7);                     /* mapping_version LE */
    CHECK_MEM(out + 32, md, 16);              /* mapping_digest */
    /* First result at 48: cat map(3), flags 5, reason missing(1), key_len 12, id 78, peer_id 0, peer_ver 0. */
    CHECK_EQ(out[48], 3);
    CHECK_EQ(out[49], 5);
    CHECK_EQ(out[50], 1);
    CHECK_EQ(out[51], 12);
    CHECK_EQ(out[52], 78);
    CHECK_MEM(out + 64, "akumi/map/78", 12);
    /* Second result at 76: cat reward(6), flags 5, reason same_id_diff_content(2), key_len 25, id 3180,
     * peer_id 3180, peer_ver 0xBBBB. */
    CHECK_EQ(out[76], 6);
    CHECK_EQ(out[77], 5);
    CHECK_EQ(out[78], 2);
    CHECK_EQ(out[79], 25);
    CHECK_EQ(out[80], (3180 & 0xff));
    CHECK_EQ(out[81], ((3180 >> 8) & 0xff));
    CHECK_EQ(out[82], 0);
    CHECK_EQ(out[83], 0);
    CHECK_EQ(out[84], (3180 & 0xff)); /* peer_id 3180 */
    CHECK_EQ(out[85], ((3180 >> 8) & 0xff));
    CHECK_EQ(out[88], 0xBB); /* peer_version_or_hash 0xBBBB */
    CHECK_EQ(out[89], 0xBB);
    CHECK_MEM(out + 88, "\xbb\xbb\x00\x00", 4);
    CHECK_MEM(out + 92, "anjanath-lab/reward/scale", 25);
    /* Reasons at 117..118 ascending, then resolved TLV at 119: type 2, flags 0, len 25 (1 count + 24 item). */
    CHECK_EQ(out[117], RMHS_REASON_MISSING);
    CHECK_EQ(out[118], RMHS_REASON_SAME_ID_DIFF_CONTENT);
    CHECK_EQ(out[119], RMHS_TLV_RESOLVED_DEPS);
    CHECK_EQ(out[120], 0);
    CHECK_EQ(out[121], 25); /* 1 count + 12 item header + 12 key = 25 (0x19) */
    CHECK_EQ(out[122], 0);
    CHECK_EQ(out[123], 1); /* resolved count */
    CHECK_EQ(out[124], 3); /* cat map */
    CHECK_EQ(out[125], 5);
    CHECK_MEM(out + 126, "\x0c\x00", 2);
    CHECK_EQ(out[128], 78);
    CHECK_EQ(out[131], 0);
    CHECK_MEM(out + 136, "akumi/map/78", 12);

    memset(&da, 0xAA, sizeof da);
    CHECK_EQ(rm_hs_decode_answer(out, (size_t)n, &da), RMHS_ERR_OK);
    CHECK_EQ(da.request_id, 0x0A0B0C0Du);
    CHECK_EQ(da.verdict, RMHS_BLOCK);
    CHECK_EQ(da.supports_v2, 1);
    CHECK_EQ(da.result_count, 2);
    CHECK_EQ(da.reason_count, 2);
    CHECK_U64(da.responder_instance, 0x0102030405060708ULL);
    CHECK_EQ(da.mapping_version, 7);
    CHECK_MEM(da.mapping_digest, md, 16);
    CHECK_EQ(da.results[0].category, RMHS_CAT_MAP);
    CHECK_EQ(da.results[0].flags, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED);
    CHECK_EQ(da.results[0].reason, RMHS_REASON_MISSING);
    CHECK_EQ(da.results[0].id, 78);
    CHECK_EQ(da.results[0].peer_id, 0);
    CHECK_EQ(da.results[0].peer_version_or_hash, 0);
    CHECK_STR(da.results[0].key, "akumi/map/78");
    CHECK_EQ(da.results[1].category, RMHS_CAT_REWARD);
    CHECK_EQ(da.results[1].reason, RMHS_REASON_SAME_ID_DIFF_CONTENT);
    CHECK_EQ(da.results[1].id, 3180);
    CHECK_EQ(da.results[1].peer_id, 3180);
    CHECK_EQ(da.results[1].peer_version_or_hash, 0xBBBBu);
    CHECK_STR(da.results[1].key, "anjanath-lab/reward/scale");
    CHECK_EQ(da.reasons[0], RMHS_REASON_MISSING);
    CHECK_EQ(da.reasons[1], RMHS_REASON_SAME_ID_DIFF_CONTENT);
    CHECK_EQ(da.resolved_count, 1);
    CHECK_STR(da.resolved[0].key, "akumi/map/78");
    CHECK_EQ(da.resolved[0].id, 78);
    CHECK_EQ(da.resolved[0].version_or_hash, 0x2Au);

    /* Empty answer: 48-byte frame. */
    memset(&a, 0, sizeof a);
    a = answer_base(1, PEER_INST, md);
    n = rm_hs_encode_answer(out, sizeof out, &a);
    CHECK_EQ(n, 48);
    memset(&da, 0xAA, sizeof da);
    CHECK_EQ(rm_hs_decode_answer(out, (size_t)n, &da), RMHS_ERR_OK);
    CHECK_EQ(da.request_id, 1);
    CHECK_EQ(da.verdict, RMHS_OK);
    CHECK_EQ(da.supports_v2, 0);
    CHECK_EQ(da.result_count, 0);
    CHECK_EQ(da.reason_count, 0);
    CHECK_EQ(da.resolved_count, 0);

    /* Encoder canonicalises reasons: unsorted + duplicate input becomes unique ascending on the wire. */
    a.reason_count = 3;
    a.reasons[0] = RMHS_REASON_ADVISORY;
    a.reasons[1] = RMHS_REASON_MISSING;
    a.reasons[2] = RMHS_REASON_ADVISORY;
    n = rm_hs_encode_answer(out, sizeof out, &a);
    CHECK_EQ(n, 48 + 2);
    CHECK_EQ(out[12 + 6], 2); /* wire reason_count */
    CHECK_MEM(out + 48, "\x01\x08", 2);
    CHECK_EQ(rm_hs_decode_answer(out, (size_t)n, &da), RMHS_ERR_OK);
    CHECK_EQ(da.reason_count, 2);
    CHECK_EQ(da.reasons[0], RMHS_REASON_MISSING);
    CHECK_EQ(da.reasons[1], RMHS_REASON_ADVISORY);
    {
        uint8_t out2[RMHS_MAX_FRAME];
        int n2 = rm_hs_encode_answer(out2, sizeof out2, &a);
        CHECK_EQ(n2, n);
        CHECK_MEM(out, out2, (size_t)n);
    }

    /* Max sizes: 61 keyless results fill payload 36 + 61*16 = 1012 exactly (frame 1024); 62 is BOUNDS. */
    memset(&a, 0, sizeof a);
    a = answer_base(77, PEER_INST, md);
    a.verdict = RMHS_DEGRADE;
    a.result_count = 61;
    {
        int i;
        for (i = 0; i < 64; i++) {
            a.results[i].category = RMHS_CAT_QUEST;
            a.results[i].flags = RMHS_DEP_REQUIRED;
            a.results[i].reason = RMHS_REASON_ADVISORY;
            a.results[i].id = (uint32_t)(i + 1);
        }
    }
    n = rm_hs_encode_answer(out, sizeof out, &a);
    CHECK_EQ(n, 1024);
    CHECK_EQ(out[8], 1012 & 0xff);
    CHECK_EQ(out[9], 1012 >> 8);
    memset(&da, 0, sizeof da);
    CHECK_EQ(rm_hs_decode_answer(out, (size_t)n, &da), RMHS_ERR_OK);
    CHECK_EQ(da.result_count, 61);
    CHECK_EQ(da.results[60].id, 61);
    a.result_count = 62;
    CHECK_EQ(rm_hs_encode_answer(out, sizeof out, &a), RMHS_ERR_BOUNDS);
    a.result_count = 64;
    CHECK_EQ(rm_hs_encode_answer(out, sizeof out, &a), RMHS_ERR_BOUNDS); /* 64 fits the count limit, not 1012 B */
    a.result_count = 61;
    /* 61 results + 2 reason bytes no longer fit. */
    a.result_count = 61;
    a.reason_count = 2;
    a.reasons[0] = RMHS_REASON_MISSING;
    a.reasons[1] = RMHS_REASON_ADVISORY;
    CHECK_EQ(rm_hs_encode_answer(out, sizeof out, &a), RMHS_ERR_BOUNDS);

    /* Max resolved deps: 64 keyless items in the RESOLVED_DEPS TLV fit alongside 0 results. */
    memset(&a, 0, sizeof a);
    a = answer_base(78, PEER_INST, md);
    a.resolved_count = 64;
    {
        int i;
        for (i = 0; i < 64; i++)
            a.resolved[i] = dep_make((uint8_t)((i % 6) + 1), RMHS_DEP_REQUIRED, (uint32_t)(i + 1), (uint32_t)i, NULL);
    }
    n = rm_hs_encode_answer(out, sizeof out, &a);
    CHECK_EQ(n, 12 + 36 + 4 + 1 + 64 * 12);
    memset(&da, 0, sizeof da);
    CHECK_EQ(rm_hs_decode_answer(out, (size_t)n, &da), RMHS_ERR_OK);
    CHECK_EQ(da.resolved_count, 64);
    CHECK_EQ(da.resolved[63].id, 64);
}

static void test_answer_reject(void) {
    uint8_t payload[1200];
    uint8_t frame[RMHS_MAX_FRAME + 32];
    RmHsAnswer da;
    size_t off, plen, flen;

#define A_BASE()                                                                                                       \
    do {                                                                                                               \
        off = 0;                                                                                                       \
        w32l(payload, &off, 7);                                                                                        \
        w8(payload, &off, RMHS_OK);                                                                                    \
        w8(payload, &off, 0);                                                                                          \
        w8(payload, &off, 0);                                                                                          \
        w8(payload, &off, 0);                                                                                          \
        w64l(payload, &off, PEER_INST);                                                                                \
        w32l(payload, &off, 7);                                                                                        \
        wbytes(payload, &off, "\x00\x01\x02\x03\x04\x05\x06\x07\x08\x09\x0a\x0b\x0c\x0d\x0e\x0f", 16);                \
    } while (0)
#define A_DECODE()                                                                                                     \
    do {                                                                                                               \
        plen = off;                                                                                                    \
        flen = frame_build(frame, RMHS_ANSWER, 0, payload, plen);                                                      \
        check_int(__LINE__, "decode", rm_hs_decode_answer(frame, flen, &da), RMHS_ERR_MALFORMED);                      \
    } while (0)

    /* Payload shorter than the 36-byte prefix. */
    A_BASE();
    plen = off - 1;
    flen = frame_build(frame, RMHS_ANSWER, 0, payload, plen);
    CHECK_EQ(rm_hs_decode_answer(frame, flen, &da), RMHS_ERR_MALFORMED);

    /* verdict 3; reserved byte at payload offset 7 nonzero; result_count 65; reason_count 9. */
    A_BASE();
    payload[4] = 3;
    A_DECODE();
    A_BASE();
    payload[7] = 1;
    A_DECODE();
    A_BASE();
    payload[5] = 65;
    A_DECODE();
    A_BASE();
    payload[6] = 9;
    A_DECODE();

    /* Result item malformed cases: payload_off 36 + one 16-byte header. */
#define A_ONE_RESULT()                                                                                                 \
    do {                                                                                                               \
        A_BASE();                                                                                                      \
        payload[5] = 1;                                                                                                \
        w8(payload, &off, RMHS_CAT_MAP);                                                                               \
        w8(payload, &off, RMHS_DEP_REQUIRED);                                                                          \
        w8(payload, &off, RMHS_REASON_NONE);                                                                           \
        w8(payload, &off, 0);                                                                                          \
        w32l(payload, &off, 78);                                                                                       \
        w32l(payload, &off, 0);                                                                                        \
        w32l(payload, &off, 0);                                                                                        \
    } while (0)

    A_ONE_RESULT();
    plen = off - 1;
    flen = frame_build(frame, RMHS_ANSWER, 0, payload, plen);
    CHECK_EQ(rm_hs_decode_answer(frame, flen, &da), RMHS_ERR_MALFORMED);

    A_ONE_RESULT();
    payload[36] = 0;
    A_DECODE();
    A_ONE_RESULT();
    payload[37] = 0x08;
    A_DECODE();
    A_ONE_RESULT();
    payload[37] = RMHS_DEP_REQUIRED | RMHS_DEP_COSMETIC;
    A_DECODE();
    A_ONE_RESULT();
    payload[38] = 9;
    A_DECODE();
    A_ONE_RESULT();
    payload[39] = 129;
    A_DECODE();
    A_ONE_RESULT();
    payload[36 + 4] = 0; /* id 0 and no key */
    payload[36 + 5] = 0;
    payload[36 + 6] = 0;
    payload[36 + 7] = 0;
    A_DECODE();

    /* key_len 1 with invalid key byte. */
    {
        A_BASE();
        payload[5] = 1;
        w8(payload, &off, RMHS_CAT_MAP);
        w8(payload, &off, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED);
        w8(payload, &off, RMHS_REASON_MISSING);
        w8(payload, &off, 1);
        w32l(payload, &off, 78);
        w32l(payload, &off, 0);
        w32l(payload, &off, 0);
        w8(payload, &off, 0x20); /* space */
        A_DECODE();
    }

    /* Reasons: bad value 0/9, unsorted, duplicate, count beyond payload. */
    A_BASE();
    payload[6] = 1;
    w8(payload, &off, 0);
    A_DECODE();
    A_BASE();
    payload[6] = 1;
    w8(payload, &off, 9);
    A_DECODE();
    A_BASE();
    payload[6] = 2;
    w8(payload, &off, RMHS_REASON_SAME_ID_DIFF_CONTENT);
    w8(payload, &off, RMHS_REASON_MISSING);
    A_DECODE();
    A_BASE();
    payload[6] = 2;
    w8(payload, &off, RMHS_REASON_MISSING);
    w8(payload, &off, RMHS_REASON_MISSING);
    A_DECODE();
    A_BASE();
    payload[6] = 2;
    w8(payload, &off, RMHS_REASON_MISSING);
    A_DECODE(); /* second reason byte missing */

    /* RESOLVED_DEPS TLV errors. */
    A_BASE();
    w8(payload, &off, RMHS_TLV_RESOLVED_DEPS); /* type 2 */
    w8(payload, &off, 0x01);                   /* flags reserved nonzero */
    w16l(payload, &off, 1);
    w8(payload, &off, 0);
    A_DECODE();

    A_BASE();
    w8(payload, &off, RMHS_TLV_RESOLVED_DEPS);
    w8(payload, &off, 0);
    w16l(payload, &off, 0); /* len 0: no count byte */
    A_DECODE();

    A_BASE();
    w8(payload, &off, RMHS_TLV_RESOLVED_DEPS);
    w8(payload, &off, 0);
    w16l(payload, &off, 1);
    w8(payload, &off, 65); /* count > 64 */
    A_DECODE();

    A_BASE();
    w8(payload, &off, RMHS_TLV_RESOLVED_DEPS);
    w8(payload, &off, 0);
    w16l(payload, &off, 5);
    w8(payload, &off, 1); /* count 1, but no item bytes */
    A_DECODE();

    /* TLV len includes an extra byte after the single 12-byte item. */
    A_BASE();
    w8(payload, &off, RMHS_TLV_RESOLVED_DEPS);
    w8(payload, &off, 0);
    w16l(payload, &off, 1 + 12 + 1);
    w8(payload, &off, 1);
    w8(payload, &off, RMHS_CAT_MAP);
    w8(payload, &off, RMHS_DEP_REQUIRED);
    w16l(payload, &off, 0);
    w32l(payload, &off, 78);
    w32l(payload, &off, 42);
    w8(payload, &off, 0xAA);
    A_DECODE();

    /* Duplicate RESOLVED_DEPS TLVs. */
    A_BASE();
    {
        size_t k;
        for (k = 0; k < 2; k++) {
            w8(payload, &off, RMHS_TLV_RESOLVED_DEPS);
            w8(payload, &off, 0);
            w16l(payload, &off, 1);
            w8(payload, &off, 0);
        }
    }
    A_DECODE();

    /* Unknown TLVs are skipped: 0x55 and LAG_COMP (type 1 is unknown in ANSWER), even with nonzero flags. */
    A_BASE();
    w8(payload, &off, 0x55);
    w8(payload, &off, 0x07);
    w16l(payload, &off, 2);
    w8(payload, &off, 0xAA);
    w8(payload, &off, 0xBB);
    w8(payload, &off, RMHS_TLV_LAG_COMP);
    w8(payload, &off, 0x00);
    w16l(payload, &off, 1);
    w8(payload, &off, 0x02);
    plen = off;
    flen = frame_build(frame, RMHS_ANSWER, 0, payload, plen);
    CHECK_EQ(rm_hs_decode_answer(frame, flen, &da), RMHS_ERR_OK);
    CHECK_EQ(da.resolved_count, 0);

    /* Broken TLV tail (2 bytes). */
    A_BASE();
    w8(payload, &off, 0x55);
    w8(payload, &off, 0x00);
    A_DECODE();

    /* Frame/type: ANSWER decoder rejects a QUERY frame; NULL args. */
    {
        RmHsQuery q;
        uint8_t qb[RMHS_MAX_FRAME];
        int qn;
        memset(&q, 0, sizeof q);
        q.request_id = 1;
        qn = rm_hs_encode_query(qb, sizeof qb, &q);
        CHECK(qn > 0);
        check_int(__LINE__, "decode", rm_hs_decode_answer(qb, (size_t)qn, &da), RMHS_ERR_MALFORMED);
    }
    CHECK_EQ(rm_hs_decode_answer(NULL, 48, &da), RMHS_ERR_ARG);
    CHECK_EQ(rm_hs_decode_answer(frame, 48, NULL), RMHS_ERR_ARG);

#undef A_BASE
#undef A_DECODE
#undef A_ONE_RESULT

    /* Encoder argument/bounds errors. */
    {
        RmHsAnswer a;
        uint8_t out[RMHS_MAX_FRAME];
        uint8_t md[16];
        fill_digest(md, 0x30);
        memset(&a, 0, sizeof a);
        a = answer_base(1, PEER_INST, md);
        CHECK_EQ(rm_hs_encode_answer(NULL, sizeof out, &a), RMHS_ERR_ARG);
        CHECK_EQ(rm_hs_encode_answer(out, sizeof out, NULL), RMHS_ERR_ARG);
        a.verdict = 3;
        CHECK_EQ(rm_hs_encode_answer(out, sizeof out, &a), RMHS_ERR_ARG);
        a.verdict = RMHS_OK;
        a.result_count = 65;
        CHECK_EQ(rm_hs_encode_answer(out, sizeof out, &a), RMHS_ERR_ARG);
        a.result_count = 0;
        a.resolved_count = 65;
        CHECK_EQ(rm_hs_encode_answer(out, sizeof out, &a), RMHS_ERR_ARG);
        a.resolved_count = 0;
        a.reason_count = 9;
        CHECK_EQ(rm_hs_encode_answer(out, sizeof out, &a), RMHS_ERR_ARG);
        a.reason_count = 1;
        a.reasons[0] = 0;
        CHECK_EQ(rm_hs_encode_answer(out, sizeof out, &a), RMHS_ERR_ARG);
        a.reasons[0] = 9;
        CHECK_EQ(rm_hs_encode_answer(out, sizeof out, &a), RMHS_ERR_ARG);
        a.reason_count = 0;
        /* cap: 48 needed for an empty answer. */
        CHECK_EQ(rm_hs_encode_answer(out, 47, &a), RMHS_ERR_BOUNDS);
        CHECK_EQ(rm_hs_encode_answer(out, 48, &a), 48);
        /* Wrong result fields. */
        a.result_count = 1;
        a.results[0].category = RMHS_CAT_MAP;
        a.results[0].flags = RMHS_DEP_REQUIRED;
        a.results[0].reason = RMHS_REASON_NONE;
        a.results[0].id = 78;
        a.results[0].peer_id = 0;
        a.results[0].peer_version_or_hash = 0;
        a.results[0].key[0] = 0;
        CHECK_EQ(rm_hs_encode_answer(out, sizeof out, &a), 48 + 16);
        a.results[0].category = 0;
        CHECK_EQ(rm_hs_encode_answer(out, sizeof out, &a), RMHS_ERR_ARG);
        a.results[0].category = RMHS_CAT_MAP;
        a.results[0].flags = 0x08;
        CHECK_EQ(rm_hs_encode_answer(out, sizeof out, &a), RMHS_ERR_ARG);
        a.results[0].flags = RMHS_DEP_REQUIRED;
        a.results[0].reason = 9;
        CHECK_EQ(rm_hs_encode_answer(out, sizeof out, &a), RMHS_ERR_ARG);
        a.results[0].reason = RMHS_REASON_NONE;
        a.results[0].id = 0;
        CHECK_EQ(rm_hs_encode_answer(out, sizeof out, &a), RMHS_ERR_ARG);
        /* 128-byte key in a result: 36 + 16 + 128 = 180. */
        a.results[0].id = 78;
        a.results[0].flags = RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED;
        memset(a.results[0].key, 'z', RMHS_KEY_MAX);
        a.results[0].key[RMHS_KEY_MAX] = 0;
        CHECK_EQ(rm_hs_encode_answer(out, sizeof out, &a), 192);
    }
}

/* ---- 5. deps/format digest ----------------------------------------------------------------------- */

static void test_deps_digest(void) {
    RmHsDep d1[3];
    RmHsDep d2[3];
    RmHsFormatReq f = fmt_v1();
    RmHsFormatReq f2 = fmt_v1();
    uint8_t a[16], b[16], c[16];

    memset(d1, 0, sizeof d1);
    d1[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 78, 0x2Au, "akumi/map/78");
    d1[1] = dep_make(RMHS_CAT_QUEST, RMHS_DEP_REQUIRED, 10000001u, 0, NULL);
    d1[2] = dep_make(RMHS_CAT_BEHAVIOR, RMHS_DEP_COSMETIC | RMHS_DEP_KEY_RESOLVED, 0, 2, "protocol/gsp1");

    rm_hs_deps_digest(d1, 3, &f, a);
    rm_hs_deps_digest(d1, 3, &f, b);
    CHECK_MEM(a, b, 16);
    CHECK_MEM(a, b, 16);

    /* Format change changes the digest (verdict depends on F). */
    f2.content_v2 = true;
    rm_hs_deps_digest(d1, 3, &f2, c);
    CHECK(memcmp(a, c, 16) != 0);
    /* NULL format == v1-only format. */
    rm_hs_deps_digest(d1, 3, NULL, c);
    CHECK_MEM(a, c, 16);

    /* Any field change changes the digest. */
    memcpy(d2, d1, sizeof d2);
    rm_hs_deps_digest(d2, 3, &f, c);
    CHECK_MEM(a, c, 16);
    d2[0].id = 79;
    rm_hs_deps_digest(d2, 3, &f, c);
    CHECK(memcmp(a, c, 16) != 0);
    memcpy(d2, d1, sizeof d2);
    d2[0].version_or_hash = 0x2Bu;
    rm_hs_deps_digest(d2, 3, &f, c);
    CHECK(memcmp(a, c, 16) != 0);
    memcpy(d2, d1, sizeof d2);
    d2[0].key[5] = 'X';
    rm_hs_deps_digest(d2, 3, &f, c);
    CHECK(memcmp(a, c, 16) != 0);
    memcpy(d2, d1, sizeof d2);
    d2[0].flags = RMHS_DEP_REQUIRED;
    rm_hs_deps_digest(d2, 3, &f, c);
    CHECK(memcmp(a, c, 16) != 0);
    memcpy(d2, d1, sizeof d2);
    d2[0].category = RMHS_CAT_QUEST;
    rm_hs_deps_digest(d2, 3, &f, c);
    CHECK(memcmp(a, c, 16) != 0);
    /* Order matters, count matters. */
    memcpy(d2, d1, sizeof d2);
    {
        RmHsDep tmp = d2[0];
        d2[0] = d2[1];
        d2[1] = tmp;
    }
    rm_hs_deps_digest(d2, 3, &f, c);
    CHECK(memcmp(a, c, 16) != 0);
    rm_hs_deps_digest(d1, 2, &f, c);
    CHECK(memcmp(a, c, 16) != 0);

    /* Empty dep set + v1: deterministic 16 bytes; not all zero. */
    rm_hs_deps_digest(NULL, 0, &f, a);
    rm_hs_deps_digest(NULL, 0, &f, b);
    CHECK_MEM(a, b, 16);
    {
        static const uint8_t zero[16] = {0};
        CHECK(memcmp(a, zero, 16) != 0);
    }
    /* NULL output is a safe no-op. */
    rm_hs_deps_digest(d1, 3, &f, NULL);
}

/* ---- 6. offline evaluation: legacy / switch (T1, T2, T3, T16) ----------------------------------- */

static void test_eval_legacy_and_switch(void) {
    RmHsDep deps[2];
    RmHsFormatReq f1 = fmt_v1();
    RmHsFormatReq f2 = fmt_v2();
    RmHsFormatReq f;
    RmHsEvalOptions o;
    RmHsPeerInput peer;
    RmHsPeerEval ev;
    RmHsAggregate agg;
    RmHsHello h1 = hello_make(PEER_INST, PEER_IP, 0, RMHS_LAG_UNKNOWN);
    FakePeer fp;
    char sum[256];
    int i;

    memset(deps, 0, sizeof deps);
    deps[0] = dep_make(RMHS_CAT_QUEST, RMHS_DEP_REQUIRED, 100, 0, NULL);
    deps[1] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 78, 0x2Au, "akumi/map/78");
    fake_init(&fp);

    /* Options default. */
    rm_hs_eval_options_init(&o);
    CHECK_EQ(o.enabled, 1);
    CHECK_EQ(o.local_lag_comp, 1);
    CHECK_EQ(o.hit_settlement, 0);
    CHECK_EQ(o.local_mapping_known, 0);

    /* T1 offline / old+old: no peers -> OK, no reasons, no packets/waits. */
    memset(&agg, 0xAA, sizeof agg);
    CHECK_EQ(rm_hs_eval_peers(deps, 2, &f1, &o, NULL, 0, &agg), RMHS_ERR_OK);
    CHECK_EQ(agg.verdict, RMHS_OK);
    CHECK_EQ(agg.peer_count, 0);
    CHECK_EQ(agg.reason_count, 0);
    CHECK_EQ(rm_hs_format_aggregate_summary(&agg, sum, sizeof sum), (int)strlen("verdict=OK peers=0"));
    CHECK_STR(sum, "verdict=OK peers=0");
    /* Even a v2-only task is fine offline: no peer to send v2 to. */
    CHECK_EQ(rm_hs_eval_peers(deps, 2, &f2, &o, NULL, 0, &agg), RMHS_ERR_OK);
    CHECK_EQ(agg.verdict, RMHS_OK);
    CHECK_EQ(agg.reason_count, 0);

    /* T2 old peer + new game, v1 task: legacy allowed with an advisory, lookup not consulted. */
    peer = peer_legacy();
    peer.lookup = fake_lookup;
    peer.lookup_ctx = &fp;
    CHECK_EQ(rm_hs_eval_peer(deps, 2, &f1, &o, &peer, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reason_count, 1);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_ADVISORY);
    CHECK_EQ(ev.result_count, 2);
    CHECK_EQ(ev.results[0].reason, RMHS_REASON_ADVISORY);
    CHECK_EQ(ev.results[1].reason, RMHS_REASON_ADVISORY);
    CHECK_EQ(ev.results[0].peer_id, 0);
    CHECK_EQ(ev.results[0].peer_version_or_hash, 0);
    CHECK_EQ(fp.lookups, 0);
    CHECK_EQ(rm_hs_format_peer_summary(&ev, sum, sizeof sum), (int)strlen("verdict=OK advisory=quest:100,map:akumi/map/78"));
    CHECK_STR(sum, "verdict=OK advisory=quest:100,map:akumi/map/78");

    /* fmt == NULL means v1; opts == NULL means defaults. */
    CHECK_EQ(rm_hs_eval_peer(deps, 2, NULL, NULL, &peer, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_ADVISORY);

    /* Current v1 format requirements (WID2 / save V3 / 8-bit icons) do NOT make a legacy peer a v2 task. */
    memset(&f, 0, sizeof f);
    f.wid_min = 2;
    f.save_min = 3;
    f.icon_min = 8;
    CHECK(!rm_hs_format_needs_v2(&f));
    CHECK_EQ(rm_hs_eval_peer(deps, 2, &f, &o, &peer, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_ADVISORY);
    CHECK_EQ(fp.lookups, 0);

    /* T3 old peer + a task that needs v2 -> BLOCK(NO_HANDSHAKE); never allow v2 towards a legacy peer. */
    CHECK_EQ(rm_hs_eval_peer(deps, 2, &f2, &o, &peer, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_BLOCK);
    CHECK_EQ(ev.reason_count, 1);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_NO_HANDSHAKE);
    CHECK_EQ(ev.results[0].reason, RMHS_REASON_NO_HANDSHAKE);
    CHECK_EQ(ev.results[1].reason, RMHS_REASON_NO_HANDSHAKE);
    CHECK_EQ(fp.lookups, 0);
    CHECK_EQ(rm_hs_format_peer_summary(&ev, sum, sizeof sum), (int)strlen("verdict=BLOCK no_handshake=quest:100,map:akumi/map/78"));
    CHECK_STR(sum, "verdict=BLOCK no_handshake=quest:100,map:akumi/map/78");
    /* Each individual v2 requirement is enough to block a legacy peer. */
    for (i = 0; i < 4; i++) {
        memset(&f, 0, sizeof f);
        if (i == 0)
            f.content_v2 = true;
        else if (i == 1)
            f.wid_min = 3;
        else if (i == 2)
            f.save_min = 4;
        else
            f.icon_min = 16;
        CHECK_EQ(rm_hs_eval_peer(deps, 2, &f, &o, &peer, &ev), RMHS_ERR_OK);
        CHECK_EQ(ev.verdict, RMHS_BLOCK);
        CHECK_EQ(ev.reasons[0], RMHS_REASON_NO_HANDSHAKE);
        CHECK_EQ(fp.lookups, 0);
    }

    /* T16 rollback switch: enabled=false behaves like no handshake even when a HELLO is supplied. */
    fake_add(&fp, RMHS_CAT_MAP, 78, 0x2Au, "akumi/map/78", "akumi");
    peer = peer_with_hello(&h1, &fp);
    o.enabled = false;
    CHECK_EQ(rm_hs_eval_peer(deps, 2, &f1, &o, &peer, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_ADVISORY);
    CHECK_EQ(fp.lookups, 0);
    CHECK_EQ(rm_hs_eval_peer(deps, 2, &f2, &o, &peer, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_BLOCK);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_NO_HANDSHAKE);
    CHECK_EQ(fp.lookups, 0);
    /* Even nice keyed matches are not consulted with the switch off. */
    {
        RmHsDep kd[1];
        kd[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 78, 0x2Au, "akumi/map/78");
        CHECK_EQ(rm_hs_eval_peer(kd, 1, &f1, &o, &peer, &ev), RMHS_ERR_OK);
        CHECK_EQ(ev.verdict, RMHS_OK);
        CHECK_EQ(ev.results[0].reason, RMHS_REASON_ADVISORY);
        CHECK_EQ(fp.lookups, 0);
    }
    /* Switch off + aggregate across a legacy and a HELLO peer: both treated legacy. */
    {
        RmHsPeerInput two[2];
        RmHsEvalOptions o2;
        two[0] = peer_legacy();
        two[1] = peer_with_hello(&h1, &fp);
        rm_hs_eval_options_init(&o2);
        o2.enabled = false;
        CHECK_EQ(rm_hs_eval_peers(deps, 2, &f1, &o2, two, 2, &agg), RMHS_ERR_OK);
        CHECK_EQ(agg.verdict, RMHS_OK);
        CHECK_EQ(agg.peer_count, 2);
        CHECK_EQ(agg.reason_count, 1);
        CHECK_EQ(agg.reasons[0], RMHS_REASON_ADVISORY);
        CHECK_EQ(rm_hs_eval_peers(deps, 2, &f2, &o2, two, 2, &agg), RMHS_ERR_OK);
        CHECK_EQ(agg.verdict, RMHS_BLOCK);
        CHECK_EQ(agg.reasons[0], RMHS_REASON_NO_HANDSHAKE);
        CHECK_EQ(fp.lookups, 0);
    }
}

/* ---- 7. offline evaluation: format gate (T4, T5, T6) -------------------------------------------- */

static void test_eval_format_gate(void) {
    RmHsDep map_dep[1];
    RmHsFormatReq f1 = fmt_v1();
    RmHsFormatReq f2 = fmt_v2();
    RmHsFormatReq f;
    RmHsEvalOptions o;
    RmHsPeerEval ev;
    RmHsAggregate agg;
    RmHsHello h1 = hello_make(PEER_INST, PEER_IP, 0, RMHS_LAG_UNKNOWN);
    RmHsHello h2 = hello_make(PEER_INST, PEER_IP, 1, RMHS_LAG_UNKNOWN);
    RmHsHello hm;
    RmHsPeerInput peers[2];
    FakePeer fp;
    char sum[256];

    map_dep[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 78, 0x2Au, "akumi/map/78");
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_MAP, 78, 0x2Au, "akumi/map/78", "akumi");
    rm_hs_eval_options_init(&o);

    /* T4 new+new, v1 task: OK, no reasons. */
    {
        RmHsPeerInput p = peer_with_hello(&h1, &fp);
        CHECK_EQ(rm_hs_eval_peer(map_dep, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
        CHECK_EQ(ev.verdict, RMHS_OK);
        CHECK_EQ(ev.reason_count, 0);
        CHECK_EQ(ev.results[0].reason, RMHS_REASON_NONE);
        CHECK_EQ(ev.results[0].peer_id, 78);
        CHECK_EQ(ev.results[0].peer_version_or_hash, 0x2Au);
        CHECK_EQ(fp.lookups, 1);
        CHECK_EQ(rm_hs_format_peer_summary(&ev, sum, sizeof sum), (int)strlen("verdict=OK"));
        CHECK_STR(sum, "verdict=OK");
    }

    /* T5 new+new, both support v2, task needs v2: OK. */
    {
        RmHsPeerInput p = peer_with_hello(&h2, &fp);
        CHECK_EQ(rm_hs_eval_peer(map_dep, 1, &f2, &o, &p, &ev), RMHS_ERR_OK);
        CHECK_EQ(ev.verdict, RMHS_OK);
        CHECK_EQ(ev.reason_count, 0);
        CHECK_EQ(fp.lookups, 2);
        peers[0] = p;
        peers[1] = p;
        CHECK_EQ(rm_hs_eval_peers(map_dep, 1, &f2, &o, peers, 2, &agg), RMHS_ERR_OK);
        CHECK_EQ(agg.verdict, RMHS_OK);
        CHECK_EQ(agg.peer_count, 2);
        CHECK_EQ(agg.reason_count, 0);
        CHECK_EQ(rm_hs_format_aggregate_summary(&agg, sum, sizeof sum), (int)strlen("verdict=OK peers=2"));
        CHECK_STR(sum, "verdict=OK peers=2");
    }

    /* T6 new+new, only one side supports v2: BLOCK(FORMAT_UNSUPPORTED); lookup never consulted. */
    {
        RmHsPeerInput p = peer_with_hello(&h1, &fp);
        int before = fp.lookups;
        CHECK_EQ(rm_hs_eval_peer(map_dep, 1, &f2, &o, &p, &ev), RMHS_ERR_OK);
        CHECK_EQ(ev.verdict, RMHS_BLOCK);
        CHECK_EQ(ev.reason_count, 1);
        CHECK_EQ(ev.reasons[0], RMHS_REASON_FORMAT_UNSUPPORTED);
        CHECK_EQ(ev.results[0].reason, RMHS_REASON_FORMAT_UNSUPPORTED);
        CHECK_EQ(ev.results[0].peer_id, 0);
        CHECK_EQ(ev.results[0].peer_version_or_hash, 0);
        CHECK_EQ(fp.lookups, before);
        CHECK_EQ(rm_hs_format_peer_summary(&ev, sum, sizeof sum), (int)strlen("verdict=BLOCK format_unsupported=map:akumi/map/78"));
        CHECK_STR(sum, "verdict=BLOCK format_unsupported=map:akumi/map/78");
    }
    /* Contradictory HELLO signals: header flag without content_fmt>=2 (and vice versa) never allow v2. */
    {
        RmHsPeerInput p;
        hm = h2;
        hm.supports_v2 = false;
        p = peer_with_hello(&hm, &fp);
        CHECK_EQ(rm_hs_eval_peer(map_dep, 1, &f2, &o, &p, &ev), RMHS_ERR_OK);
        CHECK_EQ(ev.verdict, RMHS_BLOCK);
        CHECK_EQ(ev.reasons[0], RMHS_REASON_FORMAT_UNSUPPORTED);
        hm = h2;
        hm.content_fmt = 1;
        p = peer_with_hello(&hm, &fp);
        CHECK_EQ(rm_hs_eval_peer(map_dep, 1, &f2, &o, &p, &ev), RMHS_ERR_OK);
        CHECK_EQ(ev.verdict, RMHS_BLOCK);
        CHECK_EQ(ev.reasons[0], RMHS_REASON_FORMAT_UNSUPPORTED);
        /* content_fmt=2 + flag set but only content v2 required: passes. */
        hm = h2;
        hm.wid_ver = 2;
        hm.save_ver = 3;
        hm.icon_bits = 8;
        p = peer_with_hello(&hm, &fp);
        memset(&f, 0, sizeof f);
        f.content_v2 = true;
        CHECK_EQ(rm_hs_eval_peer(map_dep, 1, &f, &o, &p, &ev), RMHS_ERR_OK);
        CHECK_EQ(ev.verdict, RMHS_OK);
    }

    /* Per-field gates: wid/wid3, save/4, icon/16 (all maxed in h2; v1 maxima in h1). */
    {
        RmHsPeerInput p1 = peer_with_hello(&h1, &fp);
        RmHsPeerInput p2 = peer_with_hello(&h2, &fp);
        memset(&f, 0, sizeof f);
        f.wid_min = 3;
        CHECK_EQ(rm_hs_eval_peer(map_dep, 1, &f, &o, &p1, &ev), RMHS_ERR_OK);
        CHECK_EQ(ev.verdict, RMHS_BLOCK);
        CHECK_EQ(ev.reasons[0], RMHS_REASON_FORMAT_UNSUPPORTED);
        CHECK_EQ(rm_hs_eval_peer(map_dep, 1, &f, &o, &p2, &ev), RMHS_ERR_OK);
        CHECK_EQ(ev.verdict, RMHS_OK);

        memset(&f, 0, sizeof f);
        f.save_min = 4;
        CHECK_EQ(rm_hs_eval_peer(map_dep, 1, &f, &o, &p1, &ev), RMHS_ERR_OK);
        CHECK_EQ(ev.verdict, RMHS_BLOCK);
        CHECK_EQ(ev.reasons[0], RMHS_REASON_FORMAT_UNSUPPORTED);
        CHECK_EQ(rm_hs_eval_peer(map_dep, 1, &f, &o, &p2, &ev), RMHS_ERR_OK);
        CHECK_EQ(ev.verdict, RMHS_OK);

        memset(&f, 0, sizeof f);
        f.icon_min = 16;
        CHECK_EQ(rm_hs_eval_peer(map_dep, 1, &f, &o, &p1, &ev), RMHS_ERR_OK);
        CHECK_EQ(ev.verdict, RMHS_BLOCK);
        CHECK_EQ(ev.reasons[0], RMHS_REASON_FORMAT_UNSUPPORTED);
        CHECK_EQ(rm_hs_eval_peer(map_dep, 1, &f, &o, &p2, &ev), RMHS_ERR_OK);
        CHECK_EQ(ev.verdict, RMHS_OK);

        /* v1 maxima accepted when asked for: WID2/save3/icons8 are not v2 requirements. */
        memset(&f, 0, sizeof f);
        f.wid_min = 2;
        f.save_min = 3;
        f.icon_min = 8;
        CHECK_EQ(rm_hs_eval_peer(map_dep, 1, &f, &o, &p1, &ev), RMHS_ERR_OK);
        CHECK_EQ(ev.verdict, RMHS_OK);

        /* A HELLO peer that reports save_ver 2 fails a save_min 3 gate (FORMAT_UNSUPPORTED, not NO_HANDSHAKE). */
        hm = h1;
        hm.save_ver = 2;
        {
            RmHsPeerInput p = peer_with_hello(&hm, &fp);
            memset(&f, 0, sizeof f);
            f.save_min = 3;
            CHECK_EQ(rm_hs_eval_peer(map_dep, 1, &f, &o, &p, &ev), RMHS_ERR_OK);
            CHECK_EQ(ev.verdict, RMHS_BLOCK);
            CHECK_EQ(ev.reasons[0], RMHS_REASON_FORMAT_UNSUPPORTED);
        }
    }

    /* A missing item is not evaluated when the format gate already blocks: results stay FORMAT_UNSUPPORTED. */
    {
        RmHsDep missing[1];
        RmHsPeerInput p = peer_with_hello(&h1, &fp);
        FakePeer empty;
        int before;
        fake_init(&empty);
        p = peer_with_hello(&h1, &empty);
        missing[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 78, 0x2Au, "akumi/map/78");
        before = empty.lookups;
        CHECK_EQ(rm_hs_eval_peer(missing, 1, &f2, &o, &p, &ev), RMHS_ERR_OK);
        CHECK_EQ(ev.verdict, RMHS_BLOCK);
        CHECK_EQ(ev.reason_count, 1);
        CHECK_EQ(ev.reasons[0], RMHS_REASON_FORMAT_UNSUPPORTED);
        CHECK_EQ(ev.results[0].reason, RMHS_REASON_FORMAT_UNSUPPORTED);
        CHECK_EQ(empty.lookups, before);
    }
}

/* ---- 8. offline evaluation: missing / cosmetic / behavior (T7, T10) ------------------------------ */

static void test_eval_missing_and_cosmetic(void) {
    RmHsEvalOptions o;
    RmHsFormatReq f1 = fmt_v1();
    RmHsHello h1 = hello_make(PEER_INST, PEER_IP, 0, RMHS_LAG_UNKNOWN);
    RmHsPeerInput p;
    RmHsPeerEval ev;
    FakePeer fp;
    FakePeer empty;
    RmHsDep d[3];
    char sum[512];

    rm_hs_eval_options_init(&o);
    fake_init(&fp);
    fake_init(&empty);

    /* T7: required keyed map missing on the peer -> BLOCK(MISSING), key/id listed. */
    fake_add(&fp, RMHS_CAT_MAP, 77, 0x2Au, "akumi/map/akumi-forest", "akumi"); /* some other map provider */
    d[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 78, 0x2Au, "akumi/map/sleeping-bird");
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_BLOCK);
    CHECK_EQ(ev.reason_count, 1);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_MISSING);
    CHECK_EQ(ev.results[0].reason, RMHS_REASON_MISSING);
    CHECK_EQ(ev.results[0].id, 78);
    CHECK_STR(ev.results[0].key, "akumi/map/sleeping-bird");
    CHECK_EQ(ev.results[0].peer_id, 0);
    CHECK_EQ(rm_hs_format_peer_summary(&ev, sum, sizeof sum), (int)strlen("verdict=BLOCK missing=map:akumi/map/sleeping-bird"));
    CHECK_STR(sum, "verdict=BLOCK missing=map:akumi/map/sleeping-bird");

    /* Other tasks are unaffected: the same peer passes a task whose map it provides (per-task judgement). */
    d[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 77, 0x2Au, "akumi/map/akumi-forest");
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reason_count, 0);

    /* Missing required + optional + cosmetic: required blocks; optional/cosmetic degrade as COSMETIC. */
    d[0] = dep_make(RMHS_CAT_QUEST, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 0, 0x1111u, "owner/quest/q1");
    d[1] = dep_make(RMHS_CAT_EQUIPMENT, RMHS_DEP_KEY_RESOLVED, 0, 0x2222u, "owner/equipment/e1");
    d[2] = dep_make(RMHS_CAT_BEHAVIOR, RMHS_DEP_COSMETIC | RMHS_DEP_KEY_RESOLVED, 0, 2, "cdd/behavior/fx");
    p = peer_with_hello(&h1, &empty);
    CHECK_EQ(rm_hs_eval_peer(d, 3, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_BLOCK);
    CHECK_EQ(ev.reason_count, 2);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_MISSING);
    CHECK_EQ(ev.reasons[1], RMHS_REASON_COSMETIC);
    CHECK_EQ(ev.results[0].reason, RMHS_REASON_MISSING);
    CHECK_EQ(ev.results[1].reason, RMHS_REASON_COSMETIC);
    CHECK_EQ(ev.results[2].reason, RMHS_REASON_COSMETIC);
    CHECK_EQ(rm_hs_format_peer_summary(&ev, sum, sizeof sum), (int)strlen("verdict=BLOCK missing=quest:owner/quest/q1 cosmetic=equipment:owner/equipment/e1,behavior:cdd/behavior/fx"));
    CHECK_STR(sum, "verdict=BLOCK missing=quest:owner/quest/q1 cosmetic=equipment:owner/equipment/e1,behavior:cdd/behavior/fx");

    /* Only optional/cosmetic missing: non-blocking DEGRADE(COSMETIC). */
    CHECK_EQ(rm_hs_eval_peer(d + 1, 2, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_DEGRADE);
    CHECK_EQ(ev.reason_count, 1);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_COSMETIC);
    CHECK_EQ(ev.results[0].reason, RMHS_REASON_COSMETIC);
    CHECK_EQ(ev.results[1].reason, RMHS_REASON_COSMETIC);
    CHECK_EQ(rm_hs_format_peer_summary(&ev, sum, sizeof sum), (int)strlen("verdict=DEGRADE cosmetic=equipment:owner/equipment/e1,behavior:cdd/behavior/fx"));
    CHECK_STR(sum, "verdict=DEGRADE cosmetic=equipment:owner/equipment/e1,behavior:cdd/behavior/fx");

    /* Cosmetic-only match -> OK; cosmetic mismatch only -> DEGRADE (never blocks). */
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_REWARD, 500, 0x11u, "cdd/reward/fx", "cdd");
    fake_add(&fp, RMHS_CAT_BEHAVIOR, 0, 2, "cdd/behavior/slash", "cdd");
    d[0] = dep_make(RMHS_CAT_REWARD, RMHS_DEP_COSMETIC | RMHS_DEP_KEY_RESOLVED, 500, 0x11u, "cdd/reward/fx");
    d[1] = dep_make(RMHS_CAT_BEHAVIOR, RMHS_DEP_COSMETIC | RMHS_DEP_KEY_RESOLVED, 0, 2, "cdd/behavior/slash");
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 2, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reason_count, 0);

    /* T10 cosmetic-only difference (Effekseer slash vs native slash; HUD/fx): DEGRADE, not BLOCK. */
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_REWARD, 500, 0x22u, "cdd/reward/fx", "cdd");
    fake_add(&fp, RMHS_CAT_BEHAVIOR, 0, 1, "cdd/behavior/slash", "cdd");
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 2, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_DEGRADE);
    CHECK_EQ(ev.reason_count, 2);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_BEHAVIOR_MISMATCH);
    CHECK_EQ(ev.reasons[1], RMHS_REASON_COSMETIC);
    CHECK_EQ(ev.results[0].reason, RMHS_REASON_COSMETIC);
    CHECK_EQ(ev.results[1].reason, RMHS_REASON_BEHAVIOR_MISMATCH);
    CHECK_EQ(ev.results[0].peer_version_or_hash, 0x22u);
    CHECK_EQ(ev.results[1].peer_version_or_hash, 1);
    CHECK_EQ(rm_hs_format_peer_summary(&ev, sum, sizeof sum), (int)strlen("verdict=DEGRADE behavior_mismatch=behavior:cdd/behavior/slash cosmetic=reward:cdd/reward/fx"));
    CHECK_STR(sum, "verdict=DEGRADE behavior_mismatch=behavior:cdd/behavior/slash cosmetic=reward:cdd/reward/fx");

    /* Optional (neither required nor cosmetic) mismatches also degrade, keeping the true reason. */
    d[0] = dep_make(RMHS_CAT_REWARD, RMHS_DEP_KEY_RESOLVED, 500, 0x11u, "cdd/reward/fx");
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_REWARD, 500, 0x22u, "cdd/reward/fx", "cdd");
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_DEGRADE);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_SAME_ID_DIFF_CONTENT);
    d[0] = dep_make(RMHS_CAT_BEHAVIOR, RMHS_DEP_KEY_RESOLVED, 0, 2, "protocol/gsp1");
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_BEHAVIOR, 0, 1, "protocol/gsp1", "mod");
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_DEGRADE);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_BEHAVIOR_MISMATCH);

    /* Required behavior protocol: match OK; version mismatch BLOCK(BEHAVIOR_MISMATCH); unknown version advisory. */
    d[0] = dep_make(RMHS_CAT_BEHAVIOR, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 0, 2, "protocol/gsp1");
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_BEHAVIOR, 0, 2, "protocol/gsp1", "mod");
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reason_count, 0);
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_BEHAVIOR, 0, 1, "protocol/gsp1", "mod");
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_BLOCK);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_BEHAVIOR_MISMATCH);
    CHECK_EQ(rm_hs_format_peer_summary(&ev, sum, sizeof sum), (int)strlen("verdict=BLOCK behavior_mismatch=behavior:protocol/gsp1"));
    CHECK_STR(sum, "verdict=BLOCK behavior_mismatch=behavior:protocol/gsp1");
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_BEHAVIOR, 0, 0, "protocol/gsp1", "mod"); /* peer version unknown */
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_ADVISORY);
    CHECK_EQ(ev.results[0].reason, RMHS_REASON_ADVISORY);
    /* Cosmetic behavior mismatch stays a degrade; required+cosmetic is rejected as invalid input. */
    d[0] = dep_make(RMHS_CAT_BEHAVIOR, RMHS_DEP_COSMETIC | RMHS_DEP_KEY_RESOLVED, 0, 2, "protocol/gsp1");
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_BEHAVIOR, 0, 1, "protocol/gsp1", "mod");
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_DEGRADE);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_BEHAVIOR_MISMATCH);
    d[0].flags = RMHS_DEP_REQUIRED | RMHS_DEP_COSMETIC;
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_ARG);
    d[0].flags = RMHS_DEP_REQUIRED;

    /* Behavior key mismatch with the same numeric id: same-id-diff-content, not a behavior-version mismatch. */
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_BEHAVIOR, 9, 2, "protocol/other", "mod");
    d[0] = dep_make(RMHS_CAT_BEHAVIOR, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 9, 2, "protocol/gsp1");
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_BLOCK);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_SAME_ID_DIFF_CONTENT);
    CHECK_EQ(ev.results[0].peer_id, 9);
    CHECK_EQ(ev.results[0].peer_version_or_hash, 2);
}

/* ---- 9. offline evaluation: same-id-different-content, mapping (T8, T9) -------------------------- */

static void test_eval_same_id_and_mapping(void) {
    RmHsEvalOptions o;
    RmHsFormatReq f1 = fmt_v1();
    RmHsHello h1 = hello_make(PEER_INST, PEER_IP, 0, RMHS_LAG_UNKNOWN);
    RmHsPeerInput p;
    RmHsPeerEval ev;
    FakePeer fp;
    RmHsDep d[2];
    uint8_t md_diff[16];
    char sum[512];

    rm_hs_eval_options_init(&o);
    fill_digest(md_diff, 0x40);

    /* T8a same id, same key, content hash differs (anjanath-lab 1.1 vs gu-levels 0.9.21 item 3180..3187). */
    d[0] = dep_make(RMHS_CAT_REWARD, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 3180, 0x11u,
                    "anjanath-lab/reward/scale");
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_REWARD, 3180, 0x22u, "anjanath-lab/reward/scale", "anjanath-lab");
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_BLOCK);
    CHECK_EQ(ev.reason_count, 1);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_SAME_ID_DIFF_CONTENT);
    CHECK_EQ(ev.results[0].reason, RMHS_REASON_SAME_ID_DIFF_CONTENT);
    CHECK_EQ(ev.results[0].id, 3180);
    CHECK_EQ(ev.results[0].peer_id, 3180);
    CHECK_EQ(ev.results[0].peer_version_or_hash, 0x22u);
    CHECK_EQ(rm_hs_format_peer_summary(&ev, sum, sizeof sum), (int)strlen("verdict=BLOCK same_id_diff_content=reward:anjanath-lab/reward/scale"));
    CHECK_STR(sum, "verdict=BLOCK same_id_diff_content=reward:anjanath-lab/reward/scale");

    /* T8b same numeric id, different logical key (the two mods' items collide on 3180). */
    d[0] = dep_make(RMHS_CAT_REWARD, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 3180, 0x11u,
                    "anjanath-lab/reward/scale");
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_REWARD, 3180, 0x22u, "gu-levels/reward/scale", "gu-levels");
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_BLOCK);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_SAME_ID_DIFF_CONTENT);
    CHECK_EQ(ev.results[0].peer_id, 3180);
    CHECK_EQ(ev.results[0].peer_version_or_hash, 0x22u);

    /* T8c unkeyed v1 numeric id with a known hash: same id, different hash -> SAME_ID_DIFF_CONTENT. */
    d[0] = dep_make(RMHS_CAT_REWARD, RMHS_DEP_REQUIRED, 3180, 0x11u, NULL);
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_REWARD, 3180, 0x22u, NULL, "anjanath-lab");
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_BLOCK);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_SAME_ID_DIFF_CONTENT);
    CHECK_EQ(rm_hs_format_peer_summary(&ev, sum, sizeof sum), (int)strlen("verdict=BLOCK same_id_diff_content=reward:3180"));
    CHECK_STR(sum, "verdict=BLOCK same_id_diff_content=reward:3180");

    /* T9 mapping_version/digest differ, but the required item matches (key/id/content): OK + advisory only. */
    d[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 78, 0x2Au, "akumi/map/78");
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_MAP, 78, 0x2Au, "akumi/map/78", "akumi");
    p = peer_with_hello(&h1, &fp); /* mapping_version 7, digest 00..0f */
    o.local_mapping_known = true;
    o.local_mapping_version = 8;
    memcpy(o.local_mapping_digest, md_diff, 16);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reason_count, 1);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_ADVISORY);
    CHECK_EQ(ev.results[0].reason, RMHS_REASON_NONE);
    CHECK_EQ(rm_hs_format_peer_summary(&ev, sum, sizeof sum), (int)strlen("verdict=OK advisory"));
    CHECK_STR(sum, "verdict=OK advisory");
    /* Version-only difference also just advisory. */
    fill_digest(o.local_mapping_digest, 0x00);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_ADVISORY);
    /* Identical mapping -> no advisory. */
    o.local_mapping_version = 7;
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reason_count, 0);
    o.local_mapping_known = false;

    /* T9b same logical key mapped to different numeric ids across the two sides (old/new mapping): OK. */
    d[0] = dep_make(RMHS_CAT_REWARD, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 3510, 0x11u,
                    "anjanath-lab/reward/scale");
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_REWARD, 3180, 0x11u, "anjanath-lab/reward/scale", "anjanath-lab");
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reason_count, 0);
    CHECK_EQ(ev.results[0].peer_id, 3180);
    CHECK_EQ(ev.results[0].peer_version_or_hash, 0x11u);
    CHECK_EQ(rm_hs_format_peer_summary(&ev, sum, sizeof sum), (int)strlen("verdict=OK"));
    CHECK_STR(sum, "verdict=OK");

    /* Same key, different numeric ids AND different content hash: still a content mismatch. */
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_REWARD, 3180, 0x22u, "anjanath-lab/reward/scale", "anjanath-lab");
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_BLOCK);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_SAME_ID_DIFF_CONTENT);

    /* Mapping conflict: callback reports the same key resolving to a different/unknown owner. */
    d[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 78, 0x2Au, "akumi/map/78");
    fake_init(&fp);
    {
        FakeItem *it = fake_add(&fp, RMHS_CAT_MAP, 78, 0x2Au, "akumi/map/78", "other-owner");
        it->mapping_conflict = 1;
    }
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_BLOCK);
    CHECK_EQ(ev.reason_count, 1);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_MAPPING_CONFLICT);
    CHECK_EQ(rm_hs_format_peer_summary(&ev, sum, sizeof sum), (int)strlen("verdict=BLOCK mapping_conflict=map:akumi/map/78"));
    CHECK_STR(sum, "verdict=BLOCK mapping_conflict=map:akumi/map/78");

    /* Unknown owner / peer cannot resolve the logical key (same numeric id, no key known): MAPPING_CONFLICT. */
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_MAP, 78, 0x2Au, NULL, "someone");
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_BLOCK);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_MAPPING_CONFLICT);
    CHECK_EQ(ev.results[0].peer_id, 78);

    /* Key resolves to a different item on the peer (different key and different id): MAPPING_CONFLICT. */
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_MAP, 79, 0x2Au, "other/map/x", "other");
    fp.force_first = 1;
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_BLOCK);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_MAPPING_CONFLICT);
    CHECK_EQ(ev.results[0].peer_id, 79);

    /* Peer provider category differs: MAPPING_CONFLICT. */
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_QUEST, 78, 0x2Au, "akumi/map/78", "x");
    fp.force_first = 1;
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_BLOCK);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_MAPPING_CONFLICT);

    /* Unkeyed numeric dep whose peer observation has a different id: MAPPING_CONFLICT. */
    d[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED, 10, 0x2Au, NULL);
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_MAP, 11, 0x2Au, NULL, "x");
    fp.force_first = 1;
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_BLOCK);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_MAPPING_CONFLICT);

    /* Mapping conflict still blocks on a cosmetic/optional item (identity problem, not a presentation one). */
    d[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_COSMETIC | RMHS_DEP_KEY_RESOLVED, 78, 0x2Au, "akumi/map/78");
    fake_init(&fp);
    {
        FakeItem *it = fake_add(&fp, RMHS_CAT_MAP, 78, 0x2Au, "akumi/map/78", "other");
        it->mapping_conflict = 1;
    }
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_BLOCK);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_MAPPING_CONFLICT);

    /* T4 unkeyed/unknown v1 numeric deps: OK + advisory (not blocking), whether or not a provider is observed. */
    d[0] = dep_make(RMHS_CAT_QUEST, RMHS_DEP_REQUIRED, 100, 0, NULL);
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_QUEST, 100, 0, NULL, NULL);
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reason_count, 1);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_ADVISORY);
    CHECK_EQ(ev.results[0].peer_id, 100);
    fake_init(&fp);
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_ADVISORY);
    CHECK_EQ(rm_hs_format_peer_summary(&ev, sum, sizeof sum), (int)strlen("verdict=OK advisory=quest:100"));
    CHECK_STR(sum, "verdict=OK advisory=quest:100");
    /* Unkeyed sample with a known hash and a matching peer: OK, no advisory; hash unknown on the peer: advisory. */
    d[0] = dep_make(RMHS_CAT_QUEST, RMHS_DEP_REQUIRED, 100, 0x77u, NULL);
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_QUEST, 100, 0x77u, NULL, NULL);
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reason_count, 0);
    fake_init(&fp);
    fake_add(&fp, RMHS_CAT_QUEST, 100, 0, NULL, NULL);
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_ADVISORY);
    /* Unkeyed sample with a known hash missing on the peer: MISSING (blocks when required). */
    fake_init(&fp);
    p = peer_with_hello(&h1, &fp);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_BLOCK);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_MISSING);
}

/* ---- 10. offline evaluation: lag compensation, aggregation (T11, T12, T13) ----------------------- */

static void test_eval_lag_and_aggregate(void) {
    RmHsEvalOptions o;
    RmHsFormatReq f1 = fmt_v1();
    RmHsFormatReq f2 = fmt_v2();
    RmHsHello h_on = hello_make(PEER_INST, PEER_IP, 0, RMHS_LAG_ON);
    RmHsHello h_off = hello_make(PEER_INST, PEER_IP, 0, RMHS_LAG_OFF);
    RmHsHello h_unknown = hello_make(PEER_INST, PEER_IP, 0, RMHS_LAG_UNKNOWN);
    RmHsPeerInput peers[4];
    RmHsPeerEval ev, evs[4];
    RmHsAggregate agg;
    RmHsDep d[2];
    FakePeer fp0, fp1, fp2, fp3;
    FakePeer empty;
    char sum[512];
    uint8_t verdicts[4];
    int i;

    rm_hs_eval_options_init(&o);
    fake_init(&fp0);
    fake_add(&fp0, RMHS_CAT_MAP, 78, 0x2Au, "akumi/map/78", "akumi");
    d[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 78, 0x2Au, "akumi/map/78");

    /* T11: both sides report LagCompensation off on a hit/settlement task -> DEGRADE + ADVISORY, never BLOCK. */
    o.local_lag_comp = false;
    o.hit_settlement = true;
    peers[0] = peer_with_hello(&h_off, &fp0);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &peers[0], &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_DEGRADE);
    CHECK_EQ(ev.reason_count, 1);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_ADVISORY);
    CHECK_EQ(ev.results[0].reason, RMHS_REASON_NONE);
    CHECK_EQ(rm_hs_format_peer_summary(&ev, sum, sizeof sum), (int)strlen("verdict=DEGRADE advisory"));
    CHECK_STR(sum, "verdict=DEGRADE advisory");

    /* Not triggered: peer on; peer unknown; local on; non-hit/settlement task. */
    peers[0] = peer_with_hello(&h_on, &fp0);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &peers[0], &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reason_count, 0);
    peers[0] = peer_with_hello(&h_unknown, &fp0);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &peers[0], &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reason_count, 0);
    o.local_lag_comp = true;
    peers[0] = peer_with_hello(&h_off, &fp0);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &peers[0], &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reason_count, 0);
    o.local_lag_comp = false;
    o.hit_settlement = false;
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &peers[0], &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reason_count, 0);

    /* Lag advisory does not mask a real block: required missing map stays BLOCK, reasons [MISSING, ADVISORY]. */
    o.hit_settlement = true;
    fake_init(&empty);
    peers[0] = peer_with_hello(&h_off, &empty);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f1, &o, &peers[0], &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_BLOCK);
    CHECK_EQ(ev.reason_count, 2);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_MISSING);
    CHECK_EQ(ev.reasons[1], RMHS_REASON_ADVISORY);
    CHECK_EQ(rm_hs_format_peer_summary(&ev, sum, sizeof sum), (int)strlen("verdict=BLOCK missing=map:akumi/map/78 advisory"));
    CHECK_STR(sum, "verdict=BLOCK missing=map:akumi/map/78 advisory");
    rm_hs_eval_options_init(&o);

    /* 3-peer aggregation: map required + cosmetic reward. p0 OK, p1 missing cosmetic (DEGRADE), p2 OK. */
    fake_init(&fp0);
    fake_init(&fp1);
    fake_init(&fp2);
    fake_add(&fp0, RMHS_CAT_MAP, 78, 0x2Au, "akumi/map/78", "akumi");
    fake_add(&fp0, RMHS_CAT_REWARD, 500, 0x11u, "cdd/reward/fx", "cdd");
    fake_add(&fp1, RMHS_CAT_MAP, 78, 0x2Au, "akumi/map/78", "akumi");
    fake_add(&fp2, RMHS_CAT_MAP, 78, 0x2Au, "akumi/map/78", "akumi");
    fake_add(&fp2, RMHS_CAT_REWARD, 500, 0x11u, "cdd/reward/fx", "cdd");
    d[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 78, 0x2Au, "akumi/map/78");
    d[1] = dep_make(RMHS_CAT_REWARD, RMHS_DEP_COSMETIC | RMHS_DEP_KEY_RESOLVED, 500, 0x11u, "cdd/reward/fx");
    peers[0] = peer_with_hello(&h_on, &fp0);
    peers[1] = peer_with_hello(&h_on, &fp1);
    peers[2] = peer_with_hello(&h_on, &fp2);
    CHECK_EQ(rm_hs_eval_peers(d, 2, &f1, &o, peers, 3, &agg), RMHS_ERR_OK);
    CHECK_EQ(agg.verdict, RMHS_DEGRADE);
    CHECK_EQ(agg.peer_count, 3);
    CHECK_EQ(agg.reason_count, 1);
    CHECK_EQ(agg.reasons[0], RMHS_REASON_COSMETIC);
    CHECK_EQ(agg.peers[0].verdict, RMHS_OK);
    CHECK_EQ(agg.peers[1].verdict, RMHS_DEGRADE);
    CHECK_EQ(agg.peers[2].verdict, RMHS_OK);
    CHECK_EQ(agg.peers[1].results[1].reason, RMHS_REASON_COSMETIC);
    CHECK_EQ(rm_hs_format_aggregate_summary(&agg, sum, sizeof sum), (int)strlen("verdict=DEGRADE peers=3 cosmetic=reward:cdd/reward/fx"));
    CHECK_STR(sum, "verdict=DEGRADE peers=3 cosmetic=reward:cdd/reward/fx");

    /* Any BLOCK wins over DEGRADE; reasons are the sorted union across peers. p2 lacks the map entirely. */
    fake_init(&fp2);
    fake_add(&fp2, RMHS_CAT_REWARD, 500, 0x11u, "cdd/reward/fx", "cdd");
    peers[2] = peer_with_hello(&h_on, &fp2);
    CHECK_EQ(rm_hs_eval_peers(d, 2, &f1, &o, peers, 3, &agg), RMHS_ERR_OK);
    CHECK_EQ(agg.verdict, RMHS_BLOCK);
    CHECK_EQ(agg.peer_count, 3);
    CHECK_EQ(agg.reason_count, 2);
    CHECK_EQ(agg.reasons[0], RMHS_REASON_MISSING);
    CHECK_EQ(agg.reasons[1], RMHS_REASON_COSMETIC);
    CHECK_EQ(agg.peers[0].verdict, RMHS_OK);
    CHECK_EQ(agg.peers[1].verdict, RMHS_DEGRADE);
    CHECK_EQ(agg.peers[2].verdict, RMHS_BLOCK);
    CHECK_EQ(rm_hs_format_aggregate_summary(&agg, sum, sizeof sum), (int)strlen("verdict=BLOCK peers=3 missing=map:akumi/map/78 cosmetic=reward:cdd/reward/fx"));
    CHECK_STR(sum, "verdict=BLOCK peers=3 missing=map:akumi/map/78 cosmetic=reward:cdd/reward/fx");

    /* 4 peers: 3 OK + 1 degrade -> DEGRADE; aggregate tokens are de-duplicated across peers. */
    fake_init(&fp3);
    fake_add(&fp3, RMHS_CAT_MAP, 78, 0x2Au, "akumi/map/78", "akumi");
    fake_add(&fp3, RMHS_CAT_REWARD, 500, 0x11u, "cdd/reward/fx", "cdd");
    peers[3] = peer_with_hello(&h_on, &fp3);
    peers[2] = peer_with_hello(&h_on, &fp1); /* p1 also misses the cosmetic reward */
    CHECK_EQ(rm_hs_eval_peers(d, 2, &f1, &o, peers, 4, &agg), RMHS_ERR_OK);
    CHECK_EQ(agg.verdict, RMHS_DEGRADE);
    CHECK_EQ(agg.peer_count, 4);
    CHECK_EQ(agg.reason_count, 1);
    CHECK_EQ(rm_hs_format_aggregate_summary(&agg, sum, sizeof sum), (int)strlen("verdict=DEGRADE peers=4 cosmetic=reward:cdd/reward/fx"));
    CHECK_STR(sum, "verdict=DEGRADE peers=4 cosmetic=reward:cdd/reward/fx");

    /* All peers OK. */
    fake_init(&fp2);
    fake_add(&fp2, RMHS_CAT_MAP, 78, 0x2Au, "akumi/map/78", "akumi");
    fake_add(&fp2, RMHS_CAT_REWARD, 500, 0x11u, "cdd/reward/fx", "cdd");
    peers[1] = peer_with_hello(&h_on, &fp0);
    peers[2] = peer_with_hello(&h_on, &fp2);
    peers[3] = peer_with_hello(&h_on, &fp3);
    CHECK_EQ(rm_hs_eval_peers(d, 2, &f1, &o, peers, 4, &agg), RMHS_ERR_OK);
    CHECK_EQ(agg.verdict, RMHS_OK);
    CHECK_EQ(agg.peer_count, 4);
    CHECK_EQ(agg.reason_count, 0);
    CHECK_EQ(rm_hs_format_aggregate_summary(&agg, sum, sizeof sum), (int)strlen("verdict=OK peers=4"));
    CHECK_STR(sum, "verdict=OK peers=4");

    /* Duplicate missing item across two peers renders once in the aggregate summary. */
    fake_init(&fp0);
    fake_init(&fp1);
    fake_init(&fp2);
    fake_add(&fp2, RMHS_CAT_MAP, 78, 0x2Au, "akumi/map/78", "akumi");
    fake_add(&fp2, RMHS_CAT_REWARD, 500, 0x11u, "cdd/reward/fx", "cdd");
    peers[0] = peer_with_hello(&h_on, &fp0);
    peers[1] = peer_with_hello(&h_on, &fp1);
    peers[2] = peer_with_hello(&h_on, &fp2);
    CHECK_EQ(rm_hs_eval_peers(d, 2, &f1, &o, peers, 3, &agg), RMHS_ERR_OK);
    CHECK_EQ(agg.verdict, RMHS_BLOCK);
    CHECK_EQ(rm_hs_format_aggregate_summary(&agg, sum, sizeof sum), (int)strlen("verdict=BLOCK peers=3 missing=map:akumi/map/78 cosmetic=reward:cdd/reward/fx"));
    CHECK_STR(sum, "verdict=BLOCK peers=3 missing=map:akumi/map/78 cosmetic=reward:cdd/reward/fx");

    /* rm_hs_aggregate over already-computed peer evals, in either order. */
    rm_hs_eval_peer(d, 2, &f1, &o, &peers[0], &evs[0]); /* BLOCK */
    rm_hs_eval_peer(d, 2, &f1, &o, &peers[2], &evs[1]); /* OK */
    CHECK_EQ(rm_hs_aggregate(evs, 2, &agg), RMHS_ERR_OK);
    CHECK_EQ(agg.verdict, RMHS_BLOCK);
    CHECK_EQ(agg.peer_count, 2);
    CHECK_EQ(agg.reason_count, 2);
    CHECK_EQ(agg.reasons[0], RMHS_REASON_MISSING);
    CHECK_EQ(agg.reasons[1], RMHS_REASON_COSMETIC);
    CHECK_EQ(agg.peers[0].verdict, RMHS_BLOCK);
    CHECK_EQ(agg.peers[1].verdict, RMHS_OK);
    CHECK_EQ(rm_hs_format_aggregate_summary(&agg, sum, sizeof sum),
             (int)strlen("verdict=BLOCK peers=2 missing=map:akumi/map/78 cosmetic=reward:cdd/reward/fx"));
    CHECK_STR(sum, "verdict=BLOCK peers=2 missing=map:akumi/map/78 cosmetic=reward:cdd/reward/fx");
    {
        RmHsPeerEval swapped[2];
        swapped[0] = evs[1];
        swapped[1] = evs[0];
        CHECK_EQ(rm_hs_aggregate(swapped, 2, &agg), RMHS_ERR_OK);
        CHECK_EQ(agg.verdict, RMHS_BLOCK);
        CHECK_EQ(agg.peers[0].verdict, RMHS_OK);
        CHECK_EQ(agg.peers[1].verdict, RMHS_BLOCK);
    }
    CHECK_EQ(rm_hs_aggregate(NULL, 0, &agg), RMHS_ERR_OK);
    CHECK_EQ(agg.verdict, RMHS_OK);
    CHECK_EQ(agg.peer_count, 0);
    CHECK_EQ(rm_hs_format_aggregate_summary(&agg, sum, sizeof sum), (int)strlen("verdict=OK peers=0"));
    CHECK_STR(sum, "verdict=OK peers=0");

    /* Worst-verdict helper (used for cached per-peer ANSWER verdicts). */
    verdicts[0] = RMHS_OK;
    verdicts[1] = RMHS_OK;
    CHECK_EQ(rm_hs_worst_verdict(verdicts, 2), RMHS_OK);
    CHECK_EQ(rm_hs_worst_verdict(NULL, 3), RMHS_OK);
    verdicts[0] = RMHS_OK;
    verdicts[1] = RMHS_DEGRADE;
    verdicts[2] = RMHS_OK;
    CHECK_EQ(rm_hs_worst_verdict(verdicts, 3), RMHS_DEGRADE);
    verdicts[2] = RMHS_BLOCK;
    CHECK_EQ(rm_hs_worst_verdict(verdicts, 3), RMHS_BLOCK);
    verdicts[0] = RMHS_BLOCK;
    verdicts[1] = RMHS_DEGRADE;
    CHECK_EQ(rm_hs_worst_verdict(verdicts, 2), RMHS_BLOCK);
    verdicts[0] = 9;
    CHECK_EQ(rm_hs_worst_verdict(verdicts, 1), RMHS_BLOCK);
    for (i = 0; i < 3; i++)
        CHECK_EQ(agg.peers[i].result_count, 0); /* aggregate(NULL,0) leaves peers zeroed */

    /* Offline: 0 peers with v2 requirements is still OK (no handshake packets sent, no waiting). */
    CHECK_EQ(rm_hs_eval_peers(d, 2, &f2, &o, NULL, 0, &agg), RMHS_ERR_OK);
    CHECK_EQ(agg.verdict, RMHS_OK);
    CHECK_EQ(agg.peer_count, 0);
    CHECK_EQ(agg.reason_count, 0);
}

/* ---- 11. argument validation, answer_from_eval, summary truncation ------------------------------- */

static void test_eval_args_and_helpers(void) {
    RmHsDep d[1];
    RmHsEvalOptions o;
    RmHsFormatReq f = fmt_v1();
    RmHsHello h = hello_make(PEER_INST, PEER_IP, 0, RMHS_LAG_UNKNOWN);
    RmHsPeerInput p;
    RmHsPeerEval ev;
    RmHsAggregate agg;
    RmHsAnswer ans;
    RmHsPeerInput five[5];
    uint8_t md[16];
    int i;

    rm_hs_eval_options_init(&o);
    fill_digest(md, 0x00);
    d[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 78, 0x2Au, "akumi/map/78");
    p = peer_legacy();

    /* rm_hs_eval_peer argument errors. */
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f, &o, &p, NULL), RMHS_ERR_ARG);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f, &o, NULL, &ev), RMHS_ERR_ARG);
    CHECK_EQ(rm_hs_eval_peer(NULL, 1, &f, &o, &p, &ev), RMHS_ERR_ARG);
    CHECK_EQ(rm_hs_eval_peer(d, 65, &f, &o, &p, &ev), RMHS_ERR_ARG);
    d[0].category = 0;
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f, &o, &p, &ev), RMHS_ERR_ARG);
    d[0].category = 7;
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f, &o, &p, &ev), RMHS_ERR_ARG);
    d[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED, 78, 0x2Au, "bad key");
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f, &o, &p, &ev), RMHS_ERR_ARG);
    d[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_COSMETIC, 78, 0x2Au, NULL);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f, &o, &p, &ev), RMHS_ERR_ARG);
    d[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_KEY_RESOLVED, 78, 0x2Au, NULL);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f, &o, &p, &ev), RMHS_ERR_ARG);
    d[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED, 0, 0x2Au, NULL);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f, &o, &p, &ev), RMHS_ERR_ARG);
    d[0] = dep_make(RMHS_CAT_MAP, 0x08, 78, 0x2Au, NULL);
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f, &o, &p, &ev), RMHS_ERR_ARG);
    d[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 78, 0x2Au, "akumi/map/78");
    p = peer_with_hello(&h, NULL);
    p.hello.lag_comp = 3;
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f, &o, &p, &ev), RMHS_ERR_ARG);
    p = peer_legacy();
    p.hello.lag_comp = 3; /* ignored for a legacy peer */
    CHECK_EQ(rm_hs_eval_peer(d, 1, &f, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_ADVISORY);

    /* rm_hs_eval_peers argument errors. */
    for (i = 0; i < 5; i++)
        five[i] = peer_legacy();
    CHECK_EQ(rm_hs_eval_peers(d, 1, &f, &o, five, 5, &agg), RMHS_ERR_ARG);
    CHECK_EQ(rm_hs_eval_peers(d, 1, &f, &o, NULL, 1, &agg), RMHS_ERR_ARG);
    CHECK_EQ(rm_hs_eval_peers(d, 1, &f, &o, five, 4, NULL), RMHS_ERR_ARG);
    CHECK_EQ(rm_hs_eval_peers(NULL, 1, &f, &o, five, 1, &agg), RMHS_ERR_ARG);

    /* No deps is legal (legacy still adds the "unverified peer" advisory; a HELLO peer has no reasons). */
    CHECK_EQ(rm_hs_eval_peer(NULL, 0, &f, &o, &p, &ev), RMHS_ERR_OK);
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(ev.result_count, 0);
    CHECK_EQ(ev.reasons[0], RMHS_REASON_ADVISORY);
    {
        RmHsPeerInput hp = peer_with_hello(&h, NULL);
        CHECK_EQ(rm_hs_eval_peer(NULL, 0, &f, &o, &hp, &ev), RMHS_ERR_OK);
        CHECK_EQ(ev.verdict, RMHS_OK);
        CHECK_EQ(ev.reason_count, 0);
    }
    CHECK_EQ(rm_hs_eval_peers(NULL, 0, NULL, NULL, NULL, 0, &agg), RMHS_ERR_OK);
    CHECK_EQ(agg.verdict, RMHS_OK);
    CHECK_EQ(agg.peer_count, 0);
    CHECK_EQ(rm_hs_eval_peers(d, 1, &f, &o, five, 4, &agg), RMHS_ERR_OK);
    CHECK_EQ(agg.verdict, RMHS_OK);
    CHECK_EQ(agg.peer_count, 4);
    CHECK_EQ(agg.reason_count, 1);
    CHECK_EQ(agg.reasons[0], RMHS_REASON_ADVISORY);

    /* rm_hs_aggregate argument errors. */
    CHECK_EQ(rm_hs_aggregate(five[0].lookup ? NULL : NULL, 1, &agg), RMHS_ERR_ARG);
    CHECK_EQ(rm_hs_aggregate((const RmHsPeerEval *)five, 5, &agg), RMHS_ERR_ARG);
    CHECK_EQ(rm_hs_aggregate((const RmHsPeerEval *)five, 0, NULL), RMHS_ERR_ARG);

    /* rm_hs_answer_from_eval: copies verdict/reasons/results; responder binding from caller; resolved empty. */
    CHECK_EQ(rm_hs_answer_from_eval(NULL, 1, PEER_INST, 7, md, false, &ans), RMHS_ERR_ARG);
    CHECK_EQ(rm_hs_answer_from_eval(&ev, 1, PEER_INST, 7, NULL, false, &ans), RMHS_ERR_ARG);
    CHECK_EQ(rm_hs_answer_from_eval(&ev, 1, PEER_INST, 7, md, false, NULL), RMHS_ERR_ARG);
    /* ev currently holds the HELLO-peer, 0-deps, OK eval: */
    CHECK_EQ(ev.verdict, RMHS_OK);
    CHECK_EQ(rm_hs_answer_from_eval(&ev, 55, PEER2_INST, 9, md, true, &ans), RMHS_ERR_OK);
    CHECK_EQ(ans.request_id, 55);
    CHECK_EQ(ans.verdict, RMHS_OK);
    CHECK_EQ(ans.supports_v2, 1);
    CHECK_U64(ans.responder_instance, PEER2_INST);
    CHECK_EQ(ans.mapping_version, 9);
    CHECK_MEM(ans.mapping_digest, md, 16);
    CHECK_EQ(ans.result_count, 0);
    CHECK_EQ(ans.reason_count, 0);
    CHECK_EQ(ans.resolved_count, 0);
    /* Invalid eval shapes are rejected by the helper. */
    ev.verdict = 3;
    CHECK_EQ(rm_hs_answer_from_eval(&ev, 1, PEER_INST, 7, md, false, &ans), RMHS_ERR_ARG);
    ev.verdict = RMHS_BLOCK;
    ev.result_count = 65;
    CHECK_EQ(rm_hs_answer_from_eval(&ev, 1, PEER_INST, 7, md, false, &ans), RMHS_ERR_ARG);
    ev.result_count = 0;
    ev.reason_count = 9;
    CHECK_EQ(rm_hs_answer_from_eval(&ev, 1, PEER_INST, 7, md, false, &ans), RMHS_ERR_ARG);

    /* Summary truncation / measure behaviour. */
    {
        RmHsDep mdeps[2];
        FakePeer empty;
        RmHsPeerInput mp;
        RmHsPeerEval mev;
        RmHsAggregate magg;
        RmHsPeerInput mpeers[3];
        char full[512];
        char small[10];
        size_t need;

        fake_init(&empty);
        mdeps[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 78, 0x2Au, "akumi/map/sleeping-bird");
        mdeps[1] = dep_make(RMHS_CAT_REWARD, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 3180, 0x11u,
                            "anjanath-lab/reward/scale");
        mp = peer_with_hello(&h, &empty);
        CHECK_EQ(rm_hs_eval_peer(mdeps, 2, &f, &o, &mp, &mev), RMHS_ERR_OK);
        CHECK_EQ(mev.verdict, RMHS_BLOCK);
        need = rm_hs_format_peer_summary(&mev, full, sizeof full);
        CHECK_EQ(need, strlen(full));
        CHECK_STR(full, "verdict=BLOCK missing=map:akumi/map/sleeping-bird,reward:anjanath-lab/reward/scale");
        CHECK_EQ(rm_hs_format_peer_summary(&mev, NULL, 0), need);
        memset(small, 'X', sizeof small);
        CHECK_EQ(rm_hs_format_peer_summary(&mev, small, sizeof small), need);
        CHECK_EQ(small[9], 0);
        CHECK_MEM(small, "verdict=B", 10);

        mpeers[0] = mp;
        mpeers[1] = mp;
        mpeers[2] = mp;
        CHECK_EQ(rm_hs_eval_peers(mdeps, 2, &f, &o, mpeers, 3, &magg), RMHS_ERR_OK);
        need = rm_hs_format_aggregate_summary(&magg, full, sizeof full);
        CHECK_EQ(need, strlen(full));
        CHECK_STR(full, "verdict=BLOCK peers=3 missing=map:akumi/map/sleeping-bird,reward:anjanath-lab/reward/scale");
        CHECK_EQ(rm_hs_format_aggregate_summary(&magg, NULL, 0), need);
        memset(small, 'X', sizeof small);
        CHECK_EQ(rm_hs_format_aggregate_summary(&magg, small, sizeof small), need);
        CHECK_EQ(small[9], 0);
        CHECK_MEM(small, "verdict=B", 10);
        /* NULL inputs: safe, zero-length. */
        CHECK_EQ(rm_hs_format_peer_summary(NULL, NULL, 0), 0);
        CHECK_EQ(rm_hs_format_aggregate_summary(NULL, NULL, 0), 0);
        memset(small, 'X', sizeof small);
        CHECK_EQ(rm_hs_format_peer_summary(NULL, small, sizeof small), 0);
        CHECK_EQ(small[0], 0);
        /* Cap 1 only ever writes the terminator. */
        small[0] = 'X';
        CHECK_EQ(rm_hs_format_peer_summary(&mev, small, 1), (int)strlen("verdict=BLOCK missing=map:akumi/map/sleeping-bird,reward:anjanath-lab/reward/scale"));
        CHECK_EQ(small[0], 0);
    }
}

/* ---- 12. state machine: peers, HELLO TTL, duplicate/change handling ------------------------------ */

static int enc_hello_pkt(uint8_t *buf, uint64_t instance, uint32_t ip, int v2, uint8_t lag_comp) {
    RmHsHello h = hello_make(instance, ip, v2, lag_comp);
    return rm_hs_encode_hello(buf, RMHS_MAX_FRAME, &h);
}

static int enc_simple_answer(uint8_t *buf, uint32_t request_id, uint64_t responder_instance,
                             const uint8_t md[16], uint8_t verdict, const uint8_t *reasons, uint8_t nreasons) {
    RmHsAnswer a;
    memset(&a, 0, sizeof a);
    a.request_id = request_id;
    a.verdict = verdict;
    a.responder_instance = responder_instance;
    a.mapping_version = 7;
    memcpy(a.mapping_digest, md, 16);
    if (nreasons > 0) {
        a.reason_count = nreasons;
        memcpy(a.reasons, reasons, nreasons);
    }
    return rm_hs_encode_answer(buf, RMHS_MAX_FRAME, &a);
}

/* Requester state with one fresh HELLO from PEER at t=1000; md receives that HELLO's mapping digest. */
static void requester_with_peer(RmHsState *r, uint8_t md[16]) {
    uint8_t pkt[RMHS_MAX_FRAME];
    RmHsEvent ev;
    int n;
    rm_hs_state_init(r, true, LOCAL_INST, LOCAL_IP);
    fill_digest(md, 0x00);
    n = enc_hello_pkt(pkt, PEER_INST, PEER_IP, 1, RMHS_LAG_ON);
    (void)rm_hs_state_ingest(r, pkt, (size_t)n, PEER_IP, 1000, &ev);
}

static void test_state_hello_ttl_duplicates(void) {
    RmHsState st;
    RmHsEvent ev;
    uint8_t pkt[RMHS_MAX_FRAME];
    RmHsPeer list[4];
    int n;
    size_t c;

    rm_hs_state_init(&st, true, LOCAL_INST, LOCAL_IP);
    CHECK_EQ(st.enabled, 1);
    CHECK_U64(st.local_instance, LOCAL_INST);
    CHECK_EQ(st.local_ip, LOCAL_IP);
    CHECK_EQ(rm_hs_state_peer_count(&st, 1000), 0);
    CHECK(rm_hs_state_peer(&st, PEER_IP, 1000) == NULL);
    CHECK(rm_hs_state_peer_count(NULL, 0) == 0);
    CHECK(rm_hs_state_peer(NULL, PEER_IP, 1000) == NULL);
    CHECK_EQ(rm_hs_state_peers(&st, 1000, list, 4), 0);

    /* First HELLO at t=1000: peer stored, TTL 5 s. */
    n = enc_hello_pkt(pkt, PEER_INST, PEER_IP, 0, RMHS_LAG_ON);
    CHECK(n > 0);
    CHECK_EQ(rm_hs_state_ingest(&st, pkt, (size_t)n, PEER_IP, 1000, &ev), RMHS_INGEST_HELLO);
    CHECK_EQ(ev.kind, RMHS_EVT_HELLO);
    CHECK_EQ(ev.result, RMHS_INGEST_HELLO);
    CHECK_EQ(ev.from_ip, PEER_IP);
    CHECK_U64(ev.now_ms, 1000);
    CHECK_U64(ev.u.hello.instance, PEER_INST);
    CHECK_EQ(ev.u.hello.ip, PEER_IP);
    CHECK_EQ(ev.u.hello.lag_comp, RMHS_LAG_ON);
    CHECK_EQ(ev.answer_cached, 0);
    CHECK_EQ(st.stats.hello_rx, 1);
    CHECK_EQ(st.stats.hello_duplicate, 0);
    CHECK_EQ(st.stats.hello_updated, 0);
    CHECK_EQ(rm_hs_state_peer_count(&st, 1000), 1);
    {
        const RmHsPeer *p = rm_hs_state_peer(&st, PEER_IP, 1000);
        CHECK(p != NULL);
        if (p) {
            CHECK_U64(p->instance, PEER_INST);
            CHECK_U64(p->seen_ms, 1000);
            CHECK_EQ(p->hello_count, 1);
            CHECK_EQ(p->hello.content_fmt, 1);
            CHECK_EQ(p->hello.wid_ver, 2);
            CHECK_EQ(p->hello.save_ver, 3);
            CHECK_EQ(p->hello.icon_bits, 8);
            CHECK_EQ(p->hello.abi_actual, 18);
            CHECK_EQ(p->hello.lag_comp, RMHS_LAG_ON);
        }
    }
    /* TTL: fresh through age 4999 ms, expired at exactly 5000 ms. */
    CHECK(rm_hs_state_peer(&st, PEER_IP, 5999) != NULL);
    CHECK_EQ(rm_hs_state_peer_count(&st, 5999), 1);
    CHECK(rm_hs_state_peer(&st, PEER_IP, 6000) == NULL);
    CHECK_EQ(rm_hs_state_peer_count(&st, 6000), 0);

    /* Duplicate HELLO (identical fields) at t=2000 refreshes TTL; not counted as a change. */
    CHECK_EQ(rm_hs_state_ingest(&st, pkt, (size_t)n, PEER_IP, 2000, &ev), RMHS_INGEST_HELLO);
    CHECK_EQ(st.stats.hello_rx, 2);
    CHECK_EQ(st.stats.hello_duplicate, 1);
    CHECK_EQ(st.stats.hello_updated, 0);
    CHECK(rm_hs_state_peer(&st, PEER_IP, 6999) != NULL);
    CHECK(rm_hs_state_peer(&st, PEER_IP, 7000) == NULL);
    {
        const RmHsPeer *p = rm_hs_state_peer(&st, PEER_IP, 2500);
        CHECK(p && p->hello_count == 2);
        if (p)
            CHECK_U64(p->seen_ms, 2000);
    }

    /* Changed HELLO (mapping_version) at t=2500: updated, not a duplicate. */
    {
        RmHsHello h = hello_make(PEER_INST, PEER_IP, 0, RMHS_LAG_ON);
        h.mapping_version = 8;
        n = rm_hs_encode_hello(pkt, sizeof pkt, &h);
        CHECK(n > 0);
        CHECK_EQ(rm_hs_state_ingest(&st, pkt, (size_t)n, PEER_IP, 2500, &ev), RMHS_INGEST_HELLO);
    }
    CHECK_EQ(st.stats.hello_rx, 3);
    CHECK_EQ(st.stats.hello_duplicate, 1);
    CHECK_EQ(st.stats.hello_updated, 1);
    {
        const RmHsPeer *p = rm_hs_state_peer(&st, PEER_IP, 2500);
        CHECK(p != NULL);
        if (p) {
            CHECK_EQ(p->hello.mapping_version, 8);
            CHECK_EQ(p->hello_count, 3);
            CHECK_U64(p->seen_ms, 2500);
        }
    }
    /* Changed LAG TLV alone also counts as an update. */
    {
        RmHsHello h = hello_make(PEER_INST, PEER_IP, 0, RMHS_LAG_OFF);
        h.mapping_version = 8;
        n = rm_hs_encode_hello(pkt, sizeof pkt, &h);
        CHECK_EQ(rm_hs_state_ingest(&st, pkt, (size_t)n, PEER_IP, 2600, &ev), RMHS_INGEST_HELLO);
    }
    CHECK_EQ(st.stats.hello_duplicate, 1);
    CHECK_EQ(st.stats.hello_updated, 2);
    CHECK(rm_hs_state_peer(&st, PEER_IP, 2600) != NULL);
    {
        const RmHsPeer *p = rm_hs_state_peer(&st, PEER_IP, 2600);
        if (p)
            CHECK_EQ(p->hello.lag_comp, RMHS_LAG_OFF);
    }

    /* New instance at the same ip replaces the peer entry (old answers would be invalidated). */
    n = enc_hello_pkt(pkt, PEER2_INST, PEER_IP, 1, RMHS_LAG_OFF);
    CHECK_EQ(rm_hs_state_ingest(&st, pkt, (size_t)n, PEER_IP, 2700, &ev), RMHS_INGEST_HELLO);
    CHECK_EQ(st.stats.hello_updated, 3);
    CHECK_EQ(st.stats.hello_rx, 5);
    CHECK_EQ(rm_hs_state_peer_count(&st, 2700), 1);
    {
        RmHsPeer *p = NULL;
        const RmHsPeer *cp = rm_hs_state_peer(&st, PEER_IP, 2700);
        CHECK(cp != NULL);
        if (cp) {
            CHECK_U64(cp->instance, PEER2_INST);
            CHECK_EQ(cp->hello_count, 1);
            CHECK_EQ(cp->hello.content_fmt, 2);
            CHECK_EQ(cp->hello.wid_ver, 3);
            CHECK_EQ(cp->hello.save_ver, 4);
            CHECK_EQ(cp->hello.icon_bits, 16);
            CHECK_EQ(cp->hello.supports_v2, 1);
        }
        (void)p;
    }

    /* Same instance from a new ip moves the entry (no duplicate peer slot). */
    n = enc_hello_pkt(pkt, PEER2_INST, PEER2_IP, 1, RMHS_LAG_OFF);
    CHECK_EQ(rm_hs_state_ingest(&st, pkt, (size_t)n, PEER2_IP, 2800, &ev), RMHS_INGEST_HELLO);
    CHECK_EQ(st.stats.hello_updated, 4);
    CHECK_EQ(st.stats.hello_rx, 6);
    CHECK_EQ(rm_hs_state_peer_count(&st, 2800), 1);
    CHECK(rm_hs_state_peer(&st, PEER_IP, 2800) == NULL);
    CHECK(rm_hs_state_peer(&st, PEER2_IP, 2800) != NULL);
    {
        const RmHsPeer *p = rm_hs_state_peer(&st, PEER2_IP, 2800);
        if (p) {
            CHECK_U64(p->instance, PEER2_INST);
            CHECK_EQ(p->hello_count, 2);
            CHECK_U64(p->seen_ms, 2800);
        }
    }

    /* A second peer adds a slot; state_peers copies fresh peers in slot order. */
    n = enc_hello_pkt(pkt, PEER3_INST, PEER3_IP, 0, RMHS_LAG_ON);
    CHECK_EQ(rm_hs_state_ingest(&st, pkt, (size_t)n, PEER3_IP, 2900, &ev), RMHS_INGEST_HELLO);
    CHECK_EQ(st.stats.hello_rx, 7);
    CHECK_EQ(rm_hs_state_peer_count(&st, 2900), 2);
    c = rm_hs_state_peers(&st, 2900, list, 4);
    CHECK_EQ(c, 2);
    CHECK_EQ(list[0].ip, PEER2_IP);
    CHECK_U64(list[0].instance, PEER2_INST);
    CHECK_EQ(list[1].ip, PEER3_IP);
    CHECK_U64(list[1].instance, PEER3_INST);
    CHECK_EQ(rm_hs_state_peers(&st, 2900, list, 1), 1);
    CHECK_EQ(list[0].ip, PEER2_IP);
    CHECK_EQ(rm_hs_state_peers(&st, 2900, NULL, 4), 0);
    CHECK_EQ(rm_hs_state_peers(NULL, 2900, list, 4), 0);

    /* Expire: peer2 seen 2800 -> expires at 7800; peer3 seen 2900 -> expires at 7900. */
    rm_hs_state_expire(&st, 7799);
    CHECK_EQ(st.stats.peers_expired, 0);
    CHECK_EQ(rm_hs_state_peer_count(&st, 7799), 2);
    rm_hs_state_expire(&st, 7800);
    CHECK_EQ(st.stats.peers_expired, 1);
    CHECK_EQ(rm_hs_state_peer_count(&st, 7800), 1);
    CHECK(rm_hs_state_peer(&st, PEER2_IP, 7800) == NULL);
    CHECK(rm_hs_state_peer(&st, PEER3_IP, 7800) != NULL);
    rm_hs_state_expire(&st, 7900);
    CHECK_EQ(st.stats.peers_expired, 2);
    CHECK_EQ(rm_hs_state_peer_count(&st, 7900), 0);
    rm_hs_state_expire(NULL, 0);
    rm_hs_state_reset_stats(&st);
    CHECK_EQ(st.stats.hello_rx, 0);
    CHECK_EQ(st.stats.peers_expired, 0);
    rm_hs_state_reset_stats(NULL);
}

/* ---- 13. state machine: self-filter, spoofing, malformed frames, rate limit (T15, T16) ----------- */

static void test_state_self_spoof_rate(void) {
    RmHsState st;
    RmHsEvent ev;
    uint8_t pkt[RMHS_MAX_FRAME + 8];
    uint8_t good[RMHS_MAX_FRAME];
    int n, good_n, i;

    /* from_ip == local_ip (broadcast loopback): self-dropped before parsing/rate limit, no token taken. */
    rm_hs_state_init(&st, true, LOCAL_INST, LOCAL_IP);
    n = enc_hello_pkt(pkt, PEER_INST, LOCAL_IP, 0, RMHS_LAG_UNKNOWN);
    CHECK(n > 0);
    CHECK_EQ(rm_hs_state_ingest(&st, pkt, (size_t)n, LOCAL_IP, 1000, &ev), RMHS_INGEST_DROP_SELF);
    CHECK_EQ(ev.kind, RMHS_EVT_DROP);
    CHECK_EQ(ev.result, RMHS_INGEST_DROP_SELF);
    CHECK_EQ(st.stats.dropped_self, 1);
    CHECK_EQ(st.stats.hello_rx, 0);
    CHECK_EQ(st.rate.started, 0);
    CHECK_EQ(rm_hs_state_peer_count(&st, 1000), 0);

    /* Claimed ip != transport source ip: spoofed, dropped; no peer stored. */
    n = enc_hello_pkt(pkt, PEER_INST, PEER2_IP, 0, RMHS_LAG_UNKNOWN);
    CHECK_EQ(rm_hs_state_ingest(&st, pkt, (size_t)n, PEER_IP, 1000, &ev), RMHS_INGEST_DROP_SPOOFED);
    CHECK_EQ(ev.kind, RMHS_EVT_DROP);
    CHECK_EQ(st.stats.dropped_spoofed, 1);
    CHECK_EQ(rm_hs_state_peer_count(&st, 1000), 0);
    CHECK_EQ(st.rate.started, 1); /* a token was spent on the spoofed datagram */

    /* Own instance announced by a foreign ip: self-dropped. */
    n = enc_hello_pkt(pkt, LOCAL_INST, PEER_IP, 0, RMHS_LAG_UNKNOWN);
    CHECK_EQ(rm_hs_state_ingest(&st, pkt, (size_t)n, PEER_IP, 1000, &ev), RMHS_INGEST_DROP_SELF);
    CHECK_EQ(st.stats.dropped_self, 2);
    CHECK_EQ(rm_hs_state_peer_count(&st, 1000), 0);

    /* Self-filter can be disabled by passing local_ip/local_instance 0: then such packets are stored. */
    rm_hs_state_init(&st, true, 0, 0);
    n = enc_hello_pkt(pkt, PEER_INST, PEER_IP, 0, RMHS_LAG_UNKNOWN);
    CHECK_EQ(rm_hs_state_ingest(&st, pkt, (size_t)n, PEER_IP, 1000, &ev), RMHS_INGEST_HELLO);
    CHECK_EQ(rm_hs_state_peer_count(&st, 1000), 1);

    /* T16 switch off: ingest ignores everything (no parse, no token, no peers). */
    rm_hs_state_init(&st, false, LOCAL_INST, LOCAL_IP);
    n = enc_hello_pkt(pkt, PEER_INST, PEER_IP, 1, RMHS_LAG_UNKNOWN);
    CHECK_EQ(rm_hs_state_ingest(&st, pkt, (size_t)n, PEER_IP, 1000, &ev), RMHS_INGEST_DROP_DISABLED);
    CHECK_EQ(ev.kind, RMHS_EVT_DROP);
    CHECK_EQ(ev.result, RMHS_INGEST_DROP_DISABLED);
    CHECK_EQ(st.stats.dropped_disabled, 1);
    CHECK_EQ(st.rate.started, 0);
    CHECK_EQ(rm_hs_state_peer_count(&st, 1000), 0);

    /* Token bucket: burst 16 at one instant; refill 8/s (1 token per 125 ms), deterministic integer arithmetic. */
    rm_hs_state_init(&st, true, LOCAL_INST, LOCAL_IP);
    good_n = enc_hello_pkt(good, PEER_INST, PEER_IP, 0, RMHS_LAG_UNKNOWN);
    for (i = 0; i < 16; i++)
        CHECK_EQ(rm_hs_state_ingest(&st, good, (size_t)good_n, PEER_IP, 0, &ev), RMHS_INGEST_HELLO);
    CHECK_EQ(st.stats.hello_rx, 16);
    CHECK_EQ(st.stats.hello_duplicate, 15);
    CHECK_EQ(st.stats.dropped_rate_limit, 0);
    {
        const RmHsPeer *p = rm_hs_state_peer(&st, PEER_IP, 0);
        CHECK(p != NULL);
        if (p)
            CHECK_EQ(p->hello_count, 16);
    }
    CHECK_EQ(rm_hs_state_ingest(&st, good, (size_t)good_n, PEER_IP, 0, &ev), RMHS_INGEST_DROP_RATE_LIMIT);
    CHECK_EQ(ev.kind, RMHS_EVT_DROP);
    CHECK_EQ(st.stats.dropped_rate_limit, 1);
    CHECK_EQ(st.stats.hello_rx, 16);
    CHECK_EQ(rm_hs_state_ingest(&st, good, (size_t)good_n, PEER_IP, 124, &ev), RMHS_INGEST_DROP_RATE_LIMIT);
    CHECK_EQ(st.stats.dropped_rate_limit, 2);
    CHECK_EQ(rm_hs_state_ingest(&st, good, (size_t)good_n, PEER_IP, 125, &ev), RMHS_INGEST_HELLO);
    CHECK_EQ(st.stats.hello_rx, 17);
    CHECK_EQ(st.stats.hello_duplicate, 16);
    CHECK_EQ(rm_hs_state_ingest(&st, good, (size_t)good_n, PEER_IP, 249, &ev), RMHS_INGEST_DROP_RATE_LIMIT);
    CHECK_EQ(rm_hs_state_ingest(&st, good, (size_t)good_n, PEER_IP, 250, &ev), RMHS_INGEST_HELLO);
    CHECK_EQ(st.stats.hello_rx, 18);

    /* Malformed frames consume tokens and are dropped without state changes. */
    rm_hs_state_init(&st, true, LOCAL_INST, LOCAL_IP);
    {
        uint8_t bad[RMHS_MAX_FRAME + 8];
        int bn;
        for (i = 0; i < 16; i++) {
            bn = enc_hello_pkt(bad, PEER_INST, PEER_IP, 0, RMHS_LAG_UNKNOWN);
            bad[0] = 'X'; /* bad magic */
            CHECK_EQ(rm_hs_state_ingest(&st, bad, (size_t)bn, PEER_IP, 0, &ev), RMHS_INGEST_DROP_MALFORMED);
            CHECK_EQ(ev.kind, RMHS_EVT_DROP);
        }
        CHECK_EQ(st.stats.dropped_malformed, 16);
        CHECK_EQ(st.stats.dropped_rate_limit, 0);
        CHECK_EQ(rm_hs_state_peer_count(&st, 0), 0);
        /* The 17th datagram (even a valid HELLO) is rate-limited before parsing. */
        bn = enc_hello_pkt(bad, PEER_INST, PEER_IP, 0, RMHS_LAG_UNKNOWN);
        CHECK_EQ(rm_hs_state_ingest(&st, bad, (size_t)bn, PEER_IP, 0, &ev), RMHS_INGEST_DROP_RATE_LIMIT);
        CHECK_EQ(st.stats.dropped_malformed, 16);
        CHECK_EQ(st.stats.dropped_rate_limit, 1);
        CHECK_EQ(st.stats.hello_rx, 0);
    }

    /* Malformed / unknown-version / unknown-type / oversized / truncated frames: each a malformed drop. */
    rm_hs_state_init(&st, true, LOCAL_INST, LOCAL_IP);
    good_n = enc_hello_pkt(good, PEER_INST, PEER_IP, 0, RMHS_LAG_UNKNOWN);
    {
        uint8_t bad[RMHS_MAX_FRAME + 16];
        int bn, k;
        struct {
            int kind;
            int len_delta;
            uint8_t off;
            uint8_t val;
        } cases[12];
        int nc = 0;
        /* 0 bad magic, 1 bad version, 2 type 0, 3 type 4, 4 reserved hdr flag, 5 reserved word, 6 payload_len+1,
         * 7 truncated, 8 oversized payload_len (>1012), 9 unknown-type query, 10 bad answer, 11 garbage 4 bytes. */
        memset(cases, 0, sizeof cases);
        cases[nc].kind = 0; cases[nc].off = 0; cases[nc].val = 'Z'; nc++;
        cases[nc].kind = 1; cases[nc].off = 4; cases[nc].val = 2; nc++;
        cases[nc].kind = 2; cases[nc].off = 5; cases[nc].val = 0; nc++;
        cases[nc].kind = 3; cases[nc].off = 5; cases[nc].val = 4; nc++;
        cases[nc].kind = 4; cases[nc].off = 7; cases[nc].val = 0x02; nc++;
        cases[nc].kind = 5; cases[nc].off = 10; cases[nc].val = 1; nc++;
        cases[nc].kind = 6; cases[nc].off = 8; cases[nc].val = (uint8_t)(good[8] + 1); nc++;
        cases[nc].kind = 7; cases[nc].len_delta = -1; nc++;
        cases[nc].kind = 8; cases[nc].off = 8; cases[nc].val = 0xF5; nc++;
        cases[nc].kind = 9; cases[nc].off = 5; cases[nc].val = RMHS_QUERY; nc++;
        cases[nc].kind = 10; cases[nc].off = 5; cases[nc].val = RMHS_ANSWER; nc++;
        cases[nc].kind = 11; cases[nc].len_delta = -1000; nc++;
        for (k = 0; k < nc; k++) {
            if (cases[k].kind == 11) {
                static const uint8_t junk[4] = {'B', 'A', 'D', '!'};
                CHECK_EQ(rm_hs_state_ingest(&st, junk, sizeof junk, PEER_IP, 0, &ev), RMHS_INGEST_DROP_MALFORMED);
                continue;
            }
            bn = good_n;
            memcpy(bad, good, (size_t)good_n);
            if (cases[k].len_delta == -1)
                bn = good_n - 1;
            else if (cases[k].kind == 9) {
                RmHsQuery q;
                memset(&q, 0, sizeof q);
                q.request_id = 1;
                bn = rm_hs_encode_query(bad, sizeof bad, &q);
                bad[5] = RMHS_HELLO; /* query payload under a HELLO header: too short for HELLO */
            } else if (cases[k].kind == 10) {
                RmHsAnswer a;
                uint8_t md[16];
                fill_digest(md, 0);
                memset(&a, 0, sizeof a);
                a.request_id = 1;
                a.responder_instance = PEER_INST;
                memcpy(a.mapping_digest, md, 16);
                bn = rm_hs_encode_answer(bad, sizeof bad, &a);
                bad[5] = RMHS_HELLO; /* answer payload under a HELLO header: too short for HELLO */
            } else {
                bad[cases[k].off] = cases[k].val;
                if (cases[k].kind == 8) {
                    bn = 12 + 1025;
                    memset(bad, 0, (size_t)bn);
                    memcpy(bad, good, 12);
                    bad[8] = 0xF5;
                    bad[9] = 0x03;
                }
            }
            CHECK_EQ(rm_hs_state_ingest(&st, bad, (size_t)bn, PEER_IP, 0, &ev), RMHS_INGEST_DROP_MALFORMED);
            CHECK_EQ(rm_hs_state_peer_count(&st, 0), 0);
        }
        CHECK_EQ(st.stats.dropped_malformed, (uint32_t)nc);
        /* NULL / empty packets are malformed drops, not crashes. */
        CHECK_EQ(rm_hs_state_ingest(&st, NULL, 20, PEER_IP, 1000, &ev), RMHS_INGEST_DROP_MALFORMED);
        CHECK_EQ(rm_hs_state_ingest(&st, good, 0, PEER_IP, 1000, &ev), RMHS_INGEST_DROP_MALFORMED);
        CHECK_EQ(st.stats.dropped_malformed, (uint32_t)(nc + 2));
        /* NULL state is an argument error (not an ingest code). */
        CHECK_EQ(rm_hs_state_ingest(NULL, good, (size_t)good_n, PEER_IP, 0, &ev), RMHS_ERR_ARG);
        /* ev == NULL is allowed: drops and deliveries still update state. */
        CHECK_EQ(rm_hs_state_ingest(&st, good, (size_t)good_n, PEER_IP, 2000, NULL), RMHS_INGEST_HELLO);
        CHECK_EQ(rm_hs_state_peer_count(&st, 2000), 1);
    }
}

/* ---- 14. state machine: QUERY/ANSWER matching, answer cache TTL, requery/leave/eviction (T13) ---- */

static void state_cache_answer(RmHsState *st, uint32_t req, uint64_t inst, const uint8_t md[16], uint8_t verdict,
                               const uint8_t *reasons, uint8_t nreasons, uint64_t t, int *out_rc) {
    uint8_t pkt[RMHS_MAX_FRAME];
    RmHsEvent ev;
    uint32_t from_ip = PEER_IP;
    size_t i;
    int n, rc;
    /* Send from the ip this instance is known at (PEER_IP when unknown, e.g. for stale-ANSWER tests). */
    for (i = 0; i < RMHS_MAX_PEERS; i++) {
        if (st && st->peers[i].used && st->peers[i].instance == inst) {
            from_ip = st->peers[i].ip;
            break;
        }
    }
    n = enc_simple_answer(pkt, req, inst, md, verdict, reasons, nreasons);
    rc = rm_hs_state_ingest(st, pkt, (size_t)n, from_ip, t, &ev);
    if (out_rc)
        *out_rc = rc;
}

static void test_state_query_answer_cache(void) {
    RmHsState R;
    RmHsEvent ev;
    uint8_t pkt[RMHS_MAX_FRAME];
    uint8_t md[16], md2[16], dd[16];
    uint8_t qn_buf[RMHS_MAX_FRAME];
    RmHsQuery q;
    RmHsCachedAnswer ca;
    int n, qn;

    rm_hs_state_init(&R, true, LOCAL_INST, LOCAL_IP);
    n = enc_hello_pkt(pkt, PEER_INST, PEER_IP, 1, RMHS_LAG_ON);
    CHECK(n > 0);
    CHECK_EQ(rm_hs_state_ingest(&R, pkt, (size_t)n, PEER_IP, 1000, &ev), RMHS_INGEST_HELLO);
    fill_digest(md, 0x00);
    fill_digest(md2, 0x20);
    fill_digest(dd, 0x40);

    /* QUERY ingest: delivered without any pending query or stored peer state. */
    memset(&q, 0, sizeof q);
    q.request_id = 42;
    q.mode = RMHS_MODE_DEPART;
    q.dep_count = 1;
    q.deps[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 78, 0x2Au, "akumi/map/78");
    qn = rm_hs_encode_query(qn_buf, sizeof qn_buf, &q);
    CHECK(qn > 0);
    CHECK_EQ(rm_hs_state_ingest(&R, qn_buf, (size_t)qn, PEER_IP, 1050, &ev), RMHS_INGEST_QUERY);
    CHECK_EQ(ev.kind, RMHS_EVT_QUERY);
    CHECK_EQ(ev.result, RMHS_INGEST_QUERY);
    CHECK_EQ(ev.from_ip, PEER_IP);
    CHECK_EQ(ev.u.query.request_id, 42);
    CHECK_EQ(ev.u.query.mode, RMHS_MODE_DEPART);
    CHECK_EQ(ev.u.query.dep_count, 1);
    CHECK_STR(ev.u.query.deps[0].key, "akumi/map/78");
    CHECK_EQ(ev.u.query.deps[0].id, 78);
    CHECK_EQ(R.stats.query_rx, 1);

    /* Register QUERY 42, then accept an ANSWER bound to peer instance + mapping digest + pending digest. */
    CHECK_EQ(rm_hs_state_begin_query(&R, 42, dd, 1000), RMHS_ERR_OK);
    {
        RmHsAnswer a;
        uint8_t reasons[1];
        memset(&a, 0, sizeof a);
        a.request_id = 42;
        a.verdict = RMHS_BLOCK;
        a.supports_v2 = true;
        a.responder_instance = PEER_INST;
        a.mapping_version = 7;
        memcpy(a.mapping_digest, md, 16);
        a.result_count = 1;
        a.results[0].category = RMHS_CAT_MAP;
        a.results[0].flags = RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED;
        a.results[0].reason = RMHS_REASON_MISSING;
        a.results[0].id = 78;
        copy_str(a.results[0].key, sizeof a.results[0].key, "akumi/map/sleeping-bird");
        reasons[0] = RMHS_REASON_MISSING;
        a.reason_count = 1;
        a.reasons[0] = reasons[0];
        n = rm_hs_encode_answer(pkt, sizeof pkt, &a);
        CHECK(n > 0);
        CHECK_EQ(rm_hs_state_ingest(&R, pkt, (size_t)n, PEER_IP, 1100, &ev), RMHS_INGEST_ANSWER);
    }
    CHECK_EQ(ev.kind, RMHS_EVT_ANSWER);
    CHECK_EQ(ev.result, RMHS_INGEST_ANSWER);
    CHECK_EQ(ev.answer_cached, 1);
    CHECK_EQ(ev.cached.verdict, RMHS_BLOCK);
    CHECK_EQ(ev.cached.request_id, 42);
    CHECK_EQ(ev.cached.reason_count, 1);
    CHECK_EQ(ev.cached.reasons[0], RMHS_REASON_MISSING);
    CHECK_EQ(ev.cached.peer_ip, PEER_IP);
    CHECK_U64(ev.cached.peer_instance, PEER_INST);
    CHECK_MEM(ev.cached.mapping_digest, md, 16);
    CHECK_MEM(ev.cached.deps_digest, dd, 16);
    CHECK_U64(ev.cached.stored_ms, 1100);
    CHECK_EQ(ev.u.answer.request_id, 42);
    CHECK_EQ(ev.u.answer.verdict, RMHS_BLOCK);
    CHECK_EQ(ev.u.answer.results[0].reason, RMHS_REASON_MISSING);
    CHECK_EQ(R.stats.answer_rx, 1);
    CHECK_EQ(R.stats.answer_cached, 1);
    CHECK_EQ(R.stats.dropped_stale, 0);

    /* Exact key match; every key component is required. */
    memset(&ca, 0xAA, sizeof ca);
    CHECK(rm_hs_state_lookup_answer(&R, 42, PEER_INST, md, dd, 1100, &ca));
    CHECK_EQ(ca.request_id, 42);
    CHECK_EQ(ca.verdict, RMHS_BLOCK);
    CHECK_EQ(ca.reason_count, 1);
    CHECK_EQ(ca.reasons[0], RMHS_REASON_MISSING);
    CHECK_EQ(ca.peer_ip, PEER_IP);
    CHECK_U64(ca.peer_instance, PEER_INST);
    CHECK_MEM(ca.mapping_digest, md, 16);
    CHECK_MEM(ca.deps_digest, dd, 16);
    CHECK_U64(ca.stored_ms, 1100);
    CHECK(rm_hs_state_lookup_answer(&R, 42, PEER_INST, md, dd, 1100, NULL));
    CHECK(!rm_hs_state_lookup_answer(&R, 43, PEER_INST, md, dd, 1100, &ca));
    CHECK(!rm_hs_state_lookup_answer(&R, 42, PEER2_INST, md, dd, 1100, &ca));
    CHECK(!rm_hs_state_lookup_answer(&R, 42, PEER_INST, md2, dd, 1100, &ca));
    CHECK(!rm_hs_state_lookup_answer(&R, 42, PEER_INST, md, md2, 1100, &ca));
    CHECK(!rm_hs_state_lookup_answer(NULL, 42, PEER_INST, md, dd, 1100, &ca));

    /* ANSWER cache TTL is 5 s: refresh the peer HELLO at t=2000 so only the answer is near expiry. */
    n = enc_hello_pkt(pkt, PEER_INST, PEER_IP, 1, RMHS_LAG_ON);
    CHECK_EQ(rm_hs_state_ingest(&R, pkt, (size_t)n, PEER_IP, 2000, &ev), RMHS_INGEST_HELLO);
    CHECK_EQ(R.stats.hello_duplicate, 1);
    CHECK(rm_hs_state_lookup_answer(&R, 42, PEER_INST, md, dd, 2000, NULL));
    CHECK(rm_hs_state_lookup_answer(&R, 42, PEER_INST, md, dd, 6099, NULL)); /* age 4999 */
    CHECK(!rm_hs_state_lookup_answer(&R, 42, PEER_INST, md, dd, 6100, &ca)); /* age 5000 */
    /* Pending query TTL is 5 s: at 6100 it is expired; expire() reports the answer expiry. */
    rm_hs_state_expire(&R, 6100);
    CHECK_EQ(R.stats.answers_expired, 1);
    CHECK_EQ(R.stats.peers_expired, 0);
    CHECK_EQ(rm_hs_state_peer_count(&R, 6100), 1);
    /* Peer expires at 7000; an expire then drops the peer (nothing cached left). */
    rm_hs_state_expire(&R, 7000);
    CHECK_EQ(R.stats.peers_expired, 1);
    CHECK_EQ(rm_hs_state_peer_count(&R, 7000), 0);

    /* ---- stale ANSWER cases (fresh states) ---- */
    {
        uint8_t reasons[1];
        reasons[0] = RMHS_REASON_MISSING;

        /* No pending QUERY for that request_id. */
        requester_with_peer(&R, md);
        CHECK_EQ(R.stats.hello_rx, 1);
        state_cache_answer(&R, 99, PEER_INST, md, RMHS_OK, NULL, 0, 1100, &n);
        CHECK_EQ(n, RMHS_INGEST_DROP_STALE);
        CHECK_EQ(R.stats.dropped_stale, 1);
        CHECK_EQ(R.stats.answer_rx, 0);
        CHECK(!rm_hs_state_lookup_answer(&R, 99, PEER_INST, md, dd, 1100, NULL));

        /* Unknown peer (no HELLO from that ip). */
        rm_hs_state_init(&R, true, LOCAL_INST, LOCAL_IP);
        CHECK_EQ(rm_hs_state_begin_query(&R, 42, dd, 1000), RMHS_ERR_OK);
        state_cache_answer(&R, 42, PEER_INST, md, RMHS_OK, NULL, 0, 1100, &n);
        CHECK_EQ(n, RMHS_INGEST_DROP_STALE);
        CHECK_EQ(R.stats.dropped_stale, 1);
        CHECK_EQ(rm_hs_state_peer_count(&R, 1100), 0);

        /* ANSWER from an unknown ip (peer known at another ip). */
        requester_with_peer(&R, md);
        CHECK_EQ(rm_hs_state_begin_query(&R, 42, dd, 1000), RMHS_ERR_OK);
        {
            uint8_t apkt[RMHS_MAX_FRAME];
            RmHsEvent aev;
            int an = enc_simple_answer(apkt, 42, PEER_INST, md, RMHS_OK, NULL, 0);
            CHECK_EQ(rm_hs_state_ingest(&R, apkt, (size_t)an, PEER2_IP, 1100, &aev), RMHS_INGEST_DROP_STALE);
        }

        /* Peer instance mismatch. */
        requester_with_peer(&R, md);
        CHECK_EQ(rm_hs_state_begin_query(&R, 42, dd, 1000), RMHS_ERR_OK);
        state_cache_answer(&R, 42, PEER2_INST, md, RMHS_OK, NULL, 0, 1100, &n);
        CHECK_EQ(n, RMHS_INGEST_DROP_STALE);

        /* Mapping digest mismatch against the peer's HELLO. */
        state_cache_answer(&R, 42, PEER_INST, md2, RMHS_OK, NULL, 0, 1100, &n);
        CHECK_EQ(n, RMHS_INGEST_DROP_STALE);

        /* Answer reason payload (structural) accepted only with the right mapping digest. */
        requester_with_peer(&R, md);
        CHECK_EQ(rm_hs_state_begin_query(&R, 42, dd, 1000), RMHS_ERR_OK);
        state_cache_answer(&R, 42, PEER_INST, md, RMHS_BLOCK, reasons, 1, 1100, &n);
        CHECK_EQ(n, RMHS_INGEST_ANSWER);
        CHECK(rm_hs_state_lookup_answer(&R, 42, PEER_INST, md, dd, 1100, NULL));
        /* Re-answer with a different verdict overwrites the same cache slot. */
        state_cache_answer(&R, 42, PEER_INST, md, RMHS_DEGRADE, NULL, 0, 1150, &n);
        CHECK_EQ(n, RMHS_INGEST_ANSWER);
        {
            RmHsCachedAnswer c2;
            CHECK(rm_hs_state_lookup_answer(&R, 42, PEER_INST, md, dd, 1150, &c2));
            CHECK_EQ(c2.verdict, RMHS_DEGRADE);
            CHECK_EQ(c2.reason_count, 0);
            CHECK_U64(c2.stored_ms, 1150);
        }

        /* Pending QUERY expired (started 2000, ANSWER at 7000 = age 5000). */
        requester_with_peer(&R, md);
        CHECK_EQ(rm_hs_state_begin_query(&R, 77, dd, 2000), RMHS_ERR_OK);
        state_cache_answer(&R, 77, PEER_INST, md, RMHS_OK, NULL, 0, 7000, &n);
        CHECK_EQ(n, RMHS_INGEST_DROP_STALE);
        CHECK_EQ(R.stats.dropped_stale, 1);

        /* Own instance in ANSWER.responder_instance: self-dropped before peer/pending matching. */
        requester_with_peer(&R, md);
        CHECK_EQ(rm_hs_state_begin_query(&R, 42, dd, 1000), RMHS_ERR_OK);
        state_cache_answer(&R, 42, LOCAL_INST, md, RMHS_OK, NULL, 0, 1100, &n);
        CHECK_EQ(n, RMHS_INGEST_DROP_SELF);
        CHECK_EQ(R.stats.dropped_self, 1);
        CHECK_EQ(R.stats.answer_rx, 0);

        /* ANSWER from own ip: self-dropped before parsing. */
        {
            uint8_t apkt[RMHS_MAX_FRAME];
            RmHsEvent aev;
            int an = enc_simple_answer(apkt, 42, PEER_INST, md, RMHS_OK, NULL, 0);
            CHECK_EQ(rm_hs_state_ingest(&R, apkt, (size_t)an, LOCAL_IP, 1100, &aev), RMHS_INGEST_DROP_SELF);
        }

        /* Malformed ANSWER (version 1 frame, truncated): dropped malformed, nothing cached. */
        requester_with_peer(&R, md);
        CHECK_EQ(rm_hs_state_begin_query(&R, 42, dd, 1000), RMHS_ERR_OK);
        {
            uint8_t apkt[RMHS_MAX_FRAME];
            RmHsEvent aev;
            int an = enc_simple_answer(apkt, 42, PEER_INST, md, RMHS_OK, NULL, 0);
            an -= 1;
            CHECK_EQ(rm_hs_state_ingest(&R, apkt, (size_t)an, PEER_IP, 1100, &aev), RMHS_INGEST_DROP_MALFORMED);
            apkt[5] = RMHS_QUERY;
            CHECK_EQ(rm_hs_state_ingest(&R, apkt, (size_t)an, PEER_IP, 1100, &aev), RMHS_INGEST_DROP_MALFORMED);
        }
        CHECK_EQ(R.stats.dropped_malformed, 2);
        CHECK(!rm_hs_state_lookup_answer(&R, 42, PEER_INST, md, dd, 1100, NULL));
    }
}

static void test_state_requery_leave_eviction(void) {
    RmHsState R;
    RmHsEvent ev;
    uint8_t pkt[RMHS_MAX_FRAME];
    uint8_t md[16], md2[16], dd[16];
    RmHsHello h;
    RmHsCachedAnswer ca;
    int n, rc, i;

    fill_digest(md, 0x00);
    fill_digest(md2, 0x20);
    fill_digest(dd, 0x40);

    /* Duplicate HELLO keeps cached answers; requery/clear_query/HELLO-change/leave invalidate them. */
    requester_with_peer(&R, md);
    CHECK_EQ(rm_hs_state_begin_query(&R, 42, dd, 1000), RMHS_ERR_OK);
    state_cache_answer(&R, 42, PEER_INST, md, RMHS_OK, NULL, 0, 1100, &rc);
    CHECK_EQ(rc, RMHS_INGEST_ANSWER);
    CHECK(rm_hs_state_lookup_answer(&R, 42, PEER_INST, md, dd, 1100, NULL));

    /* Identical duplicate HELLO at 1200: answer stays cached (not a change). */
    n = enc_hello_pkt(pkt, PEER_INST, PEER_IP, 1, RMHS_LAG_ON);
    CHECK_EQ(rm_hs_state_ingest(&R, pkt, (size_t)n, PEER_IP, 1200, &ev), RMHS_INGEST_HELLO);
    CHECK_EQ(R.stats.hello_duplicate, 1);
    CHECK_EQ(R.stats.answers_invalidated, 0);
    CHECK(rm_hs_state_lookup_answer(&R, 42, PEER_INST, md, dd, 1200, NULL));

    /* Requery with the same request_id (e.g. a retry): cached answers for it are dropped; a fresh ANSWER works. */
    CHECK_EQ(rm_hs_state_begin_query(&R, 42, dd, 1300), RMHS_ERR_OK);
    CHECK_EQ(R.stats.answers_invalidated, 1);
    CHECK(!rm_hs_state_lookup_answer(&R, 42, PEER_INST, md, dd, 1300, NULL));
    state_cache_answer(&R, 42, PEER_INST, md, RMHS_DEGRADE, NULL, 0, 1400, &rc);
    CHECK_EQ(rc, RMHS_INGEST_ANSWER);
    CHECK(rm_hs_state_lookup_answer(&R, 42, PEER_INST, md, dd, 1400, &ca));
    CHECK_EQ(ca.verdict, RMHS_DEGRADE);

    /* clear_query (timeout/abort): pending + cached answers removed; a late ANSWER is stale. */
    CHECK(rm_hs_state_clear_query(&R, 42));
    CHECK_EQ(R.stats.answers_invalidated, 2);
    CHECK(!rm_hs_state_lookup_answer(&R, 42, PEER_INST, md, dd, 1400, NULL));
    CHECK(!rm_hs_state_clear_query(&R, 42));
    state_cache_answer(&R, 42, PEER_INST, md, RMHS_OK, NULL, 0, 1500, &rc);
    CHECK_EQ(rc, RMHS_INGEST_DROP_STALE);
    CHECK_EQ(R.stats.dropped_stale, 1);

    /* New request_id 43; then a changed HELLO (mapping digest) invalidates cached answers for the peer. */
    CHECK(rm_hs_state_clear_query(&R, 43) == false);
    CHECK_EQ(rm_hs_state_begin_query(&R, 43, dd, 1600), RMHS_ERR_OK);
    state_cache_answer(&R, 43, PEER_INST, md, RMHS_OK, NULL, 0, 1700, &rc);
    CHECK_EQ(rc, RMHS_INGEST_ANSWER);
    CHECK(rm_hs_state_lookup_answer(&R, 43, PEER_INST, md, dd, 1700, NULL));
    h = hello_make(PEER_INST, PEER_IP, 1, RMHS_LAG_ON);
    memcpy(h.mapping_digest, md2, 16);
    h.mapping_version = 8;
    n = rm_hs_encode_hello(pkt, sizeof pkt, &h);
    CHECK_EQ(rm_hs_state_ingest(&R, pkt, (size_t)n, PEER_IP, 1800, &ev), RMHS_INGEST_HELLO);
    CHECK_EQ(R.stats.hello_updated, 1);
    CHECK_EQ(R.stats.answers_invalidated, 3);
    CHECK(!rm_hs_state_lookup_answer(&R, 43, PEER_INST, md, dd, 1800, NULL));
    /* New HELLO digest: requery 44 binds to the new digest and caches. */
    CHECK_EQ(rm_hs_state_begin_query(&R, 44, dd, 1900), RMHS_ERR_OK);
    state_cache_answer(&R, 44, PEER_INST, md2, RMHS_BLOCK, NULL, 0, 2000, &rc);
    CHECK_EQ(rc, RMHS_INGEST_ANSWER);
    CHECK(rm_hs_state_lookup_answer(&R, 44, PEER_INST, md2, dd, 2000, &ca));
    CHECK_EQ(ca.verdict, RMHS_BLOCK);
    CHECK_MEM(ca.mapping_digest, md2, 16);

    /* Peer leaves: entry removed and its cached answers invalidated; a late ANSWER is stale. */
    CHECK(rm_hs_state_remove_peer(&R, PEER_IP, 2100));
    CHECK_EQ(R.stats.answers_invalidated, 4);
    CHECK_EQ(rm_hs_state_peer_count(&R, 2100), 0);
    CHECK(rm_hs_state_peer(&R, PEER_IP, 2100) == NULL);
    CHECK(!rm_hs_state_lookup_answer(&R, 44, PEER_INST, md2, dd, 2100, NULL));
    CHECK(!rm_hs_state_remove_peer(&R, PEER_IP, 2100));
    state_cache_answer(&R, 44, PEER_INST, md2, RMHS_BLOCK, NULL, 0, 2200, &rc);
    CHECK_EQ(rc, RMHS_INGEST_DROP_STALE);
    CHECK_EQ(R.stats.dropped_stale, 2);
    CHECK(rm_hs_state_remove_peer(NULL, PEER_IP, 0) == false);

    /* Peer expiry invalidates cached answers even if an ANSWER is younger than its own TTL. */
    requester_with_peer(&R, md);
    CHECK_EQ(rm_hs_state_begin_query(&R, 50, dd, 1000), RMHS_ERR_OK);
    state_cache_answer(&R, 50, PEER_INST, md, RMHS_OK, NULL, 0, 1100, &rc);
    CHECK_EQ(rc, RMHS_INGEST_ANSWER);
    CHECK(rm_hs_state_lookup_answer(&R, 50, PEER_INST, md, dd, 1100, NULL));
    rm_hs_state_expire(&R, 6000); /* peer seen 1000 -> age 5000; answer stored 1100 -> age 4900 */
    CHECK_EQ(R.stats.peers_expired, 1);
    CHECK(R.stats.answers_invalidated >= 1);
    CHECK_EQ(R.stats.answers_expired, 0);
    CHECK(!rm_hs_state_lookup_answer(&R, 50, PEER_INST, md, dd, 6000, NULL));

    /* Answer cache holds 8 entries; the 9th evicts the oldest. Pending table holds 4; the 5th evicts the oldest. */
    requester_with_peer(&R, md);
    for (i = 0; i < 9; i++) {
        CHECK_EQ(rm_hs_state_begin_query(&R, (uint32_t)(100 + i), dd, 1000), RMHS_ERR_OK);
        state_cache_answer(&R, (uint32_t)(100 + i), PEER_INST, md, (uint8_t)(i % 3), NULL, 0, (uint64_t)(1000 + i), &rc);
        CHECK_EQ(rc, RMHS_INGEST_ANSWER);
    }
    CHECK(!rm_hs_state_lookup_answer(&R, 100, PEER_INST, md, dd, 1008, NULL)); /* evicted */
    CHECK(rm_hs_state_lookup_answer(&R, 101, PEER_INST, md, dd, 1008, NULL));
    CHECK(rm_hs_state_lookup_answer(&R, 108, PEER_INST, md, dd, 1008, &ca));
    CHECK_EQ(ca.verdict, (uint8_t)(8 % 3));
    /* Re-answer for request 108 after requery: accepted, does not break the other cached entries. */
    CHECK_EQ(rm_hs_state_begin_query(&R, 108, dd, 1009), RMHS_ERR_OK);
    state_cache_answer(&R, 108, PEER_INST, md, RMHS_BLOCK, NULL, 0, 1010, &rc);
    CHECK_EQ(rc, RMHS_INGEST_ANSWER);
    CHECK(rm_hs_state_lookup_answer(&R, 108, PEER_INST, md, dd, 1010, &ca));
    CHECK_EQ(ca.verdict, RMHS_BLOCK);
    CHECK(rm_hs_state_lookup_answer(&R, 101, PEER_INST, md, dd, 1010, NULL));

    /* Pending eviction: queries 200..204 registered without answers; 200 is evicted by 204. */
    requester_with_peer(&R, md);
    for (i = 0; i < 5; i++)
        CHECK_EQ(rm_hs_state_begin_query(&R, (uint32_t)(200 + i), dd, 1000), RMHS_ERR_OK);
    state_cache_answer(&R, 200, PEER_INST, md, RMHS_OK, NULL, 0, 1100, &rc);
    CHECK_EQ(rc, RMHS_INGEST_DROP_STALE);
    state_cache_answer(&R, 204, PEER_INST, md, RMHS_OK, NULL, 0, 1110, &rc);
    CHECK_EQ(rc, RMHS_INGEST_ANSWER);
    CHECK(rm_hs_state_lookup_answer(&R, 204, PEER_INST, md, dd, 1110, NULL));
    CHECK(rm_hs_state_lookup_answer(&R, 203, PEER_INST, md, dd, 1110, NULL) == false); /* no answer for 203 yet */

    /* Peer table holds 4; the 5th peer evicts the least recently seen entry. */
    rm_hs_state_init(&R, true, LOCAL_INST, LOCAL_IP);
    {
        static const uint32_t ips[5] = {0x0A000001u, 0x0A000002u, 0x0A000003u, 0x0A000004u, 0x0A000005u};
        static const uint64_t insts[5] = {0x21ULL, 0x22ULL, 0x23ULL, 0x24ULL, 0x25ULL};
        for (i = 0; i < 5; i++) {
            n = enc_hello_pkt(pkt, insts[i], ips[i], 0, RMHS_LAG_UNKNOWN);
            CHECK_EQ(rm_hs_state_ingest(&R, pkt, (size_t)n, ips[i], (uint64_t)(2000 + i), &ev), RMHS_INGEST_HELLO);
        }
        CHECK_EQ(R.stats.peers_evicted, 1);
        CHECK_EQ(rm_hs_state_peer_count(&R, 2004), 4);
        CHECK(rm_hs_state_peer(&R, ips[0], 2004) == NULL);
        for (i = 1; i < 5; i++)
            CHECK(rm_hs_state_peer(&R, ips[i], 2004) != NULL);
    }
}

/* ---- 15. state machine: 3-peer cache aggregation (T12/T13) --------------------------------------- */

static void test_state_three_peers(void) {
    RmHsState R;
    RmHsEvent ev;
    uint8_t pkt[RMHS_MAX_FRAME];
    uint8_t md[16], dd[16];
    uint8_t verdicts[3];
    static const uint32_t ips[3] = {PEER_IP, PEER2_IP, PEER3_IP};
    static const uint64_t insts[3] = {PEER_INST, PEER2_INST, PEER3_INST};
    int i, n;
    uint8_t reasons_cosmetic[1] = {RMHS_REASON_COSMETIC};
    uint8_t reasons_missing[1] = {RMHS_REASON_MISSING};
    RmHsPeer list[4];

    fill_digest(md, 0x00);
    fill_digest(dd, 0x40);
    rm_hs_state_init(&R, true, LOCAL_INST, LOCAL_IP);
    for (i = 0; i < 3; i++) {
        n = enc_hello_pkt(pkt, insts[i], ips[i], 1, RMHS_LAG_ON);
        CHECK_EQ(rm_hs_state_ingest(&R, pkt, (size_t)n, ips[i], (uint64_t)(1000 + i), &ev), RMHS_INGEST_HELLO);
    }
    CHECK_EQ(rm_hs_state_peer_count(&R, 1002), 3);
    CHECK_EQ(rm_hs_state_peers(&R, 1002, list, 4), 3);
    CHECK_EQ(list[0].ip, PEER_IP);
    CHECK_EQ(list[2].ip, PEER3_IP);

    /* Round 1: peers answer OK / DEGRADE / OK -> worst DEGRADE. */
    CHECK_EQ(rm_hs_state_begin_query(&R, 50, dd, 1000), RMHS_ERR_OK);
    {
        static const uint8_t v[3] = {RMHS_OK, RMHS_DEGRADE, RMHS_OK};
        for (i = 0; i < 3; i++) {
            void *rp = NULL;
            uint8_t rn = 0;
            if (v[i] == RMHS_DEGRADE) {
                rp = reasons_cosmetic;
                rn = 1;
            }
            state_cache_answer(&R, 50, insts[i], md, v[i], (const uint8_t *)rp, rn, (uint64_t)(1100 + i * 10), &n);
            CHECK_EQ(n, RMHS_INGEST_ANSWER);
        }
        for (i = 0; i < 3; i++) {
            RmHsCachedAnswer ca;
            CHECK(rm_hs_state_lookup_answer(&R, 50, insts[i], md, dd, 1120, &ca));
            CHECK_EQ(ca.verdict, v[i]);
            CHECK_EQ(ca.peer_ip, ips[i]);
            verdicts[i] = ca.verdict;
        }
        CHECK_EQ(rm_hs_worst_verdict(verdicts, 3), RMHS_DEGRADE);
    }

    /* Round 2 (requery): OK / BLOCK(MISSING) / DEGRADE -> worst BLOCK. */
    CHECK_EQ(rm_hs_state_begin_query(&R, 51, dd, 1200), RMHS_ERR_OK);
    {
        static const uint8_t v[3] = {RMHS_OK, RMHS_BLOCK, RMHS_DEGRADE};
        for (i = 0; i < 3; i++) {
            const uint8_t *rp = NULL;
            uint8_t rn = 0;
            if (v[i] == RMHS_BLOCK) {
                rp = reasons_missing;
                rn = 1;
            } else if (v[i] == RMHS_DEGRADE) {
                rp = reasons_cosmetic;
                rn = 1;
            }
            state_cache_answer(&R, 51, insts[i], md, v[i], rp, rn, (uint64_t)(1300 + i * 10), &n);
            CHECK_EQ(n, RMHS_INGEST_ANSWER);
        }
        for (i = 0; i < 3; i++) {
            RmHsCachedAnswer ca;
            CHECK(rm_hs_state_lookup_answer(&R, 51, insts[i], md, dd, 1320, &ca));
            verdicts[i] = ca.verdict;
        }
        CHECK_EQ(rm_hs_worst_verdict(verdicts, 3), RMHS_BLOCK);
    }

    /* Peer 2 leaves: its answer is gone, the other two stay; aggregate over the remaining two is OK. */
    CHECK(rm_hs_state_remove_peer(&R, PEER2_IP, 1400));
    CHECK_EQ(rm_hs_state_peer_count(&R, 1400), 2);
    {
        RmHsCachedAnswer ca;
        CHECK(!rm_hs_state_lookup_answer(&R, 51, PEER2_INST, md, dd, 1400, NULL));
        CHECK(rm_hs_state_lookup_answer(&R, 51, PEER_INST, md, dd, 1400, &ca));
        verdicts[0] = ca.verdict;
        CHECK(rm_hs_state_lookup_answer(&R, 51, PEER3_INST, md, dd, 1400, &ca));
        verdicts[1] = ca.verdict;
    }
    CHECK_EQ(rm_hs_worst_verdict(verdicts, 2), RMHS_DEGRADE);
    /* Re-query after the peer left: only the 2 remaining peers answer; aggregate correct. */
    CHECK_EQ(rm_hs_state_begin_query(&R, 52, dd, 1500), RMHS_ERR_OK);
    state_cache_answer(&R, 52, PEER_INST, md, RMHS_OK, NULL, 0, 1600, &n);
    CHECK_EQ(n, RMHS_INGEST_ANSWER);
    state_cache_answer(&R, 52, PEER3_INST, md, RMHS_DEGRADE, reasons_cosmetic, 1, 1610, &n);
    CHECK_EQ(n, RMHS_INGEST_ANSWER);
    CHECK(!rm_hs_state_lookup_answer(&R, 52, PEER2_INST, md, dd, 1610, NULL));
    verdicts[0] = RMHS_OK;
    verdicts[1] = RMHS_DEGRADE;
    CHECK_EQ(rm_hs_worst_verdict(verdicts, 2), RMHS_DEGRADE);
}

/* ---- 16. end-to-end offline flow: HELLO/QUERY/ANSWER bytes, state cache and evaluation agree ------- */

static void test_end_to_end_wire(void) {
    RmHsEvent ev;
    uint8_t pkt[RMHS_MAX_FRAME];
    uint8_t md[16], dd[16];
    RmHsFormatReq f1 = fmt_v1();
    RmHsFormatReq f2 = fmt_v2();
    RmHsEvalOptions o;
    RmHsPeerEval ev_peer;
    RmHsAnswer ans;
    RmHsQuery q;
    RmHsDep deps[1];
    uint8_t verdicts[1];
    RmHsCachedAnswer ca;
    char sum[256];
    int n, qn, rc;

    rm_hs_eval_options_init(&o);
    fill_digest(md, 0x00);
    /* ---------- T8: same id, different content (required reward 3180) ---------- */
    deps[0] = dep_make(RMHS_CAT_REWARD, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 3180, 0x11u,
                       "anjanath-lab/reward/scale");
    {
        FakePeer fp;
        RmHsHello h = hello_make(PEER_INST, PEER_IP, 0, RMHS_LAG_UNKNOWN);
        RmHsPeerInput pin;
        RmHsState R, P;

        fake_init(&fp);
        fake_add(&fp, RMHS_CAT_REWARD, 3180, 0x22u, "gu-levels/reward/scale", "gu-levels");
        pin = peer_with_hello(&h, &fp);
        CHECK_EQ(rm_hs_eval_peer(deps, 1, &f1, &o, &pin, &ev_peer), RMHS_ERR_OK);
        CHECK_EQ(ev_peer.verdict, RMHS_BLOCK);
        CHECK_EQ(ev_peer.reasons[0], RMHS_REASON_SAME_ID_DIFF_CONTENT);
        CHECK_EQ(ev_peer.results[0].peer_id, 3180);
        CHECK_EQ(ev_peer.results[0].peer_version_or_hash, 0x22u);
        CHECK_EQ(rm_hs_format_peer_summary(&ev_peer, sum, sizeof sum), (int)strlen("verdict=BLOCK same_id_diff_content=reward:anjanath-lab/reward/scale"));
        CHECK_STR(sum, "verdict=BLOCK same_id_diff_content=reward:anjanath-lab/reward/scale");

        /* Answerer builds the wire ANSWER for request 7 from its own evaluation. */
        CHECK_EQ(rm_hs_answer_from_eval(&ev_peer, 7, PEER_INST, 7, md, false, &ans), RMHS_ERR_OK);
        n = rm_hs_encode_answer(pkt, sizeof pkt, &ans);
        CHECK_EQ(n, 90); /* 12 + 36 + (16 + 25) + 1 reason */
        {
            RmHsAnswer da;
            CHECK_EQ(rm_hs_decode_answer(pkt, (size_t)n, &da), RMHS_ERR_OK);
            CHECK_EQ(da.request_id, 7);
            CHECK_EQ(da.verdict, RMHS_BLOCK);
            CHECK_EQ(da.result_count, 1);
            CHECK_EQ(da.reasons[0], RMHS_REASON_SAME_ID_DIFF_CONTENT);
            CHECK_STR(da.results[0].key, "anjanath-lab/reward/scale");
        }

        /* Requester side: HELLO -> QUERY bytes -> peer ingests; peer ANSWER -> requester caches it. */
        rm_hs_state_init(&R, true, LOCAL_INST, LOCAL_IP);
        rm_hs_state_init(&P, true, PEER_INST, PEER_IP);
        n = enc_hello_pkt(pkt, PEER_INST, PEER_IP, 0, RMHS_LAG_UNKNOWN);
        CHECK_EQ(rm_hs_state_ingest(&R, pkt, (size_t)n, PEER_IP, 1000, &ev), RMHS_INGEST_HELLO);
        rm_hs_deps_digest(deps, 1, &f1, dd);
        CHECK_EQ(rm_hs_state_begin_query(&R, 7, dd, 1000), RMHS_ERR_OK);
        memset(&q, 0, sizeof q);
        q.request_id = 7;
        q.mode = RMHS_MODE_DEPART;
        q.dep_count = 1;
        q.deps[0] = deps[0];
        qn = rm_hs_encode_query(pkt, sizeof pkt, &q);
        CHECK(qn > 0);
        CHECK_EQ(rm_hs_state_ingest(&P, pkt, (size_t)qn, LOCAL_IP, 1050, &ev), RMHS_INGEST_QUERY);
        CHECK_EQ(ev.u.query.request_id, 7);
        CHECK_EQ(ev.u.query.dep_count, 1);
        CHECK_STR(ev.u.query.deps[0].key, "anjanath-lab/reward/scale");
        /* Answerer re-evaluates the decoded dependency set (same peer content here) and sends the ANSWER bytes. */
        n = rm_hs_encode_answer(pkt, sizeof pkt, &ans);
        CHECK_EQ(rm_hs_state_ingest(&R, pkt, (size_t)n, PEER_IP, 1100, &ev), RMHS_INGEST_ANSWER);
        CHECK_EQ(ev.cached.verdict, RMHS_BLOCK);
        CHECK_EQ(ev.cached.reasons[0], RMHS_REASON_SAME_ID_DIFF_CONTENT);
        CHECK(rm_hs_state_lookup_answer(&R, 7, PEER_INST, md, dd, 1100, &ca));
        CHECK_EQ(ca.verdict, ev_peer.verdict);
        verdicts[0] = ca.verdict;
        CHECK_EQ(rm_hs_worst_verdict(verdicts, 1), ev_peer.verdict);
    }

    /* ---------- T7: single side lacks the map provider (map 78), task blocked with MISSING ---------- */
    deps[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 78, 0x2Au, "akumi/map/sleeping-bird");
    {
        FakePeer fp, empty;
        RmHsHello h = hello_make(PEER_INST, PEER_IP, 0, RMHS_LAG_UNKNOWN);
        RmHsPeerInput pin;
        RmHsState R;

        fake_init(&fp);
        fake_init(&empty);
        fake_add(&fp, RMHS_CAT_MAP, 77, 0x2Au, "akumi/map/akumi-forest", "akumi");
        pin = peer_with_hello(&h, &fp);
        CHECK_EQ(rm_hs_eval_peer(deps, 1, &f1, &o, &pin, &ev_peer), RMHS_ERR_OK);
        CHECK_EQ(ev_peer.verdict, RMHS_BLOCK);
        CHECK_EQ(ev_peer.reasons[0], RMHS_REASON_MISSING);
        CHECK_EQ(rm_hs_format_peer_summary(&ev_peer, sum, sizeof sum), (int)strlen("verdict=BLOCK missing=map:akumi/map/sleeping-bird"));
        CHECK_STR(sum, "verdict=BLOCK missing=map:akumi/map/sleeping-bird");
        CHECK_EQ(rm_hs_answer_from_eval(&ev_peer, 8, PEER_INST, 7, md, false, &ans), RMHS_ERR_OK);
        n = rm_hs_encode_answer(pkt, sizeof pkt, &ans);
        CHECK_EQ(n, 12 + 36 + 16 + 23 + 1); /* one result: 16 + 23-byte key; one reason */

        rm_hs_state_init(&R, true, LOCAL_INST, LOCAL_IP);
        n = enc_hello_pkt(pkt, PEER_INST, PEER_IP, 0, RMHS_LAG_UNKNOWN);
        CHECK_EQ(rm_hs_state_ingest(&R, pkt, (size_t)n, PEER_IP, 1000, &ev), RMHS_INGEST_HELLO);
        rm_hs_deps_digest(deps, 1, &f1, dd);
        CHECK_EQ(rm_hs_state_begin_query(&R, 8, dd, 1000), RMHS_ERR_OK);
        n = rm_hs_encode_answer(pkt, sizeof pkt, &ans);
        CHECK_EQ(rm_hs_state_ingest(&R, pkt, (size_t)n, PEER_IP, 1100, &ev), RMHS_INGEST_ANSWER);
        CHECK(rm_hs_state_lookup_answer(&R, 8, PEER_INST, md, dd, 1100, &ca));
        CHECK_EQ(ca.verdict, RMHS_BLOCK);
        CHECK_EQ(ca.reasons[0], RMHS_REASON_MISSING);
    }

    /* ---------- T5: both sides support v2, v2 task -> OK; QUERY carries the dependency set ---------- */
    deps[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 78, 0x2Au, "akumi/map/78");
    {
        FakePeer fp;
        RmHsHello h = hello_make(PEER_INST, PEER_IP, 1, RMHS_LAG_ON);
        RmHsPeerInput pin;
        RmHsState R, P;

        fake_init(&fp);
        fake_add(&fp, RMHS_CAT_MAP, 78, 0x2Au, "akumi/map/78", "akumi");
        pin = peer_with_hello(&h, &fp);
        CHECK_EQ(rm_hs_eval_peer(deps, 1, &f2, &o, &pin, &ev_peer), RMHS_ERR_OK);
        CHECK_EQ(ev_peer.verdict, RMHS_OK);
        CHECK_EQ(ev_peer.reason_count, 0);
        CHECK_EQ(ev_peer.results[0].peer_version_or_hash, 0x2Au);
        CHECK_EQ(rm_hs_answer_from_eval(&ev_peer, 9, PEER_INST, 7, md, true, &ans), RMHS_ERR_OK);
        CHECK_EQ(ans.supports_v2, 1);
        n = rm_hs_encode_answer(pkt, sizeof pkt, &ans);
        CHECK_EQ(n, 12 + 36 + 16 + 12); /* OK: no reasons */
        CHECK_EQ(pkt[6], 0x01);         /* header v2 flag from responder */

        rm_hs_state_init(&R, true, LOCAL_INST, LOCAL_IP);
        rm_hs_state_init(&P, true, PEER_INST, PEER_IP);
        n = enc_hello_pkt(pkt, PEER_INST, PEER_IP, 1, RMHS_LAG_ON);
        CHECK_EQ(rm_hs_state_ingest(&R, pkt, (size_t)n, PEER_IP, 1000, &ev), RMHS_INGEST_HELLO);
        {
            const RmHsPeer *peer = rm_hs_state_peer(&R, PEER_IP, 1000);
            CHECK(peer != NULL);
            if (peer) {
                CHECK_EQ(peer->hello.content_fmt, 2);
                CHECK_EQ(peer->hello.supports_v2, 1);
                CHECK_EQ(peer->hello.wid_ver, 3);
                CHECK_EQ(peer->hello.save_ver, 4);
                CHECK_EQ(peer->hello.icon_bits, 16);
            }
        }
        rm_hs_deps_digest(deps, 1, &f2, dd);
        CHECK_EQ(rm_hs_state_begin_query(&R, 9, dd, 1000), RMHS_ERR_OK);
        memset(&q, 0, sizeof q);
        q.request_id = 9;
        q.mode = RMHS_MODE_JOIN;
        q.supports_v2 = true;
        q.flags = RMHS_QUERY_FLAG_NEED_RESOLVED;
        q.dep_count = 1;
        q.deps[0] = deps[0];
        qn = rm_hs_encode_query(pkt, sizeof pkt, &q);
        CHECK(qn > 0);
        CHECK_EQ(pkt[6], 0x01);
        CHECK_EQ(rm_hs_state_ingest(&P, pkt, (size_t)qn, LOCAL_IP, 1050, &ev), RMHS_INGEST_QUERY);
        CHECK_EQ(ev.u.query.supports_v2, 1);
        CHECK_EQ(ev.u.query.flags, RMHS_QUERY_FLAG_NEED_RESOLVED);
        CHECK_STR(ev.u.query.deps[0].key, "akumi/map/78");
        n = rm_hs_encode_answer(pkt, sizeof pkt, &ans);
        CHECK_EQ(rm_hs_state_ingest(&R, pkt, (size_t)n, PEER_IP, 1100, &ev), RMHS_INGEST_ANSWER);
        CHECK(rm_hs_state_lookup_answer(&R, 9, PEER_INST, md, dd, 1100, &ca));
        CHECK_EQ(ca.verdict, RMHS_OK);
        CHECK_EQ(ca.reason_count, 0);
    }

    /* ---------- mixed task: 3 peers (OK, DEGRADE, BLOCK) via cached answers ---------- */
    {
        RmHsState R;
        static const uint32_t ips[3] = {PEER_IP, PEER2_IP, PEER3_IP};
        static const uint64_t insts[3] = {PEER_INST, PEER2_INST, PEER3_INST};
        static const uint8_t vs[3] = {RMHS_OK, RMHS_DEGRADE, RMHS_BLOCK};
        uint8_t reasons[1] = {RMHS_REASON_COSMETIC};
        uint8_t mv[3];
        int i;

        deps[0] = dep_make(RMHS_CAT_MAP, RMHS_DEP_REQUIRED | RMHS_DEP_KEY_RESOLVED, 78, 0x2Au, "akumi/map/78");
        rm_hs_deps_digest(deps, 1, &f1, dd);
        rm_hs_state_init(&R, true, LOCAL_INST, LOCAL_IP);
        for (i = 0; i < 3; i++) {
            n = enc_hello_pkt(pkt, insts[i], ips[i], 0, RMHS_LAG_UNKNOWN);
            CHECK_EQ(rm_hs_state_ingest(&R, pkt, (size_t)n, ips[i], (uint64_t)(1000 + i), &ev), RMHS_INGEST_HELLO);
        }
        CHECK_EQ(rm_hs_state_begin_query(&R, 10, dd, 1000), RMHS_ERR_OK);
        for (i = 0; i < 3; i++) {
            uint8_t rbuf[RMHS_MAX_FRAME];
            int rn = enc_simple_answer(rbuf, 10, insts[i], md, vs[i], vs[i] == RMHS_DEGRADE ? reasons : NULL,
                                       vs[i] == RMHS_DEGRADE ? 1 : 0);
            CHECK_EQ(rm_hs_state_ingest(&R, rbuf, (size_t)rn, ips[i], (uint64_t)(1100 + i * 10), &ev), RMHS_INGEST_ANSWER);
            mv[i] = ev.cached.verdict;
        }
        CHECK_EQ(mv[0], RMHS_OK);
        CHECK_EQ(mv[1], RMHS_DEGRADE);
        CHECK_EQ(mv[2], RMHS_BLOCK);
        CHECK_EQ(rm_hs_worst_verdict(mv, 3), RMHS_BLOCK);
        /* Leave the requester's own state untouched by accidental variable reuse: */
        rc = 0;
        (void)rc;
    }
}

static void test_aux_envelope(void) {
    uint8_t frame[RMHS_MAX_FRAME];
    uint8_t aux[RMHS_AUX_MAX_FRAME];
    size_t flen = 0, alen = 0;
    uint32_t src_ip = 0;
    const uint8_t *inner = NULL;
    size_t inner_len = 0;
    RmHsHello h, decoded;
    uint8_t dig[16];

    /* MHGU_RM_HANDSHAKE_AUX switch: only exact "1" enables. */
    CHECK(rm_hs_aux_from_env("1") == true);
    CHECK(rm_hs_aux_from_env(NULL) == false);
    CHECK(rm_hs_aux_from_env("") == false);
    CHECK(rm_hs_aux_from_env("0") == false);
    CHECK(rm_hs_aux_from_env("true") == false);
    CHECK(rm_hs_aux_from_env("on") == false);
    CHECK(rm_hs_aux_from_env(" 1") == false);
    CHECK(rm_hs_aux_from_env("01") == false);

    /* Wrap & unwrap a real HELLO wire frame verbatim. */
    memset(&h, 0, sizeof h);
    memset(dig, 0xAB, sizeof dig);
    h.instance = 0x123456789ABCDEF0ull;
    h.ip = 0x0A000011u;
    h.abi_actual = 18;
    h.abi_min = 13;
    h.abi_max = 18;
    h.content_fmt = 1;
    h.wid_ver = 2;
    h.save_ver = 3;
    h.icon_bits = 8;
    h.mapping_version = 4;
    memcpy(h.mapping_digest, dig, 16);
    int enc_len = rm_hs_encode_hello(frame, sizeof frame, &h);
    CHECK(enc_len >= (int)RMHS_HEADER_SIZE);
    flen = (size_t)enc_len;

    CHECK(rm_hs_aux_wrap(h.ip, frame, flen, aux, sizeof aux, &alen) == RMHS_ERR_OK);
    CHECK(alen == RMHS_AUX_HEAD + flen);
    CHECK(aux[0] == RMHS_AUX_MAGIC && aux[1] == RMHS_AUX_VERSION && aux[2] == 0 && aux[3] == 0);

    CHECK(rm_hs_aux_unwrap(aux, alen, &src_ip, &inner, &inner_len) == RMHS_ERR_OK);
    CHECK(src_ip == h.ip);
    CHECK(inner == aux + RMHS_AUX_HEAD);
    CHECK(inner_len == flen);
    CHECK(rm_hs_decode_hello(inner, inner_len, &decoded) == RMHS_ERR_OK);
    CHECK(decoded.instance == h.instance && decoded.ip == h.ip && decoded.mapping_version == 4);

    /* Reject bad args / overflow / malformed envelopes. */
    CHECK(rm_hs_aux_wrap(0, frame, flen, aux, sizeof aux, &alen) == RMHS_ERR_ARG);
    CHECK(rm_hs_aux_wrap(h.ip, frame, RMHS_HEADER_SIZE - 1, aux, sizeof aux, &alen) == RMHS_ERR_ARG);
    CHECK(rm_hs_aux_wrap(h.ip, frame, RMHS_MAX_FRAME + 1, aux, sizeof aux, &alen) == RMHS_ERR_ARG);
    CHECK(rm_hs_aux_wrap(h.ip, frame, flen, aux, RMHS_AUX_HEAD + flen - 1, &alen) == RMHS_ERR_BOUNDS);

    CHECK(rm_hs_aux_unwrap(NULL, alen, &src_ip, &inner, &inner_len) == RMHS_ERR_ARG);
    CHECK(rm_hs_aux_unwrap(aux, RMHS_AUX_HEAD + RMHS_HEADER_SIZE - 1, &src_ip, &inner, &inner_len) == RMHS_ERR_MALFORMED);
    CHECK(rm_hs_aux_unwrap(aux, RMHS_AUX_MAX_FRAME + 1, &src_ip, &inner, &inner_len) == RMHS_ERR_MALFORMED);

    aux[0] = 0xEE; /* voice magic */
    CHECK(rm_hs_aux_unwrap(aux, alen, &src_ip, &inner, &inner_len) == RMHS_ERR_MALFORMED);
    aux[0] = RMHS_AUX_MAGIC;
    aux[1] = 2; /* unknown version */
    CHECK(rm_hs_aux_unwrap(aux, alen, &src_ip, &inner, &inner_len) == RMHS_ERR_MALFORMED);
    aux[1] = RMHS_AUX_VERSION;
    aux[2] = 1; /* non-zero reserved */
    CHECK(rm_hs_aux_unwrap(aux, alen, &src_ip, &inner, &inner_len) == RMHS_ERR_MALFORMED);
    aux[2] = 0;
    aux[4] = aux[5] = aux[6] = aux[7] = 0; /* zero src_ip */
    CHECK(rm_hs_aux_unwrap(aux, alen, &src_ip, &inner, &inner_len) == RMHS_ERR_MALFORMED);
}

int main(void) {
    test_switch_and_helpers();
    test_aux_envelope();
    test_golden_hello();
    test_hello_unknown_tlv_and_reject();
    test_query_roundtrip_and_golden();
    test_query_reject();
    test_answer_roundtrip_and_layout();
    test_answer_reject();
    test_deps_digest();
    test_eval_legacy_and_switch();
    test_eval_format_gate();
    test_eval_missing_and_cosmetic();
    test_eval_same_id_and_mapping();
    test_eval_lag_and_aggregate();
    test_eval_args_and_helpers();
    test_state_hello_ttl_duplicates();
    test_state_self_spoof_rate();
    test_state_query_answer_cache();
    test_state_requery_leave_eviction();
    test_state_three_peers();
    test_end_to_end_wire();

    printf("handshake: %d checks, %d failures\n", checks, failures);
    if (failures == 0) {
        printf("OK\n");
        return 0;
    }
    printf("FAILED\n");
    return 1;
}
