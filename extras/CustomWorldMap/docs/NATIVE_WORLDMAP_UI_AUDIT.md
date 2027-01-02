# Native World Map UI Audit (MHGU 1.4.0 / Relink)

## 1. Audited Runtime Hook Points

From `runtime/gu/src/town.rs`:

- **World-map destination panel hook**: `0x570c54` (`destinations(panel: u32) -> u32`)
  - Native panels map to a fixed 4-village array: `panels = [2u32, 0, 1, 3]`.
  - Panel enabled flag at `[panel + 104]`, label pointer at `[panel + 80]`.
  - When a custom village uses a retail carrier (`1..4`), native GU disables that carrier's stock row solely because `sGameControl+0x4c == entry.carrier`. `town.rs` restores that row without modifying `sGameControl`.
- **Scene transition & location state**:
  - `sGameControl` (`0x188CA48`): `+0x4c` = current location (`0..7`), `+0x4d` = sub-area.
  - `sLobby` (`0x18979F0`): `+920` = pending lobby command.
  - `sQuestSelector` (`0x188AE38`): `+0xd65` & `+0xd68` = posted quest guard.
  - `0x6bd0fc` (`walk`), `0x6bdfd0` (`change`), `0x6bcae8` (`enter`).

## 2. Native Capacity Limitations

- The stock MHGU world map layout exposes a fixed slot count for vanilla villages and facilities (`0..7`).
- Inserting arbitrary third-party destinations directly into the native panel array cannot scale cleanly across multiple independent mods and risks overwriting vanilla resources or conflicting across providers.

## 3. Composable Extension Strategy (`WorldMapUiExtension`)

- **Overlay markers**: Uses `RmHudFrame` (`rm_native_hud_add`) to draw custom markers, icons (`ui_texture_file`), display names, and locked/travelable states scaled from a `1280x720` design space (or normalized `[0,1]` coordinates).
- **Pagination & scrolling**: Adds a composable side list with configurable `page_size` (default `6`), `NextPage()` / `PrevPage()`, and `SetScrollOffset()` so any number of providers and destinations remain accessible without modifying vanilla UI archives.
- **Deferred travel queueing**: UI hit-testing calls `QueueTravelFromUi(dest_id)` only; `WorldMapManager::Tick()` consumes the request on the game thread outside the render callback.
