# Custom Quest & Commission API — Developer Guide

## 1. Choosing C++17 or C11 ABI

- **C++17 static linking**: link `build/libcustom_quest_commission.a` and include `CustomQuestCommission/CustomQuestCommission.hpp`.
- **Cross-mod / C runtime loading**: load `custom_quest_commission.dll` (or `.so`), resolve `cqc_get_api_v1`, verify `api->version == CQC_C_API_VERSION && api->size >= sizeof(CqcApiV1)`.

### Ownership and registration

The DLL and a statically linked library do **not** share a registry. Pick one owner for the CQC sidecars. Do not save from multiple copies of the static library into the same slot.

- Static C++: the consuming mod supplies its own native entry points. In its own `rmod_init`, call `mgr.Initialize(api)`, register descriptors and call `mgr.FlushContentRegistration()` once, checking each result. Call `mgr.Shutdown()` on failure or unload. This path uses the initializing mod's API table.
- Shared C ABI v1: `register_quest_basic` adds a descriptor to CQC, not to GU's native tables. The provider must supply its own quest assets and register its GU batch using **its own** host API during **its own** init. The active CQC DLL cannot submit it later on behalf of another mod. Host acceptance is queueing, not proof of a playable quest.
- The examples run with a mock bridge. They neither register playable content with a live host nor verify game rewards or online play.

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

Finish or cancel active quests before loading another slot. A successful load selects that slot for subsequent default saves and replaces the previous runtime progress. Interrupted quests are made available again if unlocked; loading never awards completion. Timed commissions retain whole elapsed seconds (older schema-1 records without this field default to zero). Always check the load result before saving.

## 6. Reference Examples

- `examples/provider_a_village_quest/main.cpp` — standalone custom village quest lifecycle.
- `examples/provider_b_npc_commission/main.cpp` — NPC commission chain with simulated game restart recovery.
