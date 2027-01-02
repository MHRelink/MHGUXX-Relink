#include "CustomWorldMap/CustomWorldMap.hpp"
#include "MockWorldMapHost.hpp"
#include "mod_native.h"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

using namespace CustomWorldMap;
using namespace CustomWorldMap::Testing;

namespace {

void Require(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "FAIL: " << msg << std::endl;
        std::abort();
    }
}

void ResetAll(MockWorldMapHost& host, CghApiV1& cgh, CqcApiV1& cqc) {
    auto& mgr = WorldMapManager::Instance();
    mgr.Shutdown();
    GlobalMockCgh() = MockCghState{};
    GlobalMockCqc() = MockCqcState{};
    host = MockWorldMapHost{};
    host.snapshot.current_location_id = 1; // Bherna Village
    host.snapshot.can_move = true;
    host.snapshot.world_map_open = true;
    host.snapshot.hunter_rank = 1;
    host.snapshot.village_stars = 1;
    host.snapshot.g_rank = 0;

    cgh = MakeMockCghApi();
    cqc = MakeMockCqcApi();

    Require(mgr.Initialize(nullptr) == ErrorCode::Ok, "WorldMapManager::Initialize");
    mgr.AttachHostBridge(&host);
    mgr.AttachGatheringHubApi(&cgh);
    mgr.AttachQuestCommissionApi(&cqc);
}

WorldMapDestination MakeCustomVillage(const std::string& id,
                                      const std::string& provider,
                                      const std::string& name,
                                      const std::string& village_key) {
    WorldMapDestination d;
    d.destination_id = id;
    d.provider_id = provider;
    d.display_name = name;
    d.description = "Custom village destination";
    d.destination_type = DestinationType::CustomVillage;
    d.target_village_id = village_key;
    d.map_position = MapPosition{640.0f, 360.0f, 1, 100, MapCoordinateSpace::Design1280x720};
    d.icon_resource.asset_path = "ui/outpost.png";
    d.spawn_point_id = "main_gate";
    SpawnPointDescriptor sp;
    sp.spawn_point_id = "main_gate";
    sp.position[0] = 120.0f;
    sp.position[1] = 10.0f;
    sp.position[2] = -45.0f;
    sp.yaw = 180;
    sp.has_camera = true;
    sp.camera_preset = 3;
    d.spawn_points.push_back(sp);
    d.unlock_conditions.always_satisfied = true;
    d.travel_conditions.always_satisfied = true;
    d.visibility_policy = VisibilityPolicy::VisibleAsLockedPlaceholder;
    return d;
}

// Test A: Vanilla Village -> Custom Village
void TestA_VanillaToCustomVillage() {
    MockWorldMapHost host;
    CghApiV1 cgh{};
    CqcApiV1 cqc{};
    ResetAll(host, cgh, cqc);
    auto& mgr = WorldMapManager::Instance();

    host.custom_town_slots["provider_alpha/sky_hamlet"] = 1;
    Require(mgr.RegisterProvider({"provider_alpha", "Alpha Mod", "1.0.0"}) == ErrorCode::Ok, "reg provider_alpha");
    Require(mgr.RegisterDestination(MakeCustomVillage(
                "alpha:sky_hamlet", "provider_alpha", "Sky Hamlet", "provider_alpha/sky_hamlet")) == ErrorCode::Ok,
            "reg alpha:sky_hamlet");

    bool completed_event = false;
    mgr.Events().Subscribe(WorldMapEventType::TravelCompleted, [&](const WorldMapEvent& ev) {
        completed_event = (ev.destination_id == "alpha:sky_hamlet" && ev.spawn_point_id == "main_gate");
    });

    Require(mgr.RequestTravel({"alpha:sky_hamlet", "", false}) == ErrorCode::Ok, "request travel A");
    Require(mgr.Travel().CurrentState() == TravelState::LoadingDestination, "state LoadingDestination");
    Require(host.last_travel_slot == 1 && host.last_travel_retail == 0, "routed to custom town slot 1");

    Require(mgr.Travel().OnSceneLoadResult(true) == ErrorCode::Ok, "scene load ok A");
    Require(mgr.Travel().CurrentState() == TravelState::Completed, "state Completed");
    Require(completed_event, "TravelCompleted event fired");
    Require(host.arrival_pose_applied && host.last_arrival_town_key == "provider_alpha/sky_hamlet", "spawn applied");

    const auto& hist = mgr.Travel().CurrentSession().state_history;
    Require(hist.size() == 7, "full 7-step state history");
    Require(hist[0] == TravelState::Requested &&
                hist[1] == TravelState::Validating &&
                hist[2] == TravelState::Preparing &&
                hist[3] == TravelState::LeavingCurrentScene &&
                hist[4] == TravelState::LoadingDestination &&
                hist[5] == TravelState::ApplyingSpawnPoint &&
                hist[6] == TravelState::Completed,
            "exact state progression");

    std::cout << "[PASS] Test A: Vanilla village -> Custom village" << std::endl;
}

