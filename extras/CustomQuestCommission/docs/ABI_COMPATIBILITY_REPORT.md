# ABI Compatibility Report (v17 & v18)

## 1. Host ABI Preservation

- **`RmHostApi` v17 (992 B)** and **`RmHostApi` v18 (1016 B)** are completely untouched.
- No fields were inserted, reordered, or removed in any `runtime/mod_*.h` header.
- Host symbol tables and export counts (`tools/check_host_symbols.py`) are unchanged.
- All optional upstream exports are resolved dynamically via `rm_native_lookup`:
  - `rm_native_register_content_v1`
  - `rm_native_town_query_v1` / `rm_native_town_request_v1`
  - `rm_native_quest_party_v1`
  - `rm_native_net_ldn_status_v1`

## 2. Module Entry-Point & Exported C ABI

`custom_quest_commission.dll` exports:
- `rmod_abi_min()` → `17`
- `rmod_abi_max()` → `18`
- `rmod_init(const RmHostApi*)`
- `rmod_shutdown(void)`
- `rmod_last_error(void)`
- `cqc_get_api_v1(void)` → `const CqcApiV1*` (`size = sizeof(CqcApiV1)`, `version = 1`)

## 3. Automated Verification

`TestDynamicDllAndAbiV17V18` dynamically loads `custom_quest_commission.dll` via `LoadLibraryA` / `GetProcAddress`, asserts `rmod_abi_min() == 17` and `rmod_abi_max() == 18`, verifies `CqcApiV1` size/version, and runs full provider/quest/commission lifecycle calls against both a **992-byte ABI v17** host table and a **1016-byte ABI v18** host table.
