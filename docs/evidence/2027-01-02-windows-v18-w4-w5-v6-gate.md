# 2027-01-02 — Windows x64 实机验证：V18 B4-min 双实例门禁、任务看板加入与握手回滚（W4 / W5 / W13-V6）

- 状态：**部分通过**（Windows x64 双实例实机；T6/T7/T8/T10/T16 与 `RMHS_MODE_JOIN` 拦截路径已实测）。XTH `mode=midjoin`、Ryu/room crossplay、真实旧端 `1.1-preview` 混房与看板加入的匹配放行路径未实测，见 §8。
- 关联：#85 认领 W4 + W5 + W13/V6（认领评论已注明 Windows x64 实机与时间窗）；不改代码、ABI、导出、报告 schema 或存档/网络格式。
- 日期：2027-01-02（Asia/Shanghai）。

## 1. 被测构建与环境

| 项 | 值 |
| --- | --- |
| 游戏数据 | Monster Hunter Generations Ultimate 1.4.0（正版），Windows x64 桌面 |
| 源码基线 | 隔离构建基于 master `a233ccde`；其运行时代码与后续 docs-only 提交 `e744e318` 相同；本 PR 基于最新 master `e1fd3f61` 仅改文档，不重新打包二进制 |
| 可执行文件 | `mhguxx-relink.exe`；64,842,752 B；SHA-256 `8D3930FF1698087E1AAD92B36F5FD795BACB3F6616B3BB8AA0F9FC7E241E50D3` |
| Game DLL | `mhgugame.dll`；102,422,016 B；SHA-256 `A4D2E8A09F6EF6FFA8033F1C242AF2365E366961E6BE479CDA9FA0099849FF5E` |
| 运行目录 | 两个隔离运行目录（host / guest）；`data` Junction 只读指向已安装游戏数据；`SaveLocation` 指向运行目录自身；1008×567 窗口；未启动、未写入已安装的 `1.1-preview-effekseer` 目录，也未触碰并行 Phase15 沙箱 |
| 环境变量 | `MHGU_QUICKHUNT=town`、`MHGU_CONTROL=<control-file>`、`MHGU_NO_PREWARM=1`、`MHGU_RM_HANDSHAKE_LOG=1`；T16 场次 host 另设 `MHGU_RM_HANDSHAKE=0` |
| 双实例联机 | Windows 原生 LDN；host `[Multiplayer] Port=39500 Join=`，guest `Port=39501 Join=127.0.0.1:39500`；双方在集会所互见（`handshake: peer` 日志、`玩家一览` 2 人） |

每轮由测试脚本清空日志/截图/`compatibility.json`/`.identity`，复制测试模组后双开进入集会所。测试结束已停止全部测试实例并清空控制文件。

## 2. 测试模组（均为 Lua 5.4；隔离运行目录）

| 模组 | claim | `online` / 说明 |
| --- | --- | --- |
| `hs-quest` | `quest` 7001 | `logical_key=q11401`，`guest_id=10101`，`version=2`，requires `map:hs-map/map/arena`（`guest_id=78, version=2, required=true`） |
| `hs-map` | `map` 7002 | `logical_key=arena`，`guest_id=78`，`version=2` → `hs-map/map/arena` |
| `hs-map-conflict` | `map` 7002 | `logical_key=other-arena`，`guest_id=78`，`version=2` → 同 `guest_id` 异 key（用于 T8 同号异物） |
| `hs-quest-degrade` | `quest` 7001 | 同 `hs-quest`，另加 requires `behavior:hs-quest-degrade/behavior/fx`（`version=1, required=false, cosmetic=true`） |
| `hs-quest-v2` | `quest` 7001 | 同 `hs-quest`，`online` 增加 `"formats":{"content_v2":true}`（用于 T6 本机格式自检） |

## 3. 实机结果总览

