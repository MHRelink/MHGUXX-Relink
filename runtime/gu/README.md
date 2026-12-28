# Relink GU content registry

Lua, Native and WASM enqueue one JSON batch per mod during initialization. The host owns the bytes and drops failed initializations. When there is work, [gu_content.c](../gu_content.c) runs the built-in adapter once on GU 1.4.0’s game thread. [registry.rs](src/registry.rs) validates the rows and local controllers before applying them. New registrations do not call Forge, load an NRO or accept mod-supplied code pointers.

For executable styles, the separate [RMS1 entry point](../../sdk/runtime-mod/README.md#外部武器风格模块-rms1) accepts a manifest and a trusted ARM guest image through the same startup queue. The host checks relative relocations and stages hooks before [publishing a controller](src/weapon/style/module.rs). Each module owns its optional frame and foreground HUD callbacks. No content-specific build flags or client-side list are required. The normal JSON path remains data-only.

## Coexistence with mhgu-sdk

- With only legacy content, the original SDK starts normally. A new-only session uses private services and does not scan legacy tables.
- With both installed, the host recognizes `mhgu-sdk.nro`, the unpackaged `mhgu_sdk_runtime.nro`, or a provider exporting `relink_content_v1`. It preflights MT service names and scans `nativeNX/table/{item,monster_reward,equipment,quest}` before processing Relink batches. A pending weapon reserves its ID even while waiting for its class.
- After a successful batch and hook installation, Relink publishes versioned service descriptors (including WCM1 and WCM2) before the Forge content plugins initialize. Only the redundant provider is skipped. Both APIs now write through **one** registry; use distinct IDs. With an occupied service name or no successful batch, the legacy provider is not replaced.
- Back up the entire save directory before switching modes. In a mixed session only, a missing `save_0/relink-content-<slot>.json` falls back to reading `save_0/mhgu-sdk-<slot>.json`. Existing files are never merged; an unreadable or invalid Relink file does not trigger fallback. Subsequent saves go to the Relink sidecar, not the old file. A legacy-only session will not see these changes.

## Runtime

- The client embeds a Rust `no_std` ARM32 image so game pointers and calls have the guest ABI on every host. [layout.ld](layout.ld) and [rt.h](../rt.h) reserve `0xf8100000..0xf9000000` for the image and 64 KiB above it for original calls.
- The host provides game allocation, logging, dispatch hooks and fixed-name character storage (`save_0/relink-content-<slot>.json`). Preflight failures do not activate hooks. Appends spanning multiple game tables are not a transaction: on an error, restart without saving.
- Protocol, examples and limits: [Runtime Mods API §5.3.8](../../docs/RUNTIME-MODS-API.md). [Move graphs and Hunter Arts](src/weapon/style/custom.rs) default to the local offline hunter. A style can bind a button or replace a stock weapon request, use retail or author-supplied LMT clips, schedule HDP hits and branch on motion frames. Ground and air routes share the move graph. [Projectiles](src/weapon/style/custom/projectile.rs) use a separate pool of 16 contacts. Private arts use independent gauges and can opt into a retail SP template without placing private IDs in the retail list. Older clients may reject `custom_arts` or `custom_sp`.
- [Monster controllers](../../docs/RUNTIME-MODS-MONSTERS.md) accept a V2 decision callback from Lua, WASM or Native. Set `monsters[].controller.callback` for that species (`native` remains an alias), not the `controllers` list for hunter styles. The owner supplies decisions, not guest pointers. `ailments` rules work without a callback. Per-frame flags enable `gather` and `platform` at the actor or a watched joint; `carry` opts into A-button pickup and release of a mod-drawn field object in offline solo quests. It never awards a pouch item. Platforms do not transport hunters or replicate over the network.
- `styles[].sync` opts into [remote playback](src/weapon/style/custom/network.rs) for matching, advertised styles and revisions. Peers animate the move without replaying damage, spending stamina or spawning shots. This does not transfer assets or reconcile game state. Only local packet replay has been tested.
- [Smithy options](src/weapon/smithy.rs) bind infusions and ZR ashes to individual high-ID melee weapons. Nonzero parameters use the V3 sidecar. The box preserves sorted weapon positions when GU adds new equipment. No multiplayer support for these parameters.
- [Blade sweeps](src/weapon/style/custom/sweep.rs) interpolate between wrist poses within one live contact. Authors supply the nine-row HTS; the standard example does not require it.

## Build and test from the repository root

Use Rust stable with Cargo and `rustup target add armv7a-none-eabi`. `make` builds the image with the locked dependencies. If MSYS2 provides a different Rust compiler, use the matching GNU rustup toolchain for `GU_CARGO` as in the [Windows workflow](../../.github/workflows/windows-runtime.yml); the cloud build still uses its own Cargo.

- `make test-gu-content` runs the production image in Relink’s interpreter and JIT with a simulated game thread and allocator. No game files or reference checkout required.

## Source

The game bindings and table, menu and save adapters are adapted from `crates/mhgu-sdk` and `plugins/mhgu-sdk-runtime` of [mhgu-mods](https://github.com/a3905579045-alt/mhgu-mods/tree/2a3a72b175ca188f8f9a3ef362d293c6ef518c76). The equipment, smithy, monster behavior and rewards, map, compatibility and custom-move adaptations (including the `crates/mhgu-monster-dsl` compiler subset) use [revision 0f76432](https://github.com/a3905579045-alt/mhgu-mods/tree/0f76432b9c780df37a0de1ccea74eff04a1abcae). See [the upstream MIT notice](LICENSE-MIT) and [third-party notices](../../THIRD_PARTY_NOTICES). The registration entry points, startup queue, host interface and private service storage belong to Relink. Neither a checkout nor a build of the upstream SDK is needed to build or run the client.

Built-in content ports from PR #41 (tonfa, magnet-spike, accel-axe, tarnished, six extreme styles, six monster packs, frontier/mh4u maps, frontier-equipment, mhgu-utilities) and the single-weapon magnet-spike public API from PR #48 were removed in run205; content registration is generic, and mods provide their own styles, controllers and resources.
