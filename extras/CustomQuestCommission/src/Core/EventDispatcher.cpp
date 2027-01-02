#include "CustomQuestCommission/EventDispatcher.hpp"

#include <algorithm>

namespace CustomQuestCommission {

const char* EventTypeToString(EventType type) noexcept {
    switch (type) {
        case EventType::OnQuestRegistered: return "OnQuestRegistered";
        case EventType::OnQuestUnregistered: return "OnQuestUnregistered";
        case EventType::OnQuestUpdated: return "OnQuestUpdated";
        case EventType::OnQuestUnlocked: return "OnQuestUnlocked";
        case EventType::OnQuestAccepted: return "OnQuestAccepted";
        case EventType::OnQuestCancelled: return "OnQuestCancelled";
        case EventType::OnQuestPreparing: return "OnQuestPreparing";
        case EventType::OnQuestStarted: return "OnQuestStarted";
        case EventType::OnQuestObjectiveUpdated: return "OnQuestObjectiveUpdated";
        case EventType::OnQuestSettling: return "OnQuestSettling";
        case EventType::OnQuestCompleted: return "OnQuestCompleted";
        case EventType::OnQuestFailed: return "OnQuestFailed";
        case EventType::OnQuestRecovered: return "OnQuestRecovered";
        case EventType::OnCommissionRegistered: return "OnCommissionRegistered";
        case EventType::OnCommissionUnregistered: return "OnCommissionUnregistered";
        case EventType::OnCommissionUnlocked: return "OnCommissionUnlocked";
        case EventType::OnCommissionAccepted: return "OnCommissionAccepted";
        case EventType::OnCommissionProgressUpdated: return "OnCommissionProgressUpdated";
        case EventType::OnCommissionReadyToReport: return "OnCommissionReadyToReport";
        case EventType::OnCommissionRewarded: return "OnCommissionRewarded";
        case EventType::OnCommissionFailed: return "OnCommissionFailed";
        case EventType::OnCommissionCancelled: return "OnCommissionCancelled";
        case EventType::OnCommissionExpired: return "OnCommissionExpired";
        case EventType::OnCommissionResetRepeatable: return "OnCommissionResetRepeatable";
        case EventType::OnStoryEventTriggered: return "OnStoryEventTriggered";
        case EventType::OnRewardGranted: return "OnRewardGranted";
        case EventType::OnMultiplayerMemberJoined: return "OnMultiplayerMemberJoined";
        case EventType::OnMultiplayerMemberLeft: return "OnMultiplayerMemberLeft";
        case EventType::OnMultiplayerSessionSynced: return "OnMultiplayerSessionSynced";
    }
    return "UnknownEvent";
}

void EventDispatcher::SetGameThreadId(std::thread::id id) noexcept {
    game_thread_id_ = id;
    has_thread_id_ = true;
}

void EventDispatcher::ClearGameThreadId() noexcept {
    has_thread_id_ = false;
    game_thread_id_ = std::thread::id{};
}

bool EventDispatcher::IsGameThread() const noexcept {
    return !has_thread_id_ || std::this_thread::get_id() == game_thread_id_;
}

Result<SubscriptionId> EventDispatcher::Subscribe(EventType type,
                                                  EventCallback callback,
                                                  const std::string& subscriber_tag,
                                                  std::weak_ptr<void> lifetime_guard) {
    if (!IsGameThread()) {
        return Result<SubscriptionId>::Failure(ErrorCode::WrongThread);
    }
    if (!callback) {
        return Result<SubscriptionId>::Failure(ErrorCode::InvalidArgument, "Event callback is null");
    }

    if (!subscriber_tag.empty()) {
        auto exists_in = [&](const std::vector<Subscription>& list) {
            for (const auto& s : list) {
                if (!s.removed && s.type == type && s.tag == subscriber_tag) {
                    return true;
                }
            }
            return false;
        };
        if (exists_in(subscriptions_) || exists_in(pending_add_)) {
            return Result<SubscriptionId>::Failure(ErrorCode::AlreadyExists,
                                                     "Duplicate subscriber tag for event");
        }
    }

    Subscription sub;
    sub.id = next_id_++;
    sub.type = type;
    sub.tag = subscriber_tag;
    sub.callback = std::move(callback);
    sub.has_guard = !lifetime_guard.expired() || lifetime_guard.owner_before(std::weak_ptr<void>{}) ||
                    std::weak_ptr<void>{}.owner_before(lifetime_guard);
    sub.guard = std::move(lifetime_guard);

    const SubscriptionId assigned = sub.id;
    if (dispatch_depth_ > 0) {
        pending_add_.push_back(std::move(sub));
    } else {
        subscriptions_.push_back(std::move(sub));
    }
    return Result<SubscriptionId>::Success(assigned);
}

ErrorCode EventDispatcher::Unsubscribe(SubscriptionId id) {
    if (!IsGameThread()) {
        return ErrorCode::WrongThread;
    }
    auto mark_in = [&](std::vector<Subscription>& list) {
        for (auto& s : list) {
            if (!s.removed && s.id == id) {
                s.removed = true;
                return true;
            }
        }
        return false;
    };
    const bool found = mark_in(subscriptions_) || mark_in(pending_add_);
    if (!found) {
        return ErrorCode::NotFound;
    }
    if (dispatch_depth_ == 0) {
        SweepRemoved();
    }
    return ErrorCode::Ok;
}

size_t EventDispatcher::UnsubscribeByTag(const std::string& subscriber_tag) {
    if (subscriber_tag.empty() || !IsGameThread()) {
        return 0;
    }
    size_t count = 0;
    auto mark_in = [&](std::vector<Subscription>& list) {
        for (auto& s : list) {
            if (!s.removed && s.tag == subscriber_tag) {
                s.removed = true;
                ++count;
            }
        }
    };
    mark_in(subscriptions_);
    mark_in(pending_add_);
    if (dispatch_depth_ == 0 && count > 0) {
        SweepRemoved();
    }
    return count;
}

ErrorCode EventDispatcher::Dispatch(const EventData& data) {
    if (!IsGameThread()) {
        return ErrorCode::WrongThread;
    }
    ++dispatch_depth_;
    const size_t initial_count = subscriptions_.size();
    for (size_t i = 0; i < initial_count; ++i) {
        Subscription& sub = subscriptions_[i];
        if (sub.removed || sub.type != data.type) continue;
        if (sub.has_guard && sub.guard.expired()) {
            sub.removed = true;
            continue;
        }
        EventCallback cb = sub.callback;
        cb(data);
    }
    --dispatch_depth_;
    if (dispatch_depth_ == 0) {
        if (!pending_add_.empty()) {
            for (auto& p : pending_add_) {
                if (!p.removed) {
                    subscriptions_.push_back(std::move(p));
                }
            }
            pending_add_.clear();
        }
        SweepRemoved();
    }
    return ErrorCode::Ok;
}

size_t EventDispatcher::SubscriberCount() const noexcept {
    size_t n = 0;
    for (const auto& s : subscriptions_) {
        if (!s.removed) ++n;
    }
    for (const auto& s : pending_add_) {
        if (!s.removed) ++n;
    }
    return n;
}

size_t EventDispatcher::SubscriberCount(EventType type) const noexcept {
    size_t n = 0;
    for (const auto& s : subscriptions_) {
        if (!s.removed && s.type == type) ++n;
    }
    for (const auto& s : pending_add_) {
        if (!s.removed && s.type == type) ++n;
    }
    return n;
}

void EventDispatcher::Clear() {
    subscriptions_.clear();
    pending_add_.clear();
    dispatch_depth_ = 0;
}

void EventDispatcher::SweepRemoved() {
    subscriptions_.erase(
        std::remove_if(subscriptions_.begin(), subscriptions_.end(),
                       [](const Subscription& s) { return s.removed; }),
        subscriptions_.end());
    pending_add_.erase(
        std::remove_if(pending_add_.begin(), pending_add_.end(),
                       [](const Subscription& s) { return s.removed; }),
        pending_add_.end());
}

} // namespace CustomQuestCommission