// Test B: Custom Village -> Vanilla Village
void TestB_CustomToVanillaVillage() {
    MockWorldMapHost host;
    CghApiV1 cgh{};
    CqcApiV1 cqc{};
    ResetAll(host, cgh, cqc);
    auto& mgr = WorldMapManager::Instance();

    host.custom_town_slots["provider_alpha/sky_hamlet"] = 1;
    host.snapshot.current_town_slot = 1;
    host.snapshot.current_town_key = "provider_alpha/sky_hamlet";

    Require(mgr.RequestTravel({"vanilla:kokoto", "", false}) == ErrorCode::Ok, "request travel B");
    Require(host.last_travel_slot == 0 && host.last_travel_retail == 2, "routed to vanilla Kokoto (2)");
    Require(mgr.Travel().OnSceneLoadResult(true) == ErrorCode::Ok, "scene load ok B");
    Require(mgr.Travel().CurrentState() == TravelState::Completed, "completed B");
    Require(host.snapshot.current_town_slot == 0 && host.snapshot.current_location_id == 2, "arrived in Kokoto");

    std::cout << "[PASS] Test B: Custom village -> Vanilla village" << std::endl;
}

// Test C: Two distinct providers registering different destination types + UI pagination
void TestC_DualProvidersAndUiPagination() {
    MockWorldMapHost host;
    CghApiV1 cgh{};
    CqcApiV1 cqc{};
    ResetAll(host, cgh, cqc);
    auto& mgr = WorldMapManager::Instance();

    host.custom_town_slots["provider_alpha/sky_hamlet"] = 1;
    GlobalMockCgh().hubs.insert("beta_sanctuary_hub");
    host.known_standalone_scenes.insert("beta_observatory_scene");

    Require(mgr.RegisterProvider({"provider_alpha", "Alpha Mod", "1.0.0"}) == ErrorCode::Ok, "reg alpha");
    Require(mgr.RegisterProvider({"provider_beta", "Beta Mod", "1.0.0"}) == ErrorCode::Ok, "reg beta");

    Require(mgr.RegisterDestination(MakeCustomVillage(
                "alpha:sky_hamlet", "provider_alpha", "Sky Hamlet", "provider_alpha/sky_hamlet")) == ErrorCode::Ok,
            "reg alpha village");

    WorldMapDestination hub_dest;
    hub_dest.destination_id = "beta:guild_sanctuary";
    hub_dest.provider_id = "provider_beta";
    hub_dest.display_name = "Guild Sanctuary";
    hub_dest.destination_type = DestinationType::CustomGatheringHub;
    hub_dest.target_gathering_hub_id = "beta_sanctuary_hub";
    hub_dest.unlock_conditions.always_satisfied = true;
    hub_dest.map_position = MapPosition{1020.0f, 220.0f, 1, 110, MapCoordinateSpace::Design1280x720};
    Require(mgr.RegisterDestination(hub_dest) == ErrorCode::Ok, "reg beta hub");

    WorldMapDestination standalone;
    standalone.destination_id = "beta:observatory";
    standalone.provider_id = "provider_beta";
    standalone.display_name = "Star Observatory";
    standalone.destination_type = DestinationType::StandaloneScene;
    standalone.target_scene_id = "beta_observatory_scene";
    standalone.unlock_conditions.always_satisfied = true;
    standalone.map_position = MapPosition{440.0f, 120.0f, 1, 120, MapCoordinateSpace::Design1280x720};
    Require(mgr.RegisterDestination(standalone) == ErrorCode::Ok, "reg beta standalone");

    // Cross-provider isolation check
    Require(mgr.UnregisterDestination("alpha:sky_hamlet", "provider_beta") == ErrorCode::PermissionDenied,
            "cross-provider delete rejected");

    // Travel to CustomGatheringHub via CghApiV1
    Require(mgr.RequestTravel({"beta:guild_sanctuary", "", false}) == ErrorCode::Ok, "travel to hub");
    Require(GlobalMockCgh().load_calls == 1 && GlobalMockCgh().active_hub == "beta_sanctuary_hub", "hub loaded");
    Require(mgr.Travel().OnSceneLoadResult(true) == ErrorCode::Ok, "hub complete");

    // UI pagination across vanilla (8) + 3 custom = 11 entries
    mgr.Ui().SetPageSize(6);
    auto snap = mgr.Ui().BuildSnapshot(host.snapshot);
    Require(snap.markers.size() == 11, "11 total visible markers");
    Require(snap.total_pages == 2, "2 pages with page_size=6");
    Require(mgr.Ui().GetPageItems(snap).size() == 6, "page 0 has 6 items");
    mgr.Ui().NextPage();
    snap = mgr.Ui().BuildSnapshot(host.snapshot);
    Require(mgr.Ui().GetPageItems(snap).size() == 5, "page 1 has 5 items");

    // Smoke-test HUD rendering callback (counts draw calls without overwriting vanilla assets)
    static int draw_calls = 0;
    draw_calls = 0;
    RmHudFrame frame{};
    frame.size = sizeof(frame);
    frame.version = RM_HUD_VERSION;
    frame.width = 1280.0f;
    frame.height = 720.0f;
    frame.menu_open = 1;
    frame.rect = [](float, float, float, float, uint32_t, float) { ++draw_calls; };
    frame.circle = [](float, float, float, uint32_t) { ++draw_calls; };
    frame.text = [](float, float, float, uint32_t, const char*) { ++draw_calls; };
    mgr.Ui().RenderHud(&frame, host.snapshot);
    Require(draw_calls > 0, "HUD extension emitted draw calls");

    std::cout << "[PASS] Test C: Dual providers, CghApiV1 hub routing, and UI pagination" << std::endl;
}

