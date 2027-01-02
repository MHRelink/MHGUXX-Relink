# Runtime Verification Report (L0–L6)

| Level | Scope | Status | Evidence |
|---|---|---|---|
| **L0 Design** | Architecture, descriptors, state machine, UI extension strategy, reuse boundaries | **PASS** | `docs/ARCHITECTURE.md`, `docs/NATIVE_WORLDMAP_UI_AUDIT.md`, `docs/DEVELOPER_GUIDE.md` |
| **L1 Source** | Audited `runtime/gu/src/town.rs`, `runtime/mod_native.h`, `runtime/mod_native_stage.h`, `extras/CustomGatheringHub/include/CustomGatheringHub/CApi.h`, `extras/CustomQuestCommission/include/CustomQuestCommission/CApi.h` | **PASS** | `docs/NATIVE_WORLDMAP_UI_AUDIT.md` |
| **L2 Static** | Zero warnings under `clang++ -std=c++17 -O2 -Wall -Wextra`; DLL export verification (`llvm-objdump -p`) | **PASS** | Verified exports: `rmod_init`, `rmod_shutdown`, `rmod_last_error`, `rmod_abi_min`, `rmod_abi_max`, `cwm_get_api_v1` |
| **L3 Compile** | Windows x64 DLL (`custom_world_map.dll`), static lib (`libcustom_world_map.a`), test suite, Reference Providers A & B | **PASS** | `python extras/CustomWorldMap/build.py` exited `0` |
| **L4 Mock / Offline** | All 9 test suites (`A–I`) + Reference Provider A + Reference Provider B + dynamic DLL load on ABI v17 & v18 | **PASS** | `ALL 9 TEST SUITES (A-I) PASSED.` |
| **L5 Game Runtime** | Real MHGU 1.4.0 executable world map HUD rendering & live village/hub transitions | **BLOCKED(Runtime)** | No live MHGU 1.4.0 game client + RomFS dump available in this build environment |
| **L6 Full Real-Device** | End-to-end PC/Android hardware verification with multi-mod custom villages & gathering hubs | **BLOCKED(Runtime)** | Requires live MHGUXX-Relink client with custom village `.arc` archives and icon textures |

## Required Test Scenarios (A–H + I)

| ID | Scenario | Level Reached | Status |
|---|---|---|---|
| **A** | Vanilla Village → Custom Village (`alpha:sky_hamlet`, spawn applied, full state history) | L4 | **PASS** |
| **B** | Custom Village → Vanilla Village (`vanilla:kokoto`) | L4 | **PASS** |
| **C** | Two distinct providers (`provider_alpha`, `provider_beta`) registering custom village, gathering hub (`CghApiV1`), and standalone scene + UI pagination | L4 | **PASS** |
| **D** | Locked destination cannot be traveled to (`Rejected`, host never called, UI shows locked reason) | L4 | **PASS** |
| **E** | All 6 unlock conditions satisfied (Quest, Commission, VillageVisited, Rank, StoryEvent, Custom) → unlocked & travel succeeds | L4 | **PASS** |
| **F** | Target scene load failure → `LoadFailed` → `RecoveryRequired` → `AttemptRecovery()` restores previous scene | L4 | **PASS** |
| **G** | Unregistering provider cleans up destinations, custom conditions, and UI textures without affecting other providers or vanilla | L4 | **PASS** |
| **H** | Vanilla map destinations preserved, protected from spoofing/deletion, and vanilla-to-vanilla travel works | L4 | **PASS** |
| **I** | Mutual-exclusion descriptor validation (`AmbiguousTarget`), duplicate request guard (`TravelInProgress`), dynamic DLL ABI v17/v18 load | L4 | **PASS** |

## Steps Required to Unblock L5 / L6

1. Install `custom_world_map.dll` and `mod.ini` under `runtime_mods/custom-world-map-api/` alongside a test custom village mod and custom gathering hub mod.
2. Launch MHGUXX-Relink with MHGU 1.4.0 `exefs/` + `romfs/`, open the world map, verify `RmHudFrame` overlay markers and paginated destination list.
3. Execute live round-trip travel between vanilla villages, custom village (`rm_native_town_request_v1` + `rm_native_town_arrival_v1`), and custom gathering hub (`CghApiV1`), including failure recovery.
