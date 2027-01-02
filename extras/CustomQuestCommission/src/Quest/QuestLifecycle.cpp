#include "CustomQuestCommission/QuestLifecycle.hpp"

namespace CustomQuestCommission {

QuestLifecycle::QuestLifecycle(QuestRegistry& registry, EventDispatcher& events)
    : registry_(registry), events_(events) {}

bool QuestLifecycle::IsValidTransition(QuestState from, QuestState to) noexcept {
    if (from == to) return false; // A repeated command must not replay side effects.
    switch (from) {
        case QuestState::Registered:
            return to == QuestState::Available;
        case QuestState::Available:
            return to == QuestState::Accepted || to == QuestState::Registered;
        case QuestState::Accepted:
            return to == QuestState::Preparing || to == QuestState::Cancelled || to == QuestState::Available;
        case QuestState::Preparing:
            return to == QuestState::Running || to == QuestState::Cancelled ||
                   to == QuestState::Failed || to == QuestState::Available;
        case QuestState::Running:
            return to == QuestState::Settling || to == QuestState::Failed ||
                   to == QuestState::Cancelled || to == QuestState::Available;
        case QuestState::Settling:
            return to == QuestState::Completed || to == QuestState::Failed;
        case QuestState::Completed:
        case QuestState::Failed:
        case QuestState::Cancelled:
            return to == QuestState::Available;
    }
    return false;
}

void QuestLifecycle::InitObjectives(const QuestDescriptor& desc, QuestRuntimeState& state) {
    state.objective_progress.clear();
    state.objective_progress.reserve(desc.objective_definitions.size());
    for (const auto& obj : desc.objective_definitions) {
        QuestObjectiveProgress p;
        p.objective_id = obj.objective_id;
        p.current = 0;
        p.required = obj.required_count == 0 ? 1u : obj.required_count;
        p.completed = false;
        p.failed = false;
        state.objective_progress.push_back(std::move(p));
    }
    state.remaining_seconds = desc.time_limit;
    state.current_reward_zenny = desc.reward_definition.zenny;
    state.faints_used = 0;
    state.last_failure_reason.clear();
}

void QuestLifecycle::EmitQuestEvent(EventType type,
                                    const QuestDescriptor& desc,
                                    QuestState prev,
                                    QuestState curr,
                                    const std::string& reason,
                                    ErrorCode err) {
    EventData ev;
    ev.type = type;
    ev.provider_id = desc.provider_id;
    ev.quest_id = desc.quest_id;
    ev.native_quest_id = desc.native_quest_binding.native_quest_id;
    ev.previous_quest_state = prev;
    ev.current_quest_state = curr;
    ev.reason = reason;
    ev.error = err;
    events_.Dispatch(ev);
}

ErrorCode QuestLifecycle::TrackQuest(const std::string& quest_id) {
    const QuestDescriptor* desc = registry_.GetQuest(quest_id);
    if (!desc) return ErrorCode::NotFound;
    if (states_.find(quest_id) != states_.end()) return ErrorCode::AlreadyExists;

    QuestRuntimeState st;
    st.quest_id = quest_id;
    st.state = QuestState::Registered;
    st.unlocked = false;
    InitObjectives(*desc, st);
    states_.emplace(quest_id, std::move(st));
    EmitQuestEvent(EventType::OnQuestRegistered, *desc, QuestState::Registered, QuestState::Registered);
    return ErrorCode::Ok;
}

ErrorCode QuestLifecycle::UntrackQuest(const std::string& quest_id) {
    auto it = states_.find(quest_id);
    if (it == states_.end()) return ErrorCode::NotFound;
    if (active_quest_id_ == quest_id) {
        active_quest_id_.clear();
    }
    states_.erase(it);
    return ErrorCode::Ok;
}

ErrorCode QuestLifecycle::SetUnlocked(const std::string& quest_id, bool unlocked, const std::string& reason) {
    const QuestDescriptor* desc = registry_.GetQuest(quest_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(quest_id);
    if (it == states_.end()) return ErrorCode::NotFound;

    const bool was_unlocked = it->second.unlocked;
    it->second.unlocked = unlocked;
    if (unlocked && it->second.state == QuestState::Registered) {
        it->second.state = QuestState::Available;
        EmitQuestEvent(EventType::OnQuestUnlocked, *desc, QuestState::Registered, QuestState::Available, reason);
    } else if (unlocked && !was_unlocked) {
        EmitQuestEvent(EventType::OnQuestUnlocked, *desc, it->second.state, it->second.state, reason);
    } else if (!unlocked && it->second.state == QuestState::Available) {
        it->second.state = QuestState::Registered;
    }
    return ErrorCode::Ok;
}

ErrorCode QuestLifecycle::AcceptQuest(const std::string& quest_id) {
    const QuestDescriptor* desc = registry_.GetQuest(quest_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(quest_id);
    if (it == states_.end()) return ErrorCode::NotFound;

    if (!active_quest_id_.empty() && active_quest_id_ != quest_id) {
        return ErrorCode::QuestAlreadyActive;
    }
    if (!it->second.unlocked) {
        return ErrorCode::QuestLocked;
    }
    if (it->second.state == QuestState::Completed ||
        it->second.state == QuestState::Failed ||
        it->second.state == QuestState::Cancelled) {
        it->second.state = QuestState::Available;
    }
    if (!IsValidTransition(it->second.state, QuestState::Accepted)) {
        return ErrorCode::InvalidTransition;
    }
    if (bridge_ && desc->native_quest_binding.native_quest_id != 0) {
        const ErrorCode rc = bridge_->RequestNativeQuestAccept(desc->native_quest_binding.native_quest_id);
        if (rc != ErrorCode::Ok) {
            return rc;
        }
    }

    const QuestState prev = it->second.state;
    it->second.state = QuestState::Accepted;
    InitObjectives(*desc, it->second);
    active_quest_id_ = quest_id;
    EmitQuestEvent(EventType::OnQuestAccepted, *desc, prev, QuestState::Accepted);
    return ErrorCode::Ok;
}

ErrorCode QuestLifecycle::CancelQuest(const std::string& quest_id, const std::string& reason) {
    const QuestDescriptor* desc = registry_.GetQuest(quest_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(quest_id);
    if (it == states_.end()) return ErrorCode::NotFound;

    if (!IsValidTransition(it->second.state, QuestState::Cancelled)) {
        return ErrorCode::InvalidTransition;
    }
    if (bridge_ && desc->native_quest_binding.native_quest_id != 0) {
        const ErrorCode rc = bridge_->RequestNativeQuestCancel(desc->native_quest_binding.native_quest_id);
        if (rc != ErrorCode::Ok) return rc;
    }

    const QuestState prev = it->second.state;
    it->second.state = QuestState::Cancelled;
    it->second.cancel_count += 1;
    it->second.last_failure_reason = reason;
    if (active_quest_id_ == quest_id) {
        active_quest_id_.clear();
    }
    EmitQuestEvent(EventType::OnQuestCancelled, *desc, prev, QuestState::Cancelled, reason);
    // Automatically return to AVAILABLE so the player can re-accept.
    it->second.state = QuestState::Available;
    return ErrorCode::Ok;
}

ErrorCode QuestLifecycle::PrepareQuest(const std::string& quest_id) {
    const QuestDescriptor* desc = registry_.GetQuest(quest_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(quest_id);
    if (it == states_.end()) return ErrorCode::NotFound;

    if (!IsValidTransition(it->second.state, QuestState::Preparing)) {
        return ErrorCode::InvalidTransition;
    }
    if (bridge_ && desc->native_quest_binding.native_quest_id != 0) {
        const ErrorCode rc = bridge_->RequestNativeQuestDepart(desc->native_quest_binding.native_quest_id);
        if (rc != ErrorCode::Ok) {
            return rc;
        }
    }

    const QuestState prev = it->second.state;
    it->second.state = QuestState::Preparing;
    active_quest_id_ = quest_id;
    EmitQuestEvent(EventType::OnQuestPreparing, *desc, prev, QuestState::Preparing);
    return ErrorCode::Ok;
}

ErrorCode QuestLifecycle::StartQuest(const std::string& quest_id) {
    const QuestDescriptor* desc = registry_.GetQuest(quest_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(quest_id);
    if (it == states_.end()) return ErrorCode::NotFound;

    if (it->second.state == QuestState::Accepted) {
        const ErrorCode prep = PrepareQuest(quest_id);
        if (prep != ErrorCode::Ok) return prep;
    }
    if (!IsValidTransition(it->second.state, QuestState::Running)) {
        return ErrorCode::InvalidTransition;
    }

    const QuestState prev = it->second.state;
    it->second.state = QuestState::Running;
    active_quest_id_ = quest_id;
    EmitQuestEvent(EventType::OnQuestStarted, *desc, prev, QuestState::Running);
    return ErrorCode::Ok;
}

ErrorCode QuestLifecycle::UpdateObjectiveProgress(const std::string& quest_id,
                                                  const std::string& objective_id,
                                                  uint32_t current_value) {
    const QuestDescriptor* desc = registry_.GetQuest(quest_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(quest_id);
    if (it == states_.end()) return ErrorCode::NotFound;
    if (it->second.state != QuestState::Running && it->second.state != QuestState::Settling) {
        return ErrorCode::InvalidState;
    }

    for (auto& obj : it->second.objective_progress) {
        if (obj.objective_id == objective_id) {
            obj.current = current_value;
            if (obj.current >= obj.required) {
                obj.completed = true;
            }
            EventData ev;
            ev.type = EventType::OnQuestObjectiveUpdated;
            ev.provider_id = desc->provider_id;
            ev.quest_id = desc->quest_id;
            ev.native_quest_id = desc->native_quest_binding.native_quest_id;
            ev.objective_id = objective_id;
            ev.progress_current = obj.current;
            ev.progress_target = obj.required;
            ev.previous_quest_state = it->second.state;
            ev.current_quest_state = it->second.state;
            events_.Dispatch(ev);
            return ErrorCode::Ok;
        }
    }
    return ErrorCode::NotFound;
}

ErrorCode QuestLifecycle::BeginSettling(const std::string& quest_id,
                                        bool succeeded,
                                        const std::string& reason) {
    const QuestDescriptor* desc = registry_.GetQuest(quest_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(quest_id);
    if (it == states_.end()) return ErrorCode::NotFound;

    if (!IsValidTransition(it->second.state, QuestState::Settling)) {
        return ErrorCode::InvalidTransition;
    }
    const QuestState prev = it->second.state;
    it->second.state = QuestState::Settling;
    settling_success_ = succeeded;
    settling_reason_ = reason;
    EmitQuestEvent(EventType::OnQuestSettling, *desc, prev, QuestState::Settling, reason);
    return ErrorCode::Ok;
}

ErrorCode QuestLifecycle::CompleteQuest(const std::string& quest_id) {
    const QuestDescriptor* desc = registry_.GetQuest(quest_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(quest_id);
    if (it == states_.end()) return ErrorCode::NotFound;

    if (it->second.state == QuestState::Running) {
        const ErrorCode sc = BeginSettling(quest_id, true, "completed");
        if (sc != ErrorCode::Ok) return sc;
    }
    if (!IsValidTransition(it->second.state, QuestState::Completed)) {
        return ErrorCode::InvalidTransition;
    }

    const QuestState prev = it->second.state;
    it->second.state = QuestState::Completed;
    it->second.completion_count += 1;
    it->second.last_failure_reason.clear();
    if (active_quest_id_ == quest_id) {
        active_quest_id_.clear();
    }
    EmitQuestEvent(EventType::OnQuestCompleted, *desc, prev, QuestState::Completed);
    return ErrorCode::Ok;
}

ErrorCode QuestLifecycle::FailQuest(const std::string& quest_id, const std::string& reason) {
    const QuestDescriptor* desc = registry_.GetQuest(quest_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(quest_id);
    if (it == states_.end()) return ErrorCode::NotFound;

    if (!IsValidTransition(it->second.state, QuestState::Failed)) {
        return ErrorCode::InvalidTransition;
    }

    const QuestState prev = it->second.state;
    it->second.state = QuestState::Failed;
    it->second.failure_count += 1;
    it->second.last_failure_reason = reason;
    if (active_quest_id_ == quest_id) {
        active_quest_id_.clear();
    }
    EmitQuestEvent(EventType::OnQuestFailed, *desc, prev, QuestState::Failed, reason);
    return ErrorCode::Ok;
}

ErrorCode QuestLifecycle::RecoverAbnormalExit(const std::string& quest_id, const std::string& reason) {
    const QuestDescriptor* desc = registry_.GetQuest(quest_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(quest_id);
    if (it == states_.end()) return ErrorCode::NotFound;

    const QuestState prev = it->second.state;
    if (prev != QuestState::Preparing && prev != QuestState::Running && prev != QuestState::Settling) {
        return ErrorCode::InvalidState;
    }
    if (bridge_ && desc->native_quest_binding.native_quest_id != 0) {
        const ErrorCode rc = bridge_->RequestNativeQuestCancel(desc->native_quest_binding.native_quest_id);
        if (rc != ErrorCode::Ok) return rc;
    }
    it->second.state = QuestState::Available;
    it->second.last_failure_reason = reason;
    if (active_quest_id_ == quest_id) {
        active_quest_id_.clear();
    }
    EmitQuestEvent(EventType::OnQuestRecovered, *desc, prev, QuestState::Available, reason);
    return ErrorCode::Ok;
}

ErrorCode QuestLifecycle::ResetForReplay(const std::string& quest_id) {
    const QuestDescriptor* desc = registry_.GetQuest(quest_id);
    if (!desc) return ErrorCode::NotFound;
    auto it = states_.find(quest_id);
    if (it == states_.end()) return ErrorCode::NotFound;
    if (!it->second.unlocked) return ErrorCode::QuestLocked;
    it->second.state = QuestState::Available;
    InitObjectives(*desc, it->second);
    return ErrorCode::Ok;
}

// The engine has already departed; do not post a second departure to its selector.
void QuestLifecycle::ObserveNativeStart(const QuestDescriptor& desc, QuestRuntimeState& state) {
    const auto prev = state.state;
    state.state = QuestState::Running;
    active_quest_id_ = desc.quest_id;
    EmitQuestEvent(EventType::OnQuestStarted, desc, prev, state.state, "native_start");
}

void QuestLifecycle::SyncFromNativeSnapshot(const NativeQuestRuntimeSnapshot& snapshot) {
    if (!snapshot.valid) return;

    if (snapshot.in_quest && snapshot.active_quest_id != 0) {
        const QuestDescriptor* desc = registry_.FindByNativeQuestId(snapshot.active_quest_id);
        if (!desc) return;
        auto it = states_.find(desc->quest_id);
        if (it == states_.end()) return;

        it->second.remaining_seconds = snapshot.clock_frames / 60u;
        it->second.current_reward_zenny = snapshot.current_reward;
        it->second.faints_used = snapshot.paid_faints;

        if (snapshot.quest_state == 2 &&
            (it->second.state == QuestState::Accepted || it->second.state == QuestState::Preparing)) {
            ObserveNativeStart(*desc, it->second);
        }

        // Map up to 3 native objective slots onto registered quest objectives.
        for (size_t i = 0; i < 3 && i < it->second.objective_progress.size(); ++i) {
            const auto& nobj = snapshot.objectives[i];
            auto& robj = it->second.objective_progress[i];
            if (nobj.total > 0) {
                const uint32_t done_count = nobj.total > nobj.remaining ? (nobj.total - nobj.remaining) : 0u;
                robj.required = nobj.total;
                robj.current = done_count;
            }
            if (nobj.IsDone() && !robj.completed) {
                robj.completed = true;
                robj.current = robj.required;
                EventData ev;
                ev.type = EventType::OnQuestObjectiveUpdated;
                ev.provider_id = desc->provider_id;
                ev.quest_id = desc->quest_id;
                ev.native_quest_id = desc->native_quest_binding.native_quest_id;
                ev.objective_id = robj.objective_id;
                ev.progress_current = robj.current;
                ev.progress_target = robj.required;
                events_.Dispatch(ev);
            }
            if (nobj.IsImpossible()) {
                robj.failed = true;
            }
        }
        return;
    }

    // Back in town/hub while a quest was preparing/running without native end signal.
    if (!active_quest_id_.empty()) {
        auto it = states_.find(active_quest_id_);
        if (it != states_.end() && it->second.state == QuestState::Settling) {
            if (settling_success_) {
                CompleteQuest(active_quest_id_);
            } else {
                FailQuest(active_quest_id_, settling_reason_);
            }
        }
    }
}

void QuestLifecycle::HandleNativeQuestEnd(uint32_t native_quest_id, uint8_t end_state, uint8_t end_reason) {
    const QuestDescriptor* desc = registry_.FindByNativeQuestId(native_quest_id);
    if (!desc) return;
    auto it = states_.find(desc->quest_id);
    if (it == states_.end()) return;

    if (it->second.state == QuestState::Accepted || it->second.state == QuestState::Preparing) {
        ObserveNativeStart(*desc, it->second);
    }
    if (it->second.state != QuestState::Running && it->second.state != QuestState::Settling) {
        return;
    }
    if (end_state == 3) {
        if (it->second.state == QuestState::Running) {
            BeginSettling(desc->quest_id, true, "native_clear");
        }
        CompleteQuest(desc->quest_id);
    } else if (end_state == 5) {
        const std::string reason = "native_fail_code_" + std::to_string(end_reason);
        if (it->second.state == QuestState::Running) {
            BeginSettling(desc->quest_id, false, reason);
        }
        FailQuest(desc->quest_id, reason);
    }
}

QuestRuntimeState* QuestLifecycle::GetStateMutable(const std::string& quest_id) noexcept {
    auto it = states_.find(quest_id);
    return it == states_.end() ? nullptr : &it->second;
}

const QuestRuntimeState* QuestLifecycle::GetState(const std::string& quest_id) const noexcept {
    auto it = states_.find(quest_id);
    return it == states_.end() ? nullptr : &it->second;
}

// Build fresh states without registration events before importing a different slot.
void QuestLifecycle::ResetForLoad() {
    Clear();
    for (const auto& desc : registry_.ListAll()) {
        auto& state = states_[desc.quest_id];
        state.quest_id = desc.quest_id;
        InitObjectives(desc, state);
    }
}

void QuestLifecycle::ImportState(const QuestRuntimeState& state) {
    auto& saved = states_[state.quest_id];
    saved = state;
    // A sidecar has no live native quest or settlement transaction to resume.
    if (saved.state == QuestState::Accepted || saved.state == QuestState::Preparing ||
        saved.state == QuestState::Running || saved.state == QuestState::Settling) {
        saved.state = saved.unlocked ? QuestState::Available : QuestState::Registered;
    }
    if (const auto* desc = registry_.GetQuest(state.quest_id)) InitObjectives(*desc, saved);
}

void QuestLifecycle::Clear() {
    states_.clear();
    active_quest_id_.clear();
    settling_success_ = false;
    settling_reason_.clear();
}

} // namespace CustomQuestCommission
