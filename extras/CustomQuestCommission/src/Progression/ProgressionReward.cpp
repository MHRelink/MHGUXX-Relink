#include "CustomQuestCommission/ProgressionReward.hpp"

namespace CustomQuestCommission {

ProgressionManager::ProgressionManager(QuestRegistry& quest_registry,
                                       QuestLifecycle& quest_lifecycle,
                                       CommissionRegistry& commission_registry,
                                       CommissionLifecycle& commission_lifecycle)
    : quest_registry_(quest_registry),
      quest_lifecycle_(quest_lifecycle),
      commission_registry_(commission_registry),
      commission_lifecycle_(commission_lifecycle) {}

void ProgressionManager::SetHunterRank(uint16_t hr) {
    state_.hunter_rank = hr;
}

void ProgressionManager::SetFlag(const std::string& flag) {
    if (!flag.empty()) state_.flags.insert(flag);
}

bool ProgressionManager::HasFlag(const std::string& flag) const noexcept {
    return state_.flags.find(flag) != state_.flags.end();
}

void ProgressionManager::UnlockStarTier(QuestCategory category, uint8_t star_level) {
    const uint32_t key = static_cast<uint32_t>(category);
    auto& cur = state_.unlocked_star_tiers[key];
    if (star_level > cur) cur = star_level;
}

uint8_t ProgressionManager::GetUnlockedStarTier(QuestCategory category) const noexcept {
    auto it = state_.unlocked_star_tiers.find(static_cast<uint32_t>(category));
    return it == state_.unlocked_star_tiers.end() ? 0 : it->second;
}

void ProgressionManager::UnlockUrgentQuest(const std::string& quest_id) {
    if (!quest_id.empty()) state_.unlocked_urgent_quests.insert(quest_id);
}

bool ProgressionManager::IsUrgentQuestUnlocked(const std::string& quest_id) const noexcept {
    return state_.unlocked_urgent_quests.find(quest_id) != state_.unlocked_urgent_quests.end();
}

void ProgressionManager::UnlockFacility(const std::string& facility_id) {
    if (!facility_id.empty()) state_.unlocked_facilities.insert(facility_id);
}

bool ProgressionManager::IsFacilityUnlocked(const std::string& facility_id) const noexcept {
    return state_.unlocked_facilities.find(facility_id) != state_.unlocked_facilities.end();
}

void ProgressionManager::RecordQuestCompleted(const std::string& quest_id) {
    state_.quest_completions[quest_id] += 1;
}

void ProgressionManager::RecordCommissionRewarded(const std::string& commission_id) {
    state_.commission_completions[commission_id] += 1;
}

bool ProgressionManager::EvaluateQuestUnlocked(const QuestDescriptor& desc) const {
    const auto& uc = desc.unlock_conditions;
    if (uc.always_unlocked) return true;
    if (IsUrgentQuestUnlocked(desc.quest_id)) return true;

    if (uc.min_hunter_rank > 0 && state_.hunter_rank < uc.min_hunter_rank) {
        return false;
    }
    if (uc.required_star_level > 0 &&
        GetUnlockedStarTier(uc.required_star_category) < uc.required_star_level) {
        return false;
    }
    for (const auto& qid : uc.prerequisite_quest_ids) {
        auto it = state_.quest_completions.find(qid);
        if (it == state_.quest_completions.end() || it->second == 0) return false;
    }
    for (const auto& cid : uc.prerequisite_commission_ids) {
        auto it = state_.commission_completions.find(cid);
        if (it == state_.commission_completions.end() || it->second == 0) return false;
    }
    for (const auto& flag : uc.required_flags) {
        if (!HasFlag(flag)) return false;
    }
    if (uc.is_urgent && !IsUrgentQuestUnlocked(desc.quest_id)) {
        // Urgent quests still unlock if all explicit prerequisites are satisfied and non-empty.
        const bool has_prereq = !uc.prerequisite_quest_ids.empty() ||
                                !uc.prerequisite_commission_ids.empty() ||
                                !uc.required_flags.empty() ||
                                uc.required_star_level > 0;
        if (!has_prereq) return false;
    }
    return !uc.prerequisite_quest_ids.empty() ||
           !uc.prerequisite_commission_ids.empty() ||
           !uc.required_flags.empty() ||
           uc.required_star_level > 0 ||
           uc.min_hunter_rank > 0;
}

bool ProgressionManager::EvaluateCommissionAvailable(const CommissionDescriptor& desc) const {
    const auto& ac = desc.acceptance_conditions;
    if (ac.always_available) return true;
    if (ac.min_hunter_rank > 0 && state_.hunter_rank < ac.min_hunter_rank) {
        return false;
    }
    if (!ac.required_village_key.empty() && !state_.current_village_key.empty() &&
        state_.current_village_key != ac.required_village_key) {
        return false;
    }
    for (const auto& qid : ac.required_quest_ids) {
        auto it = state_.quest_completions.find(qid);
        if (it == state_.quest_completions.end() || it->second == 0) return false;
    }
    for (const auto& cid : ac.required_commission_ids) {
        auto it = state_.commission_completions.find(cid);
        if (it == state_.commission_completions.end() || it->second == 0) return false;
    }
    for (const auto& cid : desc.prerequisite_commission_ids) {
        auto it = state_.commission_completions.find(cid);
        if (it == state_.commission_completions.end() || it->second == 0) return false;
    }
    for (const auto& flag : ac.required_flags) {
        if (!HasFlag(flag)) return false;
    }
    return true;
}

void ProgressionManager::RefreshAllUnlocks() {
    auto all_quests = quest_registry_.ListAll();
    for (const auto& q : all_quests) {
        const QuestRuntimeState* st = quest_lifecycle_.GetState(q.quest_id);
        if (!st) continue;
        if (EvaluateQuestUnlocked(q) && !st->unlocked) {
            quest_lifecycle_.SetUnlocked(q.quest_id, true, "progression_satisfied");
        }
    }

    auto all_commissions = commission_registry_.ListAll();
    for (const auto& c : all_commissions) {
        const CommissionRuntimeState* st = commission_lifecycle_.GetState(c.commission_id);
        if (!st || st->state != CommissionState::Locked) continue;
        if (EvaluateCommissionAvailable(c)) {
            commission_lifecycle_.UnlockCommission(c.commission_id, "progression_satisfied");
        }
    }
}

void ProgressionManager::Clear() {
    state_ = ProgressionState{};
}

// -----------------------------------------------------------------------------
// RewardManager
// -----------------------------------------------------------------------------

RewardManager::RewardManager(ProgressionManager& progression, EventDispatcher& events)
    : progression_(progression), events_(events) {}

bool RewardManager::IsOneTimeClaimed(const std::string& reward_id) const noexcept {
    if (reward_id.empty()) return false;
    const auto& set = progression_.State().claimed_one_time_rewards;
    return set.find(reward_id) != set.end();
}

ErrorCode RewardManager::GrantReward(const RewardDefinition& def,
                                     const std::string& source_kind,
                                     const std::string& source_id,
                                     const std::string& provider_id,
                                     uint32_t override_zenny,
                                     bool use_override_zenny) {
    const std::string effective_id =
        def.reward_id.empty() ? (source_kind + ":" + source_id) : def.reward_id;

    if (def.one_time && IsOneTimeClaimed(effective_id)) {
        return ErrorCode::Ok; // Idempotent skip for already-claimed one-time reward.
    }

    RewardGrantRecord rec;
    rec.reward_id = effective_id;
    rec.source_kind = source_kind;
    rec.source_id = source_id;
    rec.zenny = use_override_zenny ? override_zenny : def.zenny;
    rec.hr_points = def.hr_points;
    rec.wycademy_points = def.wycademy_points;
    rec.one_time = def.one_time;
    rec.items = def.items;
    rec.unlock_flags = def.unlock_flags;

    if (handler_) {
        const ErrorCode rc = handler_->DeliverReward(rec);
        if (rc != ErrorCode::Ok) {
            return rc;
        }
    }

    if (def.one_time) {
        progression_.StateMutable().claimed_one_time_rewards.insert(effective_id);
    }
    for (const auto& flag : def.unlock_flags) {
        progression_.SetFlag(flag);
    }
    history_.push_back(rec);

    EventData ev;
    ev.type = EventType::OnRewardGranted;
    ev.provider_id = provider_id;
    if (source_kind == "quest") ev.quest_id = source_id;
    if (source_kind == "commission") ev.commission_id = source_id;
    ev.reason = effective_id;
    ev.payload["zenny"] = std::to_string(rec.zenny);
    ev.payload["hr_points"] = std::to_string(rec.hr_points);
    ev.payload["item_count"] = std::to_string(rec.items.size());
    ev.payload["one_time"] = rec.one_time ? "true" : "false";
    events_.Dispatch(ev);
    return ErrorCode::Ok;
}

void RewardManager::Clear() {
    history_.clear();
}

} // namespace CustomQuestCommission
