#pragma once

#include "CustomQuestCommission/CommissionRegistry.hpp"
#include "CustomQuestCommission/CommissionTypes.hpp"
#include "CustomQuestCommission/EventDispatcher.hpp"
#include "CustomQuestCommission/Types.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace CustomQuestCommission {

class CommissionLifecycle {
public:
    CommissionLifecycle(CommissionRegistry& registry, EventDispatcher& events);

    ErrorCode TrackCommission(const std::string& commission_id);
    ErrorCode UntrackCommission(const std::string& commission_id);

    ErrorCode UnlockCommission(const std::string& commission_id, const std::string& reason = {});
    ErrorCode AcceptCommission(const std::string& commission_id, const std::string& issuer_npc_id = {});
    ErrorCode AdvanceObjective(const std::string& commission_id,
                               const std::string& objective_id,
                               uint32_t delta_or_value,
                               bool is_absolute = false);
    ErrorCode MarkLinkedQuestCompleted(const std::string& commission_id, const std::string& quest_id);
    ErrorCode MarkReadyToReport(const std::string& commission_id, const std::string& reason = {});
    ErrorCode ReportAndClaimReward(const std::string& commission_id, const std::string& issuer_npc_id = {});
    ErrorCode FailCommission(const std::string& commission_id, const std::string& reason = {});
    ErrorCode CancelCommission(const std::string& commission_id, const std::string& reason = {});
    ErrorCode ExpireCommission(const std::string& commission_id, const std::string& reason = {});
    ErrorCode ResetRepeatable(const std::string& commission_id);
    void TickExpiration(double dt_seconds);

    CommissionRuntimeState* GetStateMutable(const std::string& commission_id) noexcept;
    const CommissionRuntimeState* GetState(const std::string& commission_id) const noexcept;
    const std::unordered_map<std::string, CommissionRuntimeState>& AllStates() const noexcept { return states_; }

    void ResetForLoad();
    void ImportState(const CommissionRuntimeState& state);
    void Clear();

    static bool IsValidTransition(CommissionState from, CommissionState to) noexcept;

private:
    void InitObjectives(const CommissionDescriptor& desc, CommissionRuntimeState& state);
    void CheckReadyToReport(const CommissionDescriptor& desc, CommissionRuntimeState& state);
    void EmitStoryEvents(const CommissionDescriptor& desc, StoryTriggerPhase phase);
    void EmitCommissionEvent(EventType type,
                             const CommissionDescriptor& desc,
                             CommissionState prev,
                             CommissionState curr,
                             const std::string& reason = {},
                             const std::string& objective_id = {},
                             uint32_t progress_cur = 0,
                             uint32_t progress_req = 0);

    CommissionRegistry& registry_;
    EventDispatcher& events_;
    std::unordered_map<std::string, CommissionRuntimeState> states_;
    std::unordered_map<std::string, double> elapsed_accum_;
};

} // namespace CustomQuestCommission
