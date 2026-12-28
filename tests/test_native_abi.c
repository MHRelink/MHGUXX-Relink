// Host-only guard for the Runtime Mods native ABI layout that external native mods hard-check.
// Anime Toon 10.0.0-beta.2 (external Win64 render mod) accepts RM_NATIVE_API_VERSION 13 or 17 and checks
// sizeof(RmHostApi) and the inserted v15/v16/v17 pointer positions; keeping these asserts makes an accidental
// field insertion/removal fail CI before it rejects such mods at load time.
#include <stddef.h>
#include <stdio.h>
#include "mod_native.h"
#include "mod_native_content.h"
#include "mod_native_pcm.h"
#include "mod_native_monster.h"
#include "mod_native_render.h"
#include "mod_native_net.h"
#include "mod_native_proxy.h"
#include "mod_native_call.h"
#include "mod_native_touch.h"
#include "mod_native_touch_stream.h"

#if defined(__x86_64__) || defined(_M_X64) || defined(__aarch64__) || defined(_M_ARM64)
_Static_assert(sizeof(RmMonsterFrameV1) == 104 && offsetof(RmMonsterViewV2, base) == 0, "monster v1 prefix");
_Static_assert(sizeof(RmMonsterViewV2) == 436 && sizeof(RmMonsterControlV2) == 64, "monster v2");
_Static_assert(sizeof(RmHitDetailV1) == 40, "hit detail v1 ABI");
_Static_assert(sizeof(RmMonsterWorldV1) == 1356 && offsetof(RmMonsterWorldV1, roster) == 140 &&
               offsetof(RmMonsterWorldV1, events) == 620, "monster world v1");
_Static_assert(RM_ACTION_CLIP_TERRAIN == 8 && RM_ACTION_JOINT == 16, "monster attack flags");
_Static_assert(RM_ACTION_HIT_ZONE == 7 && RM_ACTION_BREAK_HP == 8 && RM_ACTION_TRAP_BONUS == 9 &&
               RM_ACTION_FLIGHT == 24 && RM_ACTION_PROBE == 25 && RM_ACTION_TARGET == 26, "monster action IDs");
_Static_assert(offsetof(RmMonsterActionV1, data.part.value) == 16 &&
               offsetof(RmMonsterActionV1, data.part.stagger) == 16 &&
               offsetof(RmMonsterActionV1, data.part.durability) == 20, "monster part actions");
_Static_assert(sizeof(RmMonsterActionV1) == 80 && offsetof(RmMonsterActionV1, data.attack.start) == 32 &&
               offsetof(RmMonsterActionV1, data.bone.scale) == 40 &&
               offsetof(RmMonsterActionV1, data.material.light) == 36 &&
               offsetof(RmMonsterActionV1, data.material.source) == 48, "monster action v1");
_Static_assert(sizeof(RmMonsterActionStateV1) == 56 && offsetof(RmMonsterActionStateV1, start) == 28 &&
               offsetof(RmMonsterActionStateV1, remaining) == 52, "monster action state v1");
_Static_assert(sizeof(RmMonsterTraceV1) == 44 && offsetof(RmMonsterTraceV1, radius) == 40 &&
               sizeof(RmMonsterTraceResultV1) == 64 && offsetof(RmMonsterTraceResultV1, position) == 20 &&
               offsetof(RmMonsterTraceResultV1, fraction) == 60, "monster trace v1");
_Static_assert(sizeof(RmNativeRenderV1) == 88 && offsetof(RmNativeRenderV1, shader_transform_add) == 8 &&
               offsetof(RmNativeRenderV1, route_hook) == 24 && offsetof(RmNativeRenderV1, nvn_args) == 40 &&
               offsetof(RmNativeRenderV1, ret_f32) == 80, "native render API v1");
_Static_assert(sizeof(RmNativeNetLdnV1) == 48 && offsetof(RmNativeNetLdnV1, open) == 8 &&
               offsetof(RmNativeNetLdnV1, sendto) == 24 && offsetof(RmNativeNetLdnV1, close) == 40, "native net LDN v1");
_Static_assert(sizeof(RmNativeProxyV1) == 48 && offsetof(RmNativeProxyV1, create) == 8 &&
               offsetof(RmNativeProxyV1, model) == 24 && offsetof(RmNativeProxyV1, destroy) == 40, "native proxy v1");
_Static_assert(sizeof(RmNativeCallV1) == 24 && offsetof(RmNativeCallV1, call_point) == 8 &&
               offsetof(RmNativeCallV1, call_addr) == 16, "native call v1");
_Static_assert(sizeof(RmNativeTouchButtonV2) == 40 && offsetof(RmNativeTouchButtonV2, add) == 8 &&
               offsetof(RmNativeTouchButtonV2, set) == 16 && offsetof(RmNativeTouchButtonV2, remove) == 24 &&
               offsetof(RmNativeTouchButtonV2, state) == 32, "native touch button v2");
_Static_assert(sizeof(RmTouchButtonSpecV2) == 56 && offsetof(RmTouchButtonSpecV2, flags) == 8 &&
               offsetof(RmTouchButtonSpecV2, x) == 16 && offsetof(RmTouchButtonSpecV2, label) == 40 &&
               offsetof(RmTouchButtonSpecV2, buttons) == 48, "touch button spec v2");
_Static_assert(sizeof(RmTouchButtonStateV2) == 40 && offsetof(RmTouchButtonStateV2, flags) == 4 &&
               offsetof(RmTouchButtonStateV2, pointers) == 8 && offsetof(RmTouchButtonStateV2, x) == 16 &&
               offsetof(RmTouchButtonStateV2, dx) == 32, "touch button state v2");
_Static_assert(sizeof(RmNativeTouchStreamV1) == 24 && offsetof(RmNativeTouchStreamV1, points) == 8 &&
               offsetof(RmNativeTouchStreamV1, events) == 16, "native touch stream v1");
_Static_assert(sizeof(RmTouchPointV1) == 32 && sizeof(RmTouchEventV1) == 36, "touch point/event v1");
_Static_assert(sizeof(RmMonsterExchangeV2) == 500 && sizeof(RmCatalogV1) == 8296, "portable content ABI");
_Static_assert(sizeof(RmPcmV1) == 56 && sizeof(RmPcmSpatialV1) == 64, "PCM and spatial v1");
_Static_assert(sizeof(RmMonsterObservationV1) == 684 && offsetof(RmMonsterObservationV1, joint) == 108 &&
               offsetof(RmMonsterObservationV1, listener) == 48, "monster observation v1");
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
