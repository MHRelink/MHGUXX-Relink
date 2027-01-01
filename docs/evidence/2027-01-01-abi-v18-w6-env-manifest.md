# 2027-01-01 — V18 W6 (U30 阶段 1)：`[mod] environment = client|server|both` 清单解析与客户端加载守卫（仅离线）

## 范围

在不引入未实现的 headless/server 运行时、不把 `environment_get()` 伪报为 `RM_ENV_SERVER`、不修改 `RmHostApi` / 导出数 / `compatibility.json` schema 2 的前提下，落地 [V18 Help Wanted](../RUNTIME-MODS-ABI-V18-HELP-WANTED.md) **W6 (U30)** 的阶段 1 客户端侧基础：

1. **宿主侧 (`runtime/runtime_mod.c`)**：
   - `mod.ini` `[mod]` 节新增可选字段 `environment = client | server | both`（精确小写；省略默认 `client`，保护旧模组默认不误跑在未来服务端）。
   - 非法值（如 `headless` 或空串）在清单解析阶段报错 `bad environment '<v>' (client/server/both)`。
   - 声明 `environment = server` 的模组在当前客户端宿主（`RM_ENV_CLIENT`）实例化前即拒绝加载并回滚，错误 `mod requires server environment (host is client)`，不执行 Lua/native/WASM 初始化、不留副作用。
2. **SDK 工具链 (`sdk/runtime-mod/rmod_check.py`、`rmod_list.py`)**：
   - `rmod_check.py`：非法值报 error；`environment = server` 给出 advisory warning（退出码仍为 0）。
   - `rmod_list.py`：`--json`（format 1 加法字段）暴露 `environment`（默认 `"client"`），人读输出在非默认值时展示 `environment: <val>`。
3. **测试**：
   - `tests/test_runtime_mod.c`：`test_manifest_and_optin()` 新增 `env-client`/`env-both`/`env-server`/`env-bad` 断言（LuaJIT + Lua 5.4 双后端覆盖）。
   - `tests/test_rmod_check.py`（44 OK）与 `tests/test_rmod_list.py`（19 OK）覆盖 `environment` 校验与展示。

## 验证（仅离线）

- `PATH="/usr/bin:/bin:$PATH" make ci`：全量通过（含 `test-native-abi`、`test-rmod-sdk`、`test-runtime-mod` LuaJIT + Lua 5.4、`test-docs-links`）

## 红线与限制

- **不改公共 ABI**（v18 1016 B / v17 992 B / v13 944 B）、**不改导出数**（73）、**不改报告 schema**（2）、**不改 `environment_get()`**（仍报告 `RM_ENV_CLIENT` / `flags=0`、`0x0002` 保持 `1/1/0`）。
- U30 阶段 2（真实 headless/服务端进程入口、禁用 render/HUD/touch 边界、`RM_ENV_SERVER` 与 `environment_get.flags` 位分配）留待独立 headless 运行时立项后推进。
