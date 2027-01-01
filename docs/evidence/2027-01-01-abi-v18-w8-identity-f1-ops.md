# V18 B1.2b W8 后续：F1 身份映射展示、显式备份/恢复与显式孤儿清理（仅离线）

- 日期：2027-01-01
- 分支：`feat/abi-v18-w8-identity-f1-ops`
- 议题：[#85](https://github.com/MHRelink/MHGUXX-Relink/issues/85)（`W8`）
- 验证边界：**仅 Linux 无头 / 离线测试（未实机）**。`legacy_ids` 自动迁移、`unresolved` 跨模组引用解析与跨端映射合并仍保留为后续项；不触及 B2 格式 v2。

## 1. 改动范围

1. **`runtime/runtime_mod_identity.inc`**：
   - 抽取共用严格解析器 `identity_parse_file()`（`identity_load()` 与备份恢复共用同一套 schema/digest/重复键/重复预留校验）与原子写入辅助 `identity_write_file_locked()`。
   - 新增只读摘要 `identity_ui_summary()`：按有效状态统计 `active` / `disabled` / `orphan` 条目数、版本号、摘要、不可用原因与 `.identity/mapping.json.bak` 是否存在。
   - 新增显式操作：
     - `identity_backup_save()`：原子写入 `runtime_mods/.identity/mapping.json.bak`。
     - `identity_prune_orphans()`：**绝不在启动时自动清理**；仅在用户显式触发时先自动备份至 `mapping.json.bak`，再移除有效状态为 `orphan` 的条目（保留 `active` 与已知 `disabled` 模组），递增 `mapping_version` 并重算 `digest` 原子落盘（写盘失败时回滚内存状态）。
     - `identity_restore_backup()`：使用 `identity_parse_file()` 严格校验 `mapping.json.bak`（畸形/摘要不匹配直接拒绝且不触碰 `mapping.json`），通过后原子替换 `mapping.json` 并恢复内存状态。
2. **`runtime/runtime_mod.c`**：
   - `emit_manage_rows()` 在映射不可用、条目非空或存在备份文件时输出 F1 `Content identity` 区：`rm.manage.identity.status`、`rm.manage:identity-backup`、`rm.manage:identity-prune-orphans`、`rm.manage:identity-restore-backup`（无 keyed 映射与备份时不输出，保持现有 unkeyed 环境零变化）。
   - `settings_activate()` 接入上述三项显式操作并写日志/弹窗提示。
3. **测试**：
   - `tests/test_runtime_mod.c`（`test_identity_mapping` 新增 K 段）：验证 F1 状态行（`active=1, disabled=1, orphan=1`）、显式备份、显式孤儿清理（仅删 `ghost-mod` 保留 `ident-a` 与 `ident-b`，版本 `v10 -> v11`）、显式恢复（回到 `v10` 含 3 条目）及损坏备份被严格拒绝。

## 2. 不变量守卫

- 公共 ABI 不变：`RmHostApi` v18 = 1016 B，v17 = 992 B，v13 = 944 B。
- 宿主导出不变：**73** 项。
- `compatibility.json` schema 不变：**2**。
- `mapping.json` schema（1）与既有 B1.2b 预留/冲突语义不变。

## 3. 离线验证结果

- `make test-runtime-mod`（LuaJIT）& `make RM_LUA=lua54 test-runtime-mod`（Lua 5.4）：双后端 `3382 checks, 0 failures`
- `make -j$(nproc)`：主程序 `build/mhguxx-relink` 链接通过
- `PATH="/usr/bin:/bin:$PATH" make ci`：退出码 0
- `make test-docs-links`：0 断链
