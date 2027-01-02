#include "CustomWorldMap/CustomWorldMap.hpp"
#include "../../tests/MockWorldMapHost.hpp"

#include <iostream>

// Reference Provider B: registers a Custom Gathering Hub (via CghApiV1) and a Standalone Scene,
// gated by a commission completion and a custom condition.
int main() {
    using namespace CustomWorldMap;
    using namespace CustomWorldMap::Testing;

    auto& mgr = WorldMapManager::Instance();
    MockWorldMapHost host;
    CghApiV1 cgh = MakeMockCghApi();
    CqcApiV1 cqc = MakeMockCqcApi();

    GlobalMockCgh().hubs.insert("sanctuary_hall");
    GlobalMockCqc().commission_states["sanctuary:unlock_charter"] = 5; // Rewarded
    host.known_standalone_scenes.insert("sanctuary_spire_scene");

    if (mgr.Initialize(nullptr) != ErrorCode::Ok) return 1;
    mgr.AttachHostBridge(&host);
    mgr.AttachGatheringHubApi(&cgh);
    mgr.AttachQuestCommissionApi(&cqc);

    mgr.RegisterProvider({"guild_sanctuary", "Guild Sanctuary Mod", "1.0.0"});
    mgr.Conditions().RegisterCustomCondition(
        "guild_sanctuary", "sanctuary:guild_badge",
        [](const ConditionContext&) { return true; });

    WorldMapDestination hub;
    hub.destination_id = "sanctuary:hall";
    hub.provider_id = "guild_sanctuary";
    hub.display_name = "Sanctuary Hall";
    hub.description = "Custom guild gathering hub accessible from the world map.";
    hub.destination_type = DestinationType::CustomGatheringHub;
    hub.target_gathering_hub_id = "sanctuary_hall";
    hub.map_position = MapPosition{1010.0f, 300.0f, 1, 110, MapCoordinateSpace::Design1280x720};
    hub.unlock_conditions.conditions = {
        {WorldMapConditionType::CommissionCompleted, "sanctuary:unlock_charter", 1, RankKind::HunterRank, false, "Finish Guild Charter"},
        {WorldMapConditionType::CustomCondition, "sanctuary:guild_badge", 1, RankKind::HunterRank, false, "Hold Guild Badge"},
    };
    if (mgr.RegisterDestination(hub) != ErrorCode::Ok) return 2;

    WorldMapDestination spire;
    spire.destination_id = "sanctuary:spire";
    spire.provider_id = "guild_sanctuary";
    spire.display_name = "Watcher's Spire";
    spire.description = "Standalone scenic lookout scene.";
    spire.destination_type = DestinationType::StandaloneScene;
    spire.target_scene_id = "sanctuary_spire_scene";
    spire.map_position = MapPosition{960.0f, 110.0f, 1, 120, MapCoordinateSpace::Design1280x720};
    spire.unlock_conditions.always_satisfied = true;
    if (mgr.RegisterDestination(spire) != ErrorCode::Ok) return 3;

    if (mgr.RequestTravel({"sanctuary:hall", "", false}) != ErrorCode::Ok) return 4;
    if (mgr.Travel().OnSceneLoadResult(true) != ErrorCode::Ok) return 5;
    std::cout << "Provider B arrived at CustomGatheringHub: " << hub.display_name << "\n";

    if (mgr.RequestTravel({"sanctuary:spire", "", false}) != ErrorCode::Ok) return 6;
    if (mgr.Travel().OnSceneLoadResult(true) != ErrorCode::Ok) return 7;
    std::cout << "Provider B arrived at StandaloneScene: " << spire.display_name << "\n";

    mgr.Shutdown();
    return 0;
}
