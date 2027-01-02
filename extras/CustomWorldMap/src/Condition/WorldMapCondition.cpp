#include "CustomWorldMap/WorldMapCondition.hpp"

namespace CustomWorldMap {

ErrorCode WorldMapConditionEvaluator::RegisterCustomCondition(const std::string& provider_id,
                                                              const std::string& condition_id,
                                                              CustomConditionPredicate predicate) {
    if (!IsValidIdentifier(provider_id) || condition_id.empty() || !predicate) {
        return ErrorCode::InvalidArgument;
    }
    auto it = custom_conditions_.find(condition_id);
    if (it != custom_conditions_.end() && it->second.provider_id != provider_id) {
        return ErrorCode::PermissionDenied;
    }
    custom_conditions_[condition_id] = CustomEntry{provider_id, std::move(predicate)};
    return ErrorCode::Ok;
}

ErrorCode WorldMapConditionEvaluator::UnregisterCustomCondition(const std::string& provider_id,
                                                                const std::string& condition_id) {
    auto it = custom_conditions_.find(condition_id);
    if (it == custom_conditions_.end()) {
        return ErrorCode::NotFound;
    }
    if (!provider_id.empty() && it->second.provider_id != provider_id) {
        return ErrorCode::PermissionDenied;
    }
    custom_conditions_.erase(it);
    return ErrorCode::Ok;
}

size_t WorldMapConditionEvaluator::RemoveProviderConditions(const std::string& provider_id) {
    size_t removed = 0;
    for (auto it = custom_conditions_.begin(); it != custom_conditions_.end();) {
        if (it->second.provider_id == provider_id) {
            it = custom_conditions_.erase(it);
            ++removed;
        } else {
            ++it;
        }
    }
    return removed;
}

bool WorldMapConditionEvaluator::HasCustomCondition(const std::string& condition_id) const {
    return custom_conditions_.find(condition_id) != custom_conditions_.end();
}

void WorldMapConditionEvaluator::MarkVillageVisited(const std::string& village_or_destination_id) {
    if (!village_or_destination_id.empty()) {
        visited_villages_.insert(village_or_destination_id);
    }
}

bool WorldMapConditionEvaluator::HasVisitedVillage(const std::string& village_or_destination_id) const {
    return visited_villages_.find(village_or_destination_id) != visited_villages_.end();
}

void WorldMapConditionEvaluator::TriggerStoryEvent(const std::string& event_id) {
    if (!event_id.empty()) {
        story_events_.insert(event_id);
    }
}

void WorldMapConditionEvaluator::ClearStoryEvent(const std::string& event_id) {
    story_events_.erase(event_id);
}

bool WorldMapConditionEvaluator::HasStoryEvent(const std::string& event_id) const {
    return story_events_.find(event_id) != story_events_.end();
}

ConditionEvalResult WorldMapConditionEvaluator::EvaluateSingle(const ConditionDescriptor& cond,
                                                               const ConditionContext& ctx) const {
    bool raw_met = false;
    std::string reason;

    switch (cond.type) {
        case WorldMapConditionType::QuestCompleted: {
            // QuestState::Completed == 6 in CustomQuestCommission
            if (ctx.cqc_api && ctx.cqc_api->get_quest_state && !cond.target_id.empty()) {
                raw_met = (ctx.cqc_api->get_quest_state(cond.target_id.c_str()) == 6);
            }
            if (!raw_met) {
                reason = cond.description.empty()
                             ? ("Complete quest: " + cond.target_id)
                             : cond.description;
            }
            break;
        }
        case WorldMapConditionType::CommissionCompleted: {
            // CommissionState::Rewarded == 5 in CustomQuestCommission
            if (ctx.cqc_api && ctx.cqc_api->get_commission_state && !cond.target_id.empty()) {
                raw_met = (ctx.cqc_api->get_commission_state(cond.target_id.c_str()) == 5);
            }
            if (!raw_met) {
                reason = cond.description.empty()
                             ? ("Complete commission: " + cond.target_id)
                             : cond.description;
            }
            break;
        }
        case WorldMapConditionType::VillageVisited: {
            if (ctx.visited_villages) {
                raw_met = ctx.visited_villages->find(cond.target_id) != ctx.visited_villages->end();
            } else {
                raw_met = HasVisitedVillage(cond.target_id);
            }
            if (!raw_met) {
                reason = cond.description.empty()
                             ? ("Visit village: " + cond.target_id)
                             : cond.description;
            }
            break;
        }
        case WorldMapConditionType::RankReached: {
            uint32_t current = ctx.snapshot.hunter_rank;
            const char* label = "HR";
            if (cond.rank_kind == RankKind::VillageStars) {
                current = ctx.snapshot.village_stars;
                label = "Village Stars";
            } else if (cond.rank_kind == RankKind::GRank) {
                current = ctx.snapshot.g_rank;
                label = "G-Rank";
            }
            raw_met = current >= cond.min_value;
            if (!raw_met) {
                reason = cond.description.empty()
                             ? ("Reach " + std::string(label) + " " + std::to_string(cond.min_value))
                             : cond.description;
            }
            break;
        }
        case WorldMapConditionType::StoryEventTriggered: {
            if (ctx.triggered_story_events) {
                raw_met = ctx.triggered_story_events->find(cond.target_id) != ctx.triggered_story_events->end();
            } else {
                raw_met = HasStoryEvent(cond.target_id);
            }
            if (!raw_met) {
                reason = cond.description.empty()
                             ? ("Trigger story event: " + cond.target_id)
                             : cond.description;
            }
            break;
        }
        case WorldMapConditionType::CustomCondition: {
            auto it = custom_conditions_.find(cond.target_id);
            if (it != custom_conditions_.end() && it->second.predicate) {
                raw_met = it->second.predicate(ctx);
            }
            if (!raw_met) {
                reason = cond.description.empty()
                             ? ("Custom condition not met: " + cond.target_id)
                             : cond.description;
            }
            break;
        }
    }

    const bool final_met = cond.negate ? !raw_met : raw_met;
    ConditionEvalResult result;
    result.satisfied = final_met;
    if (!final_met) {
        if (cond.negate && !cond.description.empty()) {
            result.unmet_reasons.push_back(cond.description);
        } else if (cond.negate) {
            result.unmet_reasons.push_back("Condition must be false: " + cond.target_id);
        } else {
            result.unmet_reasons.push_back(std::move(reason));
        }
    }
    return result;
}

ConditionEvalResult WorldMapConditionEvaluator::Evaluate(const ConditionGroup& group,
                                                         const ConditionContext& ctx) const {
    ConditionEvalResult out;
    if (group.always_satisfied || group.IsEmpty()) {
        out.satisfied = true;
        return out;
    }

    const bool is_all = (group.logic_op == ConditionLogicOp::All);
    bool any_met = false;
    bool all_met = true;

    for (const auto& c : group.conditions) {
        auto r = EvaluateSingle(c, ctx);
        if (r.satisfied) {
            any_met = true;
        } else {
            all_met = false;
            out.unmet_reasons.insert(out.unmet_reasons.end(),
                                     r.unmet_reasons.begin(),
                                     r.unmet_reasons.end());
        }
    }

    for (const auto& child : group.child_groups) {
        auto r = Evaluate(child, ctx);
        if (r.satisfied) {
            any_met = true;
        } else {
            all_met = false;
            out.unmet_reasons.insert(out.unmet_reasons.end(),
                                     r.unmet_reasons.begin(),
                                     r.unmet_reasons.end());
        }
    }

    out.satisfied = is_all ? all_met : any_met;
    if (out.satisfied) {
        out.unmet_reasons.clear();
    }
    return out;
}

void WorldMapConditionEvaluator::Clear() {
    custom_conditions_.clear();
    visited_villages_.clear();
    story_events_.clear();
}

} // namespace CustomWorldMap
