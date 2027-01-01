# V18 B4-min W2 剩余：逐项失败 UX 与 F1 握手状态面板（仅离线）

- 日期：2027-01-01
- 分支：`feat/abi-v18-w2-handshake-ux-f1`
- 议题：[#85](https://github.com/MHRelink/MHGUXX-Relink/issues/85)（`W2` 剩余）
- 验证边界：**仅 Linux 无头 / 假宿主 / 模型测试（未实机）**。真实游戏内 F1 布局与联机门禁弹窗仍归入 W13 / V6；B4-min 门禁尚未达成，B2 格式 v2 保持关闭。

## 1. 改动范围

1. **`runtime/mod_handshake_host.{h,c}`**：
   - 扩展 `RmHsGateResult` / `RmHsHostGate`（均属内部结构，不涉及公共 ABI）：新增 `RmHsGateIssue`（最多 `RM_HS_GATE_MAX_ISSUES=8` 项 + `issue_total` 计数）与 `detail[RM_HS_GATE_DETAIL_MAX]`（512 B）。
   - `hs_gate_finalize()` 调用 `hs_collect_gate_issues()`：收集所有非 `RMHS_REASON_NONE` 的逐项 `RmHsResult` 与 peer 级原因（含 `self_blocked` / `NO_HANDSHAKE` / `FORMAT_UNSUPPORTED` / `COSMETIC` / `ADVISORY`），格式化包含对端虚拟 IP（或 `[local]`）、类别、逻辑键/数字 ID、原因与可操作引导文案的 `detail` 字符串（超 8 项附 `+N more`；`OK` 时清零）。
   - 新增只读 F1 快照接口 `rm_hs_host_ui_snapshot_from()` / `rm_hs_host_ui_snapshot()`（复用既有 `rm_hs_host_report_bind()` 与锁回调，未绑定或关闭后返回 `false`）。
2. **`runtime/hle/handshake_gate.c`、`runtime/hle/quest_party_gate.h`**：
   - 出发（`FN_START`/`0x8c02a4`）、任务板加入（`FN_BOARD_JOIN`）与 XTH 中途加入（`phase=8`）在 `BLOCK` / `DEGRADE` 弹窗中优先展示 `gr.detail`（为空时回退 `gr.summary`）。
3. **`runtime/runtime_mod.c`**：
   - `emit_manage_rows()` 在 `rm_hs_host_ui_snapshot(&hs)` 返回真时，在 F1 Runtime Mods 管理页输出 `Mod handshake` 状态区：`rm.manage.handshake.status`、`rm.manage.handshake.peer.<n>`、`rm.manage.handshake.last_gate`、`rm.manage.handshake.issue.<n>`（未绑定握手宿主时不输出，保持现有测试/无头环境零变化）。
4. **测试**：
   - `tests/test_handshake_host.c`：新增 `test_w2_ux_and_ui_snapshot()`（`BLOCK` 缺图逐项明细、`DEGRADE` 外观回退引导、本机 `self_blocked` 引导、`OK` 清零、`rm_hs_host_ui_snapshot` 绑定/解绑）。
   - `tests/test_handshake_gate.c`：验证加入 `BLOCK` 与出发 `DEGRADE` 弹窗优先展示 `gr.detail`。
   - `tests/test_runtime_mod.c`：在 `test_handshake_providers_and_gate()` 中验证 F1 `RM_UI_PAGE_MANAGE` 输出 `rm.manage.handshake.{status,peer.0,last_gate,issue.0,issue.1}` 及解绑后消失。

## 2. 不变量守卫

- 公共 ABI 不变：`RmHostApi` v18 = 1016 B，v17 = 992 B，v13 = 944 B。
- 宿主导出不变：**73** 项。
- `compatibility.json` schema 不变：**2**。
- 握手 wire format、存档格式与网络协议不变。

## 3. 离线验证结果

- `make test-handshake-host`：`655 checks, 0 failures`（`-Wall -Wextra -Werror`）
- `valgrind --leak-check=full --error-exitcode=1 obj/settings-test/test-handshake-host`：`0 errors from 0 contexts`，`0 bytes in 0 blocks`
- `make test-handshake-gate`：`357 checks, 0 failures`（`-Wall -Wextra -Werror`）
- `make test-runtime-mod`（LuaJIT）& `make RM_LUA=lua54 test-runtime-mod`（Lua 5.4）：双后端 `3371 checks, 0 failures`
- `make -j$(nproc)`：主程序 `build/mhguxx-relink` 链接通过
- `PATH="/usr/bin:/bin:$PATH" make ci`：退出码 0
- `make test-docs-links`：0 断链
