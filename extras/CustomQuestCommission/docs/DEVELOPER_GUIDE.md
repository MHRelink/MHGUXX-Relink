# Custom Quest & Commission API — Developer Guide

## 1. Choosing C++17 or C11 ABI

- **C++17 static linking**: link `build/libcustom_quest_commission.a` and include `CustomQuestCommission/CustomQuestCommission.hpp`.
- **Cross-mod / C runtime loading**: load `custom_quest_commission.dll` (or `.so`), resolve `cqc_get_api_v1`, verify `api->version == CQC_C_API_VERSION && api->size >= sizeof(CqcApiV1)`.

## 2. Registering a Provider & Custom Quest

```cpp
auto& mgr = CustomQuestCommission::QuestCommissionManager::Instance();
mgr.RegisterProvider({"my-mod", "My Mod", "1.0.0", {}, {}});

CustomQuestCommission::QuestDescriptor q;
q.quest_id = "my-mod:alpine_patrol";
q.provider_id = "my-mod";
q.quest_type = CustomQuestCommission::QuestType::Hunt;
q.display_name = "Alpine Patrol";
q.category = CustomQuestCommission::QuestCategory::Village;
q.rank = {CustomQuestCommission::RankTier::Low, 2};
q.map_id = 3;
q.native_quest_binding.native_quest_id = 10101001u; // Must be >= 10,000,000
q.unlock_conditions.always_unlocked = true;
q.reward_definition.zenny = 2800;
mgr.RegisterQuest(q);
```

To register custom quests into Relink's native GU quest tables during startup, call `mgr.FlushContentRegistration()` while `rm_native_register_content_v1` is accepting init-time batches.

## 3. Registering NPC Commissions (1:1, 1:N, N:1, 1:0)

- **1:0 (non-quest commission)**: leave `linked_quest_ids` empty and report progress via `mgr.Tracker().ReportNonQuestObjective(commission_id, objective_id, value, is_absolute)`.
- **1:1 / 1:N / N:1**: populate `linked_quest_ids`. When any linked quest finishes (`OnQuestCompleted`), `ProgressTracker` automatically updates all accepted/in-progress commissions that reference it and transitions them to `READY_TO_REPORT` once completion conditions are met.
- **Multi-stage chains**: set `unlocks_commission_ids` / `prerequisite_commission_ids` / `unlocks_quest_ids` / `unlocks_facility_ids`.

## 4. Integrating with Village & Gathering Hub APIs

- **Village**:
  - `mgr.Village().BindVillageQuestList(village_key, accept_entry_id, quest_ids)`
  - `mgr.Village().BindNpcCommission(village_key, npc_id, commission_id)`
  - `mgr.Village().ResolveNpcDialogueState(npc_id)` returns `Default`, `HasAvailableCommission`, `HasInProgressCommission`, `HasReadyToReportCommission`, or `ChainCompleted`.
- **Gathering Hub**:
  - Attach `CghApiV1` via `mgr.GatheringHub().SetGatheringHubApi(cgh_get_api_v1())`
  - `mgr.GatheringHub().BindHubQuestBoard(hub_id, board_id)`
  - `mgr.GatheringHub().PublishQuestToHubBoard(hub_id, quest_id)`
  - `mgr.GatheringHub().CreateMultiplayerQuestSession(hub_id, quest_id)` / `SyncMultiplayerSession` / `SettleMultiplayerSession`

## 5. Persistence

Call `mgr.SaveProgress(slot)` and `mgr.LoadProgress(slot)` (slots `0..2`). State is written to `save_0/cqc-state-slot<slot>.json` via Relink's transactional save APIs. Retail MHGU save files are never modified.

## 6. Reference Examples

- `examples/provider_a_village_quest/main.cpp` — standalone custom village quest lifecycle.
- `examples/provider_b_npc_commission/main.cpp` — NPC commission chain with simulated game restart recovery.