| 场景 | 模组组合（host / guest） | 结果 |
| --- | --- | --- |
| T7-A 对端缺必需地图 | `hs-quest,hs-map` / `hs-quest` | 真实 UI 承接 10101 并到出发区确认；host 查询后 `BLOCK`，toast 列出 peer 缺 `map:hs-map/map/arena`；BLOCK 后可移动；双端正常退出 |
| T7-B 发起端缺图自检 + 换任务 | `hs-quest` / `hs-quest,hs-map` | host 确认出发即本机自检 `BLOCK`，`req=0`（未向 guest 发 QUERY）；BLOCK 后取消 10101、承接 10102 并出发 → `OK` 并进入任务加载 |
| T8 对端同号异物 | `hs-quest,hs-map` / `hs-quest,hs-map-conflict` | host `BLOCK SAME_ID_DIFF_CONTENT`（`map:hs-map/map/arena`，local/peer `#78`），toast 指出双方 `#78` |
| T10 仅表现不同 | 双方 `hs-quest-degrade,hs-map` | `DEGRADE COSMETIC`（`behavior:hs-quest-degrade/behavior/fx`）；toast `Mod Handshake Warning ... may continue`；继续进入 10101 任务加载 |
| T6 本机缺 v2 格式 | 双方 `hs-quest-v2,hs-map` | 10101 确认出发：本机自检 `BLOCK FORMAT_UNSUPPORTED`（quest 与 map 两个 provider），`req=0`；BLOCK 后可移动；取消 10101 改接 10102 → `OK` 并进入任务加载 |
| T16 关闭握手开关 | 双方 `hs-quest,hs-map`；host `MHGU_RM_HANDSHAKE=0` | host `handshake: disabled ... no HELLO sent`、入站 HELLO `reason=disabled` 丢弃；host 报告 `enabled=false, peers=[]`；guest 报告 `enabled=true, peers=[]`；全程无 QUERY；host 10101 出发 `gate disabled ... OK advisory` 并进图 |
| 任务看板加入（不匹配） | host `hs-quest,hs-map` 已承接 10101 / guest `hs-quest` | guest 在看板确认加入 → `RMHS_MODE_JOIN` 本机自检 `BLOCK`（缺 `map:hs-map/map/arena`）；toast `Quest Join Blocked` 与面板“加入任务失败。”，停留看板，返回 hub 后报告 `last_gate.mode=join, verdict=BLOCK` |
| 双实例原生 LDN 可行性 | — | host `127.0.0.1:39500` 与 guest `127.0.0.1:39501` 互见，双方 `handshake: peer`，F1 管理页显示 peer；正常退出 code 0 |
| `0x8c02a4` fallback / `FN_START` OK | `hs-quest,hs-map` / 同左 | `depart 10101` 控制命令与真实 UI `FN_START` 均 `OK` 并进入任务加载（复用归档） |

### 3.1 关键日志与报告摘要

