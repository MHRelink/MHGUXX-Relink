# Custom World Map & Travel API (F05)

General-purpose, zero-hardcoding **Custom World Map & Travel API** for **MHGU (v1.4.0) / MHGUXX-Relink**.

Built as a C++17 core library + stable C11 ABI (`CwmApiV1`), layered cleanly on top of:

- **Custom Village API** (`runtime/gu/src/town.rs` — `rm_native_town_query_v1` / `rm_native_town_request_v1` / `rm_native_town_arrival_v1`)
- **Custom Gathering Hub API** (`extras/CustomGatheringHub` — `CghApiV1`)
- **Custom Quest & Commission API** (`extras/CustomQuestCommission` — `CqcApiV1`)

## Key Features

- **WorldMapDestination Descriptor**: Supports `VanillaVillage`, `CustomVillage`, `CustomGatheringHub`, and `StandaloneScene` with strict mutual-exclusion target validation.
- **WorldMapRegistry**: Namespaced IDs, provider isolation, conflict detection, vanilla destination protection, and cascading unregister cleanup.
- **WorldMapTravelManager**: Unified state machine (`REQUESTED → VALIDATING → PREPARING → LEAVING_CURRENT_SCENE → LOADING_DESTINATION → APPLYING_SPAWN_POINT → COMPLETED`) plus error states (`REJECTED`, `LOAD_FAILED`, `CANCELLED`, `RECOVERY_REQUIRED`), duplicate request protection, and safe rollback recovery.
- **WorldMapConditionEvaluator**: Combinable `All` / `Any` condition groups covering `QuestCompleted`, `CommissionCompleted`, `VillageVisited`, `RankReached`, `StoryEventTriggered`, and `CustomCondition`.
- **WorldMapUiExtension**: Composable, non-destructive `RmHudFrame` overlay with markers, locked/travelable states, and paginated/scrollable destination lists.

## Build & Verify

```bash
python extras/CustomWorldMap/build.py
```

Builds `custom_world_map.dll`, `libcustom_world_map.a`, runs all 9 test suites (`A–I`) including dynamic DLL ABI v17/v18 verification, and executes both reference provider examples.

## Documentation

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)
- [docs/NATIVE_WORLDMAP_UI_AUDIT.md](docs/NATIVE_WORLDMAP_UI_AUDIT.md)
- [docs/DEVELOPER_GUIDE.md](docs/DEVELOPER_GUIDE.md)
- [docs/ABI_COMPATIBILITY_REPORT.md](docs/ABI_COMPATIBILITY_REPORT.md)
- [docs/RUNTIME_VERIFICATION_REPORT.md](docs/RUNTIME_VERIFICATION_REPORT.md)
