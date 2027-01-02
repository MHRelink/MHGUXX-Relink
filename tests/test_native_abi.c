// Host-only guard for the Runtime Mods native ABI layout that external native mods hard-check.
// Anime Toon 10.0.0-beta.2 (external Win64 render mod) accepts RM_NATIVE_API_VERSION 13 or 17 and checks
// sizeof(RmHostApi) and the inserted v15/v16/v17 pointer positions; keeping these asserts makes an accidental
// field insertion/removal fail CI before it rejects such mods at load time. v18 appends three pointers after the
// frozen 992-byte v17 prefix (1016 B total); v17/v13 views stay fixed at 992/944 bytes.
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
#include "mod_native_guest_raw.h"
#include "mod_native_touch.h"
#include "mod_native_touch_stream.h"

#if defined(__x86_64__) || defined(_M_X64) || defined(__aarch64__) || defined(_M_ARM64)
_Static_assert(sizeof(RmTownV1) == 200 && offsetof(RmTownV1, key) == 24 &&
               offsetof(RmTownV1, name) == 120, "offline town v1");
_Static_assert(sizeof(RmMonsterFrameV1) == 104 && offsetof(RmMonsterViewV2, base) == 0, "monster v1 prefix");
_Static_assert(sizeof(RmMonsterViewV2) == 436 && sizeof(RmMonsterControlV2) == 64, "monster v2");
_Static_assert(sizeof(RmHitDetailV1) == 40, "hit detail v1 ABI");
_Static_assert(sizeof(RmMonsterWorldV1) == 1356 && offsetof(RmMonsterWorldV1, roster) == 140 &&
               offsetof(RmMonsterWorldV1, events) == 620, "monster world v1");
_Static_assert(RM_ACTION_CLIP_TERRAIN == 8 && RM_ACTION_JOINT == 16, "monster attack flags");
_Static_assert(RM_ACTION_GRIP_JOINT == 30 && RM_ACTION_GRIP_TRACK == 31 &&
               offsetof(RmMonsterActionV1, data.grip_track.track) == 16 &&
               offsetof(RmMonsterActionV1, data.grip_track.sample) == 20 &&
               offsetof(RmMonsterActionV1, data.grip_track.yaw) == 24 &&
               offsetof(RmMonsterActionV1, data.grip_track.weight) == 28, "monster grip track v1");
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
_Static_assert(sizeof(RmNativeNetLdnV1) == 48 && RM_NET_LDN_API_VERSION == 1, "LDN socket v1");
_Static_assert(sizeof(RmQuestPartyV1) == 100 && offsetof(RmQuestPartyV1, quest_id) == 4 &&
               offsetof(RmQuestPartyV1, local_seat) == 8 && offsetof(RmQuestPartyV1, connected_mask) == 12 &&
               offsetof(RmQuestPartyV1, ready_mask) == 16 && offsetof(RmQuestPartyV1, members) == 20, "quest party v1");
_Static_assert(sizeof(RmQuestMemberV1) == 20 && offsetof(RmQuestMemberV1, actor) == 4 &&
               offsetof(RmQuestMemberV1, weapon) == 8 && offsetof(RmQuestMemberV1, area) == 12 &&
               offsetof(RmQuestMemberV1, alive) == 16, "quest member v1");
_Static_assert(sizeof(RmNetLdnStatusV1) == 28 && offsetof(RmNetLdnStatusV1, connected) == 4 &&
               offsetof(RmNetLdnStatusV1, lag_compensation) == 8 && offsetof(RmNetLdnStatusV1, local_ip) == 12, "LDN status v1");
_Static_assert(sizeof(RmNativeNetLdnV1) == 48 && offsetof(RmNativeNetLdnV1, open) == 8 &&
               offsetof(RmNativeNetLdnV1, sendto) == 24 && offsetof(RmNativeNetLdnV1, close) == 40, "native net LDN v1");
_Static_assert(sizeof(RmNativeProxyV1) == 48 && offsetof(RmNativeProxyV1, create) == 8 &&
               offsetof(RmNativeProxyV1, model) == 24 && offsetof(RmNativeProxyV1, destroy) == 40, "native proxy v1");
_Static_assert(sizeof(RmNativeCallV1) == 24 && offsetof(RmNativeCallV1, call_point) == 8 &&
               offsetof(RmNativeCallV1, call_addr) == 16, "native call v1");
