// Reference Provider A: Generic Custom Village Quest Provider.
// Demonstrates registering a custom quest, binding it to a village quest list,
// accepting and launching via the native sQuestSelector path, completing it,
// settling rewards, and persisting completion state.
#include "CustomQuestCommission/CustomQuestCommission.hpp"
#include "../../tests/MockQuestRelinkHost.hpp"

#include <cstdio>
#include <memory>

using namespace CustomQuestCommission;

struct ExampleRewardSink : public IRewardDeliveryHandler {
    uint32_t total_zenny = 0;
    ErrorCode DeliverReward(const RewardGrantRecord& rec) override {
        total_zenny += rec.zenny;
        std::printf("[Provider A] Reward settled: %s (+%uz, +%u HR pts)\n",
                    rec.reward_id.c_str(), rec.zenny, rec.hr_points);
        return ErrorCode::Ok;
    }
};

int main() {
    MockQuestRelinkHost host;
    host.SetupDefaults();
    auto bridge = std::make_shared<MockQuestBridge>(host);
    auto& mgr = QuestCommissionManager::Instance();

    if (mgr.InitializeWithBridge(bridge) != ErrorCode::Ok) return 1;
    auto rewards = std::make_shared<ExampleRewardSink>();
    mgr.Rewards().SetDeliveryHandler(rewards);

    // 1. Register generic village quest provider
    ProviderDescriptor provider;
    provider.provider_id = "sample-village-provider";
    provider.display_name = "Sample Village Quest Provider";
    if (mgr.RegisterProvider(provider) != ErrorCode::Ok) return 2;

    // 2. Register custom village quest (native ID >= 10,000,000)
    QuestDescriptor quest;
    quest.quest_id = "sample-village-provider:alpine_patrol";
    quest.provider_id = provider.provider_id;
    quest.quest_type = QuestType::Hunt;
    quest.display_name = "Alpine Patrol";
    quest.description = "Clear the roaming threat near the outpost.";
    quest.category = QuestCategory::Village;
    quest.rank = {RankTier::Low, 2};
    quest.map_id = 3;
    quest.time_limit = 3000;
    quest.player_limit = 1;
    quest.reward_definition.reward_id = "rwd:alpine_patrol";
    quest.reward_definition.zenny = 2800;
    quest.reward_definition.hr_points = 150;
    quest.unlock_conditions.always_unlocked = true;
    quest.native_quest_binding.native_quest_id = 10101001u;
    quest.native_quest_binding.group[0] = 1;
    quest.objective_definitions.push_back({"obj_main", "Hunt target", "hunt", 101, 1, false, false, {}});
    if (mgr.RegisterQuest(quest) != ErrorCode::Ok) return 3;

    // 3. Bind quest to village entry & accept
    const std::string village_key = "sample-village-provider/alpine_outpost";
    mgr.Village().BindVillageQuestList(village_key, "entry.village_counter", {quest.quest_id});
    if (mgr.AcceptQuest(quest.quest_id) != ErrorCode::Ok) return 4;
    if (mgr.StartQuest(quest.quest_id) != ErrorCode::Ok) return 5;
    std::printf("[Provider A] Launched native quest %u via sQuestSelector.\n", host.last_departed_native_id);

    // 4. Simulate native quest execution, win, settle, and save
    host.EnterQuest(10101001u, 3, 2800, 2950);
    host.SetObjective(0, 0x20u, 101, 0, 1);
    mgr.Tick(0.016);
    bridge->callbacks.on_quest_end(10101001u, 3u, 0u);

    if (mgr.SaveProgress(0) != ErrorCode::Ok) return 6;
    const auto* st = mgr.QuestStates().GetState(quest.quest_id);
    if (!st || st->state != QuestState::Completed || st->completion_count != 1) return 7;

    std::printf("[Provider A] Completed and saved! total_zenny=%u\n", rewards->total_zenny);
    mgr.Shutdown();
    return 0;
}
