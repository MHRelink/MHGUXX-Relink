# Custom World Map & Travel API — Architecture

> Version: `1.0.0` · Language: C++17 core + C11 versioned ABI (`CwmApiV1`)  
> Host Target: MHGU (Switch v1.4.0) / MHGUXX-Relink (ABI v17 & ABI v18)

## 1. Design Principles

1. **Zero re-implementation of existing frameworks**:
   - **Custom Village API** (`runtime/gu/src/town.rs`): dynamically resolved via `rm_native_town_query_v1` / `rm_native_town_request_v1` and arrival poses via `rm_native_town_arrival_v1`.
   - **Custom Gathering Hub API** (`extras/CustomGatheringHub`): reused via `CghApiV1` (`has_hub`, `load_scene`, `unload_scene`, `switch_scene`).
   - **Custom Quest & Commission API** (`extras/CustomQuestCommission`): reused via `CqcApiV1` (`get_quest_state`, `get_commission_state`).
2. **General-purpose**: Zero mod-specific or town-specific hardcoding. Any third-party mod can register villages, gathering hubs, or standalone scenes under its own provider namespace.
3. **Non-destructive UI extension**: Renders custom markers and paginated lists via `RmHudFrame` without overwriting vanilla world map resources.

## 2. Travel State Machine

```text
REQUESTED -> VALIDATING -> PREPARING -> LEAVING_CURRENT_SCENE -> LOADING_DESTINATION -> APPLYING_SPAWN_POINT -> COMPLETED
                |                                                        |
                v                                                        v
            REJECTED                                                LOAD_FAILED -> RECOVERY_REQUIRED -> (AttemptRecovery) -> IDLE
```

- `CANCELLED` may be entered from any active travel state via `CancelTravel()`.
- While an active travel state is in progress, new `RequestTravel()` calls fail with `ErrorCode::TravelInProgress`.
- While in `RECOVERY_REQUIRED`, new `RequestTravel()` calls fail with `ErrorCode::RecoveryRequired` until `AttemptRecovery()` succeeds.

## 3. Target Routing Mutual Exclusion

| `DestinationType` | Required Field | Forbidden Fields | Backend |
|---|---|---|---|
| `VanillaVillage` | `retail_location_id` (0..7) | `target_village_id`, `target_gathering_hub_id`, `target_scene_id` | `rm_native_town_request_v1(0, retail_id)` |
| `CustomVillage` | `target_village_id` (`RmTownV1::key`) | `target_gathering_hub_id`, `target_scene_id` | `rm_native_town_request_v1(slot, 0)` + `rm_native_town_arrival_v1` |
| `CustomGatheringHub` | `target_gathering_hub_id` (`hub_id`) | `target_village_id`, `target_scene_id` | `CghApiV1::load_scene` / `switch_scene` / `unload_scene` |
| `StandaloneScene` | `target_scene_id` | `target_village_id`, `target_gathering_hub_id` | `IWorldMapHostBridge::RequestStandaloneSceneLoad` |
