# Native ABI V18 开发协作与认领指南 / V18 Help Wanted

> 截至 **2027-01-02**（补充 W13/V2 与 W13/V6 Windows 验证；含 PR #108/#109/#110/#112/#113–#117 与触控修复 `1d5177f1`；W13 实机结果见 §2.1；测试计数以 [STATUS](RUNTIME-MODS-STATUS.md) 顶部为准）。
> 相关文档：[V18 RFC](RUNTIME-MODS-ABI-V18-RFC.md)（范围/契约/开放问题）、[身份规则](RUNTIME-MODS-ABI-V18-IDENTITY.md)、
> [握手门禁](RUNTIME-MODS-ABI-V18-HANDSHAKE.md)、[Native ABI 政策](RUNTIME-MODS-NATIVE-ABI-POLICY.md)、[路线图](RUNTIME-MODS-ROADMAP.md)。
> 议题与进展记录：[issue #85](https://github.com/MHRelink/MHGUXX-Relink/issues/85)。

V18 不是维护者闭门项目：设计、实现、离线测试、平台实机、文档和翻译都欢迎组织里的任何人认领。本页把**已经做完的**、
**还缺的**、**怎么上手**和**红线**写清楚，照着认领即可；不需要等维护者分配。

## 1. 现在做到哪一步了

以下均为**已合入 master** 的交付；标“仅离线/假传输”的表示 Linux 无头测试与假宿主验证，**不代表真实游戏/Windows/Android 已实机**。

| 块 | 状态 | 入口 / 证据 |
| --- | --- | --- |
| **B1.1** v18 表（1016 B）/ 能力查询 / 生命周期 / 就绪 / 环境 / manifest | 已交付，离线 | [RFC](RUNTIME-MODS-ABI-V18-RFC.md)、[政策](RUNTIME-MODS-NATIVE-ABI-POLICY.md)、[证据](evidence/2026-12-31-abi-v18-b1.md) |
| **B1.2** 诊断报告 `compatibility.json` schema 2 | 已交付，离线 | [COMPAT](RUNTIME-MODS-COMPAT.md)、[证据](evidence/2026-12-31-abi-v18-b12-report.md) |
| **B1.2b** 身份映射（`logical_key`/`mapping.json`/预留/冲突） | 已交付，离线 | [IDENTITY](RUNTIME-MODS-ABI-V18-IDENTITY.md)、[证据](evidence/2026-12-31-abi-v18-b12-identity.md) |
| **U28a** catalog-only 32-bit 内容 ID（`0x0006 content32.catalog`=1/1） | 已交付，离线 | [证据](evidence/2026-12-31-u28a-content32.md) |
| **U29** u16 私有图标槽 128..65535（`0x0004 icon16`=1/1，独立端点 `mhgu_register_icon_v2`，WPN9 冻结） | 已交付，仅离线 | [证据](evidence/2026-12-31-u29-icon16.md) |
| **U32 follow-up** effects owner 计数/按 owner 撤回/`resources.effects_owners` | 已交付，仅离线（Linux 状态机） | [证据](evidence/2027-01-01-u32-effects-owner.md) |
| **B4-min 核心** 握手协议库（wire format/判定/聚合/缓存） | 已交付，离线 | [HANDSHAKE](RUNTIME-MODS-ABI-V18-HANDSHAKE.md)、[证据](evidence/2026-12-31-abi-v18-b4min-core.md) |
| **B4-min 接线 Slice 1** HELLO UDP 47360 / 开关 / `handshake` 报告 / 身份快照 | 已交付，假传输 | [证据](evidence/2026-12-31-abi-v18-b4min-wiring.md) |
| **B4-min Slice 2a/2b/2c** `online` 声明与 D/F 构建、QUERY/ANSWER 门禁状态机、出发/中途加入拦截、`last_gate` | 已交付，仅离线 | [证据](evidence/2026-12-31-abi-v18-b4min-gate.md)、[门禁模型测试证据](evidence/2026-12-31-abi-v18-b4min-gate.md) |
| **W1 加入门禁** `RMHS_MODE_JOIN`（`FN_BOARD_JOIN 0x980808` + `ldn_slot_ip`） | 已交付，仅离线 | [HANDSHAKE](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) §8.1、[证据](evidence/2027-01-01-abi-v18-b4min-join-gate.md) |
| **W2 明细日志与 UX/F1** `MHGU_RM_HANDSHAKE_LOG=1` 明细日志 + 逐项失败 `detail`/`issues[]` 提示 + F1 握手状态面板 | 已交付，仅离线 | [HANDSHAKE](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) §5.2/§5.6、[明细日志证据](evidence/2027-01-01-abi-v18-handshake-detail-log.md)、[UX/F1 证据](evidence/2027-01-01-abi-v18-w2-handshake-ux-f1.md) |
| **PR #108** native stage services（`rmod_stage_v1`，4 个可选导出） | 已交付，Windows 离线/示例测试；Linux 离线 `make ci` | [API](RUNTIME-MODS-API.md)、PR #108、[待实机 V7](#21-待实机验证清单维护者已实现等待认领) |
| **PR #109** F1 浮点滑块/精确输入/单项复位 | 已交付，Windows x64 实机部分验证（1008×567 完整交互；640×360/340×360 部分范围；1920×1080 补充确认键） | [离线证据](evidence/2027-01-01-f1-float-controls.md)、[Windows x64 实机证据](evidence/2027-01-01-windows-f1-float-controls-v8.md)、[待实机 V8](#21-待实机验证清单维护者已实现等待认领) |
| 触控菜单滑动转十字键修复 `1d5177f1`（XTH 署名） | 已交付，Linux 离线 `test-touch` | `docs/TOUCH-CONTROLS.md`、[待实机 V11](#21-待实机验证清单维护者已实现等待认领) |
| 门禁胶水层无头模型测试 `tests/test_handshake_gate.c`（355 checks） | 已交付 | 同上 |

**门禁口径没变**：B4-min 的五条门禁（① HELLO/QUERY/ANSWER 与门禁/UX，② T14 双实例网络验证，③ 旧端混房不发送 v2 数据验证，④ 开关与真实回滚演练，⑤ 依赖身份映射）**未全部达成**；**B2 格式 v2（U28b/WID3/存档 v4/WPN10 等）仍不得启用**。v18 表与导出 **73 项**（PR #108 新增 4 个 stage 独立导出；`RmHostApi` 仍 1016 B，v17 前缀 992 B 不动）。

## 2. 可认领的工作项

编号只是索引，不是顺序；**先到先得、可在 issue #85 里协商拆分**。每项都请先读对应的设计章节再动手。

| 编号 | 工作项 | 涉及位置 | 依赖 / 前置 | 验收（至少） | 需要实机？ |
| --- | --- | --- | --- | --- | --- |
| **W1** | B4-min 剩余实现：`RMHS_MODE_JOIN`（加入他人任务）接线（**已交付离线实现，2027-01-01**；实机归入 W13/V6） | `runtime/hle/handshake_gate.c`、`runtime/net/ldn.c`、`tests/test_handshake_gate.c` | 现有 Slice 2b/2c 门禁 | 已离线覆盖（`test-handshake-gate` 355/0 + `make ci`）；不改 ABI/导出 | 实机归入 V6 |
| **W2** | B4-min 逐项失败 UX / F1 面板（**已交付离线实现，2027-01-01**：`MHGU_RM_HANDSHAKE_LOG=1` 明细日志 + `detail`/`issues[]` 逐项提示 + F1 握手状态行；实机归入 W13/V6） | `runtime/hle/handshake_gate.c`、`runtime/hle/quest_party_gate.h`、`runtime/mod_handshake_host.{h,c}`、`runtime/runtime_mod.c` | W1 可并行 | 已离线覆盖（`test-handshake-host` 655/0、`test-handshake-gate` 357/0、`test-runtime-mod` 3371/0 ×2、`make ci`）；不改 ABI/导出 | 实机归入 V6 |
| **W3** | B4-min 传输后续：`MHGU_RM_HANDSHAKE_PORT` 配置化与 `rm.net_ldn_open` 保留端口冲突策略（**已交付离线实现，2027-01-01**，见[端口证据](evidence/2027-01-01-abi-v18-w3-port-policy.md)）；可选原生 LDN `F_AUX 0xF0` 路径（`MHGU_RM_HANDSHAKE_AUX=1` + `aux_from` 防伪造/限速，**已交付离线实现，2027-01-01**，见[F_AUX 证据](evidence/2027-01-01-abi-v18-w3-faux.md)） | `runtime/mod_handshake.{h,c}`、`runtime/net/handshake.c`、`runtime/net/ldn.c`、`runtime/net/vsock.c`、`runtime/runtime_mod_net.c` | 需先读 [HANDSHAKE](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) §5 | 已离线覆盖（`test-handshake` 1433/0 + `make ci`）；不破坏旧端 | 实机归入 W4/V6 |
| **W4** | **T14 双实例验证**：Windows 原生 LDN 双实例、Ryu/room crossplay（UDP 路径）、真实旧端混房、真实游戏回滚演练（`MHGU_RM_HANDSHAKE=0` 与开关切换） | 实机/组织 Windows 机器；记录到 `docs/evidence/` | 需要两台实例/真实游戏；先与维护者约时间窗 | 日志/报告/截图证据入库；更新 HANDSHAKE §7/§8 与 STATUS。**部分完成（2027-01-02，W13/V6）**：Windows x64 双实例原生 LDN + T6/T7/T8/T10/T16 + 看板不匹配 `RMHS_MODE_JOIN` 已实测，见[摘要与本地归档清单](evidence/2027-01-02-windows-v18-w4-w5-v6-gate.md)，HANDSHAKE §7.4/§8 与 STATUS 已同步；Ryu/room crossplay、F_AUX、真实旧端 `1.1-preview` 混房未测 | **是** |
| **W5** | 真实游戏复测 **FN_START 新拦截**：`BLOCK` 后仍可移动/换任务、`OK` 经 `0x5b7b94` 恢复进图、XTH `mode=midjoin`、`MHGU_RM_HANDSHAKE=0` 回滚 | `runtime/hle/handshake_gate.c`、`runtime/hle/quest_party_join.h` | W4 同类环境 | 逐项记录到证据；发现回归开 issue。**Windows x64 已验部分（2027-01-02）**：`BLOCK` 后移动/换任务、`OK` 进图、`MHGU_RM_HANDSHAKE=0` 回滚已通过；XTH `mode=midjoin` 未测；发现本机自检 `BLOCK` toast 文案误为 `lacks required v2 format support`（日志/报告正确，源码定位 `hs_collect_gate_issues`），已开 [#159](https://github.com/MHRelink/MHGUXX-Relink/issues/159) 跟踪 | **是** |
| **W6** | **U30** 环境声明：阶段 1 `[mod] environment = client\|server\|both` 清单解析、客户端加载守卫与 `rmod_check`/`rmod_list` 校验（**已交付离线实现，2027-01-01**，见[证据](evidence/2027-01-01-abi-v18-w6-env-manifest.md)）；**阶段 2（headless 服务端运行时）已搁置/暂不推进**：MHGU 本质为单机 + 点对点/房间中转联机（联邦服务端仅负责数据中转），无权威游戏逻辑服务端，无需强行建设 headless 服务端入口 | `runtime/runtime_mod.c`、`sdk/runtime-mod/rmod_{check,list}.py` | — | 阶段 1 已离线覆盖；阶段 2 搁置，不作为 V18 阻塞或认领项 | 否 |
| **W7** | **B2 格式 v2 / U28b** 设计与实现（WID3/存档 v4（提案）/WPN10 或替代、迁移与备份回滚、`0x0003 content32`） | `runtime/gu/src/**`、存档/内容编码、`runtime/mod_handshake*` | **必须先达成 B4-min 门禁**；工作量大（约 U29 的 5–10 倍） | 先 RFC 讨论，再分 PR；迁移夹具 + 双实例验证 | 部分需实机 |
| **W8** | B1.2b 后续（**离线部分全部交付**）：F1 映射/身份展示、显式孤儿清理与映射备份/回滚（2027-01-01，见[证据](evidence/2027-01-01-abi-v18-w8-identity-f1-ops.md)）；离线 CLI `rmod_identity.py`（`validate`/`show`/`diff`/`migrate-id`/`prune-orphans`/`merge`，2027-01-01，见[证据](evidence/2027-01-01-abi-v18-w8-identity-cli.md)）；`identity.unresolved` 跨模组只读引用解析（2027-01-02，见[证据](evidence/2027-01-02-abi-v18-w8-unresolved.md)） | `runtime/runtime_mod_identity.inc`、`runtime/runtime_mod_report.inc`、`runtime/runtime_mod.c`、`sdk/runtime-mod/rmod_{identity,compat}.py` | 现有 B1.2b 实现 | 已离线覆盖（`test-runtime-mod` 3540/0 ×2 + `test-rmod-identity` + `test-rmod-compat` + `make ci`） | 否 |
| **W9** | 平台实机验证：**Windows `EFFEKSEER=1`** 启用版（U32 owner 撤回/GPU 排空/CDD 双插件场景）、**旧外部 WPN9 模块**回归（U29）、Android ARM64、OHOS、Windows 双实例 | 各平台构建 + 真实游戏；记录 `docs/evidence/` | 各平台机器/构建环境 | 证据入库；修复发现的问题（单独 PR） | **是** |
| **W10** | 未实机项回归：真实游戏内 U29 图标绘制（128..65535 槽、房间/列表/工坊/手册/装备栏名称内联图标）、WPN9 旧模块、`mhgu_register_icon_v2` 外部 Rust/C 插件 | GU Rust + 真实游戏 | 需要实机 | 截图/日志证据；更新证据与 STATUS | **是** |
| **W11** | 工具链 / SDK：RM-Tools 后续（V18 检查增强、新能力/格式）、SDK 帮助头/示例、`compatibility.json` 消费者（校验/展示脚本）、文档迁移 | 见 [MHGUXX-RM-Tools](https://github.com/MHRelink/MHGUXX-RM-Tools)、`sdk/runtime-mod/`（`rmod_compat.py`、`examples/native-v18`、`rmod_check.py`/`rmod_new.py`/`rmod_list.py` V18 + UTF-8 对齐均已落地，见[工具链证据](evidence/2027-01-01-abi-v18-w11-sdk-tools-v18-utf8.md)，其余子项仍可认领） | 视具体项 | 单测/示例可编译；`rmod_check` 不误报 | 否 |
| **W12** | **本地化**：泰文母语审校（全量 1147 键已译）与繁中/梗体/日/韩/德/法/俄/西审校、README/FAQ 其它语种 | `runtime/settings_locale*.h`、`README.*.md`、`FAQ.*.md` | 见 [LOCALIZATION](LOCALIZATION.md) | `make test-settings-locale`、`test_bundled_fonts` 通过；字体覆盖检查 | 否 |
| **W13** | **实机测试认领（验收）**：在真实游戏/真实平台验证已合入但未实机的交付（清单见 §2.1 **V1–V12**），按 V 编号细分认领；只测不改代码也可以，发现 bug 另开 issue/PR 修复 | 各平台构建 + 真实游戏/真实存档；证据写 `docs/evidence/YYYY-MM-DD-*.md` | 需要自己的正版游戏副本与对应平台机器（Windows / Android / OHOS）；无需先写代码 | 逐项记录平台/版本/步骤/结果/日志或截图；通过后更新对应证据/STATUS 的"未实机"标注；失败项给出复现步骤 | **是** |

> 想做但不在表里的（例如新 SDK 能力、`map` 72 槽另开 issue、其它 U30/U31 细节）请先在 issue #85 描述场景和验证方法，避免撞车与 ABI 漂移。

> **W13/V2 Windows x64 原生补验（2027-01-02）**：Windows x64 隔离构建（master `a233ccde`，正版 1.4.0）已验证 2 native + 1 Lua 三模组 `compatibility.json` schema 2 全字段、身份映射 v1 重启沿用且五轮逐字节不变、同 ID 改绑 identity 冲突、移除 owner 后他人申请预留号 `reserved=true`/orphan、`MHGU_RM_HANDSHAKE=0` 时 `enabled=false`/`peers=[]`/无 HELLO、五轮正常退出 `shutdown(stage=4)`；五份报告 `rmod_compat.py --strict` 与映射 `rmod_identity.py validate` 全过。初始化前/关闭后 `null` 仍仅离线覆盖；Android/OHOS、双实例与真实 LDN 对端未实机。详见[证据](evidence/2027-01-02-windows-v18-v2.md)。

> **W13/V6 Windows x64 双实例门禁补验（2027-01-02）**：Windows x64 隔离构建（master `a233ccde`，正版 1.4.0）+ 本机原生 LDN 双实例（`127.0.0.1:39500` 互见）实测 B4-min：T7-A 对端缺图 `BLOCK` 后可移动；T7-B、T6 本机自检 `BLOCK` 后同会话换 10102 `OK` 进图；T8 同号异物 `BLOCK`；T10 cosmetic `DEGRADE` 警告后继续；T16 `MHGU_RM_HANDSHAKE=0` 时 host `enabled=false`/`peers=[]`/无 HELLO/入站 disabled 丢弃/无 QUERY，v1 任务 `OK`+advisory 进图；任务看板不匹配加入 `RMHS_MODE_JOIN` `BLOCK` 并干净退回看板/hub。另记录自检 `BLOCK` toast 文案误显示 `lacks required v2 format support`（日志/报告为真实 reason，源码 `hs_collect_gate_issues` 无条件写 `FORMAT_UNSUPPORTED`），已开 [#159](https://github.com/MHRelink/MHGUXX-Relink/issues/159) 跟踪。未覆盖：XTH `mode=midjoin`、Ryu/room crossplay、真实旧端 `1.1-preview` 混房、看板匹配放行。详见[证据](evidence/2027-01-02-windows-v18-w4-w5-v6-gate.md)。

### 2.1 待实机验证清单（维护者已实现，等待认领）

**离线/假宿主/模型测试通过 ≠ 实机通过。** 以下都是维护者已合入但**尚未在真实游戏/全部目标平台实机验证**的交付，现按 **V1–V12** 派发认领；认领时在 issue #85 写 `W13 + V编号 + 你有的平台` 即可，可以只领一条或拆成子项。实机验证建议同时覆盖：Windows x64、Android ARM64、OHOS 中你有的平台；至少一种真实游戏流程，并把证据放 `docs/evidence/`。

| 编号 | 待验证交付 | 具体要验证什么 | 需要平台 | 现有限制（为何还没实机） |
| --- | --- | --- | --- | --- |
| **V1** | **B1.1 V18 基础**：v18 表 1016 B、能力查询、生命周期/就绪、环境/manifest 入口 | 真实游戏启动时同时加载一个 v17 与一个 v18 模组：日志显示各自 ABI；`rm.capability` 返回正确；`pre_register/register/setup/ready/shutdown` 顺序与 `rm.on_stage` 回调；失败初始化不重复注册/不回退 ABI；`rm_mod_ready/state` 可查询 | Windows / Android / OHOS 任一或全部 | **Windows x64 已验**（[证据](evidence/2027-01-01-windows-v18-v1.md)，PR #115 + issue #85 补充）：v17 992 B/v18 1016 B 视图、能力查询、`environment=client`、setup→ready、`17..18` 失败不回退；补充在 master `6502a698` 上补采正常退出 `shutdown`(stage=4) 与 V2 `compatibility.json`（schema 2、1,783 B）。Android / OHOS 未实机 |
| **V2** | **B1.2 / B1.2b**：`compatibility.json` schema 2、身份映射/`logical_key`/预留/冲突、`handshake` 对象 | 真实游戏加载多模组后检查 `compatibility.json`：`host/capabilities/modules/identity/resources/formats/handshake` 字段完整且为真实状态；映射版本/摘要重启后沿用；改内容触发冲突/预留；禁用握手时 `handshake.enabled=false` 且空 peers；未初始化/关闭后仍 `null` | Windows / Android / OHOS | [Windows x64 原生](evidence/2027-01-02-windows-v18-v2.md)和 [Linux / Wine](evidence/2027-01-01-wine-v2-u32.md) 已部分单机实测；初始化前和关闭后的 `null` 仅离线覆盖，Android、OHOS 和真实联机待验 |
| **V3** | **U28a**：catalog-only 8 类 32-bit 内容 ID（`0x0006 content32.catalog`=1/1） | 真实游戏模组注册 `>0xffff` 的 catalog-only 内容（如 quest/item 变体），查询/跨模组读取/报告显示正确；guest 绑定类仍按原范围拒绝；旧 v17 行为不变 | Windows / Android / OHOS | 只有离线 `test-runtime-mod` 覆盖 |
| **V4** | **U29** u16 私有图标槽 128..65535（`0x0004 icon16`=1/1，`mhgu_register_icon_v2`，WPN9 冻结） | 真实游戏绘制 256/300/65535 槽图标：装备栏、房间/成员列表、工坊、手册、交易/公会等；旧外部 WPN9 模块不崩溃、仍显示 u8 图标；外部 Rust/C 插件调 `mhgu_register_icon_v2` 与 zz 槽冲突处理；确认图标不落存档/网络 | Windows / Android / OHOS；旧外部 WPN9 模块环境 | 只有离线 `test-gu-content`/`test-runtime-mod`，未实机绘制 |
| **V5** | **U32 follow-up**：effects owner 计数/按 owner 撤回/`resources.effects_owners`（含 Windows `EFFEKSEER=1`） | 非 `EFFEKSEER` 构建：模组失败初始化/卸载/热重载后 `effects_owners` 计数归零且不影响其它 owner；`EFFEKSEER=1` 构建：真实 GPU 渲染下撤回停止播放/取消 in-flight staged/释放 client、committed resident 由 hot22 回收、CDD 双插件共存、无残留/崩溃/泄漏 | Windows（`EFFEKSEER=1` 必须）、Android/OHOS（能编 `EFFEKSEER=1` 时） | 只有 Linux C++ mailbox 状态机与假 ops 测试；Windows EFFEKSEER=1/GPU 排空未实机 |
| **V6** | **B4-min 接线/gate**：HELLO/QUERY/ANSWER、`FN_START`/`0x8c02a4`/`FN_BOARD_JOIN`/XTH `phase=8` 拦截、`last_gate`、开关回滚 | 真实游戏：出发 `BLOCK` 后仍可移动/换任务，`OK` 经 `0x5b7b94` 正常进图；任务看板加入他人任务 `RMHS_MODE_JOIN` 被门禁拦截（干净退回看板）或放行；XTH `mode=midjoin` 中途加入被门禁/放行；`MHGU_RM_HANDSHAKE=0` 真实回滚；T14 双实例 Windows 原生 LDN、Ryu/room crossplay、真实旧端混房不发送 v2 数据；保存 `last_gate`/日志证据 | 两台 Windows 实例 / Android / OHOS + 真实游戏 | **Windows x64 双实例实机部分通过（2027-01-02，W13/V6）**：T7-A/T7-B/T8/T10/T6/T16、`FN_START` `OK` 进图、看板 `RMHS_MODE_JOIN` 不匹配 `BLOCK` 并干净退回看板已验，见[证据](evidence/2027-01-02-windows-v18-w4-w5-v6-gate.md)；**未验**：XTH `mode=midjoin`、Ryu/room crossplay、真实旧端 `1.1-preview` 混房、看板匹配放行；Android/OHOS 未实机；B4-min 其余门禁未达成 |
| **V7** | **PR #108 native stage services**（`rmod_stage_v1`：`translate/check_arc/scene_key/arrive`） | 真实游戏中：`translate` 平移 MOD+地面/墙 SBC 后打包进图，检查站立/行走高度与阻挡墙位置；`check_arc` 读取真实 v06 ARC 目录并报告 MRL/MOD 早期/晚期/缺失/歧义；`scene_key` 读/条件写场景扇叶角度且过期 expected 返回 1 不写；`arrive` 自定义村庄入场镜头/FOV 往返（自定义→商业→自定义）；Android/OHOS 也测 | Windows / Android / OHOS（部分仅 Windows 示例测过） | PR 作者在 Windows 做了离线预览与本地测试；Linux 只跑了示例 C 测试/`make ci`，未覆盖移动端与真实联机场景 |
| **V8** | **PR #109 F1 浮点控件**（滑块/精确输入/单项复位） | 真实游戏 F1：有界 float 显示滑块；鼠标拖动按 min/step 对齐且两端可达；点击数值/确认键打开键盘精确输入（范围内有限值、步长间值、非法输入拒绝）；回转箭头只复位该项且悬停显示默认值；方向键/手柄/触屏 ± 仍工作；窄屏/不同分辨率/Android/OHOS 触摸；Save/Discard 行为与重启持久化 | Windows / Android / OHOS（多分辨率） | PR 作者只跑了 Windows 2560×1600 离线预览和 ImGui 测试；未跑完整 Linux CI/移动端/OHOS。**Windows x64 实机已验**（[证据](evidence/2027-01-01-windows-f1-float-controls-v8.md)）：1008×567 全量交互通过（滑块拖动上下限与步长对齐、精确输入 1234.5/越界拒绝、单项复位隔离、键盘/虚拟手柄步进、Discard/Save/重启持久化、重载后 Reset/Discard 语义）；640×360 仅验证布局、已保存值回显与点击数值打开编辑器；340×360 窄布局隐藏滑块与单项复位入口（仅精确输入/键盘步进通过）；触屏模式仅用鼠标点击 −/+ 验证。补充确认键（1920×1080，同一隔离构建）：键盘 `Return` 与手柄提示的确认键（本次为 B）均可打开精确输入键盘，按返回键（A）取消后配置不变。**待验**：移动端真机触摸（Android/OHOS）、2560×1600 等更大分辨率 |
| **V9** | **多语言扩展**：繁體中文/梗体中文/泰文 + 随包 Noto Sans Thai | 真实游戏设置里 Language 列表显示名称与字形；`MHGU_LOCALE`/系统语言自动选择（zh-TW/HK/MO→繁中、th→泰文、zh-CN→简中）；切换后 F1 全部界面即时更新；泰文渲染/换行/全量文案（含长帮助）；繁體中文台湾用语、梗体中文显示；系统字体回退与三平台打包字体存在性 | Windows / Android / OHOS | 只有离线表/字体覆盖/设置测试；未实机渲染、换行、输入法/字体加载与母语审校 |
| **V10** | **上游同步**（`0c5d36fe` + `840e356f`）：Ahtal-Ka 延迟加入、>2.7 MB subsdk 加载、插件循环/XTH fallback | 我们 fork 合并后实机验证：Ahtal-Ka 延迟加入（`AhtalInfo` 120B/`say_ahtal`/`hear_ahtal`）流程；>2.7 MB subsdk 能加载且插件循环/`g_plugin_end` 不误判；XTH `late_quest/late_hunters` fallback 不回归 | Windows（上游只给 Windows 验证）；Linux/Android/OHOS 复测更好 | 合并后只跑离线 `make ci`/`make -j6`；上游验证不能代表 fork 定制（XTH fallback/插件循环） |
| **V12** | **PR #113 Runtime Mod F1 设置分类**（`settings_groups.ini` 折叠） | 真实游戏 F1：各类别展开/折叠（点击、确认、左关右开）、展开后的滑块/预设/单项复位正常、切换模组返回记得展开状态、不改设置草稿；`settings_groups.ini` 非法/重名回退平铺；旧宿主平铺兼容；Android/OHOS 触摸与窄屏布局 | Android / OHOS（Windows x64 已由作者实机；PC 其它分辨率可选） | Windows x64 实机已验证（Anime Toon 10.1.2、Hunter Wardrobe 3.3.2；旧 1.1-preview 平铺加载）；Android/OHOS 未实机 |
| **V11** | **触控菜单滑动转十字键修复 `1d5177f1`**（XTH 署名） | Android/OHOS 真机：游戏菜单/暂停/物品袋/商店打开时空白区滑动（或未知菜单）以 0.075 屏高/70ms 脉冲/130ms 间隔移动十字键光标，不再只转相机；菜单内点按/直接选中仍正常；关闭菜单/抬手/关闭触控不残留脉冲；不同分辨率/浮点左摇杆/右侧按钮同时按 | Android ARM64 / OHOS 触摸设备 | 只有 Linux `test-touch` 与完整 `make ci` 离线通过，未上真机 |
> **W13/V9 Windows x64 实机补充（2027-01-01）**：Windows x64 隔离构建（master `421b0505`，含 #147）已验证 Language 列表 12 项名称/字形、`MHGU_LOCALE`/系统首选语言自动选择、繁體中文/梗体中文/泰文/文言文切换后 F1 即时更新与泰文长帮助换行、Discard/Save/重启持久化、随包字体加载与移除随包字体后的系统回退（繁中/文言/泰文）；离线 `test_settings_locale`/`test_bundled_fonts`/`test-settings`/`test-settings-panel` 通过。Android/OHOS 真机、输入法、非 Windows 系统回退与母语审校待验。详见[证据](evidence/2027-01-01-windows-l10n-v9.md)。


## 3. 怎么认领（不用等分配）

1. **选一项**：上面表格里挑一个你最熟的（或拆出其中一小块，例如只做 W2 的日志、只做 W12 的日文审校，或 **W13 里的一条 V 编号实机测试**）。
2. **在 issue 留一句话**：在 [#85](https://github.com/MHRelink/MHGUXX-Relink/issues/85) 评论，或新开 issue 用模板
   **「V18 task claim」**（`.github/ISSUE_TEMPLATE/v18_task.yml`）：写编号（如 `W1` 或 `W13/V7`）、你的范围/平台、打算怎么验证、预计 PR 数。
   **只做实机测试也欢迎**：写清平台（Windows x64/Android/OHOS）、游戏版本/存档备份状态、能测的 V 编号和大概时间窗；不需要先写代码。
   维护者会确认并避免重复认领；多人做同一块时按子项拆开。
3. **建分支**：`feat/abi-v18-<topic>`、`fix/abi-v18-<topic>`、`test/abi-v18-<topic>`、`docs/<topic>`、`l10n/<lang>`。
4. **小 PR**：一个 PR 一个主题；不要顺手改无关格式/重排；不改 ABI/导出/存档/网络格式（要改先在 issue 讨论并更新 RFC）。
5. **补证据和文档**：新文件 `docs/evidence/YYYY-MM-DD-<topic>.md`（范围/改动/命令与结果/未实机/限制），同步
   [STATUS](RUNTIME-MODS-STATUS.md) 顶部、[ROADMAP](RUNTIME-MODS-ROADMAP.md)、[COMPAT](RUNTIME-MODS-COMPAT.md)/[RFC](RUNTIME-MODS-ABI-V18-RFC.md) 的相关行，运行 `python3 tools/check_docs_links.py`。
6. **评审与合并**：维护者或另一位成员对照下面清单复核；PR 描述里如实写“仅离线/未实机”。分支落后 master 时请先 rebase。

## 4. 本地开发与验证（Linux 无头为主）

环境注意：本机 WorkBuddy 注入的 `python3` 可能缺 `cryptography`，直接 `make ci` 会在 SDK 检查误报；把 `/usr/bin` 放到 `PATH` 前面（`export PATH="/usr/bin:/bin:$PATH"`），Windows 上按 [WINDOWS-CI](WINDOWS-CI.md)。

```sh
# 完整离线门禁（合并前必跑；约 1–2 分钟）
make ci

# 常用单测目标（按你要改的模块挑）
make test-native-abi        # v13 944 / v17 992 / v18 1016 布局
make test-handshake         # 握手协议库（1380 checks）
make test-handshake-host    # 握手宿主层（551 checks；假 ops/时钟/发送）
make test-handshake-deps    # online 声明/D/F 构建（739 checks）
make test-handshake-gate    # 出发门禁游戏胶水层无头模型（326 checks）
make test-runtime-mod       # 宿主层全量（LuaJIT + Lua54；含 U29/U32/报告）
make test-effects           # 真实 effects mailbox.inc 状态机（32/64 位本地 C++）
make test-gu-content        # GU Rust 镜像重建 + 批次/图标等（cargo 离线）
make test-settings          # 配置/语言
make test-settings-locale   # 本地化表/字体覆盖
make test-settings-panel    # F1 菜单交互
python3 tools/check_docs_links.py

# 泄漏检查（有 valgrind 时）
valgrind --leak-check=full --error-exitcode=1 obj/settings-test/test-handshake-host
make leak-runtime-mod
```

- **GU Rust 手动构建**（若只需编译镜像）：
  `CARGO_TARGET_ARMV7A_NONE_EABI_RUSTFLAGS='-Ctarget-feature=+vfp3,+d32,-neon,-soft-float' cargo build --offline --manifest-path runtime/gu/Cargo.toml --locked --target armv7a-none-eabi --target-dir obj/gu --release`
- **主程序链接**：`make -j6`（Linux 产出 `build/mhguxx-relink`）。
- **Windows/Android**：见 [WINDOWS-CI](WINDOWS-CI.md)、[PARITY-ANDROID-OHOS](PARITY-ANDROID-OHOS.md)；组织里有 Windows 机器的话，W4/W9 是最缺人手的。
- **没有实机也能做很多事**：指针/协议/状态机/判定/报告/声明解析/翻译都已有无头测试模式和假宿主示例可抄（见 `tests/test_handshake_host.c`、`tests/test_handshake_gate.c`、`tests/test_runtime_mod.c`）。

## 5. 代码地图（V18 相关）

| 模块 | 位置 |
| --- | --- |
| v18 宿主表/能力/生命周期/就绪/环境/manifest | `runtime/mod_native.h`、`runtime/mod_native_*.h`、`runtime/runtime_mod.c`、`runtime/runtime_mod_internal.h` |
| 诊断报告 / 身份映射 | `runtime/runtime_mod_report.inc`、`runtime/runtime_mod_identity.inc`、`runtime/runtime_mod_report.h` |
| 握手协议库 / 依赖模型 | `runtime/mod_handshake.{h,c}`、`runtime/mod_handshake_deps.{h,c}`、`runtime/mod_handshake_host.{h,c}` |
| 握手传输适配 / 接收拦截 | `runtime/net/handshake.c`、`runtime/net/net.h`、`runtime/net/ldn.c`、`runtime/net/vsock.c` |
| 出发/中途加入拦截（游戏侧） | `runtime/hle/handshake_gate.c`、`runtime/hle/quest_party_join.h`、`runtime/hle/input.c`、`runtime/main.c` |
| GU Rust（图标/展示/内容批次） | `runtime/gu/src/**`、`runtime/gu/bindings/src/**` |
| effects owner 桥 | `runtime/effects_owner.h`、`runtime/effects/owner_bridge.c`、`runtime/effects/owners.inc` |
| 测试 | `tests/test_handshake*.c`、`tests/test_runtime_mod.c`、`tests/test_effects.cpp`、`tests/test_gu_content.c`、`tests/test_native_abi.c`、`tests/test_rmod_check.py` |
| 文档/证据 | `docs/RUNTIME-MODS-*.md`、`docs/evidence/`、`docs/README.md` |

## 6. 红线与口径（所有 PR 适用）

- **ABI 冻结**：v13 944 B、v17 992 B 视图与偏移不变；v18 = v17 前缀 + 3 指针（1016 B）；`RmHostApi` 只允许末尾追加并升版本。
- **导出不随意增删**：当前 **73** 项（Windows CI `tools/check_host_symbols.py` 核对）；新导出需单独 RFC/issue 结论。报告 `compatibility.json` schema 保持 **2**（加法扩展）。
- **未实机不宣称**：只做了 Linux 无头/假宿主/模型的，写“仅离线/未实机”；实机截图/日志/报告放 `docs/evidence/`，并写清平台、游戏版本、操作步骤与结果；未通过实机的项（§2.1 V1–V12）保持“待实机”标注，**离线测试不能替代实机验收**。
- **B2 门禁**：B4-min 五条门禁未达成前，不启用格式 v2（WID3/存档 v4/WPN10/u16 icon 进存档或网络等）；U29 的 u16 图标槽只在定义 JSON/注册期，不落存档/网络。
- **兼容旧端**：旧模组零重编；WPN9 `register_icon(u8)`/`Weapon.icon: u8` 布局不动；旧端无握手保留旧组合、不发它无法解码的数据；离线单人不等握手。
- **副作用后不换 ABI**：失败初始化留下宿主状态（hooks/claims/instances/stage hooks/内容批次/控制器/effects owner）就不回退旧 ABI。
- **所有权**：宿主按 owner 撤回本模组注册/资源，不得影响其它模组；不跨模组调用回调。
- **安全**：不提交解密/抽取 NSP 的工具或资源；不提交外部插件源码/资源。
- **宁可少说，不伪造**：报告里的字段只能来自真实状态；未实现的能力/字段保持 `null`/`[]`/0/0，不填猜测值。

## 7. PR 评审清单

- [ ] 一个主题；提交信息与 PR 描述写清“改了什么 / 为什么 / 怎么验证”。
- [ ] `make ci` 通过（或说明哪一项因环境没跑）；改到的测试目标单独贴结果。
- [ ] 新逻辑有离线测试；测试是确定性、无网络/无真实游戏依赖；有泄漏风险时跑 valgrind。
- [ ] 未改 ABI/导出/报告 schema/存档/网络格式；若改了，有 issue/RFC 共识并更新政策与守卫测试。
- [ ] 文档同步：STATUS 顶部、证据文件、相关 RFC/COMPAT/HANDSHAKE/IDENTITY/API/ROADMAP；`docs-links` 0 断链。
- [ ] 如实标注“仅离线/假传输/未实机”的边界；未实机项列入验证矩阵；有实机的附平台/结果/证据，没有的明确写“待 W13/V编号 认领验证”。

## 8. 沟通与节奏

- **议题**：设计分歧/新工作项放 issue #85（或另开 issue 并在 #85 链接）；PR 描述里链接 issue。
- **进度**：#85 里维护者会周期性贴合并摘要；自由认领的 PR 合并后由合并者/维护者补一行。
- **每轮同步**：改完实现/验证后更新 `STATUS.md` 顶部快照与 `docs/evidence/`；不要只改代码不改文档。
- **本地化**：单独看 [LOCALIZATION.md](LOCALIZATION.md)（新增语种/补全/字体/测试步骤）。
