#pragma once

#include "CustomQuestCommission/Types.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace CustomQuestCommission {

enum class EventType : uint32_t {
    // Quest events
    OnQuestRegistered = 0,
    OnQuestUnregistered = 1,
    OnQuestUpdated = 2,
    OnQuestUnlocked = 3,
    OnQuestAccepted = 4,
    OnQuestCancelled = 5,
    OnQuestPreparing = 6,
    OnQuestStarted = 7,
    OnQuestObjectiveUpdated = 8,
    OnQuestSettling = 9,
    OnQuestCompleted = 10,
    OnQuestFailed = 11,
    OnQuestRecovered = 12,

    // Commission events
    OnCommissionRegistered = 100,
    OnCommissionUnregistered = 101,
    OnCommissionUnlocked = 102,
    OnCommissionAccepted = 103,
    OnCommissionProgressUpdated = 104,
    OnCommissionReadyToReport = 105,
    OnCommissionRewarded = 106,
    OnCommissionFailed = 107,
    OnCommissionCancelled = 108,
    OnCommissionExpired = 109,
    OnCommissionResetRepeatable = 110,

    // Story / Reward / Integration events
    OnStoryEventTriggered = 200,
    OnRewardGranted = 201,
    OnMultiplayerMemberJoined = 202,
    OnMultiplayerMemberLeft = 203,
    OnMultiplayerSessionSynced = 204
};

const char* EventTypeToString(EventType type) noexcept;

struct EventData {
    EventType type = EventType::OnQuestRegistered;
    std::string provider_id;
    std::string quest_id;
    std::string commission_id;
    std::string npc_id;
    std::string story_event_id;
    std::string objective_id;
    uint32_t native_quest_id = 0;
    uint32_t progress_current = 0;
    uint32_t progress_target = 0;
    uint32_t member_seat = 0;
    uint32_t member_id = 0;
    QuestState previous_quest_state = QuestState::Registered;
    QuestState current_quest_state = QuestState::Registered;
    CommissionState previous_commission_state = CommissionState::Locked;
    CommissionState current_commission_state = CommissionState::Locked;
    ErrorCode error = ErrorCode::Ok;
    std::string reason;
    uint64_t timestamp_frame = 0;
    CustomFields payload;
};

using SubscriptionId = uint64_t;
using EventCallback = std::function<void(const EventData&)>;

class EventDispatcher {
public:
    EventDispatcher() = default;
    ~EventDispatcher() = default;

    EventDispatcher(const EventDispatcher&) = delete;
    EventDispatcher& operator=(const EventDispatcher&) = delete;

    void SetGameThreadId(std::thread::id id) noexcept;
    void ClearGameThreadId() noexcept;

    Result<SubscriptionId> Subscribe(EventType type,
                                     EventCallback callback,
                                     const std::string& subscriber_tag = {},
                                     std::weak_ptr<void> lifetime_guard = {});

    ErrorCode Unsubscribe(SubscriptionId id);
    size_t UnsubscribeByTag(const std::string& subscriber_tag);

    ErrorCode Dispatch(const EventData& data);

    size_t SubscriberCount() const noexcept;
    size_t SubscriberCount(EventType type) const noexcept;
    void Clear();

private:
    struct Subscription {
        SubscriptionId id = 0;
        EventType type = EventType::OnQuestRegistered;
        std::string tag;
        EventCallback callback;
        bool has_guard = false;
        std::weak_ptr<void> guard;
        bool removed = false;
    };

    bool IsGameThread() const noexcept;
    void SweepRemoved();

    bool has_thread_id_ = false;
    std::thread::id game_thread_id_{};
    SubscriptionId next_id_ = 1;
    uint32_t dispatch_depth_ = 0;
    std::vector<Subscription> subscriptions_;
    std::vector<Subscription> pending_add_;
};

} // namespace CustomQuestCommission
