#include "CustomQuestCommission/ProgressTracker.hpp"
#include "CustomQuestCommission/ProgressionReward.hpp"

namespace CustomQuestCommission {

ProgressTracker::ProgressTracker(QuestRegistry& quest_registry,
                                 QuestLifecycle& quest_lifecycle,
                                 CommissionRegistry& commission_registry,
                                 CommissionLifecycle& commission_lifecycle,
                                 EventDispatcher& events,
                                 ProgressionManager& progression,
                                 RewardManager& rewards)
    : quest_registry_(quest_registry),
      quest_lifecycle_(quest_lifecycle),
      commission_registry_(commission_registry),
      commission_lifecycle_(commission_lifecycle),
      events_(events),
      progression_(progression),
      rewards_(rewards) {}

void ProgressTracker::AttachEventListeners() {
    DetachEventListeners();
    auto s1 = events_.Subscribe(
        EventType::OnQuestCompleted,
        [this](const EventData& ev) { OnQuestCompleted(ev); },
        "cqc.tracker.quest_completed");
    if (s1.ok()) subscriptions_.push_back(s1.value);

    auto s2 = events_.Subscribe(
        EventType::OnQuestFailed,
        [this](const EventData& ev) { OnQuestFailed(ev); },
        "cqc.tracker.quest_failed");
    if (s2.ok()) subscriptions_.push_back(s2.value);

    auto s3 = events_.Subscribe(
        EventType::OnQuestObjectiveUpdated,
        [this](const EventData& ev) { OnQuestObjectiveUpdated(ev); },
        "cqc.tracker.quest_objective");
    if (s3.ok()) subscriptions_.push_back(s3.value);

    auto s4 = events_.Subscribe(
        EventType::OnCommissionRewarded,
        [this](const EventData& ev) { OnCommissionRewarded(ev); },
        "cqc.tracker.commission_rewarded");
    if (s4.ok()) subscriptions_.push_back(s4.value);
}

void ProgressTracker::DetachEventListeners() {
    for (SubscriptionId id : subscriptions_) {
        events_.Unsubscribe(id);
    }
    subscriptions_.clear();
}

ErrorCode ProgressTracker::ReportNonQuestObjective(const std::string& commission_id,
                                                   const std::string& objective_id,
                                                   uint32_t value,
                                                   bool is_absolute) {
    return commission_lifecycle_.AdvanceObjective(commission_id, objective_id, value, is_absolute);
}

void ProgressTracker::OnQuestCompleted(const EventData& ev) {
    const QuestDescriptor* qdesc = quest_registry_.GetQuest(ev.quest_id);
    if (!qdesc) return;

    const QuestRuntimeState* qst = quest_lifecycle_.GetState(ev.quest_id);
    const uint32_t settled_zenny =
        (qst && qst->current_reward_zenny > 0) ? qst->current_reward_zenny : qdesc->reward_definition.zenny;

    // 1. Record progression & settle quest reward
    progression_.RecordQuestCompleted(qdesc->quest_id);
    rewards_.GrantReward(qdesc->reward_definition, "quest", qdesc->quest_id, qdesc->provider_id,
                         settled_zenny, true);

    // 2. Advance every linked Commission (supports 1:1, 1:N, N:1)
    auto linked = commission_registry_.FindByLinkedQuest(qdesc->quest_id);
    for (const auto& cdesc : linked) {
        const CommissionRuntimeState* cst = commission_lifecycle_.GetState(cdesc.commission_id);
        if (!cst) continue;
        if (cst->state == CommissionState::Accepted || cst->state == CommissionState::InProgress) {
            commission_lifecycle_.MarkLinkedQuestCompleted(cdesc.commission_id, qdesc->quest_id);
        }
    }

    // 3. Re-evaluate unlocks across quests and commissions
    progression_.RefreshAllUnlocks();
}

void ProgressTracker::OnQuestFailed(const EventData& ev) {
    // Do not auto-fail commissions on a single quest retry; emit progress note if needed.
    (void)ev;
}

void ProgressTracker::OnQuestObjectiveUpdated(const EventData& ev) {
    auto linked = commission_registry_.FindByLinkedQuest(ev.quest_id);
    for (const auto& cdesc : linked) {
        const CommissionRuntimeState* cst = commission_lifecycle_.GetState(cdesc.commission_id);
        if (!cst) continue;
        if (cst->state != CommissionState::Accepted && cst->state != CommissionState::InProgress) {
            continue;
        }
        // Propagate matching objective IDs if present on the commission.
        for (const auto& cobj : cdesc.objective_definitions) {
            if (cobj.objective_id == ev.objective_id) {
                commission_lifecycle_.AdvanceObjective(cdesc.commission_id, cobj.objective_id,
                                                       ev.progress_current, true);
            }
        }
    }
}

void ProgressTracker::OnCommissionRewarded(const EventData& ev) {
    const CommissionDescriptor* cdesc = commission_registry_.GetCommission(ev.commission_id);
    if (!cdesc) return;

    // 1. Record progression & settle commission report reward
    progression_.RecordCommissionRewarded(cdesc->commission_id);
    rewards_.GrantReward(cdesc->reward_definition, "commission", cdesc->commission_id, cdesc->provider_id);

    // 2. Apply downstream unlocks (next-stage commissions, quests, facilities)
    for (const auto& flag : cdesc->reward_definition.unlock_flags) {
        progression_.SetFlag(flag);
    }
    for (const auto& fid : cdesc->unlocks_facility_ids) {
        progression_.UnlockFacility(fid);
    }
    for (const auto& qid : cdesc->unlocks_quest_ids) {
        progression_.UnlockUrgentQuest(qid);
        quest_lifecycle_.SetUnlocked(qid, true, "unlocked_by_commission:" + cdesc->commission_id);
    }
    for (const auto& cid : cdesc->unlocks_commission_ids) {
        commission_lifecycle_.UnlockCommission(cid, "unlocked_by_commission:" + cdesc->commission_id);
    }

    // 3. Re-evaluate all prerequisites
    progression_.RefreshAllUnlocks();
}

} // namespace CustomQuestCommission
