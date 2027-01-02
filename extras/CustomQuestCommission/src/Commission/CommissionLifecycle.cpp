#include "CustomQuestCommission/CommissionLifecycle.hpp"

#include <algorithm>

namespace CustomQuestCommission {

CommissionLifecycle::CommissionLifecycle(CommissionRegistry& registry, EventDispatcher& events)
    : registry_(registry), events_(events) {}

bool CommissionLifecycle::IsValidTransition(CommissionState from, CommissionState to) noexcept {
    if (from == to) return false; // A repeated command must not replay side effects.
    switch (from) {
        case CommissionState::Locked:
            return to == CommissionState::Available;
        case CommissionState::Available:
        case CommissionState::Repeatable:
            return to == CommissionState::Accepted || to == CommissionState::Expired;
        case CommissionState::Accepted:
            return to == CommissionState::InProgress || to == CommissionState::ReadyToReport ||
                   to == CommissionState::Failed || to == CommissionState::Cancelled ||
                   to == CommissionState::Expired;
        case CommissionState::InProgress:
            return to == CommissionState::ReadyToReport || to == CommissionState::Failed ||
                   to == CommissionState::Cancelled || to == CommissionState::Expired;
        case CommissionState::ReadyToReport:
            return to == CommissionState::Rewarded || to == CommissionState::Failed ||
                   to == CommissionState::Cancelled || to == CommissionState::Expired;
        case CommissionState::Rewarded:
            return to == CommissionState::Repeatable;
        case CommissionState::Failed:
        case CommissionState::Cancelled:
            return to == CommissionState::Available || to == CommissionState::Repeatable;
        case CommissionState::Expired:
            return to == CommissionState::Repeatable;
    }
    return false;
}

void CommissionLifecycle::InitObjectives(const CommissionDescriptor& desc, CommissionRuntimeState& state) {
    state.objective_progress.clear();
    state.objective_progress.reserve(desc.objective_definitions.size());
    for (const auto& obj : desc.objective_definitions) {
        CommissionObjectiveProgress p;
        p.objective_id = obj.objective_id;
        p.current = 0;
        p.required = obj.required_count == 0 ? 1u : obj.required_count;
        p.completed = false;
        state.objective_progress.push_back(std::move(p));
    }
    state.completed_linked_quest_ids.clear();
    state.elapsed_seconds = 0;
    state.last_reason.clear();
}

void CommissionLifecycle::EmitStoryEvents(const CommissionDescriptor& desc, StoryTriggerPhase phase) {
    for (const auto& ref : desc.story_event_references) {
        if (ref.phase != phase || ref.event_id.empty()) continue;
        EventData ev;
        ev.type = EventType::OnStoryEventTriggered;
        ev.provider_id = desc.provider_id;
        ev.commission_id = desc.commission_id;
        ev.npc_id = desc.issuer_npc_id;
        ev.story_event_id = ref.event_id;
        ev.payload = ref.parameters;
        events_.Dispatch(ev);
    }
}

void CommissionLifecycle::EmitCommissionEvent(EventType type,
                                              const CommissionDescriptor& desc,
                                              CommissionState prev,
                                              CommissionState curr,
                                              const std::string& reason,
                                              const std::string& objective_id,
                                              uint32_t progress_cur,
                                              uint32_t progress_req) {
    EventData ev;
    ev.type = type;
    ev.provider_id = desc.provider_id;
    ev.commission_id = desc.commission_id;
    ev.npc_id = desc.issuer_npc_id;
    ev.previous_commission_state = prev;
    ev.current_commission_state = curr;
    ev.reason = reason;
    ev.objective_id = objective_id;
    ev.progress_current = progress_cur;
    ev.progress_target = progress_req;
    events_.Dispatch(ev);
}

ErrorCode CommissionLifecycle::TrackCommission(const std::string& commission_id) {
    const CommissionDescriptor* desc = registry_.GetCommission(commission_id);
    if (!desc) return ErrorCode::NotFound;
    if (states_.find(commission_id) != states_.end()) return ErrorCode::AlreadyExists;

    CommissionRuntimeState st;
    st.commission_id = commission_id;
    st.state = CommissionState::Locked;
    InitObjectives(*desc, st);
    states_.emplace(commission_id, std::move(st));
    EmitCommissionEvent(EventType::OnCommissionRegistered, *desc, CommissionState::Locked, CommissionState::Locked);
    return ErrorCode::Ok;
}

ErrorCode CommissionLifecycle::UntrackCommission(const std::string& commission_id) {
    auto it = states_.find(commission_id);
    if (it == states_.end()) return ErrorCode::NotFound;
    elapsed_accum_.erase(commission_id);
    states_.erase(it);
    return ErrorCode::Ok;
}

ErrorCode CommissionLifecycle::UnlockCommission(const std::string& commission_id, const std::string& reason) {
    const CommissionDescriptor* desc = registry_.GetCommission(commission_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(commission_id);
    if (it == states_.end()) return ErrorCode::NotFound;
    if (it->second.state != CommissionState::Locked) return ErrorCode::Ok;

    it->second.state = CommissionState::Available;
    EmitCommissionEvent(EventType::OnCommissionUnlocked, *desc, CommissionState::Locked, CommissionState::Available, reason);
    EmitStoryEvents(*desc, StoryTriggerPhase::OnUnlocked);
    return ErrorCode::Ok;
}

ErrorCode CommissionLifecycle::AcceptCommission(const std::string& commission_id, const std::string& issuer_npc_id) {
    const CommissionDescriptor* desc = registry_.GetCommission(commission_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(commission_id);
    if (it == states_.end()) return ErrorCode::NotFound;

    if (!issuer_npc_id.empty() && desc->issuer_npc_id != issuer_npc_id) {
        return ErrorCode::IssuerMismatch;
    }
    if (it->second.state == CommissionState::Locked) {
        return ErrorCode::CommissionLocked;
    }
    if (it->second.state == CommissionState::Expired) {
        return ErrorCode::CommissionExpired;
    }
    if (it->second.state == CommissionState::Rewarded) {
        return ErrorCode::RepeatLimitReached;
    }
    if (!IsValidTransition(it->second.state, CommissionState::Accepted)) {
        return ErrorCode::InvalidTransition;
    }

    const CommissionState prev = it->second.state;
    it->second.state = CommissionState::Accepted;
    it->second.accepted_count += 1;
    InitObjectives(*desc, it->second);
    elapsed_accum_[commission_id] = 0.0;
    EmitCommissionEvent(EventType::OnCommissionAccepted, *desc, prev, CommissionState::Accepted);
    EmitStoryEvents(*desc, StoryTriggerPhase::OnAccepted);
    return ErrorCode::Ok;
}

void CommissionLifecycle::CheckReadyToReport(const CommissionDescriptor& desc, CommissionRuntimeState& state) {
    if (state.state != CommissionState::Accepted && state.state != CommissionState::InProgress) {
        return;
    }
    bool objectives_ok = true;
    if (desc.completion_conditions.require_all_objectives && !state.objective_progress.empty()) {
        for (const auto& obj : state.objective_progress) {
            if (!obj.completed) {
                objectives_ok = false;
                break;
            }
        }
    }
    bool quests_ok = true;
    if (!desc.linked_quest_ids.empty()) {
        const uint32_t needed =
            desc.completion_conditions.required_linked_quest_count > 0
                ? desc.completion_conditions.required_linked_quest_count
                : (desc.completion_conditions.require_all_linked_quests
                       ? static_cast<uint32_t>(desc.linked_quest_ids.size())
                       : 1u);
        if (state.completed_linked_quest_ids.size() < needed) {
            quests_ok = false;
        }
    }
    if (objectives_ok && quests_ok) {
        const CommissionState prev = state.state;
        state.state = CommissionState::ReadyToReport;
        EmitCommissionEvent(EventType::OnCommissionReadyToReport, desc, prev, CommissionState::ReadyToReport);
        EmitStoryEvents(desc, StoryTriggerPhase::OnReadyToReport);
    }
}

ErrorCode CommissionLifecycle::AdvanceObjective(const std::string& commission_id,
                                                const std::string& objective_id,
                                                uint32_t delta_or_value,
                                                bool is_absolute) {
    const CommissionDescriptor* desc = registry_.GetCommission(commission_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(commission_id);
    if (it == states_.end()) return ErrorCode::NotFound;
    if (it->second.state != CommissionState::Accepted && it->second.state != CommissionState::InProgress) {
        return ErrorCode::InvalidState;
    }

    CommissionObjectiveProgress* target = nullptr;
    for (auto& obj : it->second.objective_progress) {
        if (obj.objective_id == objective_id) {
            target = &obj;
            break;
        }
    }
    if (!target) return ErrorCode::NotFound;

    const CommissionState prev = it->second.state;
    if (it->second.state == CommissionState::Accepted) {
        it->second.state = CommissionState::InProgress;
    }
    target->current = is_absolute ? delta_or_value : (target->current + delta_or_value);
    if (target->current >= target->required) {
        target->completed = true;
    }
    EmitCommissionEvent(EventType::OnCommissionProgressUpdated, *desc, prev, it->second.state, {},
                        objective_id, target->current, target->required);
    CheckReadyToReport(*desc, it->second);
    return ErrorCode::Ok;
}

ErrorCode CommissionLifecycle::MarkLinkedQuestCompleted(const std::string& commission_id,
                                                        const std::string& quest_id) {
    const CommissionDescriptor* desc = registry_.GetCommission(commission_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(commission_id);
    if (it == states_.end()) return ErrorCode::NotFound;
    if (it->second.state != CommissionState::Accepted && it->second.state != CommissionState::InProgress) {
        return ErrorCode::InvalidState;
    }
    const auto& linked = desc->linked_quest_ids;
    if (std::find(linked.begin(), linked.end(), quest_id) == linked.end()) {
        return ErrorCode::InvalidArgument;
    }
    if (std::find(it->second.completed_linked_quest_ids.begin(),
                  it->second.completed_linked_quest_ids.end(),
                  quest_id) == it->second.completed_linked_quest_ids.end()) {
        it->second.completed_linked_quest_ids.push_back(quest_id);
    }

    const CommissionState prev = it->second.state;
    if (it->second.state == CommissionState::Accepted) {
        it->second.state = CommissionState::InProgress;
    }
    EmitCommissionEvent(EventType::OnCommissionProgressUpdated, *desc, prev, it->second.state,
                        "linked_quest_completed:" + quest_id, {},
                        static_cast<uint32_t>(it->second.completed_linked_quest_ids.size()),
                        static_cast<uint32_t>(linked.size()));
    CheckReadyToReport(*desc, it->second);
    return ErrorCode::Ok;
}

ErrorCode CommissionLifecycle::MarkReadyToReport(const std::string& commission_id, const std::string& reason) {
    const CommissionDescriptor* desc = registry_.GetCommission(commission_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(commission_id);
    if (it == states_.end()) return ErrorCode::NotFound;
    if (!IsValidTransition(it->second.state, CommissionState::ReadyToReport)) {
        return ErrorCode::InvalidTransition;
    }
    const CommissionState prev = it->second.state;
    it->second.state = CommissionState::ReadyToReport;
    EmitCommissionEvent(EventType::OnCommissionReadyToReport, *desc, prev, CommissionState::ReadyToReport, reason);
    EmitStoryEvents(*desc, StoryTriggerPhase::OnReadyToReport);
    return ErrorCode::Ok;
}

ErrorCode CommissionLifecycle::ReportAndClaimReward(const std::string& commission_id,
                                                    const std::string& issuer_npc_id) {
    const CommissionDescriptor* desc = registry_.GetCommission(commission_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(commission_id);
    if (it == states_.end()) return ErrorCode::NotFound;

    if (!issuer_npc_id.empty() && desc->issuer_npc_id != issuer_npc_id) {
        return ErrorCode::IssuerMismatch;
    }
    if (it->second.state != CommissionState::ReadyToReport) {
        return ErrorCode::InvalidTransition;
    }

    const CommissionState prev = it->second.state;
    it->second.state = CommissionState::Rewarded;
    it->second.completion_count += 1;
    EmitCommissionEvent(EventType::OnCommissionRewarded, *desc, prev, CommissionState::Rewarded);
    EmitStoryEvents(*desc, StoryTriggerPhase::OnRewarded);

    // Automatically transition repeatable commissions if policy permits.
    const auto& rp = desc->repeat_policy;
    const bool can_repeat =
        (rp.mode == RepeatMode::Unlimited) ||
        (rp.mode == RepeatMode::MaxCount && it->second.completion_count < rp.max_completions);
    if (can_repeat) {
        it->second.state = CommissionState::Repeatable;
        EmitCommissionEvent(EventType::OnCommissionResetRepeatable, *desc,
                            CommissionState::Rewarded, CommissionState::Repeatable);
    }
    return ErrorCode::Ok;
}

ErrorCode CommissionLifecycle::FailCommission(const std::string& commission_id, const std::string& reason) {
    const CommissionDescriptor* desc = registry_.GetCommission(commission_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(commission_id);
    if (it == states_.end()) return ErrorCode::NotFound;
    if (!IsValidTransition(it->second.state, CommissionState::Failed)) {
        return ErrorCode::InvalidTransition;
    }
    const CommissionState prev = it->second.state;
    it->second.state = CommissionState::Failed;
    it->second.last_reason = reason;
    EmitCommissionEvent(EventType::OnCommissionFailed, *desc, prev, CommissionState::Failed, reason);
    EmitStoryEvents(*desc, StoryTriggerPhase::OnFailed);
    return ErrorCode::Ok;
}

ErrorCode CommissionLifecycle::CancelCommission(const std::string& commission_id, const std::string& reason) {
    const CommissionDescriptor* desc = registry_.GetCommission(commission_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(commission_id);
    if (it == states_.end()) return ErrorCode::NotFound;
    if (!IsValidTransition(it->second.state, CommissionState::Cancelled)) {
        return ErrorCode::InvalidTransition;
    }
    const CommissionState prev = it->second.state;
    it->second.state = CommissionState::Cancelled;
    it->second.last_reason = reason;
    EmitCommissionEvent(EventType::OnCommissionCancelled, *desc, prev, CommissionState::Cancelled, reason);
    EmitStoryEvents(*desc, StoryTriggerPhase::OnCancelled);
    // Allow re-acceptance after cancel.
    it->second.state = CommissionState::Available;
    return ErrorCode::Ok;
}

ErrorCode CommissionLifecycle::ExpireCommission(const std::string& commission_id, const std::string& reason) {
    const CommissionDescriptor* desc = registry_.GetCommission(commission_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(commission_id);
    if (it == states_.end()) return ErrorCode::NotFound;
    if (!IsValidTransition(it->second.state, CommissionState::Expired)) {
        return ErrorCode::InvalidTransition;
    }
    const CommissionState prev = it->second.state;
    it->second.state = CommissionState::Expired;
    it->second.last_reason = reason;
    EmitCommissionEvent(EventType::OnCommissionExpired, *desc, prev, CommissionState::Expired, reason);
    EmitStoryEvents(*desc, StoryTriggerPhase::OnExpired);
    return ErrorCode::Ok;
}

ErrorCode CommissionLifecycle::ResetRepeatable(const std::string& commission_id) {
    const CommissionDescriptor* desc = registry_.GetCommission(commission_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(commission_id);
    if (it == states_.end()) return ErrorCode::NotFound;

    const auto& rp = desc->repeat_policy;
    const bool can_repeat =
        (rp.mode == RepeatMode::Unlimited) ||
        (rp.mode == RepeatMode::MaxCount && it->second.completion_count < rp.max_completions);
    if (!can_repeat) {
        return ErrorCode::RepeatLimitReached;
    }
    const CommissionState prev = it->second.state;
    it->second.state = CommissionState::Repeatable;
    InitObjectives(*desc, it->second);
    EmitCommissionEvent(EventType::OnCommissionResetRepeatable, *desc, prev, CommissionState::Repeatable);
    return ErrorCode::Ok;
}

void CommissionLifecycle::TickExpiration(double dt_seconds) {
    if (dt_seconds <= 0.0) return;
    std::vector<std::string> to_expire;
    for (auto& kv : states_) {
        CommissionRuntimeState& st = kv.second;
        if (st.state != CommissionState::Accepted && st.state != CommissionState::InProgress &&
            st.state != CommissionState::ReadyToReport) {
            continue;
        }
        const CommissionDescriptor* desc = registry_.GetCommission(kv.first);
        if (!desc || desc->expiration_policy.mode != ExpirationMode::DurationSeconds ||
            desc->expiration_policy.duration_seconds == 0) {
            continue;
        }
        double& acc = elapsed_accum_[kv.first];
        acc += dt_seconds;
        st.elapsed_seconds = static_cast<uint64_t>(acc);
        if (st.elapsed_seconds >= desc->expiration_policy.duration_seconds) {
            to_expire.push_back(kv.first);
        }
    }
    for (const auto& id : to_expire) {
        ExpireCommission(id, "duration_expired");
    }
}

CommissionRuntimeState* CommissionLifecycle::GetStateMutable(const std::string& commission_id) noexcept {
    auto it = states_.find(commission_id);
    return it == states_.end() ? nullptr : &it->second;
}

const CommissionRuntimeState* CommissionLifecycle::GetState(const std::string& commission_id) const noexcept {
    auto it = states_.find(commission_id);
    return it == states_.end() ? nullptr : &it->second;
}

// Build fresh states without registration events before importing a different slot.
void CommissionLifecycle::ResetForLoad() {
    Clear();
    for (const auto& desc : registry_.ListAll()) {
        auto& state = states_[desc.commission_id];
        state.commission_id = desc.commission_id;
        InitObjectives(desc, state);
    }
}

void CommissionLifecycle::ImportState(const CommissionRuntimeState& state) {
    states_[state.commission_id] = state;
    elapsed_accum_[state.commission_id] = static_cast<double>(state.elapsed_seconds);
}

void CommissionLifecycle::Clear() {
    states_.clear();
    elapsed_accum_.clear();
}

} // namespace CustomQuestCommission