// Test D: Locked destination cannot be traveled to
void TestD_LockedDestinationRejected() {
    MockWorldMapHost host;
    CghApiV1 cgh{};
    CqcApiV1 cqc{};
    ResetAll(host, cgh, cqc);
    auto& mgr = WorldMapManager::Instance();

    host.custom_town_slots["provider_alpha/citadel"] = 2;
    Require(mgr.RegisterProvider({"provider_alpha", "Alpha Mod", "1.0.0"}) == ErrorCode::Ok, "reg alpha");
    auto dest = MakeCustomVillage("alpha:citadel", "provider_alpha", "Frozen Citadel", "provider_alpha/citadel");
    dest.unlock_conditions.always_satisfied = false;
    dest.unlock_conditions.logic_op = ConditionLogicOp::All;
    dest.unlock_conditions.conditions.push_back(
        ConditionDescriptor{WorldMapConditionType::RankReached, "", 8, RankKind::HunterRank, false, "Reach HR 8"});
    Require(mgr.RegisterDestination(dest) == ErrorCode::Ok, "reg locked dest");

    Require(mgr.RequestTravel({"alpha:citadel", "", false}) == ErrorCode::ConditionNotMet, "locked travel rejected");
    Require(mgr.Travel().CurrentState() == TravelState::Rejected, "state Rejected");
    Require(host.travel_call_count == 0, "host travel never invoked");

    auto snap = mgr.Ui().BuildSnapshot(host.snapshot);
    bool found_locked = false;
    for (const auto& m : snap.markers) {
        if (m.destination_id == "alpha:citadel") {
            found_locked = (!m.unlocked && !m.travelable && m.locked_reason == "Reach HR 8");
        }
    }
    Require(found_locked, "UI shows locked placeholder and reason");

    std::cout << "[PASS] Test D: Locked destination rejected & shown as locked" << std::endl;
}

