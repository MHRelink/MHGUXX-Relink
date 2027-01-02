#pragma once

#include "CustomQuestCommission/CommissionLifecycle.hpp"
#include "CustomQuestCommission/CommissionRegistry.hpp"
#include "CustomQuestCommission/EventDispatcher.hpp"
#include "CustomQuestCommission/NativeQuestBridge.hpp"
#include "CustomQuestCommission/ProgressTracker.hpp"
#include "CustomQuestCommission/ProgressionReward.hpp"
#include "CustomQuestCommission/ProviderRegistry.hpp"
#include "CustomQuestCommission/QuestLifecycle.hpp"
#include "CustomQuestCommission/QuestRegistry.hpp"
#include "CustomQuestCommission/SaveAdapter.hpp"
#include "CustomQuestCommission/Types.hpp"
#include "CustomQuestCommission/VillageHubIntegration.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

struct RmHostApi;

namespace CustomQuestCommission {

class QuestCommissionManager {
public:
    static QuestCommissionManager& Instance();

    QuestCommissionManager(const QuestCommissionManager&) = delete;
    QuestCommissionManager& operator=(const QuestCommissionManager&) = delete;

    // Lifecycle
    ErrorCode Initialize(const RmHostApi* api);
    ErrorCode InitializeWithBridge(std::shared_ptr<IQuestHostBridge> bridge);
    void Shutdown();

    bool IsInitialized() const noexcept { return initialized_; }
    LifecyclePhase GetLifecyclePhase() const noexcept { return phase_; }
    const std::string& GetLastError() const noexcept { return last_error_; }
    void SetActiveSaveSlot(uint8_t slot) noexcept { active_save_slot_ = slot; }
    uint8_t GetActiveSaveSlot() const noexcept { return active_save_slot_; }
    void Tick(double dt = 0.0);

    // High-level provider / quest / commission operations
    ErrorCode RegisterProvider(const ProviderDescriptor& descriptor);
    ErrorCode UnregisterProvider(const std::string& provider_id);

    ErrorCode RegisterQuest(const QuestDescriptor& descriptor);
    ErrorCode UnregisterQuest(const std::string& quest_id, const std::string& provider_id = {});
    ErrorCode AcceptQuest(const std::string& quest_id);
    ErrorCode StartQuest(const std::string& quest_id);
    ErrorCode CancelQuest(const std::string& quest_id, const std::string& reason = {});

    ErrorCode RegisterCommission(const CommissionDescriptor& descriptor);
    ErrorCode UnregisterCommission(const std::string& commission_id, const std::string& provider_id = {});
    ErrorCode AcceptCommission(const std::string& commission_id, const std::string& issuer_npc_id = {});
    ErrorCode ReportCommission(const std::string& commission_id, const std::string& issuer_npc_id = {});
    ErrorCode CancelCommission(const std::string& commission_id, const std::string& reason = {});

    ErrorCode SaveProgress(uint8_t slot = 0xFF);
    ErrorCode LoadProgress(uint8_t slot = 0xFF);

    // Flush registered custom quests to Relink's `rm_native_register_content_v1`.
    ErrorCode FlushContentRegistration();

    // Subsystem accessors
    ProviderRegistry& Providers() noexcept { return providers_; }
    EventDispatcher& Events() noexcept { return events_; }
    QuestRegistry& Quests() noexcept { return quest_registry_; }
    QuestLifecycle& QuestStates() noexcept { return quest_lifecycle_; }
    CommissionRegistry& Commissions() noexcept { return commission_registry_; }
    CommissionLifecycle& CommissionStates() noexcept { return commission_lifecycle_; }
    ProgressionManager& Progression() noexcept { return progression_; }
    RewardManager& Rewards() noexcept { return rewards_; }
    ProgressTracker& Tracker() noexcept { return tracker_; }
    VillageIntegrationAdapter& Village() noexcept { return village_; }
    GatheringHubIntegrationAdapter& GatheringHub() noexcept { return hub_; }
    IQuestHostBridge* Bridge() const noexcept { return bridge_.get(); }

private:
    QuestCommissionManager();
    ~QuestCommissionManager();

    ErrorCode EnsureGameThread() const noexcept;
    void SetError(ErrorCode code, const std::string& msg);

    bool initialized_ = false;
    LifecyclePhase phase_ = LifecyclePhase::Uninitialized;
    std::thread::id game_thread_id_{};
    uint8_t active_save_slot_ = 0;
    std::string last_error_;
    std::shared_ptr<IQuestHostBridge> bridge_;

    ProviderRegistry providers_;
    EventDispatcher events_;
    QuestRegistry quest_registry_;
    QuestLifecycle quest_lifecycle_;
    CommissionRegistry commission_registry_;
    CommissionLifecycle commission_lifecycle_;
    ProgressionManager progression_;
    RewardManager rewards_;
    ProgressTracker tracker_;
    VillageIntegrationAdapter village_;
    GatheringHubIntegrationAdapter hub_;
};

} // namespace CustomQuestCommission
