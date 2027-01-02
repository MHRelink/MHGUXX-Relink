# 2027-01-01 — V18 W11 SDK 工具链 V18 + UTF-8 对齐（`rmod_new.py` / `rmod_list.py`；仅离线）

## 范围

推进 [V18 Help Wanted](../RUNTIME-MODS-ABI-V18-HELP-WANTED.md) **W11** 工具链子项，将 `rmod_new.py` 与 `rmod_list.py` 对齐 V18 manifest 能力/ABI 声明与 PR #122 UTF-8/中文模组 ID 与目录名解耦语义。

## 改动

1. **`sdk/runtime-mod/rmod_new.py`**：
   - 新增 `--abi 5|18` 与 `--v18`（仅 `--kind native`）：生成带 `native_abi_min = 18`、`native_abi_max = 18`、`requires_capabilities = 0x0001@1, 0x0002@1` 的 `mod.ini` 与使用 `rmod_abi_min/max`、`capability_query`、`environment_get`、`lifecycle_register` 的 V18 `native.c` 脚手架，`build.sh` 可直接编译并通过 `rmod_check.py`。
   - 模组 ID 校验改用 `rmod_check.valid_mod_id()`，对齐 PR #122（支持 ≤48 字节 UTF-8 中文 ID，仍拒绝空格、`..` 等非法字符）。
2. **`sdk/runtime-mod/rmod_list.py`**：
   - `manifest_mod()` 在 `--json`（format 1 加法字段）与人读输出中新增 `native_abi`（`min`/`max`）与 `capabilities`（`required`/`optional`）展示。
   - `enabled.txt` 禁用/启用匹配优先按逻辑 `id` 查找、回退目录名，支持中文目录名与逻辑 `id` 不同的模组。
3. **测试**：
   - `tests/test_rmod_new.py`（6 OK）：覆盖 `--kind native --v18` 脚手架编译与 `rmod_check`、中文 ID 脚手架及非法 `--v18` 组合拒绝。
   - `tests/test_rmod_list.py`（19 OK）：覆盖 V18 `native_abi`/`capabilities` JSON 与人读输出、中文目录名 + 独立逻辑 ID 的 `enabled.txt` 禁用匹配。

## 验证（仅离线）

- `PATH="/usr/bin:/bin:$PATH" python3 tests/test_rmod_new.py`：6 tests OK
- `PATH="/usr/bin:/bin:$PATH" python3 tests/test_rmod_list.py`：19 tests OK
- `PATH="/usr/bin:/bin:$PATH" make ci`：全量通过
- `python3 tools/check_docs_links.py`：0 断链

## 红线与限制

- **不改公共 ABI**（v18 1016 B / v17 992 B / v13 944 B）、**不改导出数**（73）、**不改报告 schema**（2）、**不改存档/网络格式**、**不启用 B2 格式 v2**。
- 仅离线工具链与无头测试，无需实机。
