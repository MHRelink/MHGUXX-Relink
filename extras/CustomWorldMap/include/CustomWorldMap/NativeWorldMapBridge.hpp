#pragma once

#include "CustomWorldMap/DestinationTypes.hpp"
#include "CustomWorldMap/Types.hpp"

#include <cstdint>
#include <functional>
#include <string>

struct RmHostApi;
struct RmHudFrame;

namespace CustomWorldMap {

using HudDrawCallback = std::function<void(const RmHudFrame* frame)>;

class IWorldMapHostBridge {
public:
    virtual ~IWorldMapHostBridge() = default;

    virtual ErrorCode Initialize(const RmHostApi* api) = 0;
    virtual void Shutdown() = 0;
    virtual bool IsAttached() const noexcept = 0;
    virtual uint32_t HostAbiVersion() const noexcept { return 0; }

    virtual ErrorCode PollSnapshot(RuntimeProgressionSnapshot& out) = 0;

    // Reuse Custom Village API (runtime/gu/src/town.rs: rm_native_town_query_v1 / rm_native_town_request_v1)
    virtual bool HasTownApi() const noexcept { return false; }
    virtual ErrorCode QueryCurrentTown(TownLocationInfo& out) = 0;
    virtual ErrorCode FindCustomTownSlotByKey(const std::string& village_key, uint32_t& out_slot) = 0;
    virtual ErrorCode RequestTownTravel(uint32_t custom_slot, uint8_t retail_location_id) = 0;

    // Reuse arrival pose export (runtime/mod_native_stage.h: rm_native_town_arrival_v1)
    virtual ErrorCode ApplyTownArrivalPose(const std::string& town_key,
                                           uint32_t custom_slot,
                                           uint32_t generation,
                                           const SpawnPointDescriptor& spawn) = 0;

    // Standalone scene loading hook point (for DestinationType::StandaloneScene)
    virtual ErrorCode RequestStandaloneSceneLoad(const std::string& scene_id,
                                                 const SpawnPointDescriptor* spawn) = 0;

    // Composable UI extension hooks (mod_native.h: ui_texture_file, rm_native_hud_add)
    virtual int32_t LoadUiTexture(const std::string& asset_path) = 0;
    virtual void DestroyUiTexture(int32_t handle) = 0;
    virtual ErrorCode RegisterHudCallback(HudDrawCallback cb) = 0;
    virtual void UnregisterHudCallback() = 0;

    virtual void Log(int level, const char* msg) const noexcept = 0;
};

class RelinkWorldMapBridge : public IWorldMapHostBridge {
public:
    // Verified MHGU 1.4.0 offsets relative to api->game_base(api).
    static constexpr uint32_t kOffsetGameControl = 0x188CA48u;
    static constexpr uint32_t kOffsetQuestSelector = 0x188AE38u;
    static constexpr uint32_t kOffsetLobby = 0x18979F0u;
    static constexpr uint32_t kOffsetMain = 0x2126498u;
    static constexpr uint32_t kOffsetNetwork = 0x18843F0u;

    static constexpr uint32_t kOffsetFnSceneEnter = 0x6BCAE8u;
    static constexpr uint32_t kOffsetFnSceneChange = 0x6BDFD0u;

    RelinkWorldMapBridge() = default;
    ~RelinkWorldMapBridge() override;

    ErrorCode Initialize(const RmHostApi* api) override;
    void Shutdown() override;
    bool IsAttached() const noexcept override { return api_ != nullptr; }
    uint32_t HostAbiVersion() const noexcept override;

    ErrorCode PollSnapshot(RuntimeProgressionSnapshot& out) override;

    bool HasTownApi() const noexcept override { return town_query_ != nullptr && town_request_ != nullptr; }
    ErrorCode QueryCurrentTown(TownLocationInfo& out) override;
    ErrorCode FindCustomTownSlotByKey(const std::string& village_key, uint32_t& out_slot) override;
    ErrorCode RequestTownTravel(uint32_t custom_slot, uint8_t retail_location_id) override;

    ErrorCode ApplyTownArrivalPose(const std::string& town_key,
                                   uint32_t custom_slot,
                                   uint32_t generation,
                                   const SpawnPointDescriptor& spawn) override;

    ErrorCode RequestStandaloneSceneLoad(const std::string& scene_id,
                                         const SpawnPointDescriptor* spawn) override;

    int32_t LoadUiTexture(const std::string& asset_path) override;
    void DestroyUiTexture(int32_t handle) override;
    ErrorCode RegisterHudCallback(HudDrawCallback cb) override;
    void UnregisterHudCallback() override;

    void Log(int level, const char* msg) const noexcept override;

private:
    bool ReadU32(uint32_t addr, uint32_t& out) const noexcept;
    bool ReadU8(uint32_t addr, uint8_t& out) const noexcept;

    const RmHostApi* api_ = nullptr;
    uint32_t game_base_ = 0;

    void* town_query_ = nullptr;
    void* town_request_ = nullptr;
    void* town_arrival_ = nullptr;
    void* hud_add_ = nullptr;

    int hud_handle_ = 0;
    HudDrawCallback hud_callback_;
};

} // namespace CustomWorldMap