_Static_assert(sizeof(RmGuestCallRawV1) == 304 && offsetof(RmGuestCallRawV1, flags) == 8 &&
               offsetof(RmGuestCallRawV1, addr) == 12 && offsetof(RmGuestCallRawV1, r) == 16 &&
               offsetof(RmGuestCallRawV1, stack_words) == 32 && offsetof(RmGuestCallRawV1, reserved) == 36 &&
               offsetof(RmGuestCallRawV1, stack) == 40 && offsetof(RmGuestCallRawV1, v) == 48,
               "raw guest call input v1");
_Static_assert(sizeof(RmGuestResultRawV1) == 288 && offsetof(RmGuestResultRawV1, r) == 8 &&
               offsetof(RmGuestResultRawV1, r12) == 24 && offsetof(RmGuestResultRawV1, fpscr) == 28 &&
               offsetof(RmGuestResultRawV1, v) == 32, "raw guest call output v1");
_Static_assert(RM_GUEST_RAW_VERSION == 1 && RM_GUEST_RAW_ORIGINAL == 1 &&
               RM_GUEST_RAW_MAX_STACK_WORDS == 1048576 && RM_GUEST_RAW_VFP_WORDS == 64,
               "raw guest call constants");
_Static_assert(sizeof(RmNativeCallFrameV1) == 72 && offsetof(RmNativeCallFrameV1, arg) == 8 &&
               offsetof(RmNativeCallFrameV1, result) == 24 && offsetof(RmNativeCallFrameV1, arg_vfp) == 40 &&
               offsetof(RmNativeCallFrameV1, result_vfp) == 56 && offsetof(RmNativeCallFrameV1, set_result_vfp) == 64,
               "native call frame v1");
_Static_assert(RM_CALL_FRAME_API_VERSION == 1 && RM_CALL_STACK_ARG_MAX == 4096, "call frame constants");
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
_Static_assert(RM_NATIVE_ABI_MIN == 13 && RM_NATIVE_ABI_MAX == 18, "native ABI support range");
_Static_assert(RM_NATIVE_ABI_V13_SIZE == 944u && RM_NATIVE_ABI_V17_SIZE == 992u, "fixed legacy view sizes");
_Static_assert(sizeof(RmHostApi) - 9 * sizeof(void *) == 944, "legacy v13 size (v18 1016 - 9 pointers)");
_Static_assert(sizeof(RmHostApi) - 3 * sizeof(void *) == 992, "v17 prefix of the v18 table");
_Static_assert(offsetof(RmHostApi, event_add) - 8 == 184, "v13 event_add");
_Static_assert(offsetof(RmHostApi, data_delete) - 40 == 560, "v13 data_delete");
_Static_assert(offsetof(RmHostApi, guest_scan) - 48 == 864, "v13 guest_scan");
_Static_assert(offsetof(RmHostApi, notify) - 48 == 904, "v13 notify");
_Static_assert(RM_NATIVE_API_VERSION == 18, "native ABI version expected by external mods");
_Static_assert(sizeof(RmHostApi) == 1016, "v18 RmHostApi size (v17 992 + 3 appended pointers)");
_Static_assert(offsetof(RmHostApi, hit_context) == 168, "hit_context inserted before call_next");
_Static_assert(offsetof(RmHostApi, call_next) == 176, "call_next after hit_context");
_Static_assert(offsetof(RmHostApi, shared_set) == 568, "shared_* inserted before data_delete");
_Static_assert(offsetof(RmHostApi, data_delete) == 600, "data_delete after shared_*");
_Static_assert(offsetof(RmHostApi, guest_call_fp) == 904, "guest_call_fp inserted before guest_scan");
_Static_assert(offsetof(RmHostApi, guest_scan) == 912, "guest_scan after guest_call_fp");
_Static_assert(offsetof(RmHostApi, last_error) == 984, "v17 last_error stays the last v17 field");
_Static_assert(offsetof(RmHostApi, capability_query) == 992, "v18 capability_query appended at 992");
_Static_assert(offsetof(RmHostApi, lifecycle_register) == 1000, "v18 lifecycle_register appended at 1000");
_Static_assert(offsetof(RmHostApi, environment_get) == 1008, "v18 environment_get appended at 1008");
_Static_assert(RM_NATIVE_CAPABILITY_V1 == 1 && RM_NATIVE_LIFECYCLE_V1 == 1 && RM_NATIVE_ENVIRONMENT_V1 == 1 &&
               RM_MOD_STATE_V1 == 1, "v18 structure versions");
