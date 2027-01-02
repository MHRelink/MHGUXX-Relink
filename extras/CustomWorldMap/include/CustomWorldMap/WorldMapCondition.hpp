#pragma once

#include "CustomQuestCommission/CApi.h"
#include "CustomWorldMap/DestinationTypes.hpp"
#include "CustomWorldMap/Types.hpp"

#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace CustomWorldMap {

struct ConditionContext {
    RuntimeProgressionSnapshot snapshot{};
    const CqcApiV1* cqc_api = nullptr;
    const std::unordered_set<std::string>* visited_villages = nullptr;
    const std::unordered_set<std::string>* triggered_story_events = nullptr;
};

struct ConditionEvalResult {
    bool satisfied = true;
    std::vector<std::string> unmet_reasons;

    std::string FirstReason() const {
        return unmet_reasons.empty() ? std::string{} : unmet_reasons.front();
    }
};

using CustomConditionPredicate = std::function<bool(const ConditionContext&)>;

class WorldMapConditionEvaluator {
public:
    ErrorCode RegisterCustomCondition(const std::string& provider_id,
                                      const std::string& condition_id,
                                      CustomConditionPredicate predicate);
    ErrorCode UnregisterCustomCondition(const std::string& provider_id,
                                        const std::string& condition_id);
    size_t RemoveProviderConditions(const std::string& provider_id);
    bool HasCustomCondition(const std::string& condition_id) const;

    void MarkVillageVisited(const std::string& village_or_destination_id);
    bool HasVisitedVillage(const std::string& village_or_destination_id) const;
    const std::unordered_set<std::string>& VisitedVillages() const noexcept { return visited_villages_; }

    void TriggerStoryEvent(const std::string& event_id);
    void ClearStoryEvent(const std::string& event_id);
    bool HasStoryEvent(const std::string& event_id) const;
    const std::unordered_set<std::string>& TriggeredStoryEvents() const noexcept { return story_events_; }

    ConditionEvalResult Evaluate(const ConditionGroup& group, const ConditionContext& ctx) const;
    ConditionEvalResult EvaluateSingle(const ConditionDescriptor& cond, const ConditionContext& ctx) const;

    void Clear();

private:
    struct CustomEntry {
        std::string provider_id;
        CustomConditionPredicate predicate;
    };

    std::unordered_map<std::string, CustomEntry> custom_conditions_;
    std::unordered_set<std::string> visited_villages_;
    std::unordered_set<std::string> story_events_;
};

} // namespace CustomWorldMap
