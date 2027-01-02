#pragma once

#include "CustomGatheringHub/CApi.h"
#include "CustomQuestCommission/CommissionLifecycle.hpp"
#include "CustomQuestCommission/CommissionRegistry.hpp"
#include "CustomQuestCommission/EventDispatcher.hpp"
#include "CustomQuestCommission/NativeQuestBridge.hpp"
#include "CustomQuestCommission/QuestLifecycle.hpp"
#include "CustomQuestCommission/QuestRegistry.hpp"
#include "CustomQuestCommission/Types.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace CustomQuestCommission {

enum class NpcDialogueState : uint32_t {
    Default = 0,
    HasAvailableCommission = 1,
    HasInProgressCommission = 2,
    HasReadyToReportCommission = 3,
    ChainCompleted = 4,
    Custom = 5
};

const char* NpcDialogueStateToString(NpcDialogueState state) noexcept;

struct VillageQuestBinding {
    std::string village_key;      // Full key matching RmTownV1::key (e.g. "mod_id/village_key")
    std::string accept_entry_id;  // Quest counter / NPC entry point ID
    std::vector<std::string> quest_ids;
    std::vector<std::string> commission_ids;
};

// Integrates with the existing Custom Village API (PR #79 / #148) without replacing it.
class VillageIntegrationAdapter {
public:
    VillageIntegrationAdapter(QuestRegistry& quest_registry,
                              CommissionRegistry& commission_registry,
                              CommissionLifecycle& commission_lifecycle);

    void SetBridge(IQuestHostBridge* bridge) noexcept { bridge_ = bridge; }

    ErrorCode BindVillageQuestList(const std::string& village_key,
                                   const std::string& accept_entry_id,
                                   const std::vector<std::string>& quest_ids);
    ErrorCode AddQuestToVillage(const std::string& village_key, const std::string& quest_id);
    ErrorCode BindNpcCommission(const std::string& village_key,
                                const std::string& npc_id,
                                const std::string& commission_id);

    std::vector<std::string> GetVillageQuests(const std::string& village_key) const;
    std::vector<std::string> GetNpcCommissions(const std::string& npc_id) const;
    std::string GetAcceptEntryForVillage(const std::string& village_key) const;

    NpcDialogueState ResolveNpcDialogueState(const std::string& npc_id) const;
    ErrorCode QueryCurrentVillage(TownInfo& out_town) const;

    void Clear();

private:
    QuestRegistry& quest_registry_;
    CommissionRegistry& commission_registry_;
    CommissionLifecycle& commission_lifecycle_;
    IQuestHostBridge* bridge_ = nullptr;

    std::unordered_map<std::string, VillageQuestBinding> village_bindings_;
    std::unordered_map<std::string, std::vector<std::string>> npc_commissions_;
};

struct HubQuestBoardBinding {
    std::string hub_id;
    std::string board_id;
    std::vector<std::string> posted_quest_ids;
};

struct HubQuestSession {
    uint32_t session_id = 0;
    std::string hub_id;
    std::string quest_id;
    uint32_t native_quest_id = 0;
    uint32_t local_seat = 0;
    uint32_t connected_mask = 0;
    uint32_t ready_mask = 0;
    QuestState synced_state = QuestState::Accepted;
    bool active = false;
};

// Integrates with the existing Custom Gathering Hub API (extras/CustomGatheringHub, PR #94)
// and Relink's multiplayer party APIs without re-implementing hub session management.
class GatheringHubIntegrationAdapter {
public:
    GatheringHubIntegrationAdapter(QuestRegistry& quest_registry,
                                   QuestLifecycle& quest_lifecycle,
                                   EventDispatcher& events);

    void SetBridge(IQuestHostBridge* bridge) noexcept { bridge_ = bridge; }
    void SetGatheringHubApi(const CghApiV1* cgh_api) noexcept { cgh_api_ = cgh_api; }
    const CghApiV1* GetGatheringHubApi() const noexcept { return cgh_api_; }
    bool IsGatheringHubApiAttached() const noexcept { return cgh_api_ != nullptr && cgh_api_->version >= 1u; }

    ErrorCode BindHubQuestBoard(const std::string& hub_id, const std::string& board_id);
    ErrorCode PublishQuestToHubBoard(const std::string& hub_id, const std::string& quest_id);
    std::vector<std::string> GetHubBoardQuests(const std::string& hub_id) const;

    Result<uint32_t> CreateMultiplayerQuestSession(const std::string& hub_id, const std::string& quest_id);
    ErrorCode SyncMultiplayerSession(uint32_t session_id);
    ErrorCode HandleMemberJoined(uint32_t session_id, uint32_t seat, uint32_t member_id);
    ErrorCode HandleMemberLeft(uint32_t session_id, uint32_t seat, uint32_t member_id);
    ErrorCode SettleMultiplayerSession(uint32_t session_id, bool succeeded);

    void ClearSessions() { sessions_.clear(); }
    const HubQuestSession* GetSession(uint32_t session_id) const noexcept;
    void Clear();

private:
    QuestRegistry& quest_registry_;
    QuestLifecycle& quest_lifecycle_;
    EventDispatcher& events_;
    IQuestHostBridge* bridge_ = nullptr;
    const CghApiV1* cgh_api_ = nullptr;

    uint32_t next_session_id_ = 1;
    std::unordered_map<std::string, HubQuestBoardBinding> board_bindings_;
    std::unordered_map<uint32_t, HubQuestSession> sessions_;
};

} // namespace CustomQuestCommission
