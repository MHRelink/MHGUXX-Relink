# 2027-01-01 — V18 B1.2b W8 离线身份映射工具 `rmod_identity.py`（仅离线）

## 范围

完成 [V18 Help Wanted](../RUNTIME-MODS-ABI-V18-HELP-WANTED.md) **W8** 的离线工具子项：在 [IDENTITY](../RUNTIME-MODS-ABI-V18-IDENTITY.md) §2.2 规范基础上，提供与 C 宿主 `runtime/runtime_mod_identity.inc` 字节级对齐的离线身份映射 CLI 工具，补齐 `legacy_ids` 显式迁移、离线孤儿清理、跨端 `mapping.json` 比对与确定性合并。

## 改动

1. **`sdk/runtime-mod/rmod_identity.py`**：
   - `validate`：严格校验 `schema==1`、`mapping_version`、规范 SHA-256 `digest`（与 C `rmbuf_json_string()` 一致，不转义非 ASCII UTF-8）、13 个规范 `kind` 数值范围（含 U28a u32 与 U29 u16 `icon_slot`）、`owner`（对齐 PR #122 支持 ≤48 字节 UTF-8 模组 ID）、`key`、`legacy_ids`/`aliases` 上限与唯一性、同 kind 预留 ID（`id` + `legacy_ids`）全局无冲突、拒绝重复 JSON 键。
   - `show`：按 `--owner`/`--kind`/`--status` 过滤并输出人读或 `--json` 摘要。
   - `diff`：比对两份 `mapping.json` 的增删与 `id`/`legacy_ids`/`aliases`/`status`/`content_hash` 变更。
   - `migrate-id`：显式把指定 `key` 的当前主 `id` 迁入 `legacy_ids` 并切换至 `--to-id`（检查范围与跨条目预留冲突、递增 `mapping_version`、重算规范 `digest`、原子替换并可选 `--backup` 生成 `.bak`）。
   - `prune-orphans`：离线显式清理 `status=="orphan"` 条目（支持 `--dry-run`/`--backup`/`--in-place`/`-o`），保留 `active`/`disabled`。
   - `merge`：确定性合并两台设备的 `mapping.json`（同 key 同 id 合并去重 `legacy_ids`/`aliases`；检测 `key_id_mismatch`/`content_hash_mismatch`/`status_mismatch`/`reserved_id_collision`/上限溢出，默认 `--prefer fail` 中止，支持 `--prefer base|other` 显式裁决并在落盘前复核全局不变量）。
2. **`tests/test_rmod_identity.py`**：
   - 7 组单元测试覆盖：空 `[]` digest 与规范常数一致、UTF-8/中文 owner 与别名无 `\uXXXX` 转义、损坏/越界/重复键/跨条目预留冲突拒绝、`validate`/`show`/`diff`/`migrate-id`（含冲突保护与 `.bak`）/`prune-orphans`/`merge`（无冲突与冲突裁决）。
3. **`Makefile`**：
   - 新增 `test-rmod-identity` 目标并接入 `test-rmod-sdk` / `make ci`。

## 验证（仅离线）

- `PATH="/usr/bin:/bin:$PATH" make test-rmod-identity`：7 tests OK
- `PATH="/usr/bin:/bin:$PATH" make ci`：全量通过
- `python3 tools/check_docs_links.py`：0 断链

## 红线与限制

- **不改公共 ABI**（v18 1016 B / v17 992 B / v13 944 B）、**不改导出数**（73）、**不改报告 schema**（2）、**不改存档/网络格式**、**不启用 B2 格式 v2**。
- **仅离线工具与无头测试**；跨模组引用解析（`unresolved` 语义）仍待后续。
