#include "CustomWorldMap/CustomWorldMap.hpp"
#include "../../tests/MockWorldMapHost.hpp"

#include <iostream>

// Reference Provider A: registers a Custom Village destination with spawn point + rank unlock
// and demonstrates bidirectional travel between a vanilla village and the custom village.
int main() {
    using namespace CustomWorldMap;
    using namespace CustomWorldMap::Testing;

    auto& mgr = WorldMapManager::Instance();
    MockWorldMapHost host;
    host.snapshot.current_location_id = 1; // Bherna Village
    host.snapshot.hunter_rank = 5;
    host.snapshot.world_map_open = true;
    host.custom_town_slots["frontier_outpost/ridge_camp"] = 1;

    if (mgr.Initialize(nullptr) != ErrorCode::Ok) return 1;
    mgr.AttachHostBridge(&host);

    mgr.RegisterProvider({"frontier_outpost", "Frontier Outpost Mod", "1.0.0"});

    WorldMapDestination outpost;
    outpost.destination_id = "frontier:ridge_camp";
    outpost.provider_id = "frontier_outpost";
    outpost.display_name = "Ridge Camp";
    outpost.description = "High-altitude hunters' outpost overlooking the northern valley.";
    outpost.destination_type = DestinationType::CustomVillage;
    outpost.target_village_id = "frontier_outpost/ridge_camp";
    outpost.map_position = MapPosition{460.0f, 200.0f, 1, 100, MapCoordinateSpace::Design1280x720};
    outpost.icon_resource.asset_path = "ui/ridge_camp.png";
    outpost.spawn_point_id = "south_arch";

    SpawnPointDescriptor sp;
    sp.spawn_point_id = "south_arch";
    sp.position[0] = 35.0f;
    sp.position[1] = 2.0f;
    sp.position[2] = -18.0f;
    sp.yaw = 90;
    outpost.spawn_points.push_back(sp);

    outpost.unlock_conditions.conditions.push_back(
        ConditionDescriptor{WorldMapConditionType::RankReached, "", 3, RankKind::HunterRank, false, "Reach HR 3"});

    if (mgr.RegisterDestination(outpost) != ErrorCode::Ok) return 2;

    // Travel Vanilla -> Custom Village
    if (mgr.RequestTravel({"frontier:ridge_camp", "", false}) != ErrorCode::Ok) return 3;
    if (mgr.Travel().OnSceneLoadResult(true) != ErrorCode::Ok) return 4;
    std::cout << "Provider A arrived at: " << outpost.display_name
              << " (spawn=" << mgr.Travel().CurrentSession().resolved_spawn_point_id << ")\n";

    // Travel Custom Village -> Vanilla
    if (mgr.RequestTravel({"vanilla:bherna", "", false}) != ErrorCode::Ok) return 5;
    if (mgr.Travel().OnSceneLoadResult(true) != ErrorCode::Ok) return 6;
    std::cout << "Provider A returned to: Bherna Village\n";

    mgr.Shutdown();
    return 0;
}