```text
// T7-A（host 对端缺地图）
[rm] handshake: detail: gate begin mode=depart quest=10101 target=auto targets=1 need_resolved=0 deps=2 online=1
[rm] handshake: detail: tx=query req=1 mode=depart quest=10101 deps=2 flags=0x00 to=<peer> len=... ok=1 retry=0
[rm] handshake: detail: rx=answer from=<peer> req=1 accepted=1 verdict=BLOCK reasons=missing,advisory resolved=0
[rm] handshake: gate done: mode=depart quest=10101 verdict=BLOCK peers=1 missing=map:hs-map/map/arena advisory
[rm] handshake: detail: gate final req=1 mode=depart quest=10101 verdict=BLOCK peers=1 self_blocked=0 timed_out=0 reasons=missing,advisory
// guest 侧
[rm] handshake: detail: query answered ... verdict=BLOCK
// host toast
Quest Blocked (Mod Handshake) [<peer>] missing map hs-map/map/arena ...

// T7-B（发起端缺地图自检）
[rm] handshake: detail: gate begin mode=depart quest=10101 target=auto targets=1 need_resolved=0 deps=2 online=1
[rm] handshake: gate self-block: mode=depart quest=10101 verdict=BLOCK peers=1 missing=map:hs-map/map/arena
[rm] handshake: detail: gate final req=0 mode=depart quest=10101 verdict=BLOCK peers=1 self_blocked=1 timed_out=0 reasons=missing
// 同会话改接 10102
[rm] handshake: gate done: mode=depart quest=10102 verdict=OK peers=1 advisory=quest:10102
[rm] handshake: detail: gate final req=1 mode=depart quest=10102 verdict=OK peers=1 self_blocked=0 timed_out=0 reasons=advisory

// T8（同号异物）
[rm] handshake: detail: rx=answer from=<peer> req=1 accepted=1 verdict=BLOCK reasons=same_id_diff_content,advisory resolved=0
[rm] handshake: gate done: mode=depart quest=10101 verdict=BLOCK peers=1 same_id_diff_content=map:hs-map/map/arena advisory
// host toast
Mod Handshake Blocked ... same id diff content map hs-map/map/arena (local=#78, peer=#78); ... advisory.

// T10（仅表现不同）
[rm] handshake: detail: rx=answer from=<peer> req=1 accepted=1 verdict=DEGRADE reasons=cosmetic resolved=0
[rm] handshake: gate done: mode=depart quest=10101 verdict=DEGRADE peers=1 cosmetic=behavior:hs-quest-degrade/behavior/fx
// toast
Mod Handshake Warning [<peer>] cosmetic fallback behavior hs-quest-degrade/behavior/fx. Optional behavior may degrade; you may continue.

// T6（本机缺 v2 格式）
[rm] handshake: detail: gate begin mode=depart quest=10101 target=auto targets=1 need_resolved=0 deps=2 online=1
[rm] handshake: gate self-block: mode=depart quest=10101 verdict=BLOCK peers=1 format_unsupported=quest:hs-quest-v2/quest/q11401,map:hs-map/map/arena
[rm] handshake: detail: gate final req=0 mode=depart quest=10101 verdict=BLOCK peers=1 self_blocked=1 timed_out=0 reasons=format_unsupported
// 同会话取消 10101、承接 10102
[rm] handshake: gate done: mode=depart quest=10102 verdict=OK peers=1 advisory=quest:10102
[rm] handshake: detail: gate final req=2 mode=depart quest=10102 verdict=OK peers=1 self_blocked=0 timed_out=0 reasons=advisory

// T16（host 关闭握手）
[rm] handshake: disabled (MHGU_RM_HANDSHAKE=0); no HELLO sent
[rm] handshake: detail: drop from=<guest> len=57 reason=disabled
[rm] handshake: gate disabled: mode=depart quest=10101 verdict=OK peers=1 advisory=quest:hs-quest/quest/q11401,map:hs-map/map/arena
[rm] handshake: detail: gate final req=0 mode=depart quest=10101 verdict=OK peers=1 self_blocked=0 timed_out=0 reasons=advisory

// RMHS_MODE_JOIN（不匹配）
[rm] handshake: detail: gate begin mode=join quest=10101 target=<host-ip> targets=1 need_resolved=0 deps=2 online=1
[rm] handshake: gate self-block: mode=join quest=10101 verdict=BLOCK peers=1 missing=map:hs-map/map/arena
[rm] handshake: detail: gate final req=0 mode=join quest=10101 verdict=BLOCK peers=1 self_blocked=1 timed_out=0 reasons=missing
```

报告字段（`compatibility.json.handshake.last_gate`，来自各轮导出）：

