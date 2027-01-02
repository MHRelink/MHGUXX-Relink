// Reference Provider B: Generic NPC Commission Chain with Restart Recovery.
// Demonstrates an NPC issuing a commission linked to a custom quest, automatic
// commission progress update on quest completion, NPC report + reward claim,
// unlocking Stage 2 (non-quest commission), saving, shutting down, and
// recovering full progress across a simulated restart.
#include "CustomQuestCommission/CustomQuestCommission.hpp"
#include "../../tests/MockQuestRelinkHost.hpp"

#include <cstdio>
#include <memory>

using namespace CustomQuestCommission;

static void RegisterAll(QuestCommissionManager& mgr, const std::string& village_key) {
    mgr.RegisterProvider({"sample-guild-provider", "Sample Guild Provider", "1.0.0", {}, {}});

    QuestDescriptor q;
    q.quest_id = "sample-guild-provider:survey_hunt";
    q.provider_id = "sample-guild-provider";
    q.quest_type = QuestType::Hunt;
    q.display_name = "Survey Hunt";
    q.description = "Gather field data by hunting a roaming monster.";
    q.category = QuestCategory::Village;
    q.rank = {RankTier::Low, 3};
    q.map_id = 1;
    q.reward_definition.zenny = 3000;
    q.unlock_conditions.always_unlocked = true;
    q.native_quest_binding.native_quest_id = 10102001u;
    q.objective_definitions.push_back({"obj_hunt", "Hunt target", "hunt", 101, 1, false, false, {}});
    mgr.RegisterQuest(q);

    CommissionDescriptor c1;
    c1.commission_id = "sample-guild-provider:stage_1";
    c1.provider_id = "sample-guild-provider";
    c1.issuer_npc_id = "npc.guild_clerk";
    c1.display_name = "Field Survey I";
    c1.description = "Complete the Survey Hunt and report back.";
    c1.commission_type = CommissionType::NpcHunt;
    c1.acceptance_conditions.always_available = true;
    c1.linked_quest_ids = {q.quest_id};
    c1.reward_definition.reward_id = "rwd:stage_1";
    c1.reward_definition.zenny = 1200;
    c1.unlocks_commission_ids = {"sample-guild-provider:stage_2"};
    mgr.RegisterCommission(c1);

    CommissionDescriptor c2;
    c2.commission_id = "sample-guild-provider:stage_2";
    c2.provider_id = "sample-guild-provider";
    c2.issuer_npc_id = "npc.guild_clerk";
    c2.display_name = "Field Report II";
    c2.description = "Non-quest follow-up investigation report.";
    c2.commission_type = CommissionType::NpcInvestigation;
    c2.prerequisite_commission_ids = {c1.commission_id};
    c2.objective_definitions.push_back({"obj_notes", "Deliver field notes", "investigate", 0, 1, false, false, {}});
    c2.reward_definition.reward_id = "rwd:stage_2";
    c2.reward_definition.zenny = 800;
    mgr.RegisterCommission(c2);

    mgr.Village().BindNpcCommission(village_key, "npc.guild_clerk", c1.commission_id);
    mgr.Village().BindNpcCommission(village_key, "npc.guild_clerk", c2.commission_id);
}

int main() {
    MockQuestRelinkHost host;
    host.SetupDefaults();
    const std::string village_key = "sample-guild-provider/base_camp";
    auto& mgr = QuestCommissionManager::Instance();

    // Session 1: Accept -> Run Quest -> Complete -> Report -> Unlock Stage 2 -> Save
    auto bridge1 = std::make_shared<MockQuestBridge>(host);
    if (mgr.InitializeWithBridge(bridge1) != ErrorCode::Ok) return 1;
    RegisterAll(mgr, village_key);

    if (mgr.AcceptCommission("sample-guild-provider:stage_1", "npc.guild_clerk") != ErrorCode::Ok) return 2;
    if (mgr.AcceptQuest("sample-guild-provider:survey_hunt") != ErrorCode::Ok) return 3;
    if (mgr.StartQuest("sample-guild-provider:survey_hunt") != ErrorCode::Ok) return 4;
    bridge1->callbacks.on_quest_end(10102001u, 3u, 0u);

    if (mgr.Village().ResolveNpcDialogueState("npc.guild_clerk") !=
        NpcDialogueState::HasReadyToReportCommission) return 5;
    if (mgr.ReportCommission("sample-guild-provider:stage_1", "npc.guild_clerk") != ErrorCode::Ok) return 6;
    if (mgr.CommissionStates().GetState("sample-guild-provider:stage_2")->state !=
        CommissionState::Available) return 7;
    if (mgr.SaveProgress(0) != ErrorCode::Ok) return 8;
    std::printf("[Provider B] Session 1: Stage 1 reported, Stage 2 unlocked, progress saved.\n");
    mgr.Shutdown();

    // Session 2: Simulated restart -> Load progress -> Verify recovery
    auto bridge2 = std::make_shared<MockQuestBridge>(host);
    if (mgr.InitializeWithBridge(bridge2) != ErrorCode::Ok) return 9;
    RegisterAll(mgr, village_key);
    if (mgr.LoadProgress(0) != ErrorCode::Ok) return 10;

    const auto* st1 = mgr.CommissionStates().GetState("sample-guild-provider:stage_1");
    const auto* st2 = mgr.CommissionStates().GetState("sample-guild-provider:stage_2");
    if (!st1 || st1->state != CommissionState::Rewarded || st1->completion_count != 1) return 11;
    if (!st2 || st2->state != CommissionState::Available) return 12;

    std::printf("[Provider B] Session 2: Restart recovery verified (stage_1=REWARDED, stage_2=AVAILABLE).\n");
    mgr.Shutdown();
    return 0;
}
