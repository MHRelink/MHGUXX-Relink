#include "CustomQuestCommission/VillageHubIntegration.hpp"

#include <algorithm>

namespace CustomQuestCommission {

const char* NpcDialogueStateToString(NpcDialogueState state) noexcept {
    switch (state) {
        case NpcDialogueState::Default: return "Default";
        case NpcDialogueState::HasAvailableCommission: return "HasAvailableCommission";
        case NpcDialogueState::HasInProgressCommission: return "HasInProgressCommission";
        case NpcDialogueState::HasReadyToReportCommission: return "HasReadyToReportCommission";
        case NpcDialogueState::ChainCompleted: return "ChainCompleted";
        case NpcDialogueState::Custom: return "Custom";
    }
    return "Default";
}

// -----------------------------------------------------------------------------
// VillageIntegrationAdapter
// -----------------------------------------------------------------------------

VillageIntegrationAdapter::VillageIntegrationAdapter(QuestRegistry& quest_registry,
                                                     CommissionRegistry& commission_registry,
                                                     CommissionLifecycle& commission_lifecycle)
    : quest_registry_(quest_registry),
      commission_registry_(commission_registry),
      commission_lifecycle_(commission_lifecycle) {}

ErrorCode VillageIntegrationAdapter::BindVillageQuestList(const std::string& village_key,
                                                          const std::string& accept_entry_id,
                                                          const std::vector<std::string>& quest_ids) {
    if (village_key.empty() || accept_entry_id.empty()) {
        return ErrorCode::InvalidArgument;
    }
    for (const auto& qid : quest_ids) {
        if (!quest_registry_.HasQuest(qid)) return ErrorCode::NotFound;
    }
    VillageQuestBinding binding;
    binding.village_key = village_key;
    binding.accept_entry_id = accept_entry_id;
    binding.quest_ids = quest_ids;
    village_bindings_[village_key] = std::move(binding);
    return ErrorCode::Ok;
}

ErrorCode VillageIntegrationAdapter::AddQuestToVillage(const std::string& village_key,
                                                       const std::string& quest_id) {
    if (village_key.empty()) return ErrorCode::InvalidArgument;
    if (!quest_registry_.HasQuest(quest_id)) return ErrorCode::NotFound;
    auto& binding = village_bindings_[village_key];
    binding.village_key = village_key;
    if (std::find(binding.quest_ids.begin(), binding.quest_ids.end(), quest_id) ==
        binding.quest_ids.end()) {
        binding.quest_ids.push_back(quest_id);
    }
    return ErrorCode::Ok;
}

ErrorCode VillageIntegrationAdapter::BindNpcCommission(const std::string& village_key,
                                                       const std::string& npc_id,
                                                       const std::string& commission_id) {
    if (village_key.empty() || npc_id.empty()) return ErrorCode::InvalidArgument;
    if (!commission_registry_.HasCommission(commission_id)) return ErrorCode::NotFound;

    auto& binding = village_bindings_[village_key];
    binding.village_key = village_key;
    if (std::find(binding.commission_ids.begin(), binding.commission_ids.end(), commission_id) ==
        binding.commission_ids.end()) {
        binding.commission_ids.push_back(commission_id);
    }
    auto& npc_list = npc_commissions_[npc_id];
    if (std::find(npc_list.begin(), npc_list.end(), commission_id) == npc_list.end()) {
        npc_list.push_back(commission_id);
    }
    return ErrorCode::Ok;
}

std::vector<std::string> VillageIntegrationAdapter::GetVillageQuests(const std::string& village_key) const {
    auto it = village_bindings_.find(village_key);
    return it == village_bindings_.end() ? std::vector<std::string>{} : it->second.quest_ids;
}

std::vector<std::string> VillageIntegrationAdapter::GetNpcCommissions(const std::string& npc_id) const {
    auto it = npc_commissions_.find(npc_id);
    return it == npc_commissions_.end() ? std::vector<std::string>{} : it->second;
}

std::string VillageIntegrationAdapter::GetAcceptEntryForVillage(const std::string& village_key) const {
    auto it = village_bindings_.find(village_key);
    return it == village_bindings_.end() ? std::string{} : it->second.accept_entry_id;
}

NpcDialogueState VillageIntegrationAdapter::ResolveNpcDialogueState(const std::string& npc_id) const {
    auto it = npc_commissions_.find(npc_id);
    if (it == npc_commissions_.end() || it->second.empty()) {
        return NpcDialogueState::Default;
    }

    bool has_available = false;
    bool has_in_progress = false;
    bool has_rewarded = false;
    bool has_unresolved = false;

    for (const auto& cid : it->second) {
        const CommissionRuntimeState* st = commission_lifecycle_.GetState(cid);
        if (!st) continue;
        switch (st->state) {
            case CommissionState::ReadyToReport:
                return NpcDialogueState::HasReadyToReportCommission;
            case CommissionState::Accepted:
            case CommissionState::InProgress:
                has_in_progress = true;
                has_unresolved = true;
                break;
            case CommissionState::Available:
            case CommissionState::Repeatable:
                has_available = true;
                has_unresolved = true;
                break;
            case CommissionState::Rewarded:
                has_rewarded = true;
                break;
            default:
                has_unresolved = true;
                break;
        }
    }

    if (has_in_progress) return NpcDialogueState::HasInProgressCommission;
    if (has_available) return NpcDialogueState::HasAvailableCommission;
    if (has_rewarded && !has_unresolved) return NpcDialogueState::ChainCompleted;
    return NpcDialogueState::Default;
}

ErrorCode VillageIntegrationAdapter::QueryCurrentVillage(TownInfo& out_town) const {
    out_town = TownInfo{};
    if (!bridge_) return ErrorCode::HostUnavailable;
    return bridge_->QueryCurrentTown(out_town);
}

void VillageIntegrationAdapter::Clear() {
    village_bindings_.clear();
    npc_commissions_.clear();
}

// -----------------------------------------------------------------------------
// GatheringHubIntegrationAdapter
// -----------------------------------------------------------------------------

GatheringHubIntegrationAdapter::GatheringHubIntegrationAdapter(QuestRegistry& quest_registry,
                                                               QuestLifecycle& quest_lifecycle,
                                                               EventDispatcher& events)
    : quest_registry_(quest_registry),
      quest_lifecycle_(quest_lifecycle),
      events_(events) {}

ErrorCode GatheringHubIntegrationAdapter::BindHubQuestBoard(const std::string& hub_id,
                                                            const std::string& board_id) {
    if (hub_id.empty() || board_id.empty()) return ErrorCode::InvalidArgument;
    if (cgh_api_ && cgh_api_->has_hub && !cgh_api_->has_hub(hub_id.c_str())) {
        return ErrorCode::NotFound;
    }
    auto& binding = board_bindings_[hub_id];
    binding.hub_id = hub_id;
    binding.board_id = board_id;
    return ErrorCode::Ok;
}

ErrorCode GatheringHubIntegrationAdapter::PublishQuestToHubBoard(const std::string& hub_id,
                                                                 const std::string& quest_id) {
    if (hub_id.empty()) return ErrorCode::InvalidArgument;
    if (!quest_registry_.HasQuest(quest_id)) return ErrorCode::NotFound;
    auto bit = board_bindings_.find(hub_id);
    if (bit == board_bindings_.end()) return ErrorCode::NotFound;

    if (std::find(bit->second.posted_quest_ids.begin(),
                  bit->second.posted_quest_ids.end(),
                  quest_id) == bit->second.posted_quest_ids.end()) {
        bit->second.posted_quest_ids.push_back(quest_id);
    }
    return ErrorCode::Ok;
}

std::vector<std::string> GatheringHubIntegrationAdapter::GetHubBoardQuests(const std::string& hub_id) const {
    auto it = board_bindings_.find(hub_id);
    return it == board_bindings_.end() ? std::vector<std::string>{} : it->second.posted_quest_ids;
}

Result<uint32_t> GatheringHubIntegrationAdapter::CreateMultiplayerQuestSession(
    const std::string& hub_id,
    const std::string& quest_id) {
    const QuestDescriptor* q = quest_registry_.GetQuest(quest_id);
    if (!q) return Result<uint32_t>::Failure(ErrorCode::NotFound);
    auto bit = board_bindings_.find(hub_id);
    if (bit == board_bindings_.end()) return Result<uint32_t>::Failure(ErrorCode::NotFound);

    HubQuestSession session;
    session.session_id = next_session_id_++;
    session.hub_id = hub_id;
    session.quest_id = quest_id;
    session.native_quest_id = q->native_quest_binding.native_quest_id;
    session.active = true;
    if (const auto* qst = quest_lifecycle_.GetState(quest_id)) {
        session.synced_state = qst->state;
    }

    if (QuestRuntimeState* qmut = quest_lifecycle_.GetStateMutable(quest_id)) {
        qmut->bound_hub_id = hub_id;
        qmut->bound_session_id = session.session_id;
    }

    const uint32_t id = session.session_id;
    sessions_.emplace(id, std::move(session));
    return Result<uint32_t>::Success(id);
}

ErrorCode GatheringHubIntegrationAdapter::SyncMultiplayerSession(uint32_t session_id) {
    auto it = sessions_.find(session_id);
    if (it == sessions_.end()) return ErrorCode::NotFound;
    HubQuestSession& session = it->second;

    if (const auto* qst = quest_lifecycle_.GetState(session.quest_id)) {
        session.synced_state = qst->state;
    }

    if (session.active && bridge_ && bridge_->HasQuestPartyApi()) {
        PartySnapshot party;
        if (bridge_->QueryQuestParty(party) == ErrorCode::Ok && party.valid) {
            if (party.quest_id && party.quest_id != session.native_quest_id)
                return ErrorCode::InvalidState;
            session.local_seat = party.local_seat;
            session.connected_mask = party.connected_mask;
            session.ready_mask = party.ready_mask;
        }
    }

    EventData ev;
    ev.type = EventType::OnMultiplayerSessionSynced;
    ev.quest_id = session.quest_id;
    ev.native_quest_id = session.native_quest_id;
    ev.current_quest_state = session.synced_state;
    ev.member_seat = session.local_seat;
    ev.payload["hub_id"] = session.hub_id;
    ev.payload["session_id"] = std::to_string(session.session_id);
    ev.payload["connected_mask"] = std::to_string(session.connected_mask);
    ev.payload["ready_mask"] = std::to_string(session.ready_mask);
    events_.Dispatch(ev);
    return ErrorCode::Ok;
}

ErrorCode GatheringHubIntegrationAdapter::HandleMemberJoined(uint32_t session_id,
                                                             uint32_t seat,
                                                             uint32_t member_id) {
    auto it = sessions_.find(session_id);
    if (it == sessions_.end()) return ErrorCode::NotFound;
    if (!it->second.active) return ErrorCode::InvalidState;
    if (seat >= 4) return ErrorCode::InvalidArgument;
    it->second.connected_mask |= (1u << seat);

    EventData ev;
    ev.type = EventType::OnMultiplayerMemberJoined;
    ev.quest_id = it->second.quest_id;
    ev.native_quest_id = it->second.native_quest_id;
    ev.member_seat = seat;
    ev.member_id = member_id;
    ev.payload["hub_id"] = it->second.hub_id;
    ev.payload["session_id"] = std::to_string(session_id);
    events_.Dispatch(ev);
    return ErrorCode::Ok;
}

ErrorCode GatheringHubIntegrationAdapter::HandleMemberLeft(uint32_t session_id,
                                                           uint32_t seat,
                                                           uint32_t member_id) {
    auto it = sessions_.find(session_id);
    if (it == sessions_.end()) return ErrorCode::NotFound;
    if (!it->second.active) return ErrorCode::InvalidState;
    if (seat >= 4) return ErrorCode::InvalidArgument;
    it->second.connected_mask &= ~(1u << seat);
    it->second.ready_mask &= ~(1u << seat);

    EventData ev;
    ev.type = EventType::OnMultiplayerMemberLeft;
    ev.quest_id = it->second.quest_id;
    ev.native_quest_id = it->second.native_quest_id;
    ev.member_seat = seat;
    ev.member_id = member_id;
    ev.payload["hub_id"] = it->second.hub_id;
    ev.payload["session_id"] = std::to_string(session_id);
    events_.Dispatch(ev);
    return ErrorCode::Ok;
}

ErrorCode GatheringHubIntegrationAdapter::SettleMultiplayerSession(uint32_t session_id, bool succeeded) {
    auto it = sessions_.find(session_id);
    if (it == sessions_.end()) return ErrorCode::NotFound;
    HubQuestSession& session = it->second;
    const auto* state = quest_lifecycle_.GetState(session.quest_id);
    if (!session.active || !state || state->bound_session_id != session_id)
        return ErrorCode::InvalidState;
    session.active = false;

    ErrorCode rc = ErrorCode::Ok;
    if (succeeded) {
        rc = quest_lifecycle_.CompleteQuest(session.quest_id);
    } else {
        rc = quest_lifecycle_.FailQuest(session.quest_id, "multiplayer_session_failed");
    }
    // Completion can dispatch events. Reacquire the session after callbacks.
    if (auto current = sessions_.find(session_id); current != sessions_.end()) {
        if (rc != ErrorCode::Ok) current->second.active = true;
        else SyncMultiplayerSession(session_id);
    }
    return rc;
}

const HubQuestSession* GatheringHubIntegrationAdapter::GetSession(uint32_t session_id) const noexcept {
    auto it = sessions_.find(session_id);
    return it == sessions_.end() ? nullptr : &it->second;
}

void GatheringHubIntegrationAdapter::Clear() {
    board_bindings_.clear();
    sessions_.clear();
    next_session_id_ = 1;
}

} // namespace CustomQuestCommission
