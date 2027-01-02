#pragma once

#include "CustomQuestCommission/CommissionLifecycle.hpp"
#include "CustomQuestCommission/CommissionRegistry.hpp"
#include "CustomQuestCommission/EventDispatcher.hpp"
#include "CustomQuestCommission/QuestLifecycle.hpp"
#include "CustomQuestCommission/QuestRegistry.hpp"

#include <string>
#include <vector>

namespace CustomQuestCommission {

class ProgressionManager;
class RewardManager;

// Bridges Quest execution events to Commission progress tracking.
// Supports 1:1, 1:N, N:1, and 1:0 (non-quest) commission mappings.
class ProgressTracker {
public:
    ProgressTracker(QuestRegistry& quest_registry,
                    QuestLifecycle& quest_lifecycle,
                    CommissionRegistry& commission_registry,
                    CommissionLifecycle& commission_lifecycle,
                    EventDispatcher& events,
                    ProgressionManager& progression,
                    RewardManager& rewards);

    void AttachEventListeners();
    void DetachEventListeners();

    // Explicit non-quest progress reporting (gather/delivery/investigation/facility/story).
    ErrorCode ReportNonQuestObjective(const std::string& commission_id,
                                      const std::string& objective_id,
                                      uint32_t value,
                                      bool is_absolute = false);

private:
    void OnQuestCompleted(const EventData& ev);
    void OnQuestFailed(const EventData& ev);
    void OnQuestObjectiveUpdated(const EventData& ev);
    void OnCommissionRewarded(const EventData& ev);

    QuestRegistry& quest_registry_;
    QuestLifecycle& quest_lifecycle_;
    CommissionRegistry& commission_registry_;
    CommissionLifecycle& commission_lifecycle_;
    EventDispatcher& events_;
    ProgressionManager& progression_;
    RewardManager& rewards_;
    std::vector<SubscriptionId> subscriptions_;
};

} // namespace CustomQuestCommission
