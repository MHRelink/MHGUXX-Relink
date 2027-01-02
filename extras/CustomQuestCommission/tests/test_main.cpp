#include "CustomQuestCommission/CustomQuestCommission.hpp"
#include "MockQuestRelinkHost.hpp"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

using namespace CustomQuestCommission;

static int g_tests_passed = 0;

#define CHECK(cond)                                                                         \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond);          \
            std::exit(1);                                                                   \
        }                                                                                   \
    } while (0)

#define RUN_TEST(fn)                                                                        \
    do {                                                                                    \
        fn();                                                                               \
        ++g_tests_passed;                                                                   \
        std::printf("[PASS] %s\n", #fn);                                                    \
    } while (0)

struct RecordingRewardHandler : public IRewardDeliveryHandler {
    std::vector<RewardGrantRecord> granted;
    ErrorCode DeliverReward(const RewardGrantRecord& rec) override {
        granted.push_back(rec);
        return ErrorCode::Ok;
    }
};

static QuestDescriptor MakeSampleQuest(const std::string& provider,
                                       const std::string& id,
                                       uint32_t native_id,
                                       const std::string& name,
                                       QuestCategory cat = QuestCategory::Village,
                                       uint8_t stars = 1,
                                       bool always_unlocked = true) {
    QuestDescriptor q;
    q.quest_id = id;
    q.provider_id = provider;
    q.quest_type = QuestType::Hunt;
    q.display_name = name;
    q.description = "Sample quest description";
    q.category = cat;
    q.rank.tier = RankTier::Low;
    q.rank.stars = stars;
    q.map_id = 1;
    q.time_limit = 3000;
    q.player_limit = 4;
    q.reward_definition.reward_id = "rwd:" + id;
    q.reward_definition.zenny = 2400;
    q.reward_definition.hr_points = 120;
    q.unlock_conditions.always_unlocked = always_unlocked;
    q.native_quest_binding.native_quest_id = native_id;
    q.native_quest_binding.group[0] = 1;
    ObjectiveDefinition obj;
    obj.objective_id = "obj_main";
    obj.description = "Hunt target monster";
    obj.kind = "hunt";
    obj.target_entity_id = 101;
    obj.required_count = 1;
    q.objective_definitions.push_back(obj);
    q.custom_fields["theme"] = "frontier";
    return q;
}

static void TestProviderRegistryAndDependencies() {
    auto& mgr = QuestCommissionManager::Instance();
    MockQuestRelinkHost host;
    host.SetupDefaults();
    auto bridge = std::make_shared<MockQuestBridge>(host);
    CHECK(mgr.InitializeWithBridge(bridge) == ErrorCode::Ok);

    ProviderDescriptor base;
    base.provider_id = "provider-base";
    base.display_name = "Base Provider";
    CHECK(mgr.RegisterProvider(base) == ErrorCode::Ok);
    CHECK(mgr.RegisterProvider(base) == ErrorCode::AlreadyExists);

    ProviderDescriptor child;
    child.provider_id = "provider-child";
    child.display_name = "Child Provider";
    child.dependencies.push_back("missing-dep");
    CHECK(mgr.RegisterProvider(child) == ErrorCode::PrerequisiteNotMet);

    child.dependencies = {"provider-base"};
    CHECK(mgr.RegisterProvider(child) == ErrorCode::Ok);
    CHECK(mgr.UnregisterProvider("provider-base") == ErrorCode::InvalidState);
    CHECK(mgr.UnregisterProvider("provider-child") == ErrorCode::Ok);
    CHECK(mgr.UnregisterProvider("provider-base") == ErrorCode::Ok);

    mgr.Shutdown();
}

static void TestQuestCrudRetailProtectionAndContentJson() {
    auto& mgr = QuestCommissionManager::Instance();
    MockQuestRelinkHost host;
    host.SetupDefaults();
    auto bridge = std::make_shared<MockQuestBridge>(host);
    CHECK(mgr.InitializeWithBridge(bridge) == ErrorCode::Ok);

    ProviderDescriptor p{"mod-alpha", "Mod Alpha", "1.0.0", {}, {}};
    CHECK(mgr.RegisterProvider(p) == ErrorCode::Ok);

    // Retail ID (< 10,000,000) must be rejected.
    QuestDescriptor retail = MakeSampleQuest("mod-alpha", "mod-alpha:bad_retail", 101u, "Bad");
    CHECK(mgr.RegisterQuest(retail) == ErrorCode::RetailIdProtected);

    QuestDescriptor q = MakeSampleQuest("mod-alpha", "mod-alpha:q1", 10100001u, "Alpine Hunt", QuestCategory::Village, 2, true);
    CHECK(mgr.RegisterQuest(q) == ErrorCode::Ok);
    CHECK(mgr.Quests().HasQuest("mod-alpha:q1"));
    CHECK(mgr.Quests().FindByNativeQuestId(10100001u) != nullptr);

    // Wrong provider cannot modify/unregister.
    CHECK(mgr.UnregisterQuest("mod-alpha:q1", "other-mod") == ErrorCode::ProviderOwnershipMismatch);
    CHECK(mgr.Quests().UpdateQuestDescription("mod-alpha:q1", "Updated Name", "Updated Desc", "mod-alpha") == ErrorCode::Ok);
    CHECK(mgr.Quests().GetQuest("mod-alpha:q1")->display_name == "Updated Name");
    CHECK(mgr.Quests().GetQuest("mod-alpha:q1")->custom_fields.at("theme") == "frontier");

    // Verify Relink content JSON generation and submission.
    CHECK(mgr.FlushContentRegistration() == ErrorCode::Ok);
    CHECK(host.registered_content_batches.size() == 1);
    const std::string& json = host.registered_content_batches[0];
    CHECK(json.find("\"quest_id\":10100001") != std::string::npos);
    CHECK(json.find("\"category\":\"village\"") != std::string::npos);

    mgr.Shutdown();
}

static void TestQuestLifecycleAndRecovery() {
    auto& mgr = QuestCommissionManager::Instance();
    MockQuestRelinkHost host;
    host.SetupDefaults();
    auto bridge = std::make_shared<MockQuestBridge>(host);
    CHECK(mgr.InitializeWithBridge(bridge) == ErrorCode::Ok);
    auto rwd = std::make_shared<RecordingRewardHandler>();
    mgr.Rewards().SetDeliveryHandler(rwd);

    CHECK(mgr.RegisterProvider({"mod-lc", "Lifecycle", "1.0.0", {}, {}}) == ErrorCode::Ok);
    CHECK(mgr.RegisterQuest(MakeSampleQuest("mod-lc", "mod-lc:hunt1", 10100010u, "Hunt 1")) == ErrorCode::Ok);
    CHECK(mgr.QuestStates().GetState("mod-lc:hunt1")->state == QuestState::Available);

    // Accept -> Cancel -> re-Accept
    CHECK(mgr.AcceptQuest("mod-lc:hunt1") == ErrorCode::Ok);
    CHECK(host.last_accepted_native_id == 10100010u);
    CHECK(mgr.CancelQuest("mod-lc:hunt1", "changed_mind") == ErrorCode::Ok);
    CHECK(mgr.QuestStates().GetState("mod-lc:hunt1")->state == QuestState::Available);
    CHECK(mgr.QuestStates().GetState("mod-lc:hunt1")->cancel_count == 1);

    // Accept -> Start (Preparing -> Running) -> Native Snapshot -> Native End (Won)
    CHECK(mgr.AcceptQuest("mod-lc:hunt1") == ErrorCode::Ok);
    CHECK(mgr.StartQuest("mod-lc:hunt1") == ErrorCode::Ok);
    CHECK(host.last_departed_native_id == 10100010u);
    CHECK(mgr.QuestStates().GetState("mod-lc:hunt1")->state == QuestState::Running);

    host.EnterQuest(10100010u, 1, 3200, 2900);
    host.SetObjective(0, 0x20u, 101, 0, 1);
    mgr.Tick(0.016);
    CHECK(mgr.QuestStates().GetState("mod-lc:hunt1")->objective_progress[0].completed);
    CHECK(mgr.QuestStates().GetState("mod-lc:hunt1")->current_reward_zenny == 3200);

    bridge->callbacks.on_quest_end(10100010u, 3u, 0u);
    CHECK(mgr.QuestStates().GetState("mod-lc:hunt1")->state == QuestState::Completed);
    CHECK(mgr.QuestStates().GetState("mod-lc:hunt1")->completion_count == 1);
    CHECK(rwd->granted.size() == 1);
    CHECK(rwd->granted[0].zenny == 3200);

    // Fail path
    CHECK(mgr.AcceptQuest("mod-lc:hunt1") == ErrorCode::Ok);
    CHECK(mgr.StartQuest("mod-lc:hunt1") == ErrorCode::Ok);
    bridge->callbacks.on_quest_end(10100010u, 5u, 1u);
    CHECK(mgr.QuestStates().GetState("mod-lc:hunt1")->state == QuestState::Failed);
    CHECK(mgr.QuestStates().GetState("mod-lc:hunt1")->failure_count == 1);

    // Abnormal exit recovery
    CHECK(mgr.AcceptQuest("mod-lc:hunt1") == ErrorCode::Ok);
    CHECK(mgr.StartQuest("mod-lc:hunt1") == ErrorCode::Ok);
    bridge->callbacks.on_quest_return(10100010u);
    CHECK(mgr.QuestStates().GetState("mod-lc:hunt1")->state == QuestState::Available);
    CHECK(mgr.QuestStates().ActiveQuestId().empty());

    mgr.Shutdown();
}

static void TestCommissionMappingsChainsAndAllTypes() {
    auto& mgr = QuestCommissionManager::Instance();
    MockQuestRelinkHost host;
    host.SetupDefaults();
    auto bridge = std::make_shared<MockQuestBridge>(host);
    CHECK(mgr.InitializeWithBridge(bridge) == ErrorCode::Ok);

    int story_events = 0;
    mgr.Events().Subscribe(EventType::OnStoryEventTriggered, [&](const EventData&) { ++story_events; });

    CHECK(mgr.RegisterProvider({"mod-com", "Commission Mod", "1.0.0", {}, {}}) == ErrorCode::Ok);
    CHECK(mgr.RegisterQuest(MakeSampleQuest("mod-com", "mod-com:q1", 10100101u, "Q1")) == ErrorCode::Ok);
    CHECK(mgr.RegisterQuest(MakeSampleQuest("mod-com", "mod-com:q2", 10100102u, "Q2")) == ErrorCode::Ok);

    // Verify all 12 CommissionType enum values have non-empty strings.
    for (uint32_t i = 0; i <= 11; ++i) {
        CHECK(std::strlen(CommissionTypeToString(static_cast<CommissionType>(i))) > 0);
    }

    // 1:0 Pure non-quest commission
    CommissionDescriptor c0;
    c0.commission_id = "mod-com:deliver_herbs";
    c0.provider_id = "mod-com";
    c0.issuer_npc_id = "npc.herbalist";
    c0.display_name = "Herb Delivery";
    c0.commission_type = CommissionType::NpcDelivery;
    c0.acceptance_conditions.always_available = true;
    c0.objective_definitions.push_back({"obj_herbs", "Deliver 3 herbs", "deliver", 1, 3, false, false, {}});
    c0.reward_definition.reward_id = "rwd:herbs";
    c0.reward_definition.zenny = 500;
    c0.story_event_references.push_back({"evt.herbs_done", StoryTriggerPhase::OnRewarded, {}});
    CHECK(mgr.RegisterCommission(c0) == ErrorCode::Ok);

    // Wrong NPC cannot accept
    CHECK(mgr.AcceptCommission("mod-com:deliver_herbs", "npc.wrong") == ErrorCode::IssuerMismatch);
    CHECK(mgr.AcceptCommission("mod-com:deliver_herbs", "npc.herbalist") == ErrorCode::Ok);
    CHECK(mgr.Tracker().ReportNonQuestObjective("mod-com:deliver_herbs", "obj_herbs", 3, true) == ErrorCode::Ok);
    CHECK(mgr.CommissionStates().GetState("mod-com:deliver_herbs")->state == CommissionState::ReadyToReport);
    CHECK(mgr.ReportCommission("mod-com:deliver_herbs", "npc.herbalist") == ErrorCode::Ok);
    CHECK(mgr.CommissionStates().GetState("mod-com:deliver_herbs")->state == CommissionState::Rewarded);
    CHECK(story_events == 1);

    // 1:N Commission (requires BOTH q1 and q2) + N:1 (c_shared also links q1)
    CommissionDescriptor c_multi;
    c_multi.commission_id = "mod-com:dual_hunt";
    c_multi.provider_id = "mod-com";
    c_multi.issuer_npc_id = "npc.chief";
    c_multi.display_name = "Dual Hunt";
    c_multi.commission_type = CommissionType::MultiStage;
    c_multi.acceptance_conditions.always_available = true;
    c_multi.linked_quest_ids = {"mod-com:q1", "mod-com:q2"};
    c_multi.completion_conditions.require_all_linked_quests = true;
    c_multi.unlocks_commission_ids = {"mod-com:stage2"};
    c_multi.unlocks_facility_ids = {"facility.smithy_ext"};
    CHECK(mgr.RegisterCommission(c_multi) == ErrorCode::Ok);

    CommissionDescriptor c_shared;
    c_shared.commission_id = "mod-com:shared_q1";
    c_shared.provider_id = "mod-com";
    c_shared.issuer_npc_id = "npc.scholar";
    c_shared.display_name = "Research Q1";
    c_shared.commission_type = CommissionType::NpcInvestigation;
    c_shared.acceptance_conditions.always_available = true;
    c_shared.linked_quest_ids = {"mod-com:q1"};
    CHECK(mgr.RegisterCommission(c_shared) == ErrorCode::Ok);

    CommissionDescriptor c_stage2;
    c_stage2.commission_id = "mod-com:stage2";
    c_stage2.provider_id = "mod-com";
    c_stage2.issuer_npc_id = "npc.chief";
    c_stage2.display_name = "Stage 2";
    c_stage2.commission_type = CommissionType::Story;
    c_stage2.prerequisite_commission_ids = {"mod-com:dual_hunt"};
    CHECK(mgr.RegisterCommission(c_stage2) == ErrorCode::Ok);
    CHECK(mgr.CommissionStates().GetState("mod-com:stage2")->state == CommissionState::Locked);

    // Accept both linked commissions, run q1 -> c_shared becomes ReadyToReport, c_multi stays InProgress
    CHECK(mgr.AcceptCommission("mod-com:dual_hunt", "npc.chief") == ErrorCode::Ok);
    CHECK(mgr.AcceptCommission("mod-com:shared_q1", "npc.scholar") == ErrorCode::Ok);
    CHECK(mgr.AcceptQuest("mod-com:q1") == ErrorCode::Ok);
    CHECK(mgr.StartQuest("mod-com:q1") == ErrorCode::Ok);
    bridge->callbacks.on_quest_end(10100101u, 3u, 0u);
    CHECK(mgr.CommissionStates().GetState("mod-com:shared_q1")->state == CommissionState::ReadyToReport);
    CHECK(mgr.CommissionStates().GetState("mod-com:dual_hunt")->state == CommissionState::InProgress);

    // Run q2 -> c_multi becomes ReadyToReport
    CHECK(mgr.AcceptQuest("mod-com:q2") == ErrorCode::Ok);
    CHECK(mgr.StartQuest("mod-com:q2") == ErrorCode::Ok);
    bridge->callbacks.on_quest_end(10100102u, 3u, 0u);
    CHECK(mgr.CommissionStates().GetState("mod-com:dual_hunt")->state == CommissionState::ReadyToReport);

    // Report c_multi -> unlocks stage2 & facility
    CHECK(mgr.ReportCommission("mod-com:dual_hunt", "npc.chief") == ErrorCode::Ok);
    CHECK(mgr.CommissionStates().GetState("mod-com:stage2")->state == CommissionState::Available);
    CHECK(mgr.Progression().IsFacilityUnlocked("facility.smithy_ext"));

    // Repeatable & Expiration
    CommissionDescriptor c_rep;
    c_rep.commission_id = "mod-com:daily_bounty";
    c_rep.provider_id = "mod-com";
    c_rep.issuer_npc_id = "npc.board";
    c_rep.display_name = "Daily Bounty";
    c_rep.commission_type = CommissionType::Repeatable;
    c_rep.acceptance_conditions.always_available = true;
    c_rep.repeat_policy.mode = RepeatMode::MaxCount;
    c_rep.repeat_policy.max_completions = 2;
    c_rep.expiration_policy.mode = ExpirationMode::DurationSeconds;
    c_rep.expiration_policy.duration_seconds = 10;
    CHECK(mgr.RegisterCommission(c_rep) == ErrorCode::Ok);
    CHECK(mgr.AcceptCommission("mod-com:daily_bounty") == ErrorCode::Ok);
    CHECK(mgr.CommissionStates().MarkReadyToReport("mod-com:daily_bounty") == ErrorCode::Ok);
    CHECK(mgr.ReportCommission("mod-com:daily_bounty") == ErrorCode::Ok);
    CHECK(mgr.CommissionStates().GetState("mod-com:daily_bounty")->state == CommissionState::Repeatable);
    CHECK(mgr.AcceptCommission("mod-com:daily_bounty") == ErrorCode::Ok);
    mgr.Tick(12.0);
    CHECK(mgr.CommissionStates().GetState("mod-com:daily_bounty")->state == CommissionState::Expired);

    mgr.Shutdown();
}

static void TestProgressionAndOneTimeRewards() {
    auto& mgr = QuestCommissionManager::Instance();
    MockQuestRelinkHost host;
    host.SetupDefaults();
    auto bridge = std::make_shared<MockQuestBridge>(host);
    CHECK(mgr.InitializeWithBridge(bridge) == ErrorCode::Ok);
    auto rwd = std::make_shared<RecordingRewardHandler>();
    mgr.Rewards().SetDeliveryHandler(rwd);

    CHECK(mgr.RegisterProvider({"mod-prog", "Progression", "1.0.0", {}, {}}) == ErrorCode::Ok);
    QuestDescriptor urgent = MakeSampleQuest("mod-prog", "mod-prog:urgent1", 10100201u, "Urgent", QuestCategory::Village, 3, false);
    urgent.unlock_conditions.is_urgent = true;
    urgent.unlock_conditions.required_star_category = QuestCategory::Village;
    urgent.unlock_conditions.required_star_level = 3;
    urgent.reward_definition.one_time = true;
    urgent.reward_definition.reward_id = "one-time:urgent1";
    CHECK(mgr.RegisterQuest(urgent) == ErrorCode::Ok);
    CHECK(!mgr.QuestStates().GetState("mod-prog:urgent1")->unlocked);

    mgr.Progression().UnlockStarTier(QuestCategory::Village, 3);
    mgr.Progression().RefreshAllUnlocks();
    CHECK(mgr.QuestStates().GetState("mod-prog:urgent1")->unlocked);

    // Complete twice -> one-time reward delivered only once
    CHECK(mgr.AcceptQuest("mod-prog:urgent1") == ErrorCode::Ok);
    CHECK(mgr.StartQuest("mod-prog:urgent1") == ErrorCode::Ok);
    bridge->callbacks.on_quest_end(10100201u, 3u, 0u);
    CHECK(mgr.AcceptQuest("mod-prog:urgent1") == ErrorCode::Ok);
    CHECK(mgr.StartQuest("mod-prog:urgent1") == ErrorCode::Ok);
    bridge->callbacks.on_quest_end(10100201u, 3u, 0u);
    CHECK(rwd->granted.size() == 1);

    mgr.Shutdown();
}

static void TestVillageAndGatheringHubIntegration() {
    auto& mgr = QuestCommissionManager::Instance();
    MockQuestRelinkHost host;
    host.SetupDefaults();
    auto bridge = std::make_shared<MockQuestBridge>(host);
    CHECK(mgr.InitializeWithBridge(bridge) == ErrorCode::Ok);

    // Mock Gathering Hub C API
    CghApiV1 mock_cgh{};
    mock_cgh.size = sizeof(CghApiV1);
    mock_cgh.version = 1;
    mock_cgh.has_hub = [](const char* id) -> int32_t { return std::strcmp(id, "hub-alpha") == 0 ? 1 : 0; };
    mgr.GatheringHub().SetGatheringHubApi(&mock_cgh);

    CHECK(mgr.RegisterProvider({"mod-int", "Integration", "1.0.0", {}, {}}) == ErrorCode::Ok);
    CHECK(mgr.RegisterQuest(MakeSampleQuest("mod-int", "mod-int:vq", 10100301u, "VQ")) == ErrorCode::Ok);
    CHECK(mgr.RegisterQuest(MakeSampleQuest("mod-int", "mod-int:hq", 10100302u, "HQ", QuestCategory::Hub, 2)) == ErrorCode::Ok);

    CommissionDescriptor c;
    c.commission_id = "mod-int:npc_task";
    c.provider_id = "mod-int";
    c.issuer_npc_id = "npc.elder";
    c.display_name = "Elder Task";
    c.acceptance_conditions.always_available = true;
    c.linked_quest_ids = {"mod-int:vq"};
    CHECK(mgr.RegisterCommission(c) == ErrorCode::Ok);

    // Village binding & dialogue state progression
    CHECK(mgr.Village().BindVillageQuestList("mod-int/outpost", "entry.counter", {"mod-int:vq"}) == ErrorCode::Ok);
    CHECK(mgr.Village().BindNpcCommission("mod-int/outpost", "npc.elder", "mod-int:npc_task") == ErrorCode::Ok);
    CHECK(mgr.Village().ResolveNpcDialogueState("npc.elder") == NpcDialogueState::HasAvailableCommission);
    CHECK(mgr.AcceptCommission("mod-int:npc_task", "npc.elder") == ErrorCode::Ok);
    CHECK(mgr.Village().ResolveNpcDialogueState("npc.elder") == NpcDialogueState::HasInProgressCommission);

    TownInfo town;
    CHECK(mgr.Village().QueryCurrentVillage(town) == ErrorCode::Ok);
    CHECK(town.key == "sample-village-provider/alpine_outpost");

    // Hub board & multiplayer session sync
    CHECK(mgr.GatheringHub().BindHubQuestBoard("missing-hub", "board.1") == ErrorCode::NotFound);
    CHECK(mgr.GatheringHub().BindHubQuestBoard("hub-alpha", "board.main") == ErrorCode::Ok);
    CHECK(mgr.GatheringHub().PublishQuestToHubBoard("hub-alpha", "mod-int:hq") == ErrorCode::Ok);
    auto sess = mgr.GatheringHub().CreateMultiplayerQuestSession("hub-alpha", "mod-int:hq");
    CHECK(sess.ok());
    CHECK(mgr.GatheringHub().HandleMemberJoined(sess.value, 1, 2002u) == ErrorCode::Ok);
    host.mock_party.connected_mask = 0x3u;
    host.mock_party.ready_mask = 0x3u;
    CHECK(mgr.GatheringHub().SyncMultiplayerSession(sess.value) == ErrorCode::Ok);
    CHECK(mgr.GatheringHub().GetSession(sess.value)->connected_mask == 0x3u);
    CHECK(mgr.GatheringHub().HandleMemberLeft(sess.value, 1, 2002u) == ErrorCode::Ok);

    CHECK(mgr.AcceptQuest("mod-int:hq") == ErrorCode::Ok);
    CHECK(mgr.StartQuest("mod-int:hq") == ErrorCode::Ok);
    CHECK(mgr.GatheringHub().SettleMultiplayerSession(sess.value, true) == ErrorCode::Ok);
    CHECK(mgr.QuestStates().GetState("mod-int:hq")->state == QuestState::Completed);
    CHECK(mgr.AcceptQuest("mod-int:hq") == ErrorCode::Ok);
    CHECK(mgr.StartQuest("mod-int:hq") == ErrorCode::Ok);
    CHECK(mgr.GatheringHub().SettleMultiplayerSession(sess.value, true) == ErrorCode::InvalidState);
    CHECK(mgr.QuestStates().GetState("mod-int:hq")->state == QuestState::Running);
    CHECK(mgr.CancelQuest("mod-int:hq", "test") == ErrorCode::Ok);

    mgr.Shutdown();
}

static void TestSaveRoundTripAndDualProviderIsolation() {
    MockQuestRelinkHost host;
    host.SetupDefaults();
    auto& mgr = QuestCommissionManager::Instance();
    auto bridge = std::make_shared<MockQuestBridge>(host);
    CHECK(mgr.InitializeWithBridge(bridge) == ErrorCode::Ok);

    // Provider A & Provider B running simultaneously
    CHECK(mgr.RegisterProvider({"provider-a", "Village Quest Provider", "1.0.0", {}, {}}) == ErrorCode::Ok);
    CHECK(mgr.RegisterProvider({"provider-b", "Commission Provider", "1.0.0", {}, {}}) == ErrorCode::Ok);
    CHECK(mgr.RegisterQuest(MakeSampleQuest("provider-a", "provider-a:q1", 10100401u, "A Quest")) == ErrorCode::Ok);
    CHECK(mgr.RegisterQuest(MakeSampleQuest("provider-b", "provider-b:q1", 10100402u, "B Quest")) == ErrorCode::Ok);

    CommissionDescriptor cb;
    cb.commission_id = "provider-b:c1";
    cb.provider_id = "provider-b";
    cb.issuer_npc_id = "npc.clerk";
    cb.display_name = "B Comm";
    cb.acceptance_conditions.always_available = true;
    cb.linked_quest_ids = {"provider-b:q1"};
    CHECK(mgr.RegisterCommission(cb) == ErrorCode::Ok);

    CHECK(mgr.AcceptCommission("provider-b:c1", "npc.clerk") == ErrorCode::Ok);
    CHECK(mgr.AcceptQuest("provider-b:q1") == ErrorCode::Ok);
    CHECK(mgr.StartQuest("provider-b:q1") == ErrorCode::Ok);
    bridge->callbacks.on_quest_end(10100402u, 3u, 0u);
    CHECK(mgr.CommissionStates().GetState("provider-b:c1")->state == CommissionState::ReadyToReport);
    // Provider A unaffected
    CHECK(mgr.QuestStates().GetState("provider-a:q1")->state == QuestState::Available);
    CHECK(mgr.SaveProgress(0) == ErrorCode::Ok);

    // Simulate full game restart
    mgr.Shutdown();
    CHECK(mgr.InitializeWithBridge(std::make_shared<MockQuestBridge>(host)) == ErrorCode::Ok);
    CHECK(mgr.RegisterProvider({"provider-a", "Village Quest Provider", "1.0.0", {}, {}}) == ErrorCode::Ok);
    CHECK(mgr.RegisterProvider({"provider-b", "Commission Provider", "1.0.0", {}, {}}) == ErrorCode::Ok);
    CHECK(mgr.RegisterQuest(MakeSampleQuest("provider-a", "provider-a:q1", 10100401u, "A Quest")) == ErrorCode::Ok);
    CHECK(mgr.RegisterQuest(MakeSampleQuest("provider-b", "provider-b:q1", 10100402u, "B Quest")) == ErrorCode::Ok);
    CHECK(mgr.RegisterCommission(cb) == ErrorCode::Ok);
    CHECK(mgr.LoadProgress(0) == ErrorCode::Ok);
    CHECK(mgr.QuestStates().GetState("provider-b:q1")->completion_count == 1);
    CHECK(mgr.CommissionStates().GetState("provider-b:c1")->state == CommissionState::ReadyToReport);

    // Corrupted save resilience
    host.save_files["save_0/cqc-state-slot1.json"] = "{corrupt-json";
    CHECK(mgr.LoadProgress(1) == ErrorCode::ParseError);

    mgr.Shutdown();
}

static void TestThreadSafetyAndEventGuards() {
    auto& mgr = QuestCommissionManager::Instance();
    MockQuestRelinkHost host;
    host.SetupDefaults();
    CHECK(mgr.InitializeWithBridge(std::make_shared<MockQuestBridge>(host)) == ErrorCode::Ok);

    ErrorCode cross_thread_rc = ErrorCode::Ok;
    std::thread t([&]() {
        cross_thread_rc = mgr.RegisterProvider({"bg", "Background", "1.0.0", {}, {}});
    });
    t.join();
    CHECK(cross_thread_rc == ErrorCode::WrongThread);

    // Dedup + weak_ptr guard + reentrant subscribe
    int hits = 0;
    auto guard = std::make_shared<int>(42);
    auto r1 = mgr.Events().Subscribe(EventType::OnStoryEventTriggered, [&](const EventData&) {
        ++hits;
        mgr.Events().Subscribe(EventType::OnStoryEventTriggered, [&](const EventData&) {});
    }, "tag1", guard);
    CHECK(r1.ok());
    CHECK(mgr.Events().Subscribe(EventType::OnStoryEventTriggered, [&](const EventData&) {}, "tag1").error ==
          ErrorCode::AlreadyExists);

    EventData ev;
    ev.type = EventType::OnStoryEventTriggered;
    mgr.Events().Dispatch(ev);
    CHECK(hits == 1);

    guard.reset();
    mgr.Events().Dispatch(ev);
    CHECK(hits == 1);

    mgr.Shutdown();
}

static void TestDynamicDllAndAbiV17V18(const char* dll_path) {
#ifdef _WIN32
    HMODULE mod = LoadLibraryA(dll_path);
    CHECK(mod != nullptr);

    auto abi_min = reinterpret_cast<uint32_t (*)()>(GetProcAddress(mod, "rmod_abi_min"));
    auto abi_max = reinterpret_cast<uint32_t (*)()>(GetProcAddress(mod, "rmod_abi_max"));
    auto init_fn = reinterpret_cast<int (*)(const RmHostApi*)>(GetProcAddress(mod, "rmod_init"));
    auto shut_fn = reinterpret_cast<void (*)()>(GetProcAddress(mod, "rmod_shutdown"));
    auto capi_fn = reinterpret_cast<CqcGetApiV1Fn>(GetProcAddress(mod, "cqc_get_api_v1"));
    CHECK(abi_min && abi_max && init_fn && shut_fn && capi_fn);
    CHECK(abi_min() == 17u);
    CHECK(abi_max() == 18u);

    const CqcApiV1* cqc = capi_fn();
    CHECK(cqc && cqc->version == CQC_C_API_VERSION && cqc->size == sizeof(CqcApiV1));

    // Test both ABI v17 (992 B) and ABI v18 (1016 B) host tables
    MockQuestRelinkHost host;
    host.SetupDefaults();
    for (uint32_t ver : {17u, 18u}) {
        RmHostApi api = host.BuildHostApi(ver);
        CHECK(init_fn(&api) == 0);
        CHECK(cqc->is_initialized() == 1);
        CHECK(cqc->register_provider("c-mod", "C Mod", "1.0.0") == 0);
        CHECK(cqc->has_provider("c-mod") == 1);
        CHECK(cqc->register_quest_basic("c-mod:q1", "c-mod", "C Quest", "Desc", 0, 0, 1, 1, 10100901u, 1500u, 1) == 0);
        CHECK(cqc->quest_count() == 1);
        CHECK(cqc->accept_quest("c-mod:q1") == 0);
        CHECK(cqc->start_quest("c-mod:q1") == 0);
        CHECK(cqc->get_quest_state("c-mod:q1") == static_cast<int32_t>(QuestState::Running));
        CHECK(cqc->cancel_quest("c-mod:q1", "c_cancel") == 0);
        CHECK(cqc->register_commission_basic("c-mod:c1", "c-mod", "npc.c", "C Comm", "Desc", 0, "c-mod:q1", "", 900u, 1) == 0);
        CHECK(cqc->commission_count() == 1);
        CHECK(cqc->accept_commission("c-mod:c1", "npc.c") == 0);
        shut_fn();
        CHECK(cqc->is_initialized() == 0);
    }

    FreeLibrary(mod);
#else
    (void)dll_path;
#endif
}

// Exercise the real bridge against a local, in-memory RmHostApi; no game writes.
static void TestNativeSelectorOwnership() {
    constexpr uint32_t id = 10100501u;
    constexpr uint32_t order = MockQuestRelinkHost::kSelectorPtr + 0xD68u;
    constexpr uint32_t flags = MockQuestRelinkHost::kSelectorPtr + 0xD65u;
    for (uint32_t version : {17u, 18u}) {
        MockQuestRelinkHost host;
        host.SetupDefaults();
        auto api = host.BuildHostApi(version);
        RelinkQuestBridge bridge;
        auto too_short = api;
        --too_short.size;
        CHECK(bridge.Initialize(&too_short) != ErrorCode::Ok);
        CHECK(bridge.Initialize(&api) == ErrorCode::Ok);
        for (uint32_t occupied : {42u, id + 1}) {
            host.WriteU32(order, occupied);
            host.WriteU8(flags, 0x81);
            CHECK(bridge.RequestNativeQuestAccept(id) != ErrorCode::Ok);
            CHECK(bridge.RequestNativeQuestDepart(id) != ErrorCode::Ok);
            CHECK(bridge.RequestNativeQuestCancel(id) != ErrorCode::Ok);
            CHECK(bridge.RequestNativeQuestCancel(0) != ErrorCode::Ok);
            CHECK(host.ReadU32(order) == occupied && (host.ReadU32(flags) & 255u) == 0x81);
        }
        host.WriteU32(order, 0);
        host.WriteU8(flags, 0x80);
        const auto write = api.guest_write_bytes;
        api.guest_write_bytes = [](const RmHostApi*, uint32_t, const void*, int) { return -1; };
        CHECK(bridge.RequestNativeQuestAccept(id) != ErrorCode::Ok);
        CHECK(host.ReadU32(order) == 0);
        api.guest_write_bytes = write;
        CHECK(bridge.RequestNativeQuestAccept(id) == ErrorCode::Ok);
        CHECK(bridge.RequestNativeQuestDepart(id) == ErrorCode::Ok);
        CHECK((host.ReadU32(flags) & 255u) == 0x89);
        api.guest_write_bytes = [](const RmHostApi*, uint32_t, const void*, int) { return -1; };
        CHECK(bridge.RequestNativeQuestCancel(id) != ErrorCode::Ok);
        CHECK(host.ReadU32(order) == id);
        api.guest_write_bytes = write;
        CHECK(bridge.RequestNativeQuestCancel(id) == ErrorCode::Ok);
        CHECK(host.ReadU32(order) == 0 && (host.ReadU32(flags) & 255u) == 0x80);
    }
}

static void TestSingleSettlement() {
    auto& mgr = QuestCommissionManager::Instance();
    MockQuestRelinkHost host;
    host.SetupDefaults();
    auto bridge = std::make_shared<MockQuestBridge>(host);
    CHECK(mgr.InitializeWithBridge(bridge) == ErrorCode::Ok);
    auto rwd = std::make_shared<RecordingRewardHandler>();
    mgr.Rewards().SetDeliveryHandler(rwd);
    CHECK(mgr.RegisterProvider({"once","Once","1.0.0",{},{}}) == ErrorCode::Ok);
    CHECK(mgr.RegisterQuest(MakeSampleQuest("once","once:q",10100502u,"Quest")) == ErrorCode::Ok);
    CHECK(mgr.AcceptQuest("once:q") == ErrorCode::Ok);
    CHECK(mgr.StartQuest("once:q") == ErrorCode::Ok);
    CHECK(mgr.QuestStates().CompleteQuest("once:q") == ErrorCode::Ok);
    mgr.QuestStates().CompleteQuest("once:q");
    CHECK(rwd->granted.size() == 1);
    CHECK(mgr.QuestStates().GetState("once:q")->completion_count == 1);
    CHECK(mgr.AcceptQuest("once:q") == ErrorCode::Ok);
    CHECK(mgr.StartQuest("once:q") == ErrorCode::Ok);
    host.EnterQuest(10100502u, 1, 0, 2900);
    mgr.Tick(0.016);
    bridge->callbacks.on_quest_end(10100502u,3u,0u);
    CHECK(rwd->granted.size() == 2 && rwd->granted.back().zenny == 0);
    mgr.Shutdown();
}

static void TestSlotIsolationAndDuration() {
    MockQuestRelinkHost host;
    host.SetupDefaults();
    auto& mgr = QuestCommissionManager::Instance();
    auto bridge = std::make_shared<MockQuestBridge>(host);
    auto setup = [&]() {
        CHECK(mgr.InitializeWithBridge(bridge) == ErrorCode::Ok);
        CHECK(mgr.RegisterProvider({"timed","Timed","1.0.0",{},{}}) == ErrorCode::Ok);
        CommissionDescriptor c;
        c.commission_id="timed:c"; c.provider_id="timed"; c.issuer_npc_id="npc";
        c.display_name="Delivery"; c.commission_type=CommissionType::NpcDelivery;
        c.acceptance_conditions.always_available=true;
        c.objective_definitions.push_back({"obj","Deliver","deliver",1,3,false,false,{}});
        c.expiration_policy.mode=ExpirationMode::DurationSeconds;
        c.expiration_policy.duration_seconds=10;
        CHECK(mgr.RegisterCommission(c) == ErrorCode::Ok);
    };
    setup();
    CHECK(mgr.SaveProgress(1) == ErrorCode::Ok);
    CHECK(mgr.RegisterQuest(MakeSampleQuest("timed","timed:q",10100503u,"Quest")) == ErrorCode::Ok);
    CHECK(mgr.AcceptCommission("timed:c","npc") == ErrorCode::Ok);
    mgr.Tick(7.0);
    CHECK(mgr.AcceptQuest("timed:q") == ErrorCode::Ok);
    CHECK(mgr.StartQuest("timed:q") == ErrorCode::Ok);
    CHECK(mgr.SaveProgress(0) == ErrorCode::Ok);
    CHECK(mgr.LoadProgress(1) == ErrorCode::QuestAlreadyActive);
    CHECK(mgr.QuestStates().CompleteQuest("timed:q") == ErrorCode::Ok);
    CHECK(mgr.LoadProgress(1) == ErrorCode::Ok);
    CHECK(mgr.QuestStates().GetState("timed:q")->completion_count == 0);
    CHECK(mgr.GetActiveSaveSlot() == 1);
    CHECK(mgr.CommissionStates().GetState("timed:c")->state == CommissionState::Available);
    const auto slot0 = host.save_files.at("save_0/cqc-state-slot0.json");
    CHECK(mgr.SaveProgress() == ErrorCode::Ok);
    CHECK(host.save_files.at("save_0/cqc-state-slot0.json") == slot0);
    mgr.Shutdown();
    setup();
    CHECK(mgr.RegisterQuest(MakeSampleQuest("timed","timed:q",10100503u,"Quest")) == ErrorCode::Ok);
    CHECK(mgr.LoadProgress(0) == ErrorCode::Ok);
    CHECK(mgr.QuestStates().ActiveQuestId().empty());
    CHECK(mgr.QuestStates().GetState("timed:q")->state == QuestState::Available);
    CHECK(mgr.CommissionStates().GetState("timed:c")->elapsed_seconds == 7);
    mgr.Tick(3.0);
    CHECK(mgr.CommissionStates().GetState("timed:c")->state == CommissionState::Expired);
    host.save_files["save_0/cqc-state-slot2.json"] = R"({"schema_version":1,"unlocked_star_tiers":{"bad":3}})";
    CHECK(mgr.LoadProgress(2) == ErrorCode::ParseError);
    CHECK(mgr.GetActiveSaveSlot() == 0);
    CHECK(mgr.CommissionStates().GetState("timed:c")->state == CommissionState::Expired);
    mgr.Shutdown();
}


int main(int argc, char** argv) {
    RUN_TEST(TestProviderRegistryAndDependencies);
    RUN_TEST(TestQuestCrudRetailProtectionAndContentJson);
    RUN_TEST(TestQuestLifecycleAndRecovery);
    RUN_TEST(TestCommissionMappingsChainsAndAllTypes);
    RUN_TEST(TestProgressionAndOneTimeRewards);
    RUN_TEST(TestVillageAndGatheringHubIntegration);
    RUN_TEST(TestSaveRoundTripAndDualProviderIsolation);
    RUN_TEST(TestThreadSafetyAndEventGuards);
    RUN_TEST(TestNativeSelectorOwnership);
    RUN_TEST(TestSingleSettlement);
    RUN_TEST(TestSlotIsolationAndDuration);
    if (argc >= 2 && argv[1]) {
#ifdef _WIN32
        TestDynamicDllAndAbiV17V18(argv[1]);
        ++g_tests_passed;
        std::printf("[PASS] TestDynamicDllAndAbiV17V18\n");
#else
        (void)&TestDynamicDllAndAbiV17V18;
        std::puts("[SKIP] Windows DLL load requires Windows");
#endif
    }
    std::printf("\n%d test suites passed.\n", g_tests_passed);
    return 0;
}