// Test E: All 6 condition types satisfied -> destination unlocks and travel succeeds
void TestE_UnlockConditionsSatisfied() {
    MockWorldMapHost host;
    CghApiV1 cgh{};
    CqcApiV1 cqc{};
    ResetAll(host, cgh, cqc);
    auto& mgr = WorldMapManager::Instance();

    host.custom_town_slots["provider_alpha/high_spire"] = 3;
    Require(mgr.RegisterProvider({"provider_alpha", "Alpha Mod", "1.0.0"}) == ErrorCode::Ok, "reg alpha");

    bool custom_flag = false;
    Require(mgr.Conditions().RegisterCustomCondition(
                "provider_alpha", "alpha:has_airship_pass",
                [&](const ConditionContext&) { return custom_flag; }) == ErrorCode::Ok,
            "reg custom cond");

    auto dest = MakeCustomVillage("alpha:high_spire", "provider_alpha", "High Spire", "provider_alpha/high_spire");
    dest.unlock_conditions.always_satisfied = false;
    dest.unlock_conditions.logic_op = ConditionLogicOp::All;
    dest.unlock_conditions.conditions = {
        {WorldMapConditionType::QuestCompleted, "alpha:q_gatekeeper", 1, RankKind::HunterRank, false, "Clear Gatekeeper"},
        {WorldMapConditionType::CommissionCompleted, "alpha:c_charter", 1, RankKind::HunterRank, false, "Finish Charter"},
        {WorldMapConditionType::VillageVisited, "vanilla:yukumo", 1, RankKind::HunterRank, false, "Visit Yukumo"},
        {WorldMapConditionType::RankReached, "", 4, RankKind::HunterRank, false, "Reach HR 4"},
        {WorldMapConditionType::StoryEventTriggered, "ev_bridge_repaired", 1, RankKind::HunterRank, false, "Repair Bridge"},
        {WorldMapConditionType::CustomCondition, "alpha:has_airship_pass", 1, RankKind::HunterRank, false, "Obtain Airship Pass"},
    };
    Require(mgr.RegisterDestination(dest) == ErrorCode::Ok, "reg multi-cond dest");

    Require(mgr.RequestTravel({"alpha:high_spire", "", false}) == ErrorCode::ConditionNotMet, "initially locked");

    // Satisfy all 6 conditions
    GlobalMockCqc().quest_states["alpha:q_gatekeeper"] = 6;       // QuestState::Completed
    GlobalMockCqc().commission_states["alpha:c_charter"] = 5;     // CommissionState::Rewarded
    mgr.Conditions().MarkVillageVisited("vanilla:yukumo");
    host.snapshot.hunter_rank = 5;
    mgr.Conditions().TriggerStoryEvent("ev_bridge_repaired");
    custom_flag = true;

    Require(mgr.RequestTravel({"alpha:high_spire", "", false}) == ErrorCode::Ok, "unlocked travel succeeds");
    Require(mgr.Travel().OnSceneLoadResult(true) == ErrorCode::Ok, "completed E");

    std::cout << "[PASS] Test E: All 6 condition types unlock destination" << std::endl;
}

