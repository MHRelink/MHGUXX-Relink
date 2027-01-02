# Developer Guide — Custom World Map & Travel API

## 1. Quick Start (C++17)

```cpp
#include "CustomWorldMap/CustomWorldMap.hpp"

auto& mgr = CustomWorldMap::WorldMapManager::Instance();
mgr.Initialize(host_api); // Or nullptr for offline/mock testing

// 1. Register your provider
mgr.RegisterProvider({"my_mod", "My Expansion Mod", "1.0.0"});

// 2. Register a Custom Village destination (mutually exclusive target fields)
CustomWorldMap::WorldMapDestination dest;
dest.destination_id = "my_mod:harbor_town";
dest.provider_id = "my_mod";
dest.display_name = "Harbor Town";
dest.description = "Coastal fishing settlement.";
dest.destination_type = CustomWorldMap::DestinationType::CustomVillage;
dest.target_village_id = "my_mod/harbor_town"; // Matches RmTownV1::key
dest.map_position = {720.0f, 480.0f, 1, 100, CustomWorldMap::MapCoordinateSpace::Design1280x720};
dest.spawn_point_id = "dock_entry";
dest.spawn_points.push_back({"dock_entry", {10.0f, 0.0f, 20.0f}, 90, false, 0, 45.0f, {}, {}});

// 3. Optional unlock conditions (combinable All / Any groups)
dest.unlock_conditions.logic_op = CustomWorldMap::ConditionLogicOp::All;
dest.unlock_conditions.conditions.push_back({
    CustomWorldMap::WorldMapConditionType::RankReached, "", 4,
    CustomWorldMap::RankKind::HunterRank, false, "Reach HR 4"
});

mgr.RegisterDestination(dest);

// 4. Request travel
mgr.RequestTravel({"my_mod:harbor_town", "", false});
```

## 2. Quick Start (C ABI v1)

Load `custom_world_map.dll`, resolve `cwm_get_api_v1()`, and check `api->version == CWM_C_API_VERSION`:

```c
const CwmApiV1* api = cwm_get_api_v1();
api->register_provider("my_mod", "My Mod", "1.0.0");

CwmDestinationBasicV1 d = {0};
d.destination_id = "my_mod:harbor_town";
d.provider_id = "my_mod";
d.display_name = "Harbor Town";
d.destination_type = 1; /* CustomVillage */
d.target_village_id = "my_mod/harbor_town";
d.map_x = 720.0f;
d.map_y = 480.0f;
api->register_destination_basic(&d);

api->request_travel("my_mod:harbor_town", "");
```

## 3. Unloading / Cleanup

Calling `UnregisterProvider("my_mod")` automatically removes all destinations registered by `my_mod`, removes all custom conditions registered by `my_mod`, and destroys all UI textures loaded for `my_mod`. Vanilla destinations and other providers remain unaffected.
