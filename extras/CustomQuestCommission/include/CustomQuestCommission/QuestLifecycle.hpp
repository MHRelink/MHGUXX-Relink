#pragma once

#include "CustomQuestCommission/EventDispatcher.hpp"
#include "CustomQuestCommission/NativeQuestBridge.hpp"
#include "CustomQuestCommission/QuestRegistry.hpp"
#include "CustomQuestCommission/QuestTypes.hpp"
#include "CustomQuestCommission/Types.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace CustomQuestCommission {

class QuestLifecycle {
public:
    QuestLifecycle(QuestRegistry& registry, EventDispatcher& events);

    void SetBridge(IQuestHostBridge* bridge) noexcept { bridge_ = bridge; }

    ErrorCode TrackQuest(const std::string& quest_id);
    ErrorCode UntrackQuest(const std::string& quest_id);

    ErrorCode SetUnlocked(const std::string& quest_id, bool unlocked, const std::string& reason = {});
    ErrorCode AcceptQuest(const std::string& quest_id);
    ErrorCode CancelQuest(const std::string& quest_id, const std::string& reason = {});
    ErrorCode PrepareQuest(const std::string& quest_id);
    ErrorCode StartQuest(const std::string& quest_id);
    ErrorCode UpdateObjectiveProgress(const std::string& quest_id,
                                      const std::string& objective_id,
                                      uint32_t current_value);
    ErrorCode BeginSettling(const std::string& quest_id, bool succeeded, const std::string& reason = {});
    ErrorCode CompleteQuest(const std::string& quest_id);
    ErrorCode FailQuest(const std::string& quest_id, const std::string& reason = {});
    ErrorCode RecoverAbnormalExit(const std::string& quest_id, const std::string& reason = {});
    ErrorCode ResetForReplay(const std::string& quest_id);

    // Driven by live MHGU 1.4.0 native snapshot polling.
    void SyncFromNativeSnapshot(const NativeQuestRuntimeSnapshot& snapshot);
    void HandleNativeQuestEnd(uint32_t native_quest_id, uint8_t end_state, uint8_t end_reason);

    QuestRuntimeState* GetStateMutable(const std::string& quest_id) noexcept;
    const QuestRuntimeState* GetState(const std::string& quest_id) const noexcept;
    const std::unordered_map<std::string, QuestRuntimeState>& AllStates() const noexcept { return states_; }
    const std::string& ActiveQuestId() const noexcept { return active_quest_id_; }
    void ClearActiveQuestId() noexcept { active_quest_id_.clear(); }

    void ResetForLoad();
    void ImportState(const QuestRuntimeState& state);
    void Clear();

    static bool IsValidTransition(QuestState from, QuestState to) noexcept;

private:
    void ObserveNativeStart(const QuestDescriptor& desc, QuestRuntimeState& state);
    void InitObjectives(const QuestDescriptor& desc, QuestRuntimeState& state);
    void EmitQuestEvent(EventType type,
                        const QuestDescriptor& desc,
                        QuestState prev,
                        QuestState curr,
                        const std::string& reason = {},
                        ErrorCode err = ErrorCode::Ok);

    QuestRegistry& registry_;
    EventDispatcher& events_;
    IQuestHostBridge* bridge_ = nullptr;
    std::unordered_map<std::string, QuestRuntimeState> states_;
    std::string active_quest_id_;
    bool settling_success_ = false;
    std::string settling_reason_;
};

} // namespace CustomQuestCommission
