#include "CustomWorldMap/DestinationTypes.hpp"
#include "CustomWorldMap/Types.hpp"

#include <cctype>

namespace CustomWorldMap {

const char* ErrorCodeToString(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::Ok: return "Ok";
        case ErrorCode::NotInitialized: return "NotInitialized";
        case ErrorCode::AlreadyInitialized: return "AlreadyInitialized";
        case ErrorCode::InvalidArgument: return "InvalidArgument";
        case ErrorCode::NotFound: return "NotFound";
        case ErrorCode::AlreadyExists: return "AlreadyExists";
        case ErrorCode::PermissionDenied: return "PermissionDenied";
        case ErrorCode::AmbiguousTarget: return "AmbiguousTarget";
        case ErrorCode::ReservedVanillaId: return "ReservedVanillaId";
        case ErrorCode::ProviderNotFound: return "ProviderNotFound";
        case ErrorCode::ConditionNotMet: return "ConditionNotMet";
        case ErrorCode::TravelInProgress: return "TravelInProgress";
        case ErrorCode::TravelRejected: return "TravelRejected";
        case ErrorCode::SceneLoadFailed: return "SceneLoadFailed";
        case ErrorCode::RecoveryRequired: return "RecoveryRequired";
        case ErrorCode::WrongThread: return "WrongThread";
        case ErrorCode::HostUnavailable: return "HostUnavailable";
        case ErrorCode::InternalError: return "InternalError";
    }
    return "UnknownError";
}

const char* TravelStateToString(TravelState state) noexcept {
    switch (state) {
        case TravelState::Idle: return "IDLE";
        case TravelState::Requested: return "REQUESTED";
        case TravelState::Validating: return "VALIDATING";
        case TravelState::Preparing: return "PREPARING";
        case TravelState::LeavingCurrentScene: return "LEAVING_CURRENT_SCENE";
        case TravelState::LoadingDestination: return "LOADING_DESTINATION";
        case TravelState::ApplyingSpawnPoint: return "APPLYING_SPAWN_POINT";
        case TravelState::Completed: return "COMPLETED";
        case TravelState::Rejected: return "REJECTED";
        case TravelState::LoadFailed: return "LOAD_FAILED";
        case TravelState::Cancelled: return "CANCELLED";
        case TravelState::RecoveryRequired: return "RECOVERY_REQUIRED";
    }
    return "UNKNOWN";
}

const char* DestinationTypeToString(DestinationType type) noexcept {
    switch (type) {
        case DestinationType::VanillaVillage: return "VanillaVillage";
        case DestinationType::CustomVillage: return "CustomVillage";
        case DestinationType::CustomGatheringHub: return "CustomGatheringHub";
        case DestinationType::StandaloneScene: return "StandaloneScene";
    }
    return "UnknownDestinationType";
}

const char* VisibilityPolicyToString(VisibilityPolicy policy) noexcept {
    switch (policy) {
        case VisibilityPolicy::AlwaysVisible: return "AlwaysVisible";
        case VisibilityPolicy::VisibleWhenUnlocked: return "VisibleWhenUnlocked";
        case VisibilityPolicy::VisibleAsLockedPlaceholder: return "VisibleAsLockedPlaceholder";
        case VisibilityPolicy::Hidden: return "Hidden";
    }
    return "UnknownVisibilityPolicy";
}

const char* ConditionTypeToString(WorldMapConditionType type) noexcept {
    switch (type) {
        case WorldMapConditionType::QuestCompleted: return "QuestCompleted";
        case WorldMapConditionType::CommissionCompleted: return "CommissionCompleted";
        case WorldMapConditionType::VillageVisited: return "VillageVisited";
        case WorldMapConditionType::RankReached: return "RankReached";
        case WorldMapConditionType::StoryEventTriggered: return "StoryEventTriggered";
        case WorldMapConditionType::CustomCondition: return "CustomCondition";
    }
    return "UnknownConditionType";
}

bool IsValidIdentifier(const std::string& id) noexcept {
    if (id.empty() || id.size() > 96) return false;
    for (unsigned char c : id) {
        if (!(std::isalnum(c) || c == '_' || c == '-' || c == '.')) {
            return false;
        }
    }
    return true;
}

bool IsValidNamespacedId(const std::string& id) noexcept {
    if (id.empty() || id.size() > 128) return false;
    size_t colon = id.find(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 >= id.size()) {
        return false;
    }
    if (id.find(':', colon + 1) != std::string::npos) {
        return false;
    }
    return IsValidIdentifier(id.substr(0, colon)) && IsValidIdentifier(id.substr(colon + 1));
}

} // namespace CustomWorldMap
