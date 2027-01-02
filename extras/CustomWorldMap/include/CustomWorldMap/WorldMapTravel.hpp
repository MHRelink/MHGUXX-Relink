#pragma once

#include "CustomGatheringHub/CApi.h"
#include "CustomQuestCommission/CApi.h"
#include "CustomWorldMap/DestinationTypes.hpp"
#include "CustomWorldMap/EventDispatcher.hpp"
#include "CustomWorldMap/NativeWorldMapBridge.hpp"
#include "CustomWorldMap/Types.hpp"
#include "CustomWorldMap/WorldMapCondition.hpp"
#include "CustomWorldMap/WorldMapRegistry.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace CustomWorldMap {

struct TravelRequest {
    std::string destination_id;
    std::string spawn_point_id; // Optional override; falls back to destination's spawn_point_id
    bool force_skip_conditions = false;
};

struct RecoverySnapshot {
    bool valid = false;
    std::string origin_destination_id;
    DestinationType origin_type = DestinationType::VanillaVillage;
    uint8_t origin_retail_location_id = 1;
    std::string origin_village_key;
    uint32_t origin_town_slot = 0;
    std::string origin_hub_id;
    std::string origin_scene_id;
};

struct TravelSession {
    uint64_t request_id = 0;
    TravelState state = TravelState::Idle;
    std::string target_destination_id;
    std::string target_provider_id;
    DestinationType target_type = DestinationType::VanillaVillage;
    std::string resolved_spawn_point_id;
    uint32_t target_town_slot = 0;
    uint8_t target_retail_location_id = 0;
    ErrorCode last_error = ErrorCode::Ok;
    std::string error_message;
    RecoverySnapshot recovery{};
    std::vector<TravelState> state_history;
};

class WorldMapTravelManager {
public:
    WorldMapTravelManager(WorldMapRegistry& registry,
                          WorldMapConditionEvaluator& conditions,
                          EventDispatcher& events);

    void SetHostBridge(IWorldMapHostBridge* bridge) noexcept { bridge_ = bridge; }
    void SetGatheringHubApi(const CghApiV1* cgh_api) noexcept { cgh_api_ = cgh_api; }
    void SetQuestCommissionApi(const CqcApiV1* cqc_api) noexcept { cqc_api_ = cqc_api; }

    ConditionContext BuildConditionContext(const RuntimeProgressionSnapshot& snap) const;
    ConditionEvalResult EvaluateUnlock(const WorldMapDestination& dest,
                                       const RuntimeProgressionSnapshot& snap) const;
    ConditionEvalResult EvaluateTravel(const WorldMapDestination& dest,
                                       const RuntimeProgressionSnapshot& snap) const;

    // Unified travel lifecycle API
    ErrorCode RequestTravel(const TravelRequest& request);
    ErrorCode CancelTravel(const std::string& reason = "cancelled by caller");
    ErrorCode OnSceneLoadResult(bool succeeded, const std::string& error_message = {});
    ErrorCode AttemptRecovery();
    void ResetSession();

    const TravelSession& CurrentSession() const noexcept { return session_; }
    TravelState CurrentState() const noexcept { return session_.state; }
    bool IsTravelInProgress() const noexcept { return IsActiveTravelState(session_.state); }

    void Clear();

private:
    void TransitionTo(TravelState next,
                      ErrorCode err = ErrorCode::Ok,
                      const std::string& message = {});
    void CaptureRecoverySnapshot(const RuntimeProgressionSnapshot& snap);
    std::string ResolveSpawnPointId(const WorldMapDestination& dest,
                                    const std::string& requested_override) const;
    ErrorCode DispatchDestinationLoad(const WorldMapDestination& dest,
                                      const std::string& spawn_id);
    ErrorCode LeaveCurrentScene(const RecoverySnapshot& origin, const WorldMapDestination& target);

    WorldMapRegistry& registry_;
    WorldMapConditionEvaluator& conditions_;
    EventDispatcher& events_;
    IWorldMapHostBridge* bridge_ = nullptr;
    const CghApiV1* cgh_api_ = nullptr;
    const CqcApiV1* cqc_api_ = nullptr;

    uint64_t next_request_id_ = 1;
    TravelSession session_{};
};

} // namespace CustomWorldMap
