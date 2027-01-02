#pragma once

#include "CustomQuestCommission/CommissionLifecycle.hpp"
#include "CustomQuestCommission/NativeQuestBridge.hpp"
#include "CustomQuestCommission/ProgressionReward.hpp"
#include "CustomQuestCommission/QuestLifecycle.hpp"
#include "CustomQuestCommission/Types.hpp"

#include <cstdint>
#include <string>

namespace CustomQuestCommission {

class SaveAdapter {
public:
    static constexpr uint32_t kSchemaVersion = 1u;
    static constexpr uint32_t kMaxSaveBytes = 2u * 1024u * 1024u;

    static std::string SidecarPathForSlot(uint8_t slot);

    static std::string Serialize(const ProgressionState& progression,
                                 const QuestLifecycle& quests,
                                 const CommissionLifecycle& commissions);

    static ErrorCode Deserialize(const std::string& json_text,
                                 ProgressionState& out_progression,
                                 std::vector<QuestRuntimeState>& out_quests,
                                 std::vector<CommissionRuntimeState>& out_commissions);

    static ErrorCode SaveToHost(IQuestHostBridge* bridge,
                                uint8_t slot,
                                const ProgressionState& progression,
                                const QuestLifecycle& quests,
                                const CommissionLifecycle& commissions);

    static ErrorCode LoadFromHost(IQuestHostBridge* bridge,
                                  uint8_t slot,
                                  ProgressionState& out_progression,
                                  QuestLifecycle& quests,
                                  CommissionLifecycle& commissions);
};

} // namespace CustomQuestCommission
