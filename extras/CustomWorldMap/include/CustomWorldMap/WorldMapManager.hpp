#pragma once

#include "CustomGatheringHub/CApi.h"
#include "CustomQuestCommission/CApi.h"
#include "CustomWorldMap/DestinationTypes.hpp"
#include "CustomWorldMap/EventDispatcher.hpp"
#include "CustomWorldMap/NativeWorldMapBridge.hpp"
#include "CustomWorldMap/Types.hpp"
#include "CustomWorldMap/WorldMapCondition.hpp"
#include "CustomWorldMap/WorldMapRegistry.hpp"
#include "CustomWorldMap/WorldMapTravel.hpp"
#include "CustomWorldMap/WorldMapUiExtension.hpp"

#include <memory>
#include <string>

struct RmHostApi;

namespace CustomWorldMap {

class WorldMapManager {
public:
    static WorldMapManager& Instance();

    ErrorCode Initialize(const RmHostApi* api = nullptr);
    void Shutdown();
    bool IsInitialized() const noexcept { return initialized_; }

    void AttachHostBridge(IWorldMapHostBridge* bridge);
    void AttachGatheringHubApi(const CghApiV1* cgh_api);
    void AttachQuestCommissionApi(const CqcApiV1* cqc_api);

    // Provider lifecycle (cascades cleanup of destinations, conditions, and UI textures)
    ErrorCode RegisterProvider(const ProviderDescriptor& provider);
    ErrorCode UnregisterProvider(const std::string& provider_id);

    // Convenience facade wrappers
    ErrorCode RegisterDestination(const WorldMapDestination& dest);
    ErrorCode UnregisterDestination(const std::string& destination_id, const std::string& provider_id = {});
    ErrorCode RequestTravel(const TravelRequest& request);
    void Tick(double dt);

    // Subsystem accessors
    EventDispatcher& Events() noexcept { return events_; }
    WorldMapRegistry& Registry() noexcept { return registry_; }
    const WorldMapRegistry& Registry() const noexcept { return registry_; }
    WorldMapConditionEvaluator& Conditions() noexcept { return conditions_; }
    const WorldMapConditionEvaluator& Conditions() const noexcept { return conditions_; }
    WorldMapTravelManager& Travel() noexcept { return travel_; }
    const WorldMapTravelManager& Travel() const noexcept { return travel_; }
    WorldMapUiExtension& Ui() noexcept { return ui_; }
    const WorldMapUiExtension& Ui() const noexcept { return ui_; }

    IWorldMapHostBridge* HostBridge() const noexcept { return active_bridge_; }
    const CghApiV1* GatheringHubApi() const noexcept { return cgh_api_; }
    const CqcApiV1* QuestCommissionApi() const noexcept { return cqc_api_; }

    void SetLastError(const std::string& err) { last_error_ = err; }
    const std::string& GetLastError() const noexcept { return last_error_; }

private:
    WorldMapManager();
    ~WorldMapManager() = default;
    WorldMapManager(const WorldMapManager&) = delete;
    WorldMapManager& operator=(const WorldMapManager&) = delete;

    bool initialized_ = false;
    EventDispatcher events_;
    WorldMapRegistry registry_;
    WorldMapConditionEvaluator conditions_;
    WorldMapTravelManager travel_;
    WorldMapUiExtension ui_;

    std::unique_ptr<RelinkWorldMapBridge> owned_bridge_;
    IWorldMapHostBridge* active_bridge_ = nullptr;
    const CghApiV1* cgh_api_ = nullptr;
    const CqcApiV1* cqc_api_ = nullptr;
    std::string last_error_;
};

} // namespace CustomWorldMap
