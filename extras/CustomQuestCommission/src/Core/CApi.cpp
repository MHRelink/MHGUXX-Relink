#include "CustomQuestCommission/CApi.h"

#include "CustomQuestCommission/QuestCommissionManager.hpp"

namespace {

using namespace CustomQuestCommission;

int32_t c_is_initialized(void) {
    return QuestCommissionManager::Instance().IsInitialized() ? 1 : 0;
}

uint32_t c_get_lifecycle_phase(void) {
    return static_cast<uint32_t>(QuestCommissionManager::Instance().GetLifecyclePhase());
}

int32_t c_register_provider(const char* provider_id, const char* display_name, const char* version) {
    if (!provider_id || !display_name) return static_cast<int32_t>(ErrorCode::InvalidArgument);
    ProviderDescriptor d;
    d.provider_id = provider_id;
    d.display_name = display_name;
    d.version = (version && *version) ? version : "1.0.0";
    return static_cast<int32_t>(QuestCommissionManager::Instance().RegisterProvider(d));
}

int32_t c_unregister_provider(const char* provider_id) {
    if (!provider_id) return static_cast<int32_t>(ErrorCode::InvalidArgument);
    return static_cast<int32_t>(QuestCommissionManager::Instance().UnregisterProvider(provider_id));
}

int32_t c_has_provider(const char* provider_id) {
    if (!provider_id) return 0;
    return QuestCommissionManager::Instance().Providers().HasProvider(provider_id) ? 1 : 0;
}

uint32_t c_provider_count(void) {
    return static_cast<uint32_t>(QuestCommissionManager::Instance().Providers().Count());
}

int32_t c_register_quest_basic(const char* quest_id,
                               const char* provider_id,
                               const char* display_name,
                               const char* description,
                               uint32_t category,
                               uint32_t quest_type,
                               uint8_t stars,
                               uint8_t map_id,
                               uint32_t native_quest_id,
                               uint32_t reward_zenny,
                               int32_t always_unlocked) {
    if (!quest_id || !provider_id || !display_name) return static_cast<int32_t>(ErrorCode::InvalidArgument);
    QuestDescriptor q;
    q.quest_id = quest_id;
    q.provider_id = provider_id;
    q.display_name = display_name;
    q.description = description ? description : "";
    q.category = static_cast<QuestCategory>(category);
    q.quest_type = static_cast<QuestType>(quest_type);
    q.rank.stars = stars;
    q.map_id = map_id;
    q.native_quest_binding.native_quest_id = native_quest_id;
    q.reward_definition.zenny = reward_zenny;
    q.unlock_conditions.always_unlocked = (always_unlocked != 0);
    return static_cast<int32_t>(QuestCommissionManager::Instance().RegisterQuest(q));
}

int32_t c_unregister_quest(const char* quest_id, const char* provider_id) {
    if (!quest_id) return static_cast<int32_t>(ErrorCode::InvalidArgument);
    return static_cast<int32_t>(
        QuestCommissionManager::Instance().UnregisterQuest(quest_id, provider_id ? provider_id : ""));
}

int32_t c_update_quest_description(const char* quest_id,
                                   const char* display_name,
                                   const char* description,
                                   const char* provider_id) {
    if (!quest_id || !display_name) return static_cast<int32_t>(ErrorCode::InvalidArgument);
    return static_cast<int32_t>(QuestCommissionManager::Instance().Quests().UpdateQuestDescription(
        quest_id, display_name, description ? description : "", provider_id ? provider_id : ""));
}

int32_t c_has_quest(const char* quest_id) {
    if (!quest_id) return 0;
    return QuestCommissionManager::Instance().Quests().HasQuest(quest_id) ? 1 : 0;
}

uint32_t c_quest_count(void) {
    return static_cast<uint32_t>(QuestCommissionManager::Instance().Quests().Count());
}

int32_t c_get_quest_state(const char* quest_id) {
    if (!quest_id) return -1;
    const auto* st = QuestCommissionManager::Instance().QuestStates().GetState(quest_id);
    return st ? static_cast<int32_t>(st->state) : -1;
}

int32_t c_accept_quest(const char* quest_id) {
    if (!quest_id) return static_cast<int32_t>(ErrorCode::InvalidArgument);
    return static_cast<int32_t>(QuestCommissionManager::Instance().AcceptQuest(quest_id));
}

int32_t c_start_quest(const char* quest_id) {
    if (!quest_id) return static_cast<int32_t>(ErrorCode::InvalidArgument);
    return static_cast<int32_t>(QuestCommissionManager::Instance().StartQuest(quest_id));
}

int32_t c_cancel_quest(const char* quest_id, const char* reason) {
    if (!quest_id) return static_cast<int32_t>(ErrorCode::InvalidArgument);
    return static_cast<int32_t>(QuestCommissionManager::Instance().CancelQuest(quest_id, reason ? reason : ""));
}

int32_t c_register_commission_basic(const char* commission_id,
                                    const char* provider_id,
                                    const char* issuer_npc_id,
                                    const char* display_name,
                                    const char* description,
                                    uint32_t commission_type,
                                    const char* linked_quest_id,
                                    const char* prerequisite_commission_id,
                                    uint32_t reward_zenny,
                                    int32_t always_available) {
    if (!commission_id || !provider_id || !issuer_npc_id || !display_name) {
        return static_cast<int32_t>(ErrorCode::InvalidArgument);
    }
    CommissionDescriptor c;
    c.commission_id = commission_id;
    c.provider_id = provider_id;
    c.issuer_npc_id = issuer_npc_id;
    c.display_name = display_name;
    c.description = description ? description : "";
    c.commission_type = static_cast<CommissionType>(commission_type);
    if (linked_quest_id && *linked_quest_id) c.linked_quest_ids.push_back(linked_quest_id);
    if (prerequisite_commission_id && *prerequisite_commission_id) {
        c.prerequisite_commission_ids.push_back(prerequisite_commission_id);
    }
    c.reward_definition.zenny = reward_zenny;
    c.acceptance_conditions.always_available = (always_available != 0);
    return static_cast<int32_t>(QuestCommissionManager::Instance().RegisterCommission(c));
}

int32_t c_unregister_commission(const char* commission_id, const char* provider_id) {
    if (!commission_id) return static_cast<int32_t>(ErrorCode::InvalidArgument);
    return static_cast<int32_t>(
        QuestCommissionManager::Instance().UnregisterCommission(commission_id, provider_id ? provider_id : ""));
}

int32_t c_has_commission(const char* commission_id) {
    if (!commission_id) return 0;
    return QuestCommissionManager::Instance().Commissions().HasCommission(commission_id) ? 1 : 0;
}

uint32_t c_commission_count(void) {
    return static_cast<uint32_t>(QuestCommissionManager::Instance().Commissions().Count());
}

int32_t c_get_commission_state(const char* commission_id) {
    if (!commission_id) return -1;
    const auto* st = QuestCommissionManager::Instance().CommissionStates().GetState(commission_id);
    return st ? static_cast<int32_t>(st->state) : -1;
}

int32_t c_accept_commission(const char* commission_id, const char* issuer_npc_id) {
    if (!commission_id) return static_cast<int32_t>(ErrorCode::InvalidArgument);
    return static_cast<int32_t>(
        QuestCommissionManager::Instance().AcceptCommission(commission_id, issuer_npc_id ? issuer_npc_id : ""));
}

int32_t c_report_commission(const char* commission_id, const char* issuer_npc_id) {
    if (!commission_id) return static_cast<int32_t>(ErrorCode::InvalidArgument);
    return static_cast<int32_t>(
        QuestCommissionManager::Instance().ReportCommission(commission_id, issuer_npc_id ? issuer_npc_id : ""));
}

int32_t c_cancel_commission(const char* commission_id, const char* reason) {
    if (!commission_id) return static_cast<int32_t>(ErrorCode::InvalidArgument);
    return static_cast<int32_t>(
        QuestCommissionManager::Instance().CancelCommission(commission_id, reason ? reason : ""));
}

int32_t c_get_npc_dialogue_state(const char* npc_id) {
    if (!npc_id) return static_cast<int32_t>(NpcDialogueState::Default);
    return static_cast<int32_t>(QuestCommissionManager::Instance().Village().ResolveNpcDialogueState(npc_id));
}

int32_t c_save_progress(uint8_t slot) {
    return static_cast<int32_t>(QuestCommissionManager::Instance().SaveProgress(slot));
}

int32_t c_load_progress(uint8_t slot) {
    return static_cast<int32_t>(QuestCommissionManager::Instance().LoadProgress(slot));
}

const char* c_error_to_string(int32_t error_code) {
    return ErrorCodeToString(static_cast<ErrorCode>(error_code));
}

const char* c_get_last_error(void) {
    return QuestCommissionManager::Instance().GetLastError().c_str();
}

static const CqcApiV1 g_cqc_api_v1 = {
    sizeof(CqcApiV1),
    CQC_C_API_VERSION,
    c_is_initialized,
    c_get_lifecycle_phase,
    c_register_provider,
    c_unregister_provider,
    c_has_provider,
    c_provider_count,
    c_register_quest_basic,
    c_unregister_quest,
    c_update_quest_description,
    c_has_quest,
    c_quest_count,
    c_get_quest_state,
    c_accept_quest,
    c_start_quest,
    c_cancel_quest,
    c_register_commission_basic,
    c_unregister_commission,
    c_has_commission,
    c_commission_count,
    c_get_commission_state,
    c_accept_commission,
    c_report_commission,
    c_cancel_commission,
    c_get_npc_dialogue_state,
    c_save_progress,
    c_load_progress,
    c_error_to_string,
    c_get_last_error,
};

} // namespace

extern "C" CQC_EXPORT const CqcApiV1* cqc_get_api_v1(void) {
    return &g_cqc_api_v1;
}