// Test F: Target scene load failure -> RecoveryRequired -> safe recovery
void TestF_LoadFailureAndRecovery() {
    MockWorldMapHost host;
    CghApiV1 cgh{};
    CqcApiV1 cqc{};
    ResetAll(host, cgh, cqc);
    auto& mgr = WorldMapManager::Instance();

    host.custom_town_slots["provider_alpha/sky_hamlet"] = 1;
    host.snapshot.current_location_id = 3; // Pokke Village
    Require(mgr.RegisterProvider({"provider_alpha", "Alpha Mod", "1.0.0"}) == ErrorCode::Ok, "reg alpha");
    Require(mgr.RegisterDestination(MakeCustomVillage(
                "alpha:sky_hamlet", "provider_alpha", "Sky Hamlet", "provider_alpha/sky_hamlet")) == ErrorCode::Ok,
            "reg dest");

    Require(mgr.RequestTravel({"alpha:sky_hamlet", "", false}) == ErrorCode::Ok, "start travel F");
    Require(mgr.Travel().OnSceneLoadResult(false, "corrupted arc") == ErrorCode::SceneLoadFailed, "inject load fail");
    Require(mgr.Travel().CurrentState() == TravelState::RecoveryRequired, "state RecoveryRequired");

    // New travel blocked until recovery completes
    Require(mgr.RequestTravel({"vanilla:kokoto", "", false}) == ErrorCode::RecoveryRequired, "blocked until recovery");

    Require(mgr.Travel().AttemptRecovery() == ErrorCode::Ok, "AttemptRecovery succeeds");
    Require(mgr.Travel().CurrentState() == TravelState::Idle, "state back to Idle");
    Require(host.last_travel_slot == 0 && host.last_travel_retail == 3, "recovered back to Pokke (3)");

    // Subsequent travel succeeds cleanly
    Require(mgr.RequestTravel({"vanilla:yukumo", "", false}) == ErrorCode::Ok, "post-recovery travel ok");
    Require(mgr.Travel().OnSceneLoadResult(true) == ErrorCode::Ok, "post-recovery completed");

    std::cout << "[PASS] Test F: Load failure triggers safe recovery" << std::endl;
}

// Test G: Unregistering provider cleans up destinations, custom conditions, and textures
void TestG_ProviderUnregisterCleanup() {
    MockWorldMapHost host;
    CghApiV1 cgh{};
    CqcApiV1 cqc{};
    ResetAll(host, cgh, cqc);
    auto& mgr = WorldMapManager::Instance();

    Require(mgr.RegisterProvider({"provider_alpha", "Alpha", "1.0.0"}) == ErrorCode::Ok, "reg alpha");
    Require(mgr.RegisterProvider({"provider_beta", "Beta", "1.0.0"}) == ErrorCode::Ok, "reg beta");
    Require(mgr.RegisterDestination(MakeCustomVillage(
                "alpha:outpost", "provider_alpha", "Alpha Outpost", "provider_alpha/outpost")) == ErrorCode::Ok, "reg alpha dest");
    Require(mgr.RegisterDestination(MakeCustomVillage(
                "beta:haven", "provider_beta", "Beta Haven", "provider_beta/haven")) == ErrorCode::Ok, "reg beta dest");
    Require(mgr.Conditions().RegisterCustomCondition(
                "provider_alpha", "alpha:cond", [](const ConditionContext&) { return true; }) == ErrorCode::Ok, "reg alpha cond");
    Require(mgr.Ui().EnsureIconTexture("alpha:outpost", "provider_alpha", "ui/a.png") > 0, "load alpha icon");

    Require(mgr.UnregisterProvider("provider_alpha") == ErrorCode::Ok, "unregister alpha");
    Require(!mgr.Registry().HasProvider("provider_alpha"), "alpha provider removed");
    Require(!mgr.Registry().HasDestination("alpha:outpost"), "alpha dest removed");
    Require(!mgr.Conditions().HasCustomCondition("alpha:cond"), "alpha cond removed");
    Require(host.destroyed_texture_count == 1, "alpha texture released");
    Require(mgr.Registry().HasDestination("beta:haven"), "beta dest preserved");
    Require(mgr.Registry().HasDestination("vanilla:bherna"), "vanilla dest preserved");

    std::cout << "[PASS] Test G: Provider unregister cleans up all owned state" << std::endl;
}

