#pragma once

#include <cstdint>
#include <string>

namespace CustomWorldMap {

enum class ErrorCode : int32_t {
    Ok = 0,
    NotInitialized = -1,
    AlreadyInitialized = -2,
    InvalidArgument = -3,
    NotFound = -4,
    AlreadyExists = -5,
    PermissionDenied = -6,
    AmbiguousTarget = -7,
    ReservedVanillaId = -8,
    ProviderNotFound = -9,
    ConditionNotMet = -10,
    TravelInProgress = -11,
    TravelRejected = -12,
    SceneLoadFailed = -13,
    RecoveryRequired = -14,
    WrongThread = -15,
    HostUnavailable = -16,
    InternalError = -17
};

const char* ErrorCodeToString(ErrorCode code) noexcept;

template <typename T>
struct Result {
    ErrorCode code = ErrorCode::Ok;
    T value{};
    std::string message;

    bool IsOk() const noexcept { return code == ErrorCode::Ok; }

    static Result<T> Ok(T val) {
        Result<T> r;
        r.code = ErrorCode::Ok;
        r.value = std::move(val);
        return r;
    }

    static Result<T> Err(ErrorCode c, std::string msg = {}) {
        Result<T> r;
        r.code = c;
        r.message = std::move(msg);
        return r;
    }
};

struct ProviderDescriptor {
    std::string provider_id;
    std::string display_name;
    std::string version = "1.0.0";
};

enum class TravelState : uint32_t {
    Idle = 0,
    Requested = 1,
    Validating = 2,
    Preparing = 3,
    LeavingCurrentScene = 4,
    LoadingDestination = 5,
    ApplyingSpawnPoint = 6,
    Completed = 7,
    Rejected = 8,
    LoadFailed = 9,
    Cancelled = 10,
    RecoveryRequired = 11
};

const char* TravelStateToString(TravelState state) noexcept;

inline bool IsActiveTravelState(TravelState state) noexcept {
    return state == TravelState::Requested ||
           state == TravelState::Validating ||
           state == TravelState::Preparing ||
           state == TravelState::LeavingCurrentScene ||
           state == TravelState::LoadingDestination ||
           state == TravelState::ApplyingSpawnPoint;
}

inline bool IsErrorTravelState(TravelState state) noexcept {
    return state == TravelState::Rejected ||
           state == TravelState::LoadFailed ||
           state == TravelState::Cancelled ||
           state == TravelState::RecoveryRequired;
}

struct RuntimeProgressionSnapshot {
    uint32_t hunter_rank = 1;
    uint32_t village_stars = 1;
    uint32_t g_rank = 0;

    bool is_online = false;
    bool has_posted_quest = false;
    bool can_move = true;
    bool world_map_open = false;

    uint8_t current_location_id = 1; // 0=Hub, 1..4=Villages, 5=Palico Ranch, 6=Soaratorium, 7=Hunters' Pub
    uint8_t current_sub_area = 0;
    uint32_t current_town_slot = 0;  // 0 = stock location, >=1 = custom town session slot
    std::string current_town_key;    // RmTownV1::key if in custom town
    std::string current_hub_id;      // CustomGatheringHub ID if in custom gathering hub
    std::string current_scene_id;    // Standalone scene ID if in standalone scene
    uint32_t town_generation = 0;
};

struct TownLocationInfo {
    bool valid = false;
    uint32_t slot = 0;
    uint32_t retail = 0;
    uint32_t area = 0;
    uint32_t generation = 0;
    std::string key;
    std::string name;
};

bool IsValidIdentifier(const std::string& id) noexcept;
bool IsValidNamespacedId(const std::string& id) noexcept;

} // namespace CustomWorldMap
