# Custom Quest & Commission API

Generic extension framework for **MHGU (Switch v1.4.0) / MHGUXX-Relink** providing:

- **Custom Quest API** (`QuestRegistry`, `QuestLifecycle`, native `sQuestSelector` / `sQuest` / `sEnemy` execution bridge)
- **Custom Commission API** (`CommissionRegistry`, `CommissionLifecycle`, NPC issuer & story-event tracking)
- **Unified Integration** (`ProgressTracker`, `ProgressionManager`, `RewardManager`, transactional `SaveAdapter`)
- **Reuse of Existing Frameworks**:
  - **Custom Village API** (`runtime/gu/src/town.rs`, PR #79 / #148) via `rm_native_town_query_v1` / `rm_native_town_request_v1`
  - **Custom Gathering Hub API** (`extras/CustomGatheringHub`, PR #94) via `cgh_get_api_v1()`
  - **Relink Content & Multiplayer APIs**: `rm_native_register_content_v1`, `rm_native_quest_party_v1`, `rm_native_net_ldn_status_v1`
- **Dual Interfaces**: C++17 native headers + stable versioned C11 ABI (`cqc_get_api_v1()`) compatible with **ABI v17 (992 B)** and **ABI v18 (1016 B)**.

Designed for the entire **MHRelink** organization. Contains zero Dundorma-specific or mod-specific content.

## Build & Test

```powershell
python extras/CustomQuestCommission/build.py
```

Outputs under `build/`:
- `custom_quest_commission.dll` — MHGUXX-Relink Windows x64 Runtime Mod DLL
- `libcustom_quest_commission.a` — Static library for direct C++17 linking
- `test_custom_quest_commission.exe` — Unit, integration, dual-provider, restart recovery, ABI v17/v18, and dynamic DLL load tests
- `example_provider_a_village_quest.exe` — Reference Provider A (custom village quest)
- `example_provider_b_npc_commission.exe` — Reference Provider B (NPC commission chain + restart recovery)

## Documentation

- [Architecture](docs/ARCHITECTURE.md)
- [Developer Guide](docs/DEVELOPER_GUIDE.md)
- [Native Quest Call-Chain Audit](docs/NATIVE_QUEST_CHAIN_AUDIT.md)
- [Runtime Verification Report (L0–L6)](docs/RUNTIME_VERIFICATION_REPORT.md)
- [Regression Report (Village & Gathering Hub)](docs/REGRESSION_REPORT.md)
- [ABI Compatibility Report (v17 & v18)](docs/ABI_COMPATIBILITY_REPORT.md)
