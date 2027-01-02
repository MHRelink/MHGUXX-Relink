# V18 B1.2b W8 剩余：`identity.unresolved` 跨模组引用解析（仅离线）

- 日期：2027-01-02
- 分支：`feat/abi-v18-w8-unresolved`
- 议题：[#85](https://github.com/MHRelink/MHGUXX-Relink/issues/85)（`W8`）
- 验证边界：**仅 Linux 无头 / 离线测试（未实机）**。只读报告诊断，不自动修复或改写 `mapping.json`，不触及 B2 格式 v2 或联机协议。

## 1. 改动范围

遵循 [#85](https://github.com/MHRelink/MHGUXX-Relink/issues/85) 中关于跨模组引用解析的三条共识：

1. **宿主只读解析（`runtime/runtime_mod_report.inc`）**：
   - 在 `report_identity_snapshot()` 中新增只读扫描：遍历所有已注册且带 `content_meta` 的内容，解析可选 `online.requires` 与 `online.optional` 依赖项（格式：`{"category":"<cat>","id":<u32>,"key":"<owner>/<kind>/<local>"}`）。
   - 解析规则：
     - 完整逻辑键（`key` 或映射到其 `aliases`）：确认目标身份。若同时提供 `id` 且与映射条目的 `id` / `legacy_ids` 不一致，记 `"reason":"conflict"`（不修改映射）；若匹配映射但有效状态为 `disabled` / `orphan`，记对应 `"reason":"disabled"` 或 `"reason":"orphan"`；若未找到映射，记 `"reason":"missing"`。
     - 仅提供数字 `(category, id)`：仅当 `category` 映射到已知 `content_kind` 且唯一匹配到活动 claim 或唯一映射 `id`/`legacy_ids` 时视为解析成功（有效状态为 `disabled`/`orphan` 时如实报告）；多个候选报 `"ambiguous"`；未命中报 `"missing"`。
     - 解析成功（目标为 `active` 或存在唯一活动 claim）不输出；全部解析成功或无 `online` 声明时，输出与既有 schema 2 逐字节一致的 `"unresolved":[]`。
   - 输出字段（schema 2 兼容加法结构）：
     - `{"source":"<mod_id>","scope":"content_meta.online","severity":"required|optional","category":"<cat>","key":<string|null>,"id":<u32>,"reason":"missing|disabled|orphan|conflict|ambiguous"}`（确定性排序：`source` → `severity` → `category` → `id` → `key` → `reason`）。
2. **离线校验工具（`sdk/runtime-mod/rmod_compat.py`）**：
   - `_validate_identity()` 扩展结构化校验 `identity.unresolved` 条目（校验 `source`、`reason`、`scope`、`severity`、`category`、`key`、`id` 的类型与取值范围），保留非空时的非致命 advisory warning（将 schema 合法性与运行时就绪态解耦）。
3. **测试**：
   - `tests/test_runtime_mod.c`：在 `test_identity_mapping` 新增 L 段，覆盖 `key` / `aliases` / `legacy_ids` 正常解析、key/id 错配 `conflict`、`disabled`、`orphan`、逻辑键 `missing`、纯数字 `missing`、`optional` 级别，并断言 `mapping.json` 在只读扫描前后逐字节不变。
   - `tests/test_rmod_compat.py`：更新 `test_identity_entry_checks()`，验证合法结构化 `identity.unresolved` 条目 0 error + advisory warning，以及畸形条目触发 schema error。

## 2. 不变量守卫

- 公共 ABI 不变：`RmHostApi` v18 = **1016 B**，v17 = **992 B**，v13 = **944 B**。
- 宿主导出不变：**73** 项。
- `compatibility.json` schema 不变：**2**（无未解析项时仍为 `"unresolved":[]`）。
- `mapping.json` schema（1）不变，解析过程严格只读、不自动修复或写盘。
- B2 格式 v2 保持关闭。

## 3. 离线验证结果

- `python3 tests/test_rmod_compat.py`：**35 tests OK**
- `make test-rmod-sdk`：全量通过（含 `test_rmod_compat` 35 OK、`test_rmod_identity` 7 OK、`rmod_check` 16 示例 0 error / 0 warning）
- `make test-native-abi`：`v18 size=1016 v17=992 v13=944 OK`
- `make test-runtime-mod`（LuaJIT）& `make RM_LUA=lua54 test-runtime-mod`（Lua 5.4）：双后端 **3540 checks, 0 failures**
- `PATH="/usr/bin:/bin:$PATH" make ci`：退出码 0
- `make -j$(nproc)`：Linux 主程序 `build/mhguxx-relink` 链接通过
- `python3 tools/check_docs_links.py`：0 断链