```json
{"quest":10101,"mode":"depart","verdict":"BLOCK","peers":1,"timed_out":false,"summary":"verdict=BLOCK peers=1 missing=map:hs-map/map/arena advisory"}
{"quest":10102,"mode":"depart","verdict":"OK","peers":1,"timed_out":false,"summary":"verdict=OK peers=1 advisory=quest:10102"}
{"quest":10101,"mode":"depart","verdict":"BLOCK","peers":1,"timed_out":false,"summary":"verdict=BLOCK peers=1 same_id_diff_content=map:hs-map/map/arena advisory"}
{"quest":10101,"mode":"depart","verdict":"DEGRADE","peers":1,"timed_out":false,"summary":"verdict=DEGRADE peers=1 cosmetic=behavior:hs-quest-degrade/behavior/fx"}
{"quest":10101,"mode":"depart","verdict":"BLOCK","peers":1,"timed_out":false,"summary":"verdict=BLOCK peers=1 format_unsupported=quest:hs-quest-v2/quest/q11401,map:hs-map/map/arena"}
{"quest":10101,"mode":"join","verdict":"BLOCK","peers":1,"timed_out":false,"summary":"verdict=BLOCK peers=1 missing=map:hs-map/map/arena"}
```

T16 报告差异：

- host：`enabled=false`、`protocol=1`、`peers=[]`、`stats={hello_tx:0, hello_rx:0, drops:89, malformed:0}`、`last_gate={quest:10101, mode:depart, verdict:OK, peers:1, timed_out:false, summary:"verdict=OK peers=1 advisory=quest:hs-quest/quest/q11401,map:hs-map/map/arena"}`。
- guest：`enabled=true`、`peers=[]`、`stats={hello_tx:96, hello_rx:0, drops:96, malformed:0}`。
- 说明：host 关闭握手后 `last_gate.peers=1` 与顶层 `peers=[]` 并存（`gate disabled` 仍按 legacy 路径评估；不影响 `enabled=false`/空 peers/无 HELLO 的结论）；host/guest 日志中均无 QUERY 行。

### 3.2 观察到的重复查询

`FN_START` 真实 UI 出发在 OK / DEGRADE 场次中观察到同一判定连续出现两次 `gate begin/query/answer/final`（`req=1`、`req=2`，间隔约 0–300 ms；T6 的 10102 为约 293 ms，T10 约 120 ms）；两次 verdict 一致。T7-B、T6 和看板不匹配的本机自检拦截为 `req=0`，未发出 QUERY。对端返回的 `BLOCK` 不同：T7-A 与 T8 的应答均为 `req=1`。此处如实记录，不据此单独判定为回归。

## 4. 发现的问题：本机自检 `BLOCK` 的 toast 文案与实际原因不一致

- T7-B（host `hs-quest` 本机缺 map）与任务看板不匹配加入（guest `hs-quest` 本机缺 map）的日志和报告均为 `reasons=missing`、`missing=map:hs-map/map/arena`，但游戏 toast 均显示：
  `Quest Blocked (Mod Handshake) [local] lacks required v2 format support. Use a v1-compatible quest/loadout.`（看板为 `Quest Join Blocked (Mod Handshake)` + 相同正文）
