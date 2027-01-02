#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace CustomQuestCommission {

inline constexpr uint32_t kApiVersionMajor = 1;
inline constexpr uint32_t kApiVersionMinor = 0;
inline constexpr uint32_t kApiVersionPatch = 0;
inline constexpr uint32_t kCApiVersion = 1;
inline constexpr uint32_t kFirstCustomNativeQuestId = 10000000u;

enum class ErrorCode : int32_t {
    Ok = 0,
    NotInitialized = 1,
    AlreadyInitialized = 2,
    InvalidArgument = 3,
    NotFound = 4,
    AlreadyExists = 5,
    InvalidState = 6,
    InvalidTransition = 7,
    WrongThread = 8,
    RetailIdProtected = 9,
    ProviderNotFound = 10,
    ProviderOwnershipMismatch = 11,
    PrerequisiteNotMet = 12,
    QuestLocked = 13,
    QuestAlreadyActive = 14,
    CommissionLocked = 15,
    CommissionExpired = 16,
    RepeatLimitReached = 17,
    IssuerMismatch = 18,
    HostUnavailable = 19,
    NativeLaunchFailed = 20,
    MultiplayerUnavailable = 21,
    SaveError = 22,
    ParseError = 23,
    UnsupportedOperation = 24
};

const char* ErrorCodeToString(ErrorCode code) noexcept;

template <typename T>
struct Result {
    ErrorCode error = ErrorCode::Ok;
    std::string message;
    T value{};

    bool ok() const noexcept { return error == ErrorCode::Ok; }
    explicit operator bool() const noexcept { return ok(); }

    static Result<T> Success(T v) {
        Result<T> r;
        r.error = ErrorCode::Ok;
        r.value = std::move(v);
        return r;
    }

    static Result<T> Failure(ErrorCode code, std::string msg = {}) {
        Result<T> r;
        r.error = code;
        r.message = msg.empty() ? ErrorCodeToString(code) : std::move(msg);
        return r;
    }
};

enum class QuestState : uint32_t {
    Registered = 0,
    Available = 1,
    Accepted = 2,
    Preparing = 3,
    Running = 4,
    Settling = 5,
    Completed = 6,
    Failed = 7,
    Cancelled = 8
};

const char* QuestStateToString(QuestState state) noexcept;

enum class CommissionState : uint32_t {
    Locked = 0,
    Available = 1,
    Accepted = 2,
    InProgress = 3,
    ReadyToReport = 4,
    Rewarded = 5,
    Failed = 6,
    Cancelled = 7,
    Expired = 8,
    Repeatable = 9
};

const char* CommissionStateToString(CommissionState state) noexcept;

enum class LifecyclePhase : uint32_t {
    Uninitialized = 0,
    Initializing = 1,
    Running = 2,
    ShuttingDown = 3
};

const char* LifecyclePhaseToString(LifecyclePhase phase) noexcept;

struct NativeObjectiveSlot {
    uint32_t flags = 0; // bit 0x20 = done, bit 0x40 = impossible
    uint16_t target_id = 0;
    uint16_t remaining = 0;
    uint16_t total = 0;

    bool IsDone() const noexcept { return (flags & 0x20u) != 0u; }
    bool IsImpossible() const noexcept { return (flags & 0x40u) != 0u; }
};

struct NativeMonsterSlot {
    uint32_t actor_addr = 0;
    uint16_t monster_id = 0;
    int32_t hp = 0;
};

struct NativeQuestRuntimeSnapshot {
    bool valid = false;
    uint32_t mode = 0;              // 2..=4 = village/hub, 5|6|8 = quest
    uint8_t location_id = 0xFF;     // 0 = Hub, 1..=6 = Village, 7 = Pub, 0xFF = Quest
    uint8_t area_id = 0;            // town sub-area or quest displayed area
    uint8_t prev_location_id = 0xFF;
    uint32_t local_seat = 0;

    uint32_t ordered_quest_id = 0;  // sQuestSelector +0xD68
    uint8_t depart_flags = 0;       // sQuestSelector +0xD65 (bit 0 ordered, bit 3 depart)

    bool in_quest = false;
    uint32_t active_quest_id = 0;   // sQuest +0xE0 (224) / cQuestData +0x08
    uint8_t quest_state = 0;        // sQuest +0x50 (2 = active, 3 = won, 5 = failed)
    uint8_t quest_map_id = 0;       // cQuestData +0x10
    uint8_t quest_rank = 0;         // cQuestData +0x2C
    uint32_t quest_flags = 0;       // sQuest +0xB8
    uint32_t clock_frames = 0;      // sQuest +0x1C (1/60s remaining)
    uint32_t current_reward = 0;    // sQuest +0xC0
    uint8_t paid_faints = 0;        // sQuest +0x166A
    std::array<NativeObjectiveSlot, 3> objectives{};
    std::vector<NativeMonsterSlot> monsters;

    bool online = false;
    uint32_t party_connected_mask = 0;
    uint32_t party_ready_mask = 0;
    uint32_t generation = 0;
};

using CustomFields = std::unordered_map<std::string, std::string>;

inline bool IsCustomNativeQuestId(uint32_t native_quest_id) noexcept {
    return native_quest_id >= kFirstCustomNativeQuestId;
}

bool IsValidIdentifier(const std::string& id) noexcept;
bool ValidateNamespacedId(const std::string& id) noexcept;
std::string MakeNamespacedId(const std::string& provider_id, const std::string& local_id);
std::string ExtractProviderFromId(const std::string& namespaced_id);

} // namespace CustomQuestCommission