// Test H: Vanilla destinations remain intact and functional
void TestH_VanillaDestinationsPreserved() {
    MockWorldMapHost host;
    CghApiV1 cgh{};
    CqcApiV1 cqc{};
    ResetAll(host, cgh, cqc);
    auto& mgr = WorldMapManager::Instance();

    Require(mgr.Registry().HasDestination("vanilla:bherna"), "has bherna");
    Require(mgr.Registry().HasDestination("vanilla:kokoto"), "has kokoto");
    Require(mgr.Registry().HasDestination("vanilla:pokke"), "has pokke");
    Require(mgr.Registry().HasDestination("vanilla:yukumo"), "has yukumo");
    Require(mgr.Registry().HasDestination("vanilla:palico_ranch"), "has palico_ranch");
    Require(mgr.Registry().HasDestination("vanilla:soaratorium"), "has soaratorium");
    Require(mgr.Registry().HasDestination("vanilla:hunters_pub"), "has hunters_pub");

    // Attempting to delete or spoof vanilla namespace fails
    Require(mgr.UnregisterDestination("vanilla:bherna", "any_mod") == ErrorCode::ReservedVanillaId,
            "cannot delete vanilla");
    Require(mgr.RegisterProvider({"vanilla", "Spoof", "1.0"}) == ErrorCode::ReservedVanillaId,
            "cannot spoof vanilla provider");

    // Vanilla -> Vanilla travel works normally
    Require(mgr.RequestTravel({"vanilla:yukumo", "", false}) == ErrorCode::Ok, "bherna -> yukumo");
    Require(host.last_travel_slot == 0 && host.last_travel_retail == 4, "routed to Yukumo (4)");
    Require(mgr.Travel().OnSceneLoadResult(true) == ErrorCode::Ok, "yukumo completed");

    std::cout << "[PASS] Test H: Vanilla map destinations preserved & functional" << std::endl;
}