- T6 的真正 `format_unsupported` 自检也显示同一句，因此用户无法从 toast 区分“缺依赖地图”和“本机缺 v2 格式”。
- 源码定位（隔离构建对应的 `runtime/mod_handshake_host.c`）：`hs_collect_gate_issues()` 在 `g->self_blocked` 分支无条件写入 `reason = RMHS_REASON_FORMAT_UNSUPPORTED`、`category = 0`、无 key/id/peer 信息，未保留真实 self-block reason；`hs_append_issue_text()` 对 `category == 0` 的 `FORMAT_UNSUPPORTED` 输出 `lacks required v2 format support`。因此日志/报告正确，而 toast 文案被统一成 v2 format 提示。
- 后续：已单开 [#159](https://github.com/MHRelink/MHGUXX-Relink/issues/159) 跟踪（修正 self-block 的 issue 收集，至少保留 missing/same_id/format 的分类与 key；或至少在 `self_blocked` 时使用真实原因）。本次为 docs-only 证据 PR，未改代码。

## 5. 测试覆盖对照（V6/W4/W5 验收项）

| 验收项 | 本证据结果 |
| --- | --- |
| 真实游戏出发 `BLOCK` 后仍可移动/换任务 | 通过：T7-A BLOCK 后移动；T7-B、T6 自检 BLOCK 后同会话取消 10101、承接 10102 并 `OK` 出发 |
| `OK` 经 `0x5b7b94` 正常进图 | 通过：真实 UI `FN_START` 10101（`hs-quest,hs-map`）与 10102（`hs-quest-v2,hs-map` 与 `hs-quest,hs-map`）均出现任务加载画面；补充 `0x8c02a4` fallback 10101 `OK` 进图 |
| T7 缺地图 `BLOCK(MISSING)` 并列出 key/id；其它任务正常 | 拦截通过：对端缺图 T7-A；发起端自检 T7-B 的日志正确，但提示未列出缺图原因（#159）；其它任务 10102 `OK` |
| T8 同号异物 `BLOCK(SAME_ID_DIFF_CONTENT)` 指出双方 key/ID | 通过：`map:hs-map/map/arena (local=#78, peer=#78)` |
| T10 仅表现不同 `OK`/`DEGRADE(COSMETIC)` 不拦 | 通过：`DEGRADE` 警告后继续进入任务加载 |
| T6 单端支持 v2 等 `BLOCK(FORMAT_UNSUPPORTED)`，其它任务可玩 | 通过：本机格式自检 `BLOCK FORMAT_UNSUPPORTED`；10102 `OK` 并进图 |
| `RMHS_MODE_JOIN` 被拦截（干净退回看板）或放行 | 不匹配场景通过：`BLOCK`、toast、`加入任务失败。`、停留看板、返回 hub；匹配放行未测（§8） |
| T16 `MHGU_RM_HANDSHAKE=0` 真实回滚 | 通过：host 禁用握手、无 HELLO、入站 disabled 丢弃、报告 `enabled:false`/`peers:[]`、v1 任务 `OK`+advisory 进图；默认轮次（其余场次）握手启用且 peers 正常 |
| T14 双实例 Windows 原生 LDN | 通过：本机双实例原生 LDN 互见、HELLO/QUERY/ANSWER 实际往返 |
| T14 Ryu/room crossplay、F_AUX 回退 | 未测（§8） |
| 真实旧端混房不发送 v2 数据 | 未测（§8）；本构建 `formats=1/2/3/8`、B2 v2 未启用，实机日志未见 v2 载荷发送 |
| XTH `mode=midjoin` | 未测（§8） |

## 6. 证据归档（本地隔离归档，未随仓库提交原始日志/截图）

每场测试的完整 `log.txt`、`compatibility.json` 与关键帧截图保存在本机隔离归档目录，文件名按场景分组：

- T7-A：`host-log.txt`、`guest-log.txt`、`host-compatibility.json`、`host-b25_depart.png`、`host-b26_prompt.png`、`host-b27_after_block.png`、`host-b28_after_wait.png`、`host-b29_moved_after_block.png`、`host-b34_saved.png`
- T7-B：`host-log.txt`、`guest-log.txt`、`host-compatibility.json`、`host-10101-depart.png`、`host-10101-confirm.png`、`host-10101-self-block.png`、`host-cancel-10101.png`、`host-select-10102.png`、`host-10102-depart.png`、`host-10102-confirm.png`、`host-10102-loading.png`、`host-report-saved.png`
- T8：`host-log.txt`、`guest-log.txt`、`host-compatibility.json`、`host-depart.png`、`host-confirm.png`、`host-block-same-id.png`、`host-report-saved.png`
- T10：`host-log.txt`、`guest-log.txt`、`host-compatibility.json`、`host-depart.png`、`host-confirm.png`、`host-degrade-warning-loading.png`、`host-report-saved.png`
- T6：`host-log.txt`、`guest-log.txt`、`host-compatibility.json`、`host-depart.png`、`host-confirm.png`、`host-self-block-toast.png`、`host-moved-after-block.png`、`host-cancel-10101.png`、`host-qlist-lv1.png`、`host-accept-10102.png`、`host-f1-lastgate-10102-ok.png`
- T16：`host-log.txt`、`guest-log.txt`、`host-compatibility.json`、`guest-compatibility.json`、`host-qlist.png`、`host-depart.png`、`host-confirm.png`、`host-in-quest-f1.png`、`host-report-saved.png`、`guest-report-saved.png`
- 任务看板不匹配：`host-log.txt`、`guest-log.txt`、`guest-compatibility.json`、`host-quest-accepted.png`、`guest-board-prompt.png`、`guest-board-list.png`、`guest-join-confirm.png`、`guest-join-blocked.png`、`guest-back-hub.png`、`guest-report-saved.png`
- 补充：`ok_fallback_hubquest10101`（`0x8c02a4` fallback OK 进图）、`fn_start_ok_hubquest10101`（`FN_START` OK 进图）、双实例 LDN 可行性归档（`handshake.enabled=true`、`peers` 非空、正常退出 code 0）。

## 7. 复现要点（不含本机路径）

1. 隔离构建后准备两个运行目录（host/guest），各用只读 `data` Junction 指向已安装游戏数据，`SaveLocation` 指运行目录自身；两端 `[Multiplayer]` 分别配置 `Port=39500 Join=` 与 `Port=39501 Join=127.0.0.1:39500`。
2. 按场景把测试模组放入各自 `runtime_mods/<id>/` 并在 `runtime_mods/enabled.txt` 写目录名；启动参数 `MHGU_QUICKHUNT=town`、`MHGU_NO_PREWARM=1`、`MHGU_RM_HANDSHAKE_LOG=1`。
3. 双开进入集会所（host 创建本地集会所、guest 搜索加入）；随后用游戏 UI 完成：接待员承接 10101/10102 → 到出发区确认（触发 `FN_START`）；任务看板选择已承接任务（触发 `FN_BOARD_JOIN`）。
4. F1 → 模组 → Runtime-Mod → 导出模组兼容性报告，读取 `runtime_mods/compatibility.json` 的 `handshake.last_gate` 与 peer/stats；正常退出用 `sdlquit` → 确认。
5. T16 只在 host 启动环境设置 `MHGU_RM_HANDSHAKE=0`；其余轮次不设置该变量。

## 8. 未覆盖 / 边界

- **XTH `mode=midjoin`（`phase=8`）**：本机尚未取得 XTH 运行环境/测试手段，未实测。
- **Ryu/room crossplay（UDP 路径）与 F_AUX 回退**：无 Ryujinx 对端/跨 play 环境，未实测。
- **真实旧端 `1.1-preview` 混房**：未下载并运行旧发布包做新旧混房；当前构建未启用 B2 v2 载荷，双实例测试未包含真实旧端，“真实旧端无感”仍待独立验证。
- **任务看板加入的匹配放行路径**：仅实测不匹配场景（`BLOCK` + 干净退回看板/回 hub）；`hs-quest,hs-map` ↔ `hs-quest,hs-map` 的 `RMHS_MODE_JOIN` `OK`/`DEGRADE` 放行仍未实测（`FN_BOARD_JOIN` 的 `PENDING`/`OK` 透传逻辑仅有离线模型测试）。
- **发起端同号异物自检**：仅实测对端侧 T8；发起端自检 `SAME_ID_DIFF_CONTENT` 未单轮验证。
- **3–4 人局 / 中途换区 / 重聚 / 任务重开**：未覆盖。
- 本证据只代表 Windows x64 正版 1.4.0 + 隔离测试模组；Android/OHOS 未测。B4-min 其他门禁（B2 格式 v2 等）仍按维护者口径保持关闭。
