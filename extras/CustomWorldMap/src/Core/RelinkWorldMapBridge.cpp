#include "CustomWorldMap/NativeWorldMapBridge.hpp"

#include "mod_native.h"
#include "mod_native_content.h"
#include "mod_native_lookup.h"
#include "mod_native_stage.h"

#include <cstring>

namespace CustomWorldMap {

namespace {

static RelinkWorldMapBridge* g_active_hud_bridge = nullptr;
static HudDrawCallback* g_active_hud_cb = nullptr;

static void HudBridgeTrampoline(const RmHostApi* api, void* user, const RmHudFrame* frame) {
    (void)api;
    (void)user;
    if (g_active_hud_cb && *g_active_hud_cb) {
        (*g_active_hud_cb)(frame);
    }
}

} // namespace

RelinkWorldMapBridge::~RelinkWorldMapBridge() {
    Shutdown();
}

ErrorCode RelinkWorldMapBridge::Initialize(const RmHostApi* api) {
    if (!api) return ErrorCode::InvalidArgument;
    if (api->version < 17u || api->size < (api->version == 17u ? 992u : 1016u)) {
        return ErrorCode::HostUnavailable;
    }

    api_ = api;
    game_base_ = (RM_HOST_HAS_FIELD(api, game_base) && api->game_base) ? api->game_base(api) : 0;

    town_query_ = reinterpret_cast<void*>(rm_native_lookup(api, "rm_native_town_query_v1"));
    town_request_ = reinterpret_cast<void*>(rm_native_lookup(api, "rm_native_town_request_v1"));
    town_arrival_ = reinterpret_cast<void*>(rm_native_lookup(api, "rm_native_town_arrival_v1"));
    hud_add_ = reinterpret_cast<void*>(rm_native_lookup(api, "rm_native_hud_add"));

    Log(0, "CustomWorldMap: RelinkWorldMapBridge attached.");
    return ErrorCode::Ok;
}

void RelinkWorldMapBridge::Shutdown() {
    UnregisterHudCallback();
    town_query_ = nullptr;
    town_request_ = nullptr;
    town_arrival_ = nullptr;
    hud_add_ = nullptr;
    api_ = nullptr;
    game_base_ = 0;
}

uint32_t RelinkWorldMapBridge::HostAbiVersion() const noexcept {
    if (!api_) return 0;
    return api_->version;
}

bool RelinkWorldMapBridge::ReadU32(uint32_t addr, uint32_t& out) const noexcept {
    if (!api_ || !RM_HOST_HAS_FIELD(api_, guest_read_u32) || !api_->guest_read_u32 || addr == 0) {
        return false;
    }
    return api_->guest_read_u32(api_, addr, &out) == 0;
}

bool RelinkWorldMapBridge::ReadU8(uint32_t addr, uint8_t& out) const noexcept {
    if (!api_ || !RM_HOST_HAS_FIELD(api_, guest_read_bytes) || !api_->guest_read_bytes || addr == 0) {
        return false;
    }
    return api_->guest_read_bytes(api_, addr, &out, 1) == 0;
}

ErrorCode RelinkWorldMapBridge::PollSnapshot(RuntimeProgressionSnapshot& out) {
    if (!api_) return ErrorCode::NotInitialized;

    uint32_t game = 0;
    uint32_t lobby = 0;
    uint32_t selector = 0;
    uint32_t network = 0;

    if (game_base_ != 0) {
        (void)ReadU32(game_base_ + kOffsetGameControl, game);
        (void)ReadU32(game_base_ + kOffsetLobby, lobby);
        (void)ReadU32(game_base_ + kOffsetQuestSelector, selector);
        (void)ReadU32(game_base_ + kOffsetNetwork, network);
    }

    if (game != 0) {
        (void)ReadU8(game + 0x4Cu, out.current_location_id);
        (void)ReadU8(game + 0x4Du, out.current_sub_area);
    }

    uint32_t lobby_cmd = 0;
    uint8_t sel_flags = 0;
    uint32_t sel_quest = 0;
    if (lobby != 0) (void)ReadU32(lobby + 920u, lobby_cmd);
    if (selector != 0) {
        (void)ReadU8(selector + 0xD65u, sel_flags);
        (void)ReadU32(selector + 0xD68u, sel_quest);
    }

    out.has_posted_quest = (sel_quest != 0) || ((sel_flags & 9u) != 0);
    out.can_move = (lobby_cmd == 0) && !out.has_posted_quest;

    TownLocationInfo town{};
    if (HasTownApi() && QueryCurrentTown(town) == ErrorCode::Ok && town.valid) {
        out.current_town_slot = town.slot;
        out.current_town_key = town.key;
        out.town_generation = town.generation;
        out.current_location_id = static_cast<uint8_t>(town.retail);
        out.current_sub_area = static_cast<uint8_t>(town.area);
    }
    return ErrorCode::Ok;
}

ErrorCode RelinkWorldMapBridge::QueryCurrentTown(TownLocationInfo& out) {
    out = TownLocationInfo{};
    if (!api_ || !town_query_) return ErrorCode::HostUnavailable;

    auto fn = reinterpret_cast<RmNativeTownQueryV1>(town_query_);
    RmTownV1 reply{};
    reply.size = sizeof(reply);
    reply.version = 1;
    if (fn(api_, 0, &reply) != 0) {
        return ErrorCode::NotFound;
    }
    out.valid = true;
    out.slot = reply.slot;
    out.retail = reply.retail;
    out.area = reply.area;
    out.generation = reply.generation;
    reply.key[sizeof(reply.key) - 1] = '\0';
    reply.name[sizeof(reply.name) - 1] = '\0';
    out.key = reply.key;
    out.name = reply.name;
    return ErrorCode::Ok;
}

ErrorCode RelinkWorldMapBridge::FindCustomTownSlotByKey(const std::string& village_key, uint32_t& out_slot) {
    out_slot = 0;
    if (!api_ || !town_query_) return ErrorCode::HostUnavailable;
    if (village_key.empty()) return ErrorCode::InvalidArgument;

    auto fn = reinterpret_cast<RmNativeTownQueryV1>(town_query_);
    for (uint32_t idx = 1; idx <= 256u; ++idx) {
        RmTownV1 reply{};
        reply.size = sizeof(reply);
        reply.version = 1;
        if (fn(api_, idx, &reply) != 0) {
            break;
        }
        reply.key[sizeof(reply.key) - 1] = '\0';
        if (village_key == reply.key) {
            out_slot = reply.slot;
            return ErrorCode::Ok;
        }
    }
    return ErrorCode::NotFound;
}

ErrorCode RelinkWorldMapBridge::RequestTownTravel(uint32_t custom_slot, uint8_t retail_location_id) {
    if (!api_ || !town_request_) return ErrorCode::HostUnavailable;
    auto fn = reinterpret_cast<RmNativeTownRequestV1>(town_request_);
    const int rc = fn(api_, custom_slot, static_cast<uint32_t>(retail_location_id));
    return (rc == 0) ? ErrorCode::Ok : ErrorCode::TravelRejected;
}

ErrorCode RelinkWorldMapBridge::ApplyTownArrivalPose(const std::string& town_key,
                                                     uint32_t custom_slot,
                                                     uint32_t generation,
                                                     const SpawnPointDescriptor& spawn) {
    if (!api_ || !town_arrival_) return ErrorCode::HostUnavailable;
    auto fn = reinterpret_cast<RmNativeTownArrivalV1>(town_arrival_);
    RmArrivalState state{custom_slot, generation};
    RmArrivalPose pose{};
    pose.town = town_key.c_str();
    pose.position[0] = spawn.position[0];
    pose.position[1] = spawn.position[1];
    pose.position[2] = spawn.position[2];
    pose.yaw = spawn.yaw;
    pose.camera = spawn.has_camera ? spawn.camera_preset : 0u;
    pose.fov = spawn.fov;
    pose.eye[0] = spawn.eye[0];
    pose.eye[1] = spawn.eye[1];
    pose.eye[2] = spawn.eye[2];
    pose.target[0] = spawn.target[0];
    pose.target[1] = spawn.target[1];
    pose.target[2] = spawn.target[2];

    const int rc = fn(api_, &state, &pose);
    return (rc >= 0) ? ErrorCode::Ok : ErrorCode::InternalError;
}

ErrorCode RelinkWorldMapBridge::RequestStandaloneSceneLoad(const std::string& scene_id,
                                                           const SpawnPointDescriptor* spawn) {
    (void)scene_id;
    (void)spawn;
    // Stock GU runtime does not expose a generic standalone non-village/non-hub scene loader yet.
    // Providers targeting StandaloneScene can supply a custom IWorldMapHostBridge adapter.
    return ErrorCode::HostUnavailable;
}

int32_t RelinkWorldMapBridge::LoadUiTexture(const std::string& asset_path) {
    if (!api_ || !RM_HOST_HAS_FIELD(api_, ui_texture_file) || !api_->ui_texture_file || asset_path.empty()) {
        return 0;
    }
    return api_->ui_texture_file(api_, asset_path.c_str());
}

void RelinkWorldMapBridge::DestroyUiTexture(int32_t handle) {
    if (!api_ || !RM_HOST_HAS_FIELD(api_, ui_texture_destroy) || !api_->ui_texture_destroy || handle <= 0) {
        return;
    }
    api_->ui_texture_destroy(handle);
}

ErrorCode RelinkWorldMapBridge::RegisterHudCallback(HudDrawCallback cb) {
    if (!api_ || !hud_add_) return ErrorCode::HostUnavailable;
    hud_callback_ = std::move(cb);
    g_active_hud_bridge = this;
    g_active_hud_cb = &hud_callback_;

    auto fn = reinterpret_cast<RmHudAddFn>(hud_add_);
    RmHudSpec spec{};
    spec.size = sizeof(spec);
    spec.version = RM_HUD_VERSION;
    spec.draw = HudBridgeTrampoline;
    spec.user = this;
    int handle = 0;
    if (fn(api_, &spec, &handle) != 0) {
        return ErrorCode::InternalError;
    }
    hud_handle_ = handle;
    return ErrorCode::Ok;
}

void RelinkWorldMapBridge::UnregisterHudCallback() {
    if (g_active_hud_bridge == this) {
        g_active_hud_bridge = nullptr;
        g_active_hud_cb = nullptr;
    }
    hud_callback_ = nullptr;
    hud_handle_ = 0;
}

void RelinkWorldMapBridge::Log(int level, const char* msg) const noexcept {
    if (!api_ || !RM_HOST_HAS_FIELD(api_, log) || !api_->log || !msg) return;
    api_->log(api_, level, msg);
}

} // namespace CustomWorldMap