_Static_assert(sizeof(RmCapabilityQueryV1) == 24 && offsetof(RmCapabilityQueryV1, size) == 0 &&
               offsetof(RmCapabilityQueryV1, version) == 4 && offsetof(RmCapabilityQueryV1, capability_id) == 8 &&
               offsetof(RmCapabilityQueryV1, supported) == 12 && offsetof(RmCapabilityQueryV1, capability_version) == 16 &&
               offsetof(RmCapabilityQueryV1, flags) == 20, "capability query v1 ABI (24 B)");
_Static_assert(sizeof(RmLifecycleOpsV1) == 32 && offsetof(RmLifecycleOpsV1, size) == 0 &&
               offsetof(RmLifecycleOpsV1, version) == 4 && offsetof(RmLifecycleOpsV1, stage) == 8 &&
               offsetof(RmLifecycleOpsV1, flags) == 12 && offsetof(RmLifecycleOpsV1, fn) == 16 &&
               offsetof(RmLifecycleOpsV1, user) == 24, "lifecycle ops v1 ABI (32 B)");
_Static_assert(sizeof(RmEnvironmentV1) == 16 && offsetof(RmEnvironmentV1, size) == 0 &&
               offsetof(RmEnvironmentV1, version) == 4 && offsetof(RmEnvironmentV1, mode) == 8 &&
               offsetof(RmEnvironmentV1, flags) == 12, "environment v1 ABI (16 B)");
_Static_assert(sizeof(RmModStateV1) == 144 && offsetof(RmModStateV1, size) == 0 &&
               offsetof(RmModStateV1, version) == 4 && offsetof(RmModStateV1, state) == 8 &&
               offsetof(RmModStateV1, stage) == 12 && offsetof(RmModStateV1, reason) == 16, "mod state v1 ABI (144 B)");
_Static_assert(RM_CAP_LIFECYCLE_V1 == 0x0001u && RM_CAP_ENVIRONMENT_V1 == 0x0002u &&
               RM_CAP_CONTENT32_V1 == 0x0003u && RM_CAP_ICON16_V1 == 0x0004u &&
               RM_CAP_RENDER_EFFECTS_V1 == 0x0005u && RM_CAP_CONTENT32_CATALOG_V1 == 0x0006u &&
               RM_CAP_FLAG_EXPERIMENTAL == 0x1u, "v18 capability IDs/flags");
_Static_assert(RM_STAGE_PRE_REGISTER == 0 && RM_STAGE_REGISTER == 1 && RM_STAGE_SETUP == 2 &&
               RM_STAGE_READY == 3 && RM_STAGE_SHUTDOWN == 4, "lifecycle stage values");
_Static_assert(RM_ENV_CLIENT == 1u && RM_ENV_SERVER == 2u, "environment mode values");
_Static_assert(RM_MOD_STATE_ABSENT == 0 && RM_MOD_STATE_REGISTERING == 1 && RM_MOD_STATE_SETUP == 2 &&
               RM_MOD_STATE_READY == 3 && RM_MOD_STATE_FAILED == 4 && RM_MOD_STATE_DISABLED == 5,
               "mod state values");
#endif

int main(void) {
    printf("native-abi: v%d size=%zu v17=%zu v13=%zu hit_context=%zu call_next=%zu shared_set=%zu data_delete=%zu "
           "guest_call_fp=%zu guest_scan=%zu last_error=%zu capability_query=%zu lifecycle_register=%zu "
           "environment_get=%zu capq=%zu lifecycle=%zu env=%zu state=%zu OK\n",
           RM_NATIVE_API_VERSION, sizeof(RmHostApi), (size_t)RM_NATIVE_ABI_V17_SIZE, (size_t)RM_NATIVE_ABI_V13_SIZE,
           offsetof(RmHostApi, hit_context), offsetof(RmHostApi, call_next), offsetof(RmHostApi, shared_set),
           offsetof(RmHostApi, data_delete), offsetof(RmHostApi, guest_call_fp), offsetof(RmHostApi, guest_scan),
           offsetof(RmHostApi, last_error), offsetof(RmHostApi, capability_query),
           offsetof(RmHostApi, lifecycle_register), offsetof(RmHostApi, environment_get),
           sizeof(RmCapabilityQueryV1), sizeof(RmLifecycleOpsV1), sizeof(RmEnvironmentV1), sizeof(RmModStateV1));
    return 0;
}