// Test I: Mutual-exclusion validation, duplicate request guard, and dynamic DLL ABI v17/v18
void TestI_ValidationDuplicateAndDllAbi(const char* dll_path) {
    MockWorldMapHost host;
    CghApiV1 cgh{};
    CqcApiV1 cqc{};
    ResetAll(host, cgh, cqc);
    auto& mgr = WorldMapManager::Instance();

    Require(mgr.RegisterProvider({"provider_v", "Validator", "1.0.0"}) == ErrorCode::Ok, "reg validator");

    // Ambiguous target (both village and hub set)
    WorldMapDestination bad;
    bad.destination_id = "val:ambiguous";
    bad.provider_id = "provider_v";
    bad.display_name = "Ambiguous";
    bad.destination_type = DestinationType::CustomVillage;
    bad.target_village_id = "provider_v/a";
    bad.target_gathering_hub_id = "hub_a";
    Require(mgr.Registry().ValidateDestination(bad).code == ErrorCode::AmbiguousTarget,
            "mutual exclusion enforced");

    // Duplicate travel request protection
    host.custom_town_slots["provider_v/ok"] = 9;
    Require(mgr.RegisterDestination(MakeCustomVillage(
                "val:ok", "provider_v", "OK Town", "provider_v/ok")) == ErrorCode::Ok, "reg ok town");
    Require(mgr.RequestTravel({"val:ok", "", false}) == ErrorCode::Ok, "first travel starts");
    Require(mgr.RequestTravel({"vanilla:kokoto", "", false}) == ErrorCode::TravelInProgress,
            "duplicate travel blocked");
    Require(mgr.Travel().CancelTravel("test") == ErrorCode::Ok, "cancel travel ok");
    mgr.Shutdown();

#ifdef _WIN32
    if (dll_path && *dll_path) {
        HMODULE mod = LoadLibraryA(dll_path);
        Require(mod != nullptr, "LoadLibraryA(custom_world_map.dll)");

        using AbiFn = uint32_t (*)();
        using InitFn = int (*)(const RmHostApi*);
        using ShutdownFn = void (*)();
        using GetApiFn = CwmGetApiV1Fn;

        auto abi_min = reinterpret_cast<AbiFn>(GetProcAddress(mod, "rmod_abi_min"));
        auto abi_max = reinterpret_cast<AbiFn>(GetProcAddress(mod, "rmod_abi_max"));
        auto init_fn = reinterpret_cast<InitFn>(GetProcAddress(mod, "rmod_init"));
        auto shutdown_fn = reinterpret_cast<ShutdownFn>(GetProcAddress(mod, "rmod_shutdown"));
        auto get_api = reinterpret_cast<GetApiFn>(GetProcAddress(mod, "cwm_get_api_v1"));

        Require(abi_min && abi_max && init_fn && shutdown_fn && get_api, "DLL exports resolved");
        Require(abi_min() == 17u && abi_max() == 18u, "ABI range 17..18");

        const CwmApiV1* api = get_api();
        Require(api && api->size == sizeof(CwmApiV1) && api->version == CWM_C_API_VERSION, "CwmApiV1 header ok");

        Require(init_fn(nullptr) == 0, "DLL rmod_init(nullptr)");
        Require(api->is_initialized() == 1, "DLL initialized");
        Require(api->register_provider("dll_mod", "DLL Test Mod", "1.0.0") == 0, "DLL register_provider");

        CwmDestinationBasicV1 cdesc{};
        cdesc.destination_id = "dll:outpost";
        cdesc.provider_id = "dll_mod";
        cdesc.display_name = "DLL Outpost";
        cdesc.destination_type = 1; // CustomVillage
        cdesc.target_village_id = "dll_mod/outpost";
        cdesc.map_x = 700.0f;
        cdesc.map_y = 400.0f;
        Require(api->register_destination_basic(&cdesc) == 0, "DLL register_destination_basic");
        Require(api->has_destination("dll:outpost") == 1, "DLL has_destination");
        Require(api->unregister_provider("dll_mod") == 0, "DLL unregister_provider");
        Require(api->has_destination("dll:outpost") == 0, "DLL dest cleaned up");
        shutdown_fn();

        // Also smoke-test with minimal v17 & v18 RmHostApi structs
        RmHostApi v17{};
        v17.size = 992u;
        v17.version = 17u;
        Require(init_fn(&v17) == 0, "DLL rmod_init(v17)");
        shutdown_fn();

        RmHostApi v18{};
        v18.size = sizeof(RmHostApi);
        v18.version = 18u;
        Require(init_fn(&v18) == 0, "DLL rmod_init(v18)");
        shutdown_fn();

        FreeLibrary(mod);
    }
#else
    (void)dll_path;
#endif

    std::cout << "[PASS] Test I: Mutual-exclusion validation, duplicate guard, and DLL ABI v17/v18" << std::endl;
}

} // namespace

int main(int argc, char** argv) {
    const char* dll_path = (argc > 1) ? argv[1] : "";
    TestA_VanillaToCustomVillage();
    TestB_CustomToVanillaVillage();
    TestC_DualProvidersAndUiPagination();
    TestD_LockedDestinationRejected();
    TestE_UnlockConditionsSatisfied();
    TestF_LoadFailureAndRecovery();
    TestG_ProviderUnregisterCleanup();
    TestH_VanillaDestinationsPreserved();
    TestI_ValidationDuplicateAndDllAbi(dll_path);

    std::cout << "\nALL 9 TEST SUITES (A-I) PASSED." << std::endl;
    return 0;
}
