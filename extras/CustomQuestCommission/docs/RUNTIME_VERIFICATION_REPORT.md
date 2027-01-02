# Runtime Verification Report (L0–L6)

> The matrix below describes the original #155 Windows submission. For the follow-up changes see the [offline follow-up results](../../../docs/evidence/2027-01-02-cqc-regressions.md). The modified Windows DLL was tested under Wine with a mock host, not in a real game.

| Level | Scope | Status | Evidence |
|---|---|---|---|
| **L0 Design** | Architecture, descriptors, state machines, reuse boundaries | **PASS** | `docs/ARCHITECTURE.md`, `docs/DEVELOPER_GUIDE.md` |
| **L1 Source** | Audited `runtime/gu/src/town.rs`, `runtime/gu/src/quest/*`, `runtime/hle/*`, `extras/CustomGatheringHub/` | **PASS** | `docs/NATIVE_QUEST_CHAIN_AUDIT.md` |
| **L2 Static** | Zero warnings under `clang++ -std=c++17 -O2 -Wall -Wextra`; DLL export verification (`llvm-objdump -p`) | **PASS** | Exports verified: `rmod_init`, `rmod_shutdown`, `rmod_last_error`, `rmod_abi_min`, `rmod_abi_max`, `cqc_get_api_v1` |
| **L3 Compile** | Windows x64 DLL (`custom_quest_commission.dll`), static lib (`libcustom_quest_commission.a`), tests, Reference Providers A & B | **PASS** | `python extras/CustomQuestCommission/build.py` exited `0` |
| **L4 Mock / Offline** | All 9 test suites + Reference Provider A + Reference Provider B + dynamic DLL load on ABI v17 & v18 | **PASS** | `9 test suites passed.`; Provider A settled/saved; Provider B restart recovery verified |
| **L5 Game Runtime** | Real MHGU 1.4.0 executable quest launch, monster spawn, live tracking, clear/fail & reward screen | **BLOCKED(Runtime)** | No live MHGU 1.4.0 game client + RomFS dump available in this build environment |
| **L6 Full Real-Device / Multi-Client** | End-to-end PC/Android hardware verification & multi-client LDN quest sync | **BLOCKED(Runtime)** | Requires two live MHGUXX-Relink clients connected over LDN with custom quest `.arc` assets |

## Verified L4 Test Matrix

1. `TestProviderRegistryAndDependencies` — PASS
2. `TestQuestCrudRetailProtectionAndContentJson` — PASS
3. `TestQuestLifecycleAndRecovery` — PASS
4. `TestCommissionMappingsChainsAndAllTypes` — PASS
5. `TestProgressionAndOneTimeRewards` — PASS
6. `TestVillageAndGatheringHubIntegration` — PASS
7. `TestSaveRoundTripAndDualProviderIsolation` — PASS
8. `TestThreadSafetyAndEventGuards` — PASS
9. `TestDynamicDllAndAbiV17V18` — PASS

## Steps Required to Unblock L5 / L6

1. Package a test custom quest `q10101001.arc` into RomFS overlay and install `custom_quest_commission.dll` under `runtime_mods/custom-quest-commission-api/`.
2. Launch MHGUXX-Relink with MHGU 1.4.0 `exefs/` + `romfs/`, accept/depart the registered quest via `sQuestSelector`, verify monster spawn, objective updates, `0x3A9490` win/fail callback, `0x388D40` clear credit, `0x6A2380` return to town, and sidecar JSON persistence.
3. Repeat with two connected LDN clients using `GatheringHubIntegrationAdapter` + `rm_native_quest_party_v1` to verify multi-client member join/leave/settlement sync.
