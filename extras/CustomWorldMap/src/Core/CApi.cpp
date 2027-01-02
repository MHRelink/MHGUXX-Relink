#include "CustomWorldMap/CApi.h"

#include "CustomWorldMap/WorldMapManager.hpp"
#include "mod_native.h"

namespace {

using namespace CustomWorldMap;

int32_t c_is_initialized(void) {
    return WorldMapManager::Instance().IsInitialized() ? 1 : 0;
}

int32_t c_register_provider(const char* provider_id, const char* display_name, const char* version) {
    if (!provider_id || !display_name) return static_cast<int32_t>(ErrorCode::InvalidArgument);
    ProviderDescriptor d;
    d.provider_id = provider_id;
    d.display_name = display_name;
    d.version = (version && *version) ? version : "1.0.0";
    return static_cast<int32_t>(WorldMapManager::Instance().RegisterProvider(d));
}

int32_t c_unregister_provider(const char* provider_id) {
    if (!provider_id) return static_cast<int32_t>(ErrorCode::InvalidArgument);
    return static_cast<int32_t>(WorldMapManager::Instance().UnregisterProvider(provider_id));
}

int32_t c_has_provider(const char* provider_id) {
    if (!provider_id) return 0;
    return WorldMapManager::Instance().Registry().HasProvider(provider_id) ? 1 : 0;
}

uint32_t c_provider_count(void) {
    return static_cast<uint32_t>(WorldMapManager::Instance().Registry().ProviderCount());
}

int32_t c_register_destination_basic(const CwmDestinationBasicV1* desc) {
    if (!desc || !desc->destination_id || !desc->provider_id || !desc->display_name) {
        return static_cast<int32_t>(ErrorCode::InvalidArgument);
    }
    WorldMapDestination d;
    d.destination_id = desc->destination_id;
    d.provider_id = desc->provider_id;
    d.display_name = desc->display_name;
    d.description = desc->description ? desc->description : "";
    d.destination_type = static_cast<DestinationType>(desc->destination_type);
    d.map_position.x = desc->map_x;
    d.map_position.y = desc->map_y;
    d.icon_resource.asset_path = desc->icon_asset_path ? desc->icon_asset_path : "";
    d.target_village_id = desc->target_village_id ? desc->target_village_id : "";
    d.target_gathering_hub_id = desc->target_gathering_hub_id ? desc->target_gathering_hub_id : "";
    d.target_scene_id = desc->target_scene_id ? desc->target_scene_id : "";
    d.retail_location_id = desc->retail_location_id;
    d.spawn_point_id = desc->spawn_point_id ? desc->spawn_point_id : "";
    d.visibility_policy = static_cast<VisibilityPolicy>(desc->visibility_policy);
    return static_cast<int32_t>(WorldMapManager::Instance().RegisterDestination(d));
}

int32_t c_unregister_destination(const char* destination_id, const char* provider_id) {
    if (!destination_id) return static_cast<int32_t>(ErrorCode::InvalidArgument);
    return static_cast<int32_t>(WorldMapManager::Instance().UnregisterDestination(
        destination_id, provider_id ? provider_id : ""));
}

int32_t c_has_destination(const char* destination_id) {
    if (!destination_id) return 0;
    return WorldMapManager::Instance().Registry().HasDestination(destination_id) ? 1 : 0;
}

uint32_t c_destination_count(void) {
    return static_cast<uint32_t>(WorldMapManager::Instance().Registry().DestinationCount());
}

int32_t c_set_destination_visibility(const char* destination_id,
                                     uint32_t visibility_policy,
                                     const char* provider_id) {
    if (!destination_id) return static_cast<int32_t>(ErrorCode::InvalidArgument);
    return static_cast<int32_t>(WorldMapManager::Instance().Registry().SetDestinationVisibility(
        destination_id, static_cast<VisibilityPolicy>(visibility_policy), provider_id ? provider_id : ""));
}

int32_t c_set_destination_unlocked(const char* destination_id,
                                   int32_t unlocked,
                                   const char* provider_id) {
    if (!destination_id) return static_cast<int32_t>(ErrorCode::InvalidArgument);
    return static_cast<int32_t>(WorldMapManager::Instance().Registry().SetDestinationUnlocked(
        destination_id, unlocked != 0, provider_id ? provider_id : ""));
}

int32_t c_request_travel(const char* destination_id, const char* spawn_point_id) {
    if (!destination_id) return static_cast<int32_t>(ErrorCode::InvalidArgument);
    TravelRequest req;
    req.destination_id = destination_id;
    req.spawn_point_id = spawn_point_id ? spawn_point_id : "";
    return static_cast<int32_t>(WorldMapManager::Instance().RequestTravel(req));
}

int32_t c_cancel_travel(const char* reason) {
    return static_cast<int32_t>(WorldMapManager::Instance().Travel().CancelTravel(
        reason ? reason : "cancelled via C API"));
}

int32_t c_attempt_recovery(void) {
    return static_cast<int32_t>(WorldMapManager::Instance().Travel().AttemptRecovery());
}

uint32_t c_get_travel_state(void) {
    return static_cast<uint32_t>(WorldMapManager::Instance().Travel().CurrentState());
}

void c_mark_village_visited(const char* village_or_dest_id) {
    if (!village_or_dest_id) return;
    WorldMapManager::Instance().Conditions().MarkVillageVisited(village_or_dest_id);
}

void c_trigger_story_event(const char* event_id) {
    if (!event_id) return;
    WorldMapManager::Instance().Conditions().TriggerStoryEvent(event_id);
}

const char* c_error_to_string(int32_t error_code) {
    return ErrorCodeToString(static_cast<ErrorCode>(error_code));
}

const char* c_travel_state_to_string(uint32_t state) {
    return TravelStateToString(static_cast<TravelState>(state));
}

const char* c_get_last_error(void) {
    return WorldMapManager::Instance().GetLastError().c_str();
}

const CwmApiV1 kCwmApiV1 = {
    static_cast<uint32_t>(sizeof(CwmApiV1)),
    CWM_C_API_VERSION,
    c_is_initialized,
    c_register_provider,
    c_unregister_provider,
    c_has_provider,
    c_provider_count,
    c_register_destination_basic,
    c_unregister_destination,
    c_has_destination,
    c_destination_count,
    c_set_destination_visibility,
    c_set_destination_unlocked,
    c_request_travel,
    c_cancel_travel,
    c_attempt_recovery,
    c_get_travel_state,
    c_mark_village_visited,
    c_trigger_story_event,
    c_error_to_string,
    c_travel_state_to_string,
    c_get_last_error
};

} // namespace

extern "C" {

CWM_EXPORT const CwmApiV1* cwm_get_api_v1(void) {
    return &kCwmApiV1;
}

CWM_EXPORT uint32_t rmod_abi_min(void) {
    return 17u;
}

CWM_EXPORT uint32_t rmod_abi_max(void) {
    return 18u;
}

CWM_EXPORT int rmod_init(const RmHostApi* api) {
    auto err = CustomWorldMap::WorldMapManager::Instance().Initialize(api);
    return (err == CustomWorldMap::ErrorCode::Ok) ? 0 : -1;
}

CWM_EXPORT void rmod_shutdown(void) {
    CustomWorldMap::WorldMapManager::Instance().Shutdown();
}

CWM_EXPORT const char* rmod_last_error(void) {
    return CustomWorldMap::WorldMapManager::Instance().GetLastError().c_str();
}

} // extern "C"
