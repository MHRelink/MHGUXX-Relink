#include "CustomWorldMap/EventDispatcher.hpp"

#include <algorithm>

namespace CustomWorldMap {

EventDispatcher::EventDispatcher() : game_thread_id_(std::this_thread::get_id()) {}

void EventDispatcher::BindGameThread() {
    game_thread_id_ = std::this_thread::get_id();
}

bool EventDispatcher::IsOnGameThread() const noexcept {
    return std::this_thread::get_id() == game_thread_id_;
}

uint64_t EventDispatcher::Subscribe(WorldMapEventType type,
                                    EventCallback callback,
                                    const std::string& tag,
                                    std::weak_ptr<void> guard) {
    if (!callback) return 0;
    if (!tag.empty()) {
        UnsubscribeByTag(tag);
    }
    Subscription sub;
    sub.id = next_id_++;
    sub.type = type;
    sub.tag = tag;
    sub.callback = std::move(callback);
    sub.has_guard = !guard.expired();
    sub.guard = std::move(guard);

    if (dispatch_depth_ > 0) {
        pending_add_.push_back(std::move(sub));
        return pending_add_.back().id;
    }
    subs_.push_back(std::move(sub));
    return subs_.back().id;
}

bool EventDispatcher::Unsubscribe(uint64_t subscription_id) {
    bool found = false;
    for (auto& s : subs_) {
        if (s.id == subscription_id && !s.removed) {
            s.removed = true;
            found = true;
        }
    }
    for (auto& s : pending_add_) {
        if (s.id == subscription_id && !s.removed) {
            s.removed = true;
            found = true;
        }
    }
    if (dispatch_depth_ == 0) {
        FlushPending();
    }
    return found;
}

void EventDispatcher::UnsubscribeByTag(const std::string& tag) {
    if (tag.empty()) return;
    for (auto& s : subs_) {
        if (s.tag == tag) s.removed = true;
    }
    for (auto& s : pending_add_) {
        if (s.tag == tag) s.removed = true;
    }
    if (dispatch_depth_ == 0) {
        FlushPending();
    }
}

ErrorCode EventDispatcher::Emit(const WorldMapEvent& event) {
    if (!IsOnGameThread()) {
        return ErrorCode::WrongThread;
    }
    ++dispatch_depth_;
    const size_t count = subs_.size();
    for (size_t i = 0; i < count; ++i) {
        auto& s = subs_[i];
        if (s.removed || s.type != event.type) continue;
        if (s.has_guard) {
            auto pinned = s.guard.lock();
            if (!pinned) {
                s.removed = true;
                continue;
            }
        }
        s.callback(event);
    }
    --dispatch_depth_;
    if (dispatch_depth_ == 0) {
        FlushPending();
    }
    return ErrorCode::Ok;
}

void EventDispatcher::FlushPending() {
    subs_.erase(
        std::remove_if(subs_.begin(), subs_.end(),
                       [](const Subscription& s) { return s.removed; }),
        subs_.end());
    for (auto& s : pending_add_) {
        if (!s.removed) {
            subs_.push_back(std::move(s));
        }
    }
    pending_add_.clear();
}

void EventDispatcher::Clear() {
    subs_.clear();
    pending_add_.clear();
    dispatch_depth_ = 0;
}

} // namespace CustomWorldMap
