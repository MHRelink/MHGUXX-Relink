// P2.1 native probe: read the global Runtime Mods content catalog via the independent export
// rm_native_content_query_v1 (no RmHostApi needed) and verify a weapon registered by a Lua mod.
#include "mod_native.h"
#include "mod_native_content.h"
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#define DLSYM(name) GetProcAddress(GetModuleHandleW(NULL), name)
#else
#include <dlfcn.h>
#define DLSYM(name) dlsym(RTLD_DEFAULT, name)
#endif

RM_NATIVE_EXPORT int rmod_init(const RmHostApi *api) {
    if (!api || api->size < sizeof(RmHostApi) || api->version != RM_NATIVE_API_VERSION) return 1;
    RmNativeContentQueryFn fn = (RmNativeContentQueryFn)DLSYM("rm_native_content_query_v1");
    const RmNativeContentQueryV1 *q = fn ? fn() : NULL;
    int ok = q && q->size >= sizeof(RmNativeContentQueryV1) && q->version == 1;
    const char *why = "query"; char msg[200]; int n2 = 0, at2 = 0, rc1 = -99, rc2 = -99, rc3 = -99; uint32_t cid = 0, aid = 0; char owner4[64] = {0}, json4[768] = {0};
    if (ok) {
        uint32_t id = 0;
        char owner[64] = {0}, json[768] = {0};
        int n = q->meta_count("weapon_piece");
        int at = n > 0 ? q->meta_at("weapon_piece", 0, &id, owner, sizeof owner, json, sizeof json) : 0;
        if (!ok) why = "query-head";
        ok = n == 1 && at > 0 && id == 0x7f70u && !strcmp(owner, "registry-native-meta") &&
             strstr(json, "\"id\":\"nativemeta:blade\"") && strstr(json, "\"piece_id\":32624") != NULL;
        if (!ok) why = "query-meta";
        char owner2[64] = {0}, json2[768] = {0};
        int g = q->meta_get("weapon_piece", 0x7f70u, owner2, sizeof owner2, json2, sizeof json2);
        ok = ok && g > 0 && !strcmp(owner2, "registry-native-meta") && strstr(json2, "\"kind\":7") != NULL;
        char owner3[8] = {0}, json3[8] = {0};
        int missing = q->meta_get("weapon_piece", 0x7f40u, owner3, sizeof owner3, json3, sizeof json3);
        int unknown = q->meta_count("no_such_kind");
        int at_oob = q->meta_at("weapon_piece", 99u, &id, owner, sizeof owner, json, sizeof json);
        ok = ok && missing == 0 && unknown == 0 && at_oob == 0;
        // small output buffers must be truncated safely (NUL-terminated)
        int trunc = q->meta_get("weapon_piece", 0x7f70u, owner3, sizeof owner3, json3, sizeof json3);
        ok = ok && trunc > 0 && owner3[sizeof owner3 - 1] == 0 && json3[sizeof json3 - 1] == 0;
        // P2.1 native write path: claim explicit ID + metadata, auto-allocate, conflict, meta update, then verify reads.
        RmNativeContentClaimFn claim = (RmNativeContentClaimFn)DLSYM("rm_native_content_claim_v1");
        RmNativeContentMetaSetFn setmeta = (RmNativeContentMetaSetFn)DLSYM("rm_native_content_meta_set_v1");
        uint32_t did = 0;
        RmNativeContentClaimV1 spec = {sizeof spec, 1, "weapon_piece", 0x7f71u, "{\"id\":\"native:blade\",\"native\":true}", &cid};
        if (!ok) why = "query-2";
        rc1 = claim ? claim(api, &spec) : -98; ok = ok && setmeta && rc1 == 0 && cid == 0x7f71u;
        if (!ok) why = "claim-explicit";
        RmNativeContentClaimV1 ca = {sizeof ca, 1, "trait", 0u, "{\"id\":\"native:trait\"}", &aid};
        rc2 = claim(api, &ca); ok = ok && rc2 == 0 && aid >= 0x100u && aid <= 0xffffu;
        if (!ok) why = "claim-auto";
        RmNativeContentClaimV1 cd = {sizeof cd, 1, "weapon_piece", 0x7f71u, NULL, &did};
        rc3 = claim(api, &cd); ok = ok && rc3 != 0;  // duplicate claim rejected
        if (!ok) why = "claim-dup";
        char large[8194];
        memset(large, 'x', sizeof large - 1); large[sizeof large - 1] = 0;
        cd.id = 0x7f72u; cd.json = large;
        ok = ok && claim(api, &cd) != 0 && setmeta(api, "weapon_piece", cd.id, "{}") != 0;
        ok = ok && setmeta(api, "weapon_piece", 0x17f71u, "{}") != 0;
        if (!ok) why = "claim-rollback";
        ok = ok && setmeta(api, "weapon_piece", 0x7f71u, "{\"id\":\"native:blade\",\"updated\":true}") == 0;
        if (!ok) why = "meta-set";
        n2 = q->meta_count("weapon_piece");
        at2 = q->meta_get("weapon_piece", 0x7f71u, owner4, sizeof owner4, json4, sizeof json4);
        if (!ok) why = "meta-pre";
        ok = ok && n2 == 2 && at2 > 0 && !strcmp(owner4, "native-content") && strstr(json4, "\"updated\":true") != NULL;
        if (!ok) why = "meta-get";
        int tn = q->meta_count("trait");
        ok = ok && tn == 1 && q->meta_get("trait", aid, owner4, sizeof owner4, json4, sizeof json4) > 0 &&
             strstr(json4, "native:trait") != NULL;
        // P2.1 native instance API: create/get/count/at/update/remove for the native-claimed weapon 0x7f71.
        RmNativeInstanceFn ifn = (RmNativeInstanceFn)DLSYM("rm_native_instance_v1");
        const RmNativeInstanceV1 *iv = ifn ? ifn() : NULL;
        ok = ok && iv && iv->size >= sizeof(RmNativeInstanceV1) && iv->version == 1;
        if (ok) {
            uint32_t iid = 0, icid = 0, ilvl = 0;
            char ikind[32] = {0}, iown[64] = {0}, imeta[256] = {0};
            int rc = iv->create(api, "weapon_piece", 0x7f71u, 2u, "{\"native\":\"inst\"}", &iid);
            int nn = iv->count("weapon_piece");
            int atn = iv->at(0u, "weapon_piece", &iid, ikind, sizeof ikind, &icid, &ilvl, iown, sizeof iown, imeta, sizeof imeta);
            int up = iv->update(api, iid, 4u, "{\"native\":\"inst\",\"up\":1}");
            int g = iv->get(iid, ikind, sizeof ikind, &icid, &ilvl, iown, sizeof iown, imeta, sizeof imeta);
            ok = ok && rc == 0 && iid > 0 && nn == 1 && atn > 0 && !strcmp(ikind, "weapon_piece") && icid == 0x7f71u &&
                 !strcmp(iown, "native-content") && up == 0 && g > 0 && ilvl == 4u && strstr(imeta, "\"up\":1") != NULL;
            int rm = iv->remove(api, iid);
            ok = ok && rm == 0 && iv->count("weapon_piece") == 0;
        }
    }
    if (ok) api->notify(api, "native-content", "ok");
    else { snprintf(msg, sizeof msg, "bad:%s rc=%d/%d/%d cid=%x aid=%x n2=%d at2=%d ow=%s up=%d", why, rc1, rc2, rc3, cid, aid, n2, at2, owner4, strstr(json4, "updated") != NULL); api->notify(api, "native-content", msg); }
    return ok ? 0 : 2;
}
RM_NATIVE_EXPORT void rmod_shutdown(void) {}
RM_NATIVE_EXPORT const char *rmod_last_error(void) { return "native content query failed"; }
RM_NATIVE_EXPORT uint32_t rmod_abi_min(void) { return RM_NATIVE_API_VERSION; }
RM_NATIVE_EXPORT uint32_t rmod_abi_max(void) { return RM_NATIVE_API_VERSION; }
