#pragma once

#include "CustomWorldMap/Types.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace CustomWorldMap {

enum class WorldMapEventType : uint32_t {
    DestinationRegistered = 0,
    DestinationUnregistered = 1,
    DestinationUpdated = 2,
    DestinationUnlockChanged = 3,
    TravelStateChanged = 4,
    TravelCompleted = 5,
    TravelFailed = 6,
    TravelRecovered = 7
};

struct WorldMapEvent {
    WorldMapEventType type = WorldMapEventType::DestinationRegistered;
    std::string destination_id;
    std::string provider_id;
    std::string spawn_point_id;
    uint64_t request_id = 0;
    TravelState previous_state = TravelState::Idle;
    TravelState current_state = TravelState::Idle;
    ErrorCode error_code = ErrorCode::Ok;
    bool unlocked = false;
    std::string message;
};

using EventCallback = std::function<void(const WorldMapEvent&)>;

class EventDispatcher {
public:
    EventDispatcher();

    void BindGameThread();
    bool IsOnGameThread() const noexcept;

    uint64_t Subscribe(WorldMapEventType type,
                       EventCallback callback,
                       const std::string& tag = {},
                       std::weak_ptr<void> guard = {});
    bool Unsubscribe(uint64_t subscription_id);
    void UnsubscribeByTag(const std::string& tag);

    ErrorCode Emit(const WorldMapEvent& event);
    void Clear();

private:
    struct Subscription {
        uint64_t id = 0;
        WorldMapEventType type = WorldMapEventType::DestinationRegistered;
        std::string tag;
        EventCallback callback;
        std::weak_ptr<void> guard;
        bool has_guard = false;
        bool removed = false;
    };

    void FlushPending();

    std::thread::id game_thread_id_;
    uint64_t next_id_ = 1;
    int dispatch_depth_ = 0;
    std::vector<Subscription> subs_;
    std::vector<Subscription> pending_add_;
};

} // namespace CustomWorldMap
