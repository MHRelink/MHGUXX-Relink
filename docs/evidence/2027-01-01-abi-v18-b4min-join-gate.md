# V18 B4-min W1：`RMHS_MODE_JOIN`（加入他人任务）门禁接线交付证据（2027-01-01）

- **分支 / 基线**：`feat/abi-v18-b4min-join-gate`，基于 `origin/master` `a39aa2c5`。
- **范围**：**B4-min W1 剩余接线（仅离线）**——在 Quest Board 加入轮询函数 `FN_BOARD_JOIN (0x980808)` 上挂外层门禁钩子 `board_join_gate`，在 `req->state == 0`（调用 `f_5bf558` 发送集会所加入请求之前）触发 `handshake_gate_begin(RMHS_MODE_JOIN, &task, target_ip)`，并新增内部辅助 `ldn_slot_ip(int slot)` 将发布者槽位 `0..3` 解析为精准 LDN 虚拟 IPv4（未知/跨端/多义时回退 `0` 查询全部已连同伴）。
- **明确边界**：**仅 Linux 无头模型测试与离线 CI**，未跑真实游戏实机（与 `FN_START` 一起留待 W13/V6 实机验收）；不改公共 ABI（仍 `RmHostApi` v18 1016 B / v17 992 B / v13 944 B）、不改宿主导出数（仍 73 项）、不改 `compatibility.json` schema（仍 2）、不改 wire format、不改存档与网络协议；**B4-min 五条门禁仍未全部达成，B2 格式 v2 仍不得启用**。

## 1. 交付改动

- `runtime/net/net.h`、`runtime/net/ldn.c`：新增内部函数 `uint32_t ldn_slot_ip(int slot)`：
  - station 端 `slot == 0` 返回集会所房主虚拟 IP（优先 `L.info` node 0，回退 `L.up.ip`）；
  - host 端直连/LAN 按唯一匹配的 `L.nodes[i].game_slot == slot + 1` 返回对应 station IP；
  - 永不返回 `L.own_ip`；跨端（Ryujinx/room）或无法唯一确定时返回 `0`（调用方回退全员查询）。
- `runtime/hle/handshake_gate.c`：
  - 新增 `FN_BOARD_JOIN (0x980808)` 外层钩子 `handshake:join_gate`（`board_join_gate`），利用游戏自身每帧轮询机制实现完全非阻塞门禁：
    - 仅在 `req->state == 0`、`!in_quest()`、`ldn_net_up()` 且 `FN_BOARD_ENTRY (0x5bd8c0)` 返回有效条目、记录号与 `req+0x14` 匹配、`quest_id != 0` 且存在已连同伴时拦截；其余情况（离线、0 同伴、任务中、`state != 0`、记录失效、`begin` 返回错误）直接透传原函数，零发包、零延迟。
    - `RMHS_GATE_PENDING` 时返回 `0`（保持游戏原生“加入中”轮询，`req->state` 保持 `0`，不发送 `f_5bf558` 组队包）；
    - `RMHS_GATE_DONE` 且 `RMHS_BLOCK` 时弹出 `Quest Join Blocked (Mod Handshake)`（7000 ms）并返回 `3`（走游戏自身加入失败/取消分支 `L_97f638`，干净退回任务看板）；
    - `RMHS_GATE_DONE` 且 `RMHS_OK`/`RMHS_DEGRADE`（`DEGRADE` 弹出 `Mod Handshake Warning` 5000 ms）时透传原函数完成加入（状态 `0 -> 1`）；
    - 挂起期间上下文变化（换任务/记录号/槽位/房间/同伴变化）自动重置并重新发起查询；被其它门禁抢占（`mode`/`request_id` 不符）时安全取消并返回 `3`；`handshake_gate_tick()` 在离线/入图/状态离开 `0` 时清理残留 `g_join`。
- `tests/test_handshake_gate.c`：
  - 更新钩子安装断言（3 → 4 项：`FN_START`、`FN_SEL_UPDATE`、`FN_TOWN_DEPART`、`FN_BOARD_JOIN`）与 `test_partial_install`（覆盖 4 个钩子任一安装失败）；
  - 新增 `test_board_join_gate()`（+29 checks → **355 checks / 0 failures**）：覆盖离线/0 同伴/任务中/`state!=0`/记录号不匹配/`quest_id=0`/`begin` 错误透传、即时 `OK`（含 `poster_slot` 精准 IP 目标）、即时 `DEGRADE`、即时 `BLOCK`（返回 `3` 且不改 `req->state`）、异步 `PENDING→PENDING→OK`、`PENDING→BLOCK`（含未知槽位回退 `target_ip=0`）、`PENDING→DEGRADE`、挂起期间上下文切换重查、被其它门禁抢占取消、以及 `handshake_gate_tick` 离线清理。

## 2. 本机离线验证（Linux 无头）

| 命令 | 结果 |
| --- | --- |
| `make test-handshake` | 通过：`handshake: 1388 checks, 0 failures` |
| `make test-handshake-deps` | 通过：`handshake-deps: 739 checks, 0 failures` |
| `make test-handshake-host` | 通过：`handshake-host: 613 checks, 0 failures` |
| `make test-handshake-gate` | 通过：`handshake-gate: 355 checks, 0 failures`（clang `-std=gnu11 -O2 -g -Wall -Wextra -Werror`） |
| `valgrind --leak-check=full --error-exitcode=1 obj/settings-test/test-handshake-gate` | 通过：`355 checks, 0 failures`；`0 errors from 0 contexts`；`in use at exit: 0 bytes in 0 blocks` |
| `make -j$(nproc)` | 通过：`build/mhguxx-relink` 主程序链接通过 |
| `make ci` | 通过（见提交前全量复跑：`CI_EXIT=0`，含 `test-native-abi` v18 1016 B、`test-layering`、`test-docs-links` 0 断链、双后端 `test-runtime-mod`、`test-handshake*`） |
| `git diff --check` | 通过（无输出） |

## 3. 限制与未做

1. **未实机**：`FN_BOARD_JOIN (0x980808)` 与 `FN_START (0x5bf934)` 均尚未在真实游戏双实例中验收（归入 W13/V6）。
2. **B4-min 仍未达门禁**：逐项失败 UX / F1 握手状态面板（W2 剩余）、可选 `F_AUX` 传输（W3）、T14 双实例联机与旧端混房/实机回滚（W4/W5/V6）仍待完成；B2 格式 v2 继续禁用。
