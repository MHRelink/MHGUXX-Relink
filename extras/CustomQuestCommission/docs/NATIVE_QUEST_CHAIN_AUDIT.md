# MHGU 1.4.0 Native Quest Call-Chain Audit

All offsets below are relative to `api->game_base(api)` and were audited directly against `MHRelink/MHGUXX-Relink` (`master` commit `e744e318`).

## 1. Verified Native Singletons

| Singleton | Offset | Key Fields Verified | Source Evidence |
|---|---|---|---|
| `sGameControl*` | `+0x188CA48` | `+0x1C` mode (`2..=4` town/hub, `5\|6\|8` quest), `+0x30` local seat, `+0x49` quest area, `+0x4C` location (`0`=Hub, `1..=6`=Village, `7`=Pub, `0xFF`=quest), `+0x4D` sub-area, `+0x50` prev_location | `runtime/gu/src/town.rs`, `bindings/src/scene/runtime.rs` |
| `sQuest*` | `+0x188AD90` | `+0x1C` remaining clock (1/60s), `+0x50` state (`2`=active, `3`=won, `5`=failed), `+0xA4` `cQuestData*` (`+0x08` quest_id, `+0x10` map_id, `+0x2C` rank), `+0xB8` flags, `+0xC0` current reward zenny, `+0xD0` active, `+0xE0` (224) quest_id, `+0xEC` 3×12B objective structs (`+0` flags `0x20`=done/`0x40`=impossible, `+4` u16 target, `+6` u16 remaining, `+8` u16 total), `+0x166A` paid faints | `runtime/hle/latejoin.c`, `runtime/hle/hpscale.c`, `runtime/runtime_mod.c` |
| `sQuestSelector*` | `+0x188AE38` | `+0xD65` flags (`0x01`=ordered, `0x08`=depart), `+0xD68` ordered quest ID | `runtime/hle/quickhunt.c`, `runtime/gu/src/town.rs`, `runtime/host_input.c` |
| `sEnemy*` | `+0x1851FE0` | `+0x1C` 10 monster pointers; actor `+0x1428` status block (`+0x1B6` u16 id, `+0x370` i32 HP) | `runtime/hle/latejoin.c`, `runtime/hle/quickhunt.c` |
| `sNetwork*` | `+0x18843F0` | Online state check via `0x227BA8` | `runtime/gu/src/gu.rs` |
| `sSaveData*` | `+0x1897F78` | `+1068` retail quest bitsets (2048-bit limit; custom IDs `>= 10,000,000` routed to sidecar by `runtime/gu/src/quest/flags.rs`) | `runtime/gu/src/quest/flags.rs` |

## 2. Verified Native Execution Chain & Hooks

| Stage | Function Offset | Role |
|---|---|---|
| Register / Unlock | `0x3D7E90` (`quest_open`), `0x39BB30` (`r_quest_group_load`), `0x3BA88C` (`load_local_quest_data`) | Handled by Relink's built-in `runtime/gu/src/quest/mod.rs` |
| Accept / Cancel | `sQuestSelector +0xD68` / `+0xD65` (`0x01` ordered) | Written by `RelinkQuestBridge::RequestNativeQuestAccept/Cancel` |
| Depart / Start | `sQuestSelector +0xD65` (`0x09` ordered+depart) | Triggers native town idle departure (`0x6BD0FC` -> `0x6C02A4` -> `0x6BDFD0` with `+0xCC == 2`) |
| Scene Transitions | `0x6BCAE8` (`enter`), `0x6BDFD0` (`change`), `0x6A2380` (`quest_return`) | Hooked by `RelinkQuestBridge` for lifecycle tracking and abnormal-exit recovery |
| Multiplayer Board | `0x3BE7E4` (`post_quest`), `0x3BF558` (`join_posted_quest`) | Handled by Relink `runtime/gu/src/quest/mod.rs` for custom IDs |
| Live Progress | `sQuest` `+0x1C`, `+0x50`, `+0xC0`, `+0xEC`, `+0x166A` + `sEnemy` | Polled via `RelinkQuestBridge::PollNativeSnapshot` |
| Win / Fail End | `0x3A9490` (`sQuest` `FN_END`, record `+0x28` state 3=won / 5=failed, `+0x29` reason, `+0x2A` final) | Hooked by `RelinkQuestBridge` (`QuestEndTrampoline`) |
| Clear Credit Commit | `0x388D40` | Hooked by `RelinkQuestBridge` (`QuestClearCommitTrampoline`) |
| Return to Base | `0x6A2380` (`quest_return`) | Hooked by `RelinkQuestBridge` (`QuestReturnTrampoline`) |

## 3. Honest Limitations & Boundaries

- **Native dynamic quest-counter reward item injection outside a quest**: MHGU 1.4.0 does not expose a safe generic runtime API to mutate retail item-box reward screens from arbitrary NPC dialogues. `CustomQuestCommission` therefore exposes a pluggable `IRewardDeliveryHandler` interface alongside a persistent one-time/repeatable reward ledger.
- **Retail ID protection**: All quest IDs `< 10,000,000` are strictly rejected (`ErrorCode::RetailIdProtected`) to match `runtime/gu/bindings/src/quest/mod.rs`.
- **Save format safety**: Retail MHGU save files are never modified; all custom quest/commission progression lives in `save_0/cqc-state-slot<N>.json`.
