#pragma once

#include "CustomGatheringHub/CApi.h"
#include "CustomQuestCommission/CApi.h"
#include "CustomWorldMap/NativeWorldMapBridge.hpp"

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace CustomWorldMap::Testing {

class MockWorldMapHost : public IWorldMapHostBridge {
public:
    RuntimeProgressionSnapshot snapshot{};
    std::unordered_map<std::string, uint32_t> custom_town_slots;
    std::unordered_set<std::string> known_standalone_scenes;

    bool has_town_api = true;
    bool inject_load_failure = false;
    bool inject_standalone_failure = false;
    int32_t next_tex_handle = 1;

    uint32_t last_travel_slot = 0;
    uint8_t last_travel_retail = 0;
    uint32_t travel_call_count = 0;
    std::string last_standalone_scene;

    bool arrival_pose_applied = false;
    std::string last_arrival_town_key;
    SpawnPointDescriptor last_arrival_pose{};

    int32_t destroyed_texture_count = 0;
    std::vector<std::string> logs;

    ErrorCode Initialize(const RmHostApi* api) override {
        (void)api;
        attached_ = true;
        return ErrorCode::Ok;
    }

    void Shutdown() override { attached_ = false; }
    bool IsAttached() const noexcept override { return attached_; }
    uint32_t HostAbiVersion() const noexcept override { return 18u; }

    ErrorCode PollSnapshot(RuntimeProgressionSnapshot& out) override {
        out = snapshot;
        return ErrorCode::Ok;
    }

    bool HasTownApi() const noexcept override { return has_town_api; }

    ErrorCode QueryCurrentTown(TownLocationInfo& out) override {
        out = TownLocationInfo{};
        out.valid = true;
        out.slot = snapshot.current_town_slot;
        out.retail = snapshot.current_location_id;
        out.area = snapshot.current_sub_area;
        out.generation = snapshot.town_generation;
        out.key = snapshot.current_town_key;
        return ErrorCode::Ok;
    }

    ErrorCode FindCustomTownSlotByKey(const std::string& village_key, uint32_t& out_slot) override {
        auto it = custom_town_slots.find(village_key);
        if (it == custom_town_slots.end()) return ErrorCode::NotFound;
        out_slot = it->second;
        return ErrorCode::Ok;
    }

    ErrorCode RequestTownTravel(uint32_t custom_slot, uint8_t retail_location_id) override {
        last_travel_slot = custom_slot;
        last_travel_retail = retail_location_id;
        ++travel_call_count;
        if (inject_load_failure) {
            return ErrorCode::SceneLoadFailed;
        }
        if (custom_slot == 0) {
            snapshot.current_town_slot = 0;
            snapshot.current_town_key.clear();
            snapshot.current_hub_id.clear();
            snapshot.current_scene_id.clear();
            snapshot.current_location_id = retail_location_id;
            snapshot.current_sub_area = 0;
        } else {
            for (const auto& kv : custom_town_slots) {
                if (kv.second == custom_slot) {
                    snapshot.current_town_slot = custom_slot;
                    snapshot.current_town_key = kv.first;
                    snapshot.current_hub_id.clear();
                    snapshot.current_scene_id.clear();
                    snapshot.town_generation += 1;
                    break;
                }
            }
        }
        return ErrorCode::Ok;
    }

    ErrorCode ApplyTownArrivalPose(const std::string& town_key,
                                   uint32_t custom_slot,
                                   uint32_t generation,
                                   const SpawnPointDescriptor& spawn) override {
        (void)custom_slot;
        (void)generation;
        arrival_pose_applied = true;
        last_arrival_town_key = town_key;
        last_arrival_pose = spawn;
        return ErrorCode::Ok;
    }

    ErrorCode RequestStandaloneSceneLoad(const std::string& scene_id,
                                         const SpawnPointDescriptor* spawn) override {
        if (inject_standalone_failure || inject_load_failure) {
            return ErrorCode::SceneLoadFailed;
        }
        if (known_standalone_scenes.find(scene_id) == known_standalone_scenes.end()) {
            return ErrorCode::NotFound;
        }
        last_standalone_scene = scene_id;
        snapshot.current_town_slot = 0;
        snapshot.current_town_key.clear();
        snapshot.current_hub_id.clear();
        snapshot.current_scene_id = scene_id;
        if (spawn) {
            arrival_pose_applied = true;
            last_arrival_pose = *spawn;
        }
        return ErrorCode::Ok;
    }

    int32_t LoadUiTexture(const std::string& asset_path) override {
        if (asset_path.empty()) return 0;
        return next_tex_handle++;
    }

    void DestroyUiTexture(int32_t handle) override {
        if (handle > 0) ++destroyed_texture_count;
    }

    ErrorCode RegisterHudCallback(HudDrawCallback cb) override {
        hud_cb = std::move(cb);
        return ErrorCode::Ok;
    }

    void UnregisterHudCallback() override { hud_cb = nullptr; }

    void Log(int level, const char* msg) const noexcept override {
        (void)level;
        (void)msg;
    }

    HudDrawCallback hud_cb;

private:
    bool attached_ = true;
};

struct MockCghState {
    std::unordered_set<std::string> hubs;
    std::string active_hub;
    int load_calls = 0;
    int unload_calls = 0;
    int switch_calls = 0;
    bool inject_fail = false;
};

inline MockCghState& GlobalMockCgh() {
    static MockCghState s;
    return s;
}

inline int32_t MockCghHasHub(const char* id) {
    if (!id) return 0;
    return GlobalMockCgh().hubs.count(id) ? 1 : 0;
}

inline int32_t MockCghLoadScene(const char* id) {
    auto& s = GlobalMockCgh();
    ++s.load_calls;
    if (!id || s.inject_fail || !s.hubs.count(id)) return -1;
    s.active_hub = id;
    return 0;
}

inline int32_t MockCghUnloadScene(const char* id) {
    auto& s = GlobalMockCgh();
    ++s.unload_calls;
    if (id && s.active_hub == id) s.active_hub.clear();
    return 0;
}

inline int32_t MockCghSwitchScene(const char* id) {
    auto& s = GlobalMockCgh();
    ++s.switch_calls;
    if (!id || s.inject_fail || !s.hubs.count(id)) return -1;
    s.active_hub = id;
    return 0;
}

inline CghApiV1 MakeMockCghApi() {
    CghApiV1 api{};
    api.size = sizeof(CghApiV1);
    api.version = CGH_C_API_VERSION;
    api.has_hub = MockCghHasHub;
    api.load_scene = MockCghLoadScene;
    api.unload_scene = MockCghUnloadScene;
    api.switch_scene = MockCghSwitchScene;
    return api;
}

struct MockCqcState {
    std::unordered_map<std::string, int32_t> quest_states;
    std::unordered_map<std::string, int32_t> commission_states;
};

inline MockCqcState& GlobalMockCqc() {
    static MockCqcState s;
    return s;
}

inline int32_t MockCqcGetQuestState(const char* id) {
    if (!id) return -1;
    auto& m = GlobalMockCqc().quest_states;
    auto it = m.find(id);
    return it == m.end() ? -1 : it->second;
}

inline int32_t MockCqcGetCommissionState(const char* id) {
    if (!id) return -1;
    auto& m = GlobalMockCqc().commission_states;
    auto it = m.find(id);
    return it == m.end() ? -1 : it->second;
}

inline CqcApiV1 MakeMockCqcApi() {
    CqcApiV1 api{};
    api.size = sizeof(CqcApiV1);
    api.version = CQC_C_API_VERSION;
    api.get_quest_state = MockCqcGetQuestState;
    api.get_commission_state = MockCqcGetCommissionState;
    return api;
}

} // namespace CustomWorldMap::Testing
