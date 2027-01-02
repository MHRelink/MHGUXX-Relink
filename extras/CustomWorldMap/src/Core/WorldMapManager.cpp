#include "CustomWorldMap/WorldMapManager.hpp"

namespace CustomWorldMap {

WorldMapManager& WorldMapManager::Instance() {
    static WorldMapManager instance;
    return instance;
}

WorldMapManager::WorldMapManager()
    : registry_(events_),
      travel_(registry_, conditions_, events_),
      ui_(registry_, travel_) {}

ErrorCode WorldMapManager::Initialize(const RmHostApi* api) {
    if (initialized_) {
        return ErrorCode::AlreadyInitialized;
    }

    events_.BindGameThread();
    registry_.SeedVanillaDestinations();

    if (api) {
        auto bridge = std::make_unique<RelinkWorldMapBridge>();
        auto err = bridge->Initialize(api);
        if (err != ErrorCode::Ok) {
            last_error_ = ErrorCodeToString(err);
            return err;
        }
        owned_bridge_ = std::move(bridge);
        active_bridge_ = owned_bridge_.get();
        travel_.SetHostBridge(active_bridge_);
        ui_.SetHostBridge(active_bridge_);
    }

    initialized_ = true;
    last_error_.clear();
    return ErrorCode::Ok;
}

void WorldMapManager::Shutdown() {
    ui_.Clear();
    travel_.Clear();
    conditions_.Clear();
    registry_.Clear();
    events_.Clear();

    if (owned_bridge_) {
        owned_bridge_->Shutdown();
        owned_bridge_.reset();
    }
    active_bridge_ = nullptr;
    cgh_api_ = nullptr;
    cqc_api_ = nullptr;
    initialized_ = false;
    last_error_.clear();
}

void WorldMapManager::AttachHostBridge(IWorldMapHostBridge* bridge) {
    active_bridge_ = bridge;
    travel_.SetHostBridge(bridge);
    ui_.SetHostBridge(bridge);
}

void WorldMapManager::AttachGatheringHubApi(const CghApiV1* cgh_api) {
    cgh_api_ = cgh_api;
    travel_.SetGatheringHubApi(cgh_api);
}

void WorldMapManager::AttachQuestCommissionApi(const CqcApiV1* cqc_api) {
    cqc_api_ = cqc_api;
    travel_.SetQuestCommissionApi(cqc_api);
}

ErrorCode WorldMapManager::RegisterProvider(const ProviderDescriptor& provider) {
    if (!initialized_) return ErrorCode::NotInitialized;
    auto err = registry_.RegisterProvider(provider);
    if (err != ErrorCode::Ok) {
        last_error_ = ErrorCodeToString(err);
    }
    return err;
}

ErrorCode WorldMapManager::UnregisterProvider(const std::string& provider_id) {
    if (!initialized_) return ErrorCode::NotInitialized;
    auto err = registry_.UnregisterProvider(provider_id);
    if (err != ErrorCode::Ok) {
        last_error_ = ErrorCodeToString(err);
        return err;
    }
    conditions_.RemoveProviderConditions(provider_id);
    ui_.ReleaseProviderTextures(provider_id);
    return ErrorCode::Ok;
}

ErrorCode WorldMapManager::RegisterDestination(const WorldMapDestination& dest) {
    if (!initialized_) return ErrorCode::NotInitialized;
    auto err = registry_.RegisterDestination(dest);
    if (err != ErrorCode::Ok) {
        last_error_ = ErrorCodeToString(err);
    }
    return err;
}

ErrorCode WorldMapManager::UnregisterDestination(const std::string& destination_id,
                                                 const std::string& provider_id) {
    if (!initialized_) return ErrorCode::NotInitialized;
    auto err = registry_.UnregisterDestination(destination_id, provider_id);
    if (err != ErrorCode::Ok) {
        last_error_ = ErrorCodeToString(err);
    }
    return err;
}

ErrorCode WorldMapManager::RequestTravel(const TravelRequest& request) {
    if (!initialized_) return ErrorCode::NotInitialized;
    auto err = travel_.RequestTravel(request);
    if (err != ErrorCode::Ok) {
        last_error_ = travel_.CurrentSession().error_message.empty()
                          ? ErrorCodeToString(err)
                          : travel_.CurrentSession().error_message;
    }
    return err;
}

void WorldMapManager::Tick(double dt) {
    (void)dt;
    if (!initialized_) return;
    if (ui_.HasQueuedTravel() && !travel_.IsTravelInProgress()) {
        (void)ui_.ConsumeQueuedTravel();
    }
}

} // namespace CustomWorldMap
