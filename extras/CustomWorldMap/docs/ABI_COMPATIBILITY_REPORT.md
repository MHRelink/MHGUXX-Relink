# ABI Compatibility Report

| Export Symbol | Purpose | Required |
|---|---|---|
| `rmod_abi_min` | Returns `17` | Yes |
| `rmod_abi_max` | Returns `18` | Yes |
| `rmod_init` | Initializes `WorldMapManager` and attaches optional `RmHostApi` | Yes |
| `rmod_shutdown` | Releases textures, resets travel/registry/event state | Yes |
| `rmod_last_error` | Returns last diagnostic string | Yes |
| `cwm_get_api_v1` | Returns versioned `CwmApiV1` function table (`size`, `version=1`) | Yes |

## Host ABI Checks

- `RelinkWorldMapBridge::Initialize` accepts any `RmHostApi` with `api->version >= 17` and `api->size >= (api->version == 17 ? 992 : 1016)`.
- All optional host exports (`rm_native_town_query_v1`, `rm_native_town_request_v1`, `rm_native_town_arrival_v1`, `rm_native_hud_add`) are resolved dynamically via `rm_native_lookup`.
- Verified via dynamic `LoadLibraryA("custom_world_map.dll")` with both ABI v17 and ABI v18 mock `RmHostApi` structs in `TestI_ValidationDuplicateAndDllAbi`.
