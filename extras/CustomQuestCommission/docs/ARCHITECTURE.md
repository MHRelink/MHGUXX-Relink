# Custom Quest & Commission API — Architecture

> Version: `1.0.0` · Language: C++17 core + C11 versioned ABI (`CqcApiV1`)  
> Host Target: MHGU (Switch v1.4.0) / MHGUXX-Relink (ABI v17 992 B & ABI v18 1016 B)

## 1. Design Principles

1. **Zero re-implementation of existing frameworks**:
   - **Custom Village API** (`runtime/gu/src/town.rs`, PR #79 / #148): dynamically resolved via `rm_native_town_query_v1` / `rm_native_town_request_v1`.
   - **Custom Gathering Hub API** (`extras/CustomGatheringHub`, PR #94): reused directly via `extras/CustomGatheringHub/include/CustomGatheringHub/CApi.h` (`CghApiV1`).
   - **Relink Quest Backend** (`runtime/gu/src/quest/`): custom quests with `native_quest_id >= 10,000,000` are queued via `rm_native_register_content_v1` (`{"quests":[...]}`).
   - **Relink Multiplayer & LDN**: reused via `rm_native_quest_party_v1` (`RmQuestPartyV1`) and `rm_native_net_ldn_status_v1` (`RmNetLdnStatusV1`).
2. **Organization-wide generality**: Zero Dundorma-specific code, zero hardcoded mod content, and zero changes to `runtime/` or `extras/CustomGatheringHub/`.
3. **Strict separation of layers**:
   - **Quest** (`QuestRegistry` / `QuestLifecycle`): actual executable MHGU quest.
   - **Commission** (`CommissionRegistry` / `CommissionLifecycle`): NPC or story-driven request that may link 0, 1, or many Quests.

## 2. Module Layout

```text
extras/CustomQuestCommission/
├── include/CustomQuestCommission/
│   ├── Types.hpp                  # Error codes, Result<T>, state enums, snapshots, namespaced IDs
│   ├── ProviderRegistry.hpp       # Multi-mod provider registration, dependency & ownership checks
│   ├── EventDispatcher.hpp        # Typed events, game-thread affinity, tag dedup, weak_ptr guards
│   ├── QuestTypes.hpp             # QuestDescriptor (16 fields + custom_fields), filters, states
│   ├── QuestRegistry.hpp          # CRUD, query, retail ID protection, Relink content JSON builder
│   ├── QuestLifecycle.hpp         # REGISTERED -> AVAILABLE -> ACCEPTED -> PREPARING -> RUNNING -> SETTLING -> COMPLETED/FAILED
│   ├── CommissionTypes.hpp        # 12 CommissionTypes, CommissionDescriptor (15 fields + custom_fields)
│   ├── CommissionRegistry.hpp     # CRUD, issuer/linked-quest lookup, query
│   ├── CommissionLifecycle.hpp    # LOCKED -> AVAILABLE -> ACCEPTED -> IN_PROGRESS -> READY_TO_REPORT -> REWARDED (+ REPEATABLE/FAILED/CANCELLED/EXPIRED)
│   ├── ProgressTracker.hpp        # 1:1, 1:N, N:1, 1:0 Quest↔Commission bridge & chain unlocks
│   ├── ProgressionReward.hpp      # Prerequisite/star/urgent unlocks & idempotent reward settlement
│   ├── SaveAdapter.hpp            # Transactional versioned JSON sidecar (save_0/cqc-state-slot<N>.json)
│   ├── NativeQuestBridge.hpp      # IQuestHostBridge + RelinkQuestBridge (MHGU 1.4.0 verified offsets)
│   ├── VillageHubIntegration.hpp  # VillageIntegrationAdapter + GatheringHubIntegrationAdapter
│   ├── QuestCommissionManager.hpp # Unified game-thread facade singleton
│   ├── CApi.h                     # Stable C11 ABI (`cqc_get_api_v1`)
│   └── CustomQuestCommission.hpp  # Umbrella header
└── src/                           # 14 C++17 implementation units
```

## 3. Existing Framework Gap Report

| Capability | Existing Upstream Status | Minimal Extension in This PR |
|---|---|---|
| Custom quest table registration (`>= 10,000,000`) | Provided by `rm_native_register_content_v1` | `QuestRegistry::BuildRelinkContentJson()` generates valid batches |
| Runtime Quest state machine & event bus | Not exposed as unified C++/C API | Added `QuestLifecycle` + `EventDispatcher` |
| NPC Commission & multi-stage chain system | Not present upstream | Added `CommissionRegistry` / `CommissionLifecycle` / `ProgressTracker` |
| Village quest list & NPC dialogue state binding | `town.rs` handles scene/ARC routing only | Added `VillageIntegrationAdapter` layered over `rm_native_town_query_v1` |
| Gathering Hub board & session quest sync | `CustomGatheringHub` handles hub scenes/objects | Added `GatheringHubIntegrationAdapter` layered over `CghApiV1` + `RmQuestPartyV1` |
| Arbitrary out-of-quest item-box reward injection | Not exposed as a generic host C ABI | Exposed pluggable `IRewardDeliveryHandler` + persistent reward ledger (no unsafe raw save-binary writes) |

## 4. Threading & Lifecycle Safety

- Use the game thread for all operations. High-level manager commands and event dispatch check thread affinity; direct registry and lifecycle access is not synchronized.
- `EventDispatcher` supports tag-based deduplication, `std::weak_ptr<void>` expiration cleanup, and reentrant-safe queued add/remove during dispatch.
- `SaveAdapter` uses Relink's transactional `save_tx_begin`/`save_tx_write`/`save_tx_commit` (with `save_tx_discard` rollback and `save_tx_recover` on load).
