# V18 W11 SDK 工具链：`native-v18` 原生示例与 `rmod_check.py` 中文/UTF-8 ID 对齐（仅离线）

- 日期：2027-01-01
- 分支：`feat/abi-v18-w11-sdk-native-v18-utf8`
- 议题：[#85](https://github.com/MHRelink/MHGUXX-Relink/issues/85)（`W11`）
- 验证边界：**仅 Linux 离线单测与假宿主测试（未实机）**。不改运行时 ABI/导出/报告 schema/存档/网络。

## 1. 改动范围

1. **新增 V18 原生示例 `sdk/runtime-mod/examples/native-v18/`**：
   - `mod.ini`：声明 `native_abi_min = 18`、`native_abi_max = 18`、`requires_capabilities = 0x0001, 0x0002`、`optional_capabilities = 0x0004, 0x0005, 0x0006`。
   - `native.c`：演示 `rmod_abi_min`/`rmod_abi_max`、`api->capability_query`、`api->environment_get`、`api->lifecycle_register`（`SETUP`/`READY`/`SHUTDOWN`）与 `rm_native_lookup` 查询 `rm_mod_ready_v1`。
   - `test.c`：离线假宿主 C11 测试（验证拒绝 v17 表、接受 v18 表并按序触发 `SETUP`/`READY`/`SHUTDOWN` 与 `rmod_shutdown`），已接入 `Makefile` `test-sdk-helpers` / `make ci`（含 `native-v18.so` `-Wall -Wextra -Werror` 编译）。
2. **对齐 `sdk/runtime-mod/rmod_check.py` 与 PR #122 运行时行为**：
   - 新增 `valid_mod_id()`（与 `runtime/runtime_mod.c` `name_ok()` 一致：≤48 UTF-8 字节、拒绝 `..`/控制字符/路径分隔符、允许中文等合法非 ASCII UTF-8）。
   - `tests/test_rmod_check.py` 新增 `test_utf8_chinese_mod_ids`（43 tests OK）。

## 2. 离线验证结果

- `make test-sdk-helpers`：`native-v18-test`（`10 checks, 0 failures`）+ `native-v18.so` 零警告通过
- `make test-rmod-sdk`：`test_rmod_check.py` 43 OK + `test_rmod_pack.py` + `test_rmod_compat.py` 全通过
- `PATH="/usr/bin:/bin:$PATH" make ci`：退出码 0
- `make test-docs-links`：0 断链
