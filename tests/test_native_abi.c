// Host-only guard for the Runtime Mods native ABI layout that external native mods hard-check.
// Anime Toon 10.0.0-beta.2 (external Win64 render mod) accepts RM_NATIVE_API_VERSION 13 or 17 and checks
// sizeof(RmHostApi) and the inserted v15/v16/v17 pointer positions; keeping these asserts makes an accidental
// field insertion/removal fail CI before it rejects such mods at load time.
#include <stddef.h>
#include <stdio.h>
#include "mod_native.h"
#include "mod_native_content.h"
#include "mod_native_pcm.h"

#if defined(__x86_64__) || defined(_M_X64) || defined(__aarch64__) || defined(_M_ARM64)
_Static_assert(sizeof(RmMonsterFrameV1) == 104 && offsetof(RmMonsterViewV2, base) == 0, "monster v1 prefix");
_Static_assert(sizeof(RmMonsterViewV2) == 436 && sizeof(RmMonsterControlV2) == 64, "monster v2");
_Static_assert(sizeof(RmMonsterExchangeV2) == 500 && sizeof(RmCatalogV1) == 8296, "portable content ABI");
_Static_assert(sizeof(RmPcmV1) == 56 && sizeof(RmPcmSpatialV1) == 64, "PCM and spatial v1");
_Static_assert(sizeof(RmPcmMixedV1) == 72 && sizeof(RmPcmMixConfigV1) == 208, "PCM actor mix v1");
_Static_assert(sizeof(RmHostApi) - 6 * sizeof(void *) == 944, "legacy v13 size");
_Static_assert(offsetof(RmHostApi, event_add) - 8 == 184, "v13 event_add");
_Static_assert(offsetof(RmHostApi, data_delete) - 40 == 560, "v13 data_delete");
_Static_assert(offsetof(RmHostApi, guest_scan) - 48 == 864, "v13 guest_scan");
_Static_assert(offsetof(RmHostApi, notify) - 48 == 904, "v13 notify");
_Static_assert(RM_NATIVE_API_VERSION == 17, "native ABI version expected by external mods");
_Static_assert(sizeof(RmHostApi) == 992, "v17 RmHostApi size (v13 944 + 6 pointers)");
_Static_assert(offsetof(RmHostApi, hit_context) == 168, "hit_context inserted before call_next");
_Static_assert(offsetof(RmHostApi, call_next) == 176, "call_next after hit_context");
_Static_assert(offsetof(RmHostApi, shared_set) == 568, "shared_* inserted before data_delete");
_Static_assert(offsetof(RmHostApi, data_delete) == 600, "data_delete after shared_*");
_Static_assert(offsetof(RmHostApi, guest_call_fp) == 904, "guest_call_fp inserted before guest_scan");
_Static_assert(offsetof(RmHostApi, guest_scan) == 912, "guest_scan after guest_call_fp");
#endif

int main(void) {
    printf("native-abi: v%d size=%zu hit_context=%zu call_next=%zu shared_set=%zu data_delete=%zu guest_call_fp=%zu guest_scan=%zu OK\n",
           RM_NATIVE_API_VERSION, sizeof(RmHostApi), offsetof(RmHostApi, hit_context), offsetof(RmHostApi, call_next),
           offsetof(RmHostApi, shared_set), offsetof(RmHostApi, data_delete), offsetof(RmHostApi, guest_call_fp),
           offsetof(RmHostApi, guest_scan));
    return 0;
}
