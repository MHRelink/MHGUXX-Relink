#pragma once

#include "CustomQuestCommission/CommissionLifecycle.hpp"
#include "CustomQuestCommission/CommissionRegistry.hpp"
#include "CustomQuestCommission/EventDispatcher.hpp"
#include "CustomQuestCommission/QuestLifecycle.hpp"
#include "CustomQuestCommission/QuestRegistry.hpp"
#include "CustomQuestCommission/Types.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace CustomQuestCommission {

struct ProgressionState {
    uint16_t hunter_rank = 1;
    std::string current_village_key;
    std::unordered_map<std::string, uint32_t> quest_completions;
    std::unordered_map<std::string, uint32_t> commission_completions;
    std::unordered_set<std::string> flags;
    std::unordered_set<std::string> unlocked_urgent_quests;
    std::unordered_set<std::string> unlocked_facilities;
    std::unordered_set<std::string> claimed_one_time_rewards;
    std::unordered_map<uint32_t, uint8_t> unlocked_star_tiers; // key = static_cast<uint32_t>(QuestCategory)
};

class ProgressionManager {
public:
    ProgressionManager(QuestRegistry& quest_registry,
                       QuestLifecycle& quest_lifecycle,
                       CommissionRegistry& commission_registry,
                       CommissionLifecycle& commission_lifecycle);

    void SetHunterRank(uint16_t hr);
    uint16_t GetHunterRank() const noexcept { return state_.hunter_rank; }

    void SetCurrentVillageKey(const std::string& village_key) { state_.current_village_key = village_key; }
    const std::string& GetCurrentVillageKey() const noexcept { return state_.current_village_key; }

    void SetFlag(const std::string& flag);
    bool HasFlag(const std::string& flag) const noexcept;
    void UnlockStarTier(QuestCategory category, uint8_t star_level);
    uint8_t GetUnlockedStarTier(QuestCategory category) const noexcept;
    void UnlockUrgentQuest(const std::string& quest_id);
    bool IsUrgentQuestUnlocked(const std::string& quest_id) const noexcept;
    void UnlockFacility(const std::string& facility_id);
    bool IsFacilityUnlocked(const std::string& facility_id) const noexcept;

    void RecordQuestCompleted(const std::string& quest_id);
    void RecordCommissionRewarded(const std::string& commission_id);

    bool EvaluateQuestUnlocked(const QuestDescriptor& desc) const;
    bool EvaluateCommissionAvailable(const CommissionDescriptor& desc) const;

    // Re-evaluates all quests and commissions, transitioning newly satisfied entries.
    void RefreshAllUnlocks();

    const ProgressionState& State() const noexcept { return state_; }
    ProgressionState& StateMutable() noexcept { return state_; }
    void ReplaceState(const ProgressionState& s) { state_ = s; }
    void Clear();

private:
    QuestRegistry& quest_registry_;
    QuestLifecycle& quest_lifecycle_;
    CommissionRegistry& commission_registry_;
    CommissionLifecycle& commission_lifecycle_;
    ProgressionState state_;
};

struct RewardGrantRecord {
    std::string reward_id;
    std::string source_kind; // "quest" or "commission"
    std::string source_id;
    uint32_t zenny = 0;
    uint32_t hr_points = 0;
    uint32_t wycademy_points = 0;
    bool one_time = false;
    std::vector<RewardItem> items;
    std::vector<std::string> unlock_flags;
};

class IRewardDeliveryHandler {
public:
    virtual ~IRewardDeliveryHandler() = default;
    // Delivers rewards to the player / mod backend. Returns Ok if handled.
    virtual ErrorCode DeliverReward(const RewardGrantRecord& record) = 0;
};

class RewardManager {
public:
    RewardManager(ProgressionManager& progression, EventDispatcher& events);

    void SetDeliveryHandler(std::shared_ptr<IRewardDeliveryHandler> handler) { handler_ = std::move(handler); }

    ErrorCode GrantReward(const RewardDefinition& def,
                          const std::string& source_kind,
                          const std::string& source_id,
                          const std::string& provider_id,
                          uint32_t override_zenny = 0,
                          bool use_override_zenny = false);

    bool IsOneTimeClaimed(const std::string& reward_id) const noexcept;
    const std::vector<RewardGrantRecord>& History() const noexcept { return history_; }
    void Clear();

private:
    ProgressionManager& progression_;
    EventDispatcher& events_;
    std::shared_ptr<IRewardDeliveryHandler> handler_;
    std::vector<RewardGrantRecord> history_;
};

} // namespace CustomQuestCommission
