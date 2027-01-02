# Runtime Mods 状态、验收清单与逐轮记录

> 2026-12-25 整理：P1–P4 历史验收清单/逐轮记录已移到
> [`archive/RUNTIME-MODS-STATUS-HISTORY.md`](archive/RUNTIME-MODS-STATUS-HISTORY.md)（其中旧状态标记不再维护）；本文档保留
> **当前快照 + 校正后的 P1–P4 审计 + P2 逐轮记录**。API/规范见 [`RUNTIME-MODS-API.md`](RUNTIME-MODS-API.md) 与
> [`RUNTIME-MODS-GUIDE.md`](RUNTIME-MODS-GUIDE.md)，路线图见 [`RUNTIME-MODS-ROADMAP.md`](RUNTIME-MODS-ROADMAP.md)，
> 实机证据见 [`evidence/README.md`](evidence/README.md)。

> **2027-01-02（V18 B1.2b W8 剩余：`identity.unresolved` 跨模组只读引用解析；仅离线）**：`runtime/runtime_mod_report.inc` 在 `report_identity_snapshot()` 中只读扫描 `content_meta.online`（`requires`/`optional`），按逻辑键（含 `aliases`）优先、唯一数字回退（含 `legacy_ids` 与活动 claim）解析跨模组引用，未解出项输出 `{source, scope, severity, category, key, id, reason}`（`missing`/`disabled`/`orphan`/`conflict`/`ambiguous`），全解出或无声明时仍保持 `"unresolved":[]`，绝不改写 `mapping.json`；`sdk/runtime-mod/rmod_compat.py` 同步校验结构并保留非空 warning；`test-runtime-mod` 双后端 **3540/0**、`test_rmod_compat` 35 OK、`make ci` 与 `make -j` 全通过；**不改 ABI（v18 1016 B）/导出（73）/报告 schema（2）**。详见 [证据](evidence/2027-01-02-abi-v18-w8-unresolved.md)。

> **2027-01-02（可选扩展 CustomQuestCommission）**：修复任务选择覆盖、重复结算和跨角色进度残留。[离线回归](evidence/2027-01-02-cqc-regressions.md)仅覆盖 Linux 模拟宿主，未验证实机；不改变 Relink 宿主 ABI。

> **2027-01-02（W13/V2，Windows x64 原生单机）**：在 GU 1.4.0 上完成五轮隔离测试。五份兼容性报告均通过严格校验，身份映射重启后沿用，同一 ID 改绑和预留号冲突均按预期记录。禁用握手时未发送 HELLO。初始化前及关闭后的 `null` 仍仅有离线测试；Android、OHOS 和真实联机待验。见[报告、截图与日志](evidence/2027-01-02-windows-v18-v2.md)。

> **2027-01-02（W4/W5/W13-V6，Windows x64 双实例实机，部分通过）**：GU 1.4.0 隔离构建双实例（原生 LDN，两端互见）实测 B4-min 门禁：对端缺地图 T7-A `BLOCK` 后可移动；发起端自检 T7-B 与 `hs-quest-v2` 格式自检 T6 `BLOCK` 后同会话取消 10101、改接 10102 出发 `OK` 并进入任务；T8 同号异物 `BLOCK`（`#78/#78`）；T10 仅表现不同 `DEGRADE(COSMETIC)` 警告后继续；`MHGU_RM_HANDSHAKE=0` 时 host `enabled=false`/`peers=[]`/无 HELLO/入站 disabled 丢弃/无 QUERY，v1 任务 `OK`+advisory 进图，guest 无 peer；任务看板不匹配加入 `RMHS_MODE_JOIN` `BLOCK` 并干净退回看板/可回 hub。另记录本机自检 `BLOCK` toast 文案误显示为 “lacks required v2 format support”（源码 `hs_collect_gate_issues` 无条件写 `FORMAT_UNSUPPORTED`），已开 [#159](https://github.com/MHRelink/MHGUXX-Relink/issues/159) 跟踪。**未覆盖**：XTH `mode=midjoin`、Ryu/room crossplay、真实旧端 `1.1-preview` 混房、看板匹配放行；B4-min 其余门禁与 B2 v2 状态不变。详见[证据](evidence/2027-01-02-windows-v18-w4-w5-v6-gate.md)。

> **2027-01-01（猎人姿势轨道）**　[怪物控制器](RUNTIME-MODS-MONSTERS.md#猎人姿势轨道)支持从 Lua、Native 和 WASM 逐帧采样多关节姿势，沿用本地单人引导与落地检查。SDK 可合并分层数据。见[离线验证记录](evidence/2027-01-01-grip-tracks.md)。

> **2027-01-01（Lua 世界空间特效）**　[Lua 接入指南](LUA-EFFECTS.md) 与[命中示例](../sdk/runtime-mod/examples/lua-hit-fx/main.lua)。Lua 和 WASM 共用播放服务，支持关闭 WASM 的构建。见[验证记录](evidence/2027-01-01-lua-effects.md)。

> **2027-01-01（三端场景主相机）**　新增[只读相机快照](SCENE-CAMERA.md)。Windows 任务内核对三端一致、加载切换和 FSR 抖动隔离。见[验证记录](evidence/2027-01-01-scene-camera.md)。

> **2027-01-01（命中位置）**　同一接触内的伤害累积会更新 `world_pos`。Windows 任务中已核对两次实际扣血、攻击包复用和纯结算订阅。见[验证记录](evidence/2027-01-01-hit-position.md)。

> **2027-01-01（V18 W6 / U30 阶段 1：`[mod] environment = client|server|both` 清单守卫与 SDK 校验；仅离线）**：`runtime/runtime_mod.c` 支持可选 `[mod] environment`（`client`/`server`/`both`，默认 `client`），非法值拒绝解析，`server` 模组在当前 `RM_ENV_CLIENT` 宿主实例化前安全拒绝（`mod requires server environment (host is client)`，零副作用）；`rmod_check.py` 与 `rmod_list.py` 同步校验与展示；`test_runtime_mod` 双后端、`test_rmod_check`（44 OK）、`test_rmod_list`（19 OK）与 `make ci` 全通过；**不改 ABI（v18 1016 B）/导出（73）/报告 schema（2）**，`environment_get()` 仍如实报告 `RM_ENV_CLIENT`/`flags=0`（阶段 2 headless 服务端留待独立运行时）。详见 [证据](evidence/2027-01-01-abi-v18-w6-env-manifest.md)。

> **2027-01-01（V18 B4-min W3 剩余：可选 `F_AUX 0xF0` 加速传输；仅离线，非实机）**：`runtime/mod_handshake.{h,c}` 新增 `RMHS_AUX_MAGIC (0xF0)` 8 字节封装、`rm_hs_aux_from_env()`（`MHGU_RM_HANDSHAKE_AUX=1`，默认关闭）与 `rm_hs_aux_wrap/unwrap()`；`runtime/net/handshake.c` 保持 UDP 为主路径，启用且非 crossplay 时经 `ldn_send_aux()` 镜像发送并通过 `handshake_aux_received()` 解包回灌；`runtime/net/ldn.c` 在 `aux_from()` 校验 `0xF0` 帧长/版本/保留位/`src_ip == l->ip` 防伪造并施加 8/s + 16 突发限速；`test-handshake` **1433/0**（+29）、`make ci` 与 Linux 主程序链接通过；**不改 ABI（v18 1016 B）/导出（73）/报告 schema（2）/wire format**；未实机（归入 W4 / W13 V6）。详见 [证据](evidence/2027-01-01-abi-v18-w3-faux.md)。

> **2027-01-01（WASM 可选特效播放 V1）**　[接入指南](WASM-EFFECTS.md) 与 [验证记录](evidence/2027-01-01-wasm-effects.md)。用 WAMR 测试了批量命令、回执、隔离和回退，用 Windows 离屏 Vulkan 验证了单模组、双模组、混用 Native 客户端和中途卸载。未进行游戏内或移动设备验收。

> **2027-01-01（V18 W11 SDK 工具链：`rmod_new.py` `--v18`/UTF-8 与 `rmod_list.py` V18 元数据/目录解耦；仅离线）**：`sdk/runtime-mod/rmod_new.py` 新增 `--abi 5|18` / `--v18` 原生 V18 脚手架（`native_abi_min/max = 18`、`requires_capabilities = 0x0001@1, 0x0002@1`、`capability_query`/`environment_get`/`lifecycle_register`）并对齐 `valid_mod_id()` 支持中文/UTF-8 ID；`sdk/runtime-mod/rmod_list.py` 暴露 `native_abi` 与 `capabilities`（JSON + 人读）并按逻辑 `id` 优先匹配 `enabled.txt`（支持中文目录名与逻辑 ID 不同）；`test_rmod_new.py` 6 OK、`test_rmod_list.py` 19 OK、`make ci` 与 `test-docs-links` 全通过；**不改 ABI（v18 1016 B）/导出（73）/报告 schema（2）**。详见 [证据](evidence/2027-01-01-abi-v18-w11-sdk-tools-v18-utf8.md)。

> **2027-01-01（V18 B1.2b W8 离线工具：`rmod_identity.py` 校验/迁移/跨端合并；仅离线）**：新增 `sdk/runtime-mod/rmod_identity.py`（`validate`/`show`/`diff`/`migrate-id`/`prune-orphans`/`merge`，与 `runtime_mod_identity.inc` 规范 JSON、SHA-256 `digest`、13 类范围、预留 ID 唯一性及 UTF-8 `owner` 字节级对齐）与 `tests/test_rmod_identity.py`（7 用例，接入 `Makefile` `test-rmod-identity` / `test-rmod-sdk` / `make ci`）；**不改 ABI（v18 1016 B）/导出（73）/报告 schema（2）/存档/网络**；`unresolved` 跨模组引用解析仍待后续。详见 [证据](evidence/2027-01-01-abi-v18-w8-identity-cli.md)。

> **2027-01-01（V18 W11 SDK：`native-v18` 原生示例 + `rmod_check.py` 中文/UTF-8 ID 对齐；仅离线）**：新增 `sdk/runtime-mod/examples/native-v18/`（演示 V18 ABI 范围声明、`capability_query`、`environment_get`、`lifecycle_register` 与 `rm_native_lookup`，附假宿主 C11 测试接入 `make test-sdk-helpers` / `make ci`）；`sdk/runtime-mod/rmod_check.py` 对齐 PR #122 运行时规则支持 ≤48 UTF-8 字节中文/非 ASCII ID（`test_rmod_check.py` 43 OK）；`make ci` 与 `test-docs-links` 全通过；**不改 ABI（v18 1016 B）/导出（73）/报告 schema（2）**。详见 [证据](evidence/2027-01-01-abi-v18-w11-sdk-native-v18-utf8.md)。

> **2027-01-01（V18 B4-min W3 端口配置与冲突策略；仅离线，非实机）**：`runtime/mod_handshake.{h,c}` 新增 `rm_hs_port_from_env()`（`MHGU_RM_HANDSHAKE_PORT`，仅接受 `1024..65535` 且拒绝与 47318/47319/47321/47322/47350 冲突，默认 `47360`）；`handshake_udp_port()` 统一接入 `handshake.c`/`vsock.c`/`ldn.c`（含 B-entry 隔离放行）；`rm_host_net_ldn_open()` 经 `RmNetLdnOps.reserved_port` 拒绝模组绑定握手保留端口并返回明确错误；`test-handshake` **1404/0**（+16）、`test-runtime-mod` **3384/0 ×2**、`make ci` 与 `make -j` 全量通过；**不改 ABI（v18 1016 B）/导出（73）/报告 schema（2）/wire format**；F_AUX 可选路径与双实例实机仍待后续。详见 [证据](evidence/2027-01-01-abi-v18-w3-port-policy.md)。

> **2027-01-01（V18 B1.2b W8 后续：F1 身份映射展示、显式备份/恢复与显式孤儿清理；仅离线，非实机）**：`runtime/runtime_mod_identity.inc` 与 `runtime/runtime_mod.c` 新增 F1 `Content identity` 区（`rm.manage.identity.status` 显示 `mapping_version`、`active/disabled/orphan` 计数与 `digest`，不可用时显示原因）及三项显式操作：`rm.manage:identity-backup`（原子写入 `.identity/mapping.json.bak`）、`rm.manage:identity-prune-orphans`（绝不自动清理；先自动备份再仅移除有效 `orphan` 条目、保留 `active`/`disabled`、递增版本并原子落盘，失败回滚）、`rm.manage:identity-restore-backup`（经共用 `identity_parse_file()` 严格校验后原子替换 `mapping.json`）；`test-runtime-mod` 双后端 **3382/0**（+11）、`make ci` 与 `make -j` 全量通过；**不改 ABI（v18 1016 B）/导出（73）/报告 schema（2）/存档/网络**；`legacy_ids` 自动迁移、`unresolved` 跨模组引用解析与跨端合并仍待后续。详见 [证据](evidence/2027-01-01-abi-v18-w8-identity-f1-ops.md)。

> **2027-01-01（V18 B4-min W2 剩余：逐项失败 UX 与 F1 握手状态面板；仅离线，非实机）**：`runtime/mod_handshake_host.{h,c}` 为 `RmHsGateResult` 新增 `issues[8]` 与 `detail[512]` 逐项明细及可操作引导文案（`BLOCK`/`DEGRADE`/`self_blocked`/`NO_HANDSHAKE`），出发/加入/中途加入门禁弹窗（`handshake_gate.c`、`quest_party_gate.h`）优先展示 `detail`；新增 `rm_hs_host_ui_snapshot()` 并在 `runtime/runtime_mod.c` 的 F1 Runtime Mods 管理页输出 `rm.manage.handshake.{status,peer.*,last_gate,issue.*}`（未绑定时不输出）；`test-handshake-host` **655/0**（+42，valgrind 0/0）、`test-handshake-gate` **357/0**（+2）、`test-runtime-mod` **3371/0 ×2**、`make ci` 与 `make -j` 全量通过；**不改 ABI（v18 1016 B）/导出（73）/报告 schema（2）/存档/网络**；未实机（归入 W13/V6），B4-min 门禁仍未达成、B2 格式 v2 保持关闭。详见 [证据](evidence/2027-01-01-abi-v18-w2-handshake-ux-f1.md)。

> **2027-01-01（V18 B4-min W1：`RMHS_MODE_JOIN` 加入他人任务门禁接线；仅离线，非实机）**：`runtime/hle/handshake_gate.c` 新增 `FN_BOARD_JOIN (0x980808)` 外层钩子 `board_join_gate`，在 `req->state == 0`（`f_5bf558` 发送加入请求前）读取 `FN_BOARD_ENTRY (0x5bd8c0)` 的任务号与发布者槽位并经内部辅助 `ldn_slot_ip(slot)`（`runtime/net/ldn.c` + `net.h`）精准定位发布者 IP（未知/跨端回退 `0`），以游戏原生每帧轮询实现非阻塞 `RMHS_MODE_JOIN` 门禁（`PENDING` 返回 `0`、`BLOCK` 弹 `Quest Join Blocked (Mod Handshake)` 并返回 `3` 干净退回看板、`OK`/`DEGRADE` 透传原函数）；`tests/test_handshake_gate.c` 扩至 **355 checks/0**（+29）、valgrind 0/0、`make ci` 与 `make -j` 全量通过；**不改 ABI（v18 1016 B）/导出（73）/报告 schema（2）/存档/网络**；未实机（归入 W13/V6），逐项 UX/F1（W2 剩余）、F_AUX（W3）与 T14 双实例（W4/W5）仍待完成，B4-min 门禁未达成、B2 格式 v2 仍禁用。详见 [证据](evidence/2027-01-01-abi-v18-b4min-join-gate.md)。

> **2027-01-01（F1 设置分组，Linux 无头）** 修复含点号的模组 ID 和分组 ID 组合共用展开状态的问题。跨页展开、收起与焦点回归通过，实机待验。[验证记录](evidence/2027-01-01-f1-group-keys.md)

> **2027-01-01（F1 Runtime Mod 设置分类）**：可选 `settings_groups.ini` 将单个模组设置页按类别折叠。Windows 用 Anime Toon 与猎人衣橱验证展开、滑块、预设和快捷换装，旧宿主继续平铺显示。[验收记录](evidence/2027-01-01-runtime-mod-f1-groups.md)

> **2027-01-01（泰文补全：1147/1147 键）**：`runtime/settings_locale_th.h` 补齐剩余 349 条长帮助段落，泰文改为与其它语言一致的全量表（键序同英文基准、格式符逐条一致、除泰文区块外无其它非 ASCII 字符）；`tests/test_settings_locale.py` 按完整表校验、`tests/test_settings.c` 改断言泰文长帮助已译；[LOCALIZATION](LOCALIZATION.md) 与证据同步；不改 ABI/导出/存档/网络；仍需母语审校与实机渲染/换行验证（W12 / V9）。详见[证据](evidence/2027-01-01-thai-localization-complete.md)。

> **2027-01-02（Vulkan 地图光照探针）**　运行时模组可使用静态地形的天光和反弹光探针。Windows 默认构建验证了进区烘焙、昼夜缓存和 F1 重算。见[接口文档](RUNTIME-MOD-SHADERS.md)和[验证记录](evidence/2027-01-02-runtime-mod-map-light-probes.md)。

> **2027-01-01（Vulkan 场景后处理）**：运行时模组可选用 `scene.post.glsl` 读取光照合成后的场景和相机对焦距离。后处理在 HUD 前运行，失败时保留既有光照。见[接口文档](RUNTIME-MOD-SHADERS.md)与 [Windows 实机证据](evidence/2027-01-01-runtime-mod-scene-post.md)。
> **2027-01-01（V18 B4-min W2 明细日志：`MHGU_RM_HANDSHAKE_LOG=1`；仅离线，非实机）**：`runtime/mod_handshake.{h,c}` 新增 `rm_hs_detail_log_from_env`（仅精确 `"1"` 开启；NULL/""/"0"/"01"/" 1"/"true"/"on" 均关）；`runtime/mod_handshake_host.{h,c}` 新增 `RmHsHostConfig.detail_log`（零初始化默认 false）与 `detail: ` 前缀逐事件日志（HELLO tx first/changed/periodic 与编码/发送失败、rx 新/重复/更新、self 回送不记；QUERY/ANSWER 收发、`accepted=0 why=no-gate|wrong-req|not-target|duplicate|no-hello|eval`、`answer=0 why=eval|encode|send`；门禁 `begin/pending/retry/timeout/cancel/final`；入站丢弃 `disabled|offline|rate-limited|malformed|spoofed|stale|invalid`；单播缺失回退 `to=broadcast`）；默认关闭零输出、不额外限速（核心入站 8/s + 16 burst 不变）；`runtime/net/handshake.c` 启动读取并记录 `detail_log=on|off`。脱敏只含 LDN 虚拟 IPv4、进程随机 instance、映射 version/16 B digest 哈希、ABI/formats/lag、request/quest id、verdict/reason 名称与帧长；不含原始报文/真实地址/账号/mod 路径/存档。`test-handshake` **1388 checks/0**（+8）、`test-handshake-host` **613 checks/0**（+62，含 `test_detail_log`）、`test-handshake-gate` **326/0**、`make ci` 全量 rc=0、docs 137 文件 0 断链；**不改 ABI（v18 1016 B）/导出（73）/报告 schema（2）/wire format/存档/网络**；W2 剩余逐项失败 UX/F1 未做，`RMHS_MODE_JOIN`/F_AUX/T14 双实例/真实回滚仍缺，B4-min 门禁未达成、B2 格式 v2 仍禁用。详见 [证据](evidence/2027-01-01-abi-v18-handshake-detail-log.md) 与 [HANDSHAKE §5.6](RUNTIME-MODS-ABI-V18-HANDSHAKE.md)。



> **2027-01-01（W13/V1 Windows x64 实机验证；其余平台未实机）**：Windows x64 正版 1.4.0 隔离运行验证 V18 B1.1 的 v17/992 B 与 v18/1016 B 视图、`capability_query`（`0x0001` lifecycle / `0x0002` environment / `0x0006` content32.catalog = `1/1`，`0x0003` 与非法 `0xffff` = `0/0`）、`environment_get=client`、lifecycle setup→ready 回调与 `rm_mod_ready_v1`/`rm_mod_state_v1` 一致性；声明 `native_abi_min=17` / `native_abi_max=18` 且 DLL 导出范围一致的失败探针，在 v18 注册 setup 后返回 42，日志记录 `not retrying older ABI`，仅一次 init、无 setup 回调、无 v17 重试；补充（issue #85 评论，master `6502a698` 隔离构建）：正常退出 `shutdown`（stage=4）已采（`sdlquit` 路径；回调内 `state` 枚举仍为 2/SETUP，`stage_field=4`），V2 `compatibility.json` 已导出（1,783 B，schema 2，v17/v18 模块、`handshake.enabled=true`/`peers=[]`）；被测二进制为 `0395e53` 近似构建（补充为 `6502a698`）；详见[证据](evidence/2027-01-01-windows-v18-v1.md) §6。Android/OHOS 未实机。

> **2027-01-01（W13/V2 与 U32 怪猎任务合集混装，部分实测）** Linux 经 Wine 运行 Windows x64，GU 1.4.0。七份 F1 报告通过严格校验，映射重启复用、冲突与预留、禁用握手符合预期。两种顺序均可接取蛮颚龙任务，反序完成受控结算。批次被拒时苍火龙仍可接取。握手初始化前及关闭后的 `null` 仅离线覆盖。该轮未测原生平台或联机；V2 的 Windows 原生补验见上。见[截图、报告与日志](evidence/2027-01-01-wine-v2-u32.md)。

> **2027-01-01（W11 子项跟进：`rmod_compat.py` 加固 + 真实宿主报告 fixture；仅离线，非实机）**：PR #110 合入后补齐真实宿主回放与遗漏校验：`rmod_compat.py` 支持 stdin（`-`）与非 UTF-8 退出码 2、摘要/人读输出含 `registrations`/`claims` 计数、补 `scope`/`stats.last`/冲突 location/`hook_order`↔`registrations` 交叉核对/`handshake.protocol` warning；新增 `tests/fixtures/rmod_compat_host_schema2.json` 与 `rmod_compat_host_handshake.json`（来自 `test-runtime-mod` 真实导出，仅删 `disabled` 模块行）；45 份真实导出 `--strict` 全部 0 error/0 warning；`tests/test_rmod_compat.py` 35 用例（Python 3.12/3.10 OK）；本地 clang 18.1.8 下 `make ci` 全量 rc=0、`make test-rmod-sdk`（`rmod_check` 15 例 0 error/0 warning）与 `make test-runtime-mod`（3319 checks, 0 failures）跑通；**不改 ABI（v18 1016 B）/导出（73）/报告 schema（仍 2）/存档/网络**；详见[证据](evidence/2027-01-01-rmod-compat-consumer-hardening.md)。
>
> **2027-01-01（W11 子项：`compatibility.json` 离线消费者 `rmod_compat.py`；仅离线）**：新增只读脚本 `sdk/runtime-mod/rmod_compat.py`（按 [COMPAT](RUNTIME-MODS-COMPAT.md) 校验/摘要 schema 1/2 报告：`host`/`capabilities`、`modules` 扩展、registrations/claims/conflicts/hook_order、`identity`、`resources`、`formats`、`handshake` `null`/对象/`last_gate`；人读摘要、`--json` 确定性摘要、`--strict`/`--quiet`，退出码 0/1/2）与 `tests/test_rmod_compat.py`（28 用例，Python 3.12/3.10 OK）；`Makefile` 新增 `test-rmod-compat` 并接入 `test-rmod-sdk`/`make ci`；[COMPAT](RUNTIME-MODS-COMPAT.md)、[SDK README](../sdk/runtime-mod/README.md)、[HELP-WANTED](RUNTIME-MODS-ABI-V18-HELP-WANTED.md) W11 行同步；**不改 ABI（v18 1016 B）/导出（69）/报告 schema（仍 2）/存档/网络**；不连接宿主/游戏，未实机（不需要实机）；详见[证据](evidence/2027-01-01-rmod-compat-consumer.md)。
>
> **2027-01-01 最新（F1 浮点参数；Windows x64 实机部分验证，PR #109）** 有明确范围的运行时模组浮点设置可用鼠标拖动、点击数值精确输入、单项复位；保留方向键、手柄和触屏步进；仅内部 UI 行增加注册默认值。Windows x64 隔离构建（master `6502a698`，含 #109 `d506a39d`）实机 **1008×567 全量交互已验证**：滑块拖动上下限与步长对齐、精确输入 1234.5 与越界拒绝、单项复位隔离、键盘/虚拟手柄步进、Discard/Save/重启持久化及重载后 Reset/Discard 语义；**640×360 仅验证**布局、已保存值回显和点击数值打开编辑器；**340×360 窄布局**隐藏滑块与单项复位入口，仅精确输入/键盘步进通过；触屏模式仅用鼠标点击 −/+ 验证；**补充复测（1920×1080）**：同一隔离构建上键盘 `Return` 与手柄提示的确认键（本次为 B）均可打开精确输入键盘，取消后配置不变；**移动端真机触摸、2560×1600 等更大分辨率待验**。离线/ImGui 测试见[原测试记录](evidence/2027-01-01-f1-float-controls.md)，实机证据见[W13/V8 实机记录](evidence/2027-01-01-windows-f1-float-controls-v8.md)。
>
> **2027-01-01（PR #108 native stage services；仅离线）**：新增 4 个独立可选导出 `rm_native_stage_translate_v1`/`rm_native_arc_check_v1`/`rm_native_scene_key_v1`/`rm_native_town_arrival_v1`，由 `rmod_stage_v1` 经 `rm_native_lookup` 按需探测；`runtime/stage/{geometry,arc_order,scene_tracks,arrival}.h` 与 SDK `lib/{arc_order,scene_tracks,town_arrival}.h` 共用实现，`runtime/stage/native.inc` 校验调用上下文（native 运行中/API 匹配/游戏线程）；SDK 示例 `stage-native` 与四个示例 `test.c` 离线通过；`RmHostApi` v18 1016 B/v17 992 B 不变，导出 69→**73**（`tools/check_host_symbols.py` 同步）；`make ci` 通过（`test-runtime-mod` 3332/0 ×2、ABI/握手/分层/文档等），未改存档/网络，Linux/Android 未实机。
>
> **2027-01-01（多语言扩展 繁體中文/梗体中文/泰文 + V18 协作/本地化指南；仅离线）**：`[Application] Language` 新增 8=繁體中文（`zh-TW`/`hant`）、9=梗体中文（`meme`，趣味变体）、10=ไทย（`th`，初始 798 键，后补全为全量 1147）；`settings_locale_zh_hant.h`（OpenCC `s2twp` + 台湾用语校对）、`settings_locale_zh_meme.h`（约 80 条人工梗改写 + 稳定后缀）、`settings_locale_th.h`（初始英文 ≤40 字符键，后补全 349 条长帮助）；`settings_text()` 回退链 8/9→简体→英文、10→英文；`config.c` 别名/`names[]`/`system_language()`（zh-TW/HK/MO→繁體中文、th→ไทย、梗体不自动选）、`settings_panel.cpp` Language 列表（`language_name` 探字形）、`services/misc.c` `settings_language()` 映射；随包 `extras/fonts/NotoSansThai-Regular.ttf`（37 KB，OFL）并在 `overlay.cpp` 启动合并 + `language_font_merge` 系统字体回退；`Makefile`/`dist.py`/OHOS/`THIRD_PARTY_NOTICES`/`extras/fonts/README.md` 同步；`test_settings_locale.py`/`test_bundled_fonts.py`/`test_settings.c` 扩展（含系统语言 zh_TW/zh-HK/zh_CN/th_TH 与别名往返）；新增 [LOCALIZATION.md](LOCALIZATION.md)、[RUNTIME-MODS-ABI-V18-HELP-WANTED.md](RUNTIME-MODS-ABI-V18-HELP-WANTED.md)、`.github/ISSUE_TEMPLATE/v18_task.yml`，`CONTRIBUTING.md` 与 9 份 README 更新；**不改 ABI/导出/报告 schema/存档/网络**；未实机（泰文渲染/换行、打包三平台字体存在性、译文母语审校未做）；详见下文「多语言扩展」节与 [证据](evidence/2027-01-01-localization-hant-meme-th.md)。
>
> **2027-01-01（U32 follow-up：effects owner 计数/按 owner 撤回 + `resources.effects_owners`；仅离线）**：新增宿主桥 `runtime/effects_owner.h` + `runtime/effects/owner_bridge.c` + `runtime/effects/owners.inc`（`mailbox.inc` 静态注册 ops；非 `EFFEKSEER=1` 构建为空实现，不改 ABI/导出）：`F21Api.open()` 捕获当前 native mod 标签（`rm_effects_owner_set_host_tag` → `g_native_running`），`native_registration_count()` 计入 `rm_effects_owner_state_count()`（活动 owner + 在途 staged job + committed F22 resident），`init_native` 失败清理与 `remove_mod_bits` 按标签撤回（`rm_effects_owner_revoke_tag`：停播放/取消在途 staged/释放 client；不触及其它标签；committed resident 留待渲染侧 `hot22` 回收），`compatibility.json.resources.effects_owners` 按模组 id 分组 `[{"owner":"<id>"|"null","count":N}]`（按 owner 排序、无归属在后）；`tests/test_effects.cpp`（真实 `mailbox.inc` 状态机）与 `test_runtime_mod.c`（假 ops，+24 → 3305/0）离线验证；**Windows `EFFEKSEER=1` 实机/真实 GPU 排空/真实插件未跑**；详见下文「U32」节与 [证据](evidence/2027-01-01-u32-effects-owner.md)。
>
> **2026-12-31（U29 图标槽 `icon16`：u16 128..65535 全链，`0x0004`=1/1；不改 ABI/导出/存档/网络；仅离线）**：host `content_kind("icon_slot")` 128..65535 + `0x0004 icon16` 1/1/0；Lua `mhgu.lua` 按 `rm.capability(0x0004)` 门控上限（旧宿主仍 128..255）；GU Rust `icons[].slot`/`styles[].weapon_type.icon`/native `icon_slot`/`ICONS`/`draw`/`room_icon`/`member_weapon`/`equipment`/trade/guild/manual 展示全 u16（`Entry.icon`/`Presentation.icon`），WPN9 `register_icon(u8)` 与 `Weapon.icon: u8` 保留（布局不变），u16 外部路径为独立单函数端点 `mhgu_register_icon_v2`（magic `ICN2`，不新增 WPN10）；`rmod_check.py` `0x0004`→v1；`tests/test_gu_content.c` 新增 icons 256/300/0xffff + weapon_type.icon=300 用例（`make test-gu-content` 通过）；`test-runtime-mod` **3281/0**（LuaJIT；Lua54 见 `make ci`）、`tests/test_rmod_check.py` 42 OK；**未实机，旧外部 WPN9 模块回归未跑**；详见下文「U29」节与 [证据](evidence/2026-12-31-u29-icon16.md)。
>
> **2026-12-31 之前（V18 B4-min 接线 Slice 2b/2c，`feat/abi-v18-b4min-gate`；QUERY/ANSWER 门禁 + 出发/中途加入拦截 + `last_gate`；仅离线）**：宿主层 `runtime/mod_handshake_host.{h,c}` 扩为门禁状态机（`rm_hs_host_gate_begin/poll/cancel`，单播/广播 QUERY、750 ms 重试、1500 ms 超时按 legacy、应答方 `rm_hs_eval_self(fmt=NULL)`→ANSWER、`NEED_RESOLVED` 回填、T12/T16/本机 v2 自拦、聚合与 `last_gate`）；适配层 `runtime/net/handshake.c` 单播/提供者/任务声明/参与者回调；`runtime_mods_handshake_providers/quest_online`（`runtime_mod_identity.inc`）；`ldn_players` 允许 `names==NULL`、B-entry 隔离门放行 UDP 47360；游戏侧 `runtime/hle/handshake_gate.c`（`FN_START 0x5bf934` 主拦截→取消走 `0x986a14`，`0x5b7b94` 帧钩子置 `READY|DEPART` 恢复，`0x8c02a4` 兜底 + `depart_cancel_restore`）、`runtime/hle/quest_party_join.h` 中途加入 `phase=8`、`hle/input.c` tick、`main.c` 初始化；`tests/test_handshake_host.c` **551/0**（+79）、`test-runtime-mod` **3280/0 ×2**（+33）、`tests/test_handshake_gate.c` **326/0**（`make test-handshake-gate`，`handshake_gate.c` 无头模型测试）；`make ci` 通过（docs 126/0）、valgrind 0/0（host 551/0；gate 148/0；leak 2836/0、0/0）、`make -j` 主程序链接通过；**仅离线**：改到 `FN_START` 后重新编译的二进制未再实机（`BLOCK` 后可移动/换任务、`OK` 恢复进图、XTH `mode=midjoin`、`MHGU_RM_HANDSHAKE=0` 实机回滚均未验证）；逐项 UX/F1、`RMHS_MODE_JOIN` 接线、T14 双实例/旧端混房未做；不改 ABI/导出（v18 1016 B、69 项）；**B4-min 门禁未达成、B2 格式 v2 仍关闭**。详见下文「V18 B4-min 接线 Slice 2b/2c」节与 [证据](evidence/2026-12-31-abi-v18-b4min-gate.md)。
>
> **2026-12-31 之前（V18 B4-min 依赖/判定纯模块 Slice 2a，`feat/abi-v18-b4min-deps`；纯 C99 离线）**：`runtime/mod_handshake_deps.{h,c}` 实现 `content_meta` 顶层可选 `"online"` JSON 解析、提供者快照查找、`D`/`F` 构建器、`hit_settlement`、ANSWER 校验、answer-derived 判定与本机自检；`tests/test_handshake_deps.c` 739 checks（`make test-handshake-deps` 接入 `make ci`，valgrind 0/0）；**未接线到宿主/网络/游戏/F1/UX，不改 ABI/导出（v18 1016 B、69 项）/报告/HELLO 接线，`mhgu.lua` 未改；B4-min 门禁未达成、B2 格式 v2 仍关闭**。详见下文「V18 B4-min 依赖/判定纯模块 Slice 2a」节与 [证据](evidence/2026-12-31-abi-v18-b4min-deps.md)。
>
> **2026-12-31 之前（V18 B4-min 接线 Slice 1，`feat/abi-v18-b4min-wiring`；HELLO UDP 47360 + 开关 + `compatibility.json.handshake`）**：HELLO 已接入 LDN 虚拟网络 UDP 47360 广播/端口拦截、`MHGU_RM_HANDSHAKE=0` 开关、游戏线程逐帧 tick、B1.2b 映射版本/digest 与 LagCompensation 快照；`compatibility.json.handshake` 在运行时宿主初始化后输出对象（禁用 `enabled:false`+空 peers；未初始化/关闭后仍 `null`）；`tests/test_handshake_host.c` 472 checks（`make test-handshake-host` 接入 `make ci`）、`test-runtime-mod` 3247/0 双后端（+77，含 `test_compat_report_handshake`）、leak 3247/0 & skip-WASM 2803/0（0/0）、`make ci` 通过；**QUERY/ANSWER 门禁/UX/F1、T14 双实例/真实联机、F_AUX、`MHGU_RM_HANDSHAKE_LOG`、真实游戏回滚/报告、B2 格式 v2、effects owner 仍未做；B4-min 门禁未达成、B2 格式 v2 仍禁用**；不改 ABI/导出（v18 1016 B、69 项）/claim/identity 语义。详见下文「V18 B4-min 接线 Slice 1」节与 [证据](evidence/2026-12-31-abi-v18-b4min-wiring.md)。

## 1.1-preview 预览版（2026-12-31，run225）

- **发布**：tag/pre-release **`1.1-preview`**（独立编号第二版；源码 `b225ee2e` + 发布文档提交）；Linux + Android 本机打包；Windows zip 由组织 Windows 成员构建、维护者核验后上传（zip 80,957,134 B / `6e62f1a1…`，预 V18 守卫 67/67 导出 + 23/23 符号 OK）；`SHA256SUMS-1.1-preview.txt` 覆盖三平台（334 B / `861e2c7a…`）；`1.0-preview` 已按约定清理。
- **内容**：`1.0-preview` 之后 156 commits——MHXX/MHGU 同入口（MHXX Switch 1.5.1；语音/后台 FPS/更新提示/完整 CJK/云存档/3DS 转换/Streamer/SGSR2/UI 语言/联邦 hub/启动器工具模式）、PR #68–#87、上游同步、Forge 修复、可选 Effekseer（`EFFEKSEER=1` 默认关）。
- **ABI**：仍 **v17 / 992 B + 67 项导出**（普通构建；`EFFEKSEER=1` 另 18 个可选特效导出）；**V18 B1.1（PR #88）未合入本版**。
- **验证**：`make ci` 2650×2、docs-links 114/0、`test-gu-content` OK、`test-actions` 2,983,536/0；干净 Linux 构建 + `make dist`（79,799,384 B，sha `88b73ef2…`）；Android debug 签名同 1.0 证书（182,630,645 B，sha `cc5eb450…`，versionCode 1501）。
- **未验证**：真实游戏、Windows/Android 真机、OHOS、联机/多人、MHXX 实机全流程、Effekseer 启用版对照；Android 为 debug 签名；V18/后续不在本版。证据 [`evidence/p2/run225-1.1-preview-release.txt`](evidence/p2/run225-1.1-preview-release.txt)。

## Native ABI V18 B1.1（2026-12-31，PR [#88](https://github.com/MHRelink/MHGUXX-Relink/pull/88) 已合入；`1.1-preview` 之后，进入下一预览版）

**决策**：issue [#85](https://github.com/MHRelink/MHGUXX-Relink/issues/85) 协商定案方案 B（分阶段），先落 B1；**B4-min 最小握手必须先于 B2 新格式启用**；U28a 独立 PR；U28b 延后；U29 在 V18 表落地后 opt-in；U30 待 headless/服务端运行时。完整范围/契约/验证矩阵/开放问题见 [`RUNTIME-MODS-ABI-V18-RFC.md`](RUNTIME-MODS-ABI-V18-RFC.md)、[`RUNTIME-MODS-NATIVE-ABI-POLICY.md`](RUNTIME-MODS-NATIVE-ABI-POLICY.md)「V18 表」、API §11。

**B1.1 交付（PR #88）**：

- **v18 表**：`RM_NATIVE_API_VERSION=18`、`sizeof(RmHostApi)=1016`；在 v17 前缀（固定 **992 B**）后追加 `capability_query@992`、`lifecycle_register@1000`、`environment_get@1008`（不预留 `reserved[N]`）；v13 视图固定 **944 B**；旧视图/偏移/字段语义不变，旧模组零重编；未声明模组候选仍 `{17,13}`（永不含 18）。
- **能力查询**：`RmCapabilityQueryV1` 24 B（含 `flags`；bit0 experimental）；能力 ID `0x0001` lifecycle(1/1)、`0x0002` environment(1/1)、`0x0003` content32(0/0 占位)、`0x0004` icon16(0/0 占位)、`0x0005` render.effects（动态：仅宿主导出 `rm_native_effects_v1` 时 1/1/experimental）、`0x0006` content32.catalog（U28a 预留/提案，0/0，B1.1 不宣告）；未知/非法能力返回 0 已应答/0；能力只答“接口是否存在/版本/实验性”，不答资源是否可用。Native `api->capability_query`、Lua `rm.capability`/`rm.capability_flags`、WASM `rm_capability_version`/`rm_capability_flags`。
- **生命周期/就绪**：阶段 `PRE_REGISTER(0)→REGISTER(1)→SETUP(2)→READY(3)→SHUTDOWN(4)`（shutdown 后重置 PRE_REGISTER）；native `lifecycle_register`（`RmLifecycleOpsV1` 32 B；仅 `rmod_init` 期间；SETUP/READY/SHUTDOWN；每 mod 16、全局 256；只触发一次、注册顺序；失败/回滚按 owner 清理；v1 无 remove）；Lua `rm.on_stage`/`rm.stage_hook_remove`/`rm.stage`；WASM 只读 `rm_stage`/`rm_mod_ready`/`rm_mod_state`；独立导出 `rm_mod_ready_v1`（1/0，`api` 忽略）与 `rm_mod_state_v1`（`RmModStateV1` 144 B：state/stage/reason[128]；state ABSENT/REGISTERING/SETUP/READY/FAILED/DISABLED；失败 -1 不改 out；未知合法 id→ABSENT/0）；Lua `rm.mod_ready`/`rm.mod_state`（状态字符串，无 reason）。
- **就绪语义**：ready = `active && !failed && !rollback_done && stage==READY && style_hooks_ready && (!controller.version || controller_ready)`；无批次/全部批次成功才置 `style_hooks_ready`；pending 不 ready；批次被拒/适配器不可用 → FAILED/not ready；`SETUP` 时内容批次可能 pending，`content_drain` 结束后进入 READY。
- **环境查询**：`RmEnvironmentV1` 16 B；`environment_get` 仅 native；B1 只报 `mode=RM_ENV_CLIENT(1), flags=0`；`RM_ENV_SERVER=2` 预留；`environment=1/1` 只表示查询接口就绪。
- **Manifest 能力协商**：`[mod] requires_capabilities`/`optional_capabilities`（`ID[@min_version]`，hex/十进制，每列表 ≤16；缺必需 → 实例化前失败 `missing required capabilities: ...`；可选缺失 → 日志 `[rm] <id>: optional capabilities unavailable: ...` 并允许降级；旧模组/旧宿主忽略新键；需硬依赖 v18 能力的模组仍应声明 `native_abi_min=18`）。`rmod_check` 结构错误 error / 未知 ID、占位、版本过高、同 ID 同现 required+optional 仅 warning。
- **协商/回退**：导出 `rmod_abi_min/max` > manifest；候选 18→17→13 与范围求交，取最高共同版本；`17..18`/`13..18` → v18；`18..18` 在旧宿主无交集；无交集错误动态列 `v13`/`v17`/`v18`；已注册宿主状态（含 stage hooks/内容批次/控制器）后失败不换 ABI 重试（`... not retrying older ABI`）；v17→v13 干净失败回退保留。
- **导出**：67 → **69**（新增 `rm_mod_ready_v1`、`rm_mod_state_v1`；`tools/check_host_symbols.py`）。
- **测试/夹具/文档**：`tests/test_native_abi.c`（v18 1016/v17 992/v13 944、偏移/结构断言）、`tests/native_abi_mod.c`（modes 13/17/113/117/118/18/218/318/418/119）、`tests/native_v18_mod.c`（v18 查询/生命周期/内容批次/失败回滚）、`tests/wasm_v18_mod.c`（WASM 5 查询导入）、`tests/test_runtime_mod.c` v18 用例、`tests/test_rmod_check.py`、`sdk/runtime-mod/{mod_api.h,rmod_wasm.h,rmod_check.py}`、`runtime/mod_api.h`；新增 RFC/证据/身份规则/握手门禁文档，更新 ABI 政策/API/路线图/STATUS/SDK README。
- **设计交付（未实现）**：[`RUNTIME-MODS-ABI-V18-IDENTITY.md`](RUNTIME-MODS-ABI-V18-IDENTITY.md)（逻辑键/owner/映射版本/诊断报告）、[`RUNTIME-MODS-ABI-V18-HANDSHAKE.md`](RUNTIME-MODS-ABI-V18-HANDSHAKE.md)（B4-min 门禁/报文提案/判定矩阵）。

**本机验证（Linux 无头；精确命令/输出见 [`evidence/2026-12-31-abi-v18-b1.md`](evidence/2026-12-31-abi-v18-b1.md)）**：

| 检查 | 结果 |
| --- | --- |
| `make test-native-abi` | 通过：`native-abi: v18 size=1016 v17=992 v13=944 … last_error=984 capability_query=992 lifecycle_register=1000 environment_get=1008 capq=24 lifecycle=32 env=16 state=144 OK` |
| `make test-runtime-mod`（LuaJIT / Lua54） | 通过：LuaJIT `2865 checks, 0 failures`；Lua54 `2865 checks, 0 failures`（基线 2650，+215）；含 `test_v18_capabilities_env`/`test_v18_lifecycle_native`/`test_v18_lifecycle_lua`/`test_v18_readiness_content_lua`/`test_v18_rollback`/`test_v18_manifest_capabilities`/`test_wasm_v18` 与扩展 `test_native_views` 协商矩阵；v18 夹具 `native_abi_mod` modes 13/17/113/117/118/18/218/318/418/119、`native_v18_mod`（v18/v18-fail/v18-content）、`wasm_v18_mod` |
| `make test-rmod-sdk` / `rmod_check` 示例与 `test_rmod_check` | 通过：`rmod_check` 15 示例 0 error/0 warning；`test_rmod_check` 42 tests OK（含能力键 error/warning/0x0006 预留用例）、`test_rmod_pack` 7、`test_rmod_new` 4、`test_rmod_audit` 3、`test_rmod_list` 18、`hit-settle-csv` 12 checks/0 failures；`mod_api.h` 两份 `cmp` 一致 |
| `make ci`（含 docs-links） | 通过（本地；`CI_EXIT=0`，`.work/ci.log`）：native-abi v18、layering、license-bundle、docs-links 119/0、audio-pack、rmod-sdk（`test_rmod_check` 42 OK 等）、effects（PASS + 31 tests，1 skip `EFK_SDK`）、xianjue-fx、sdk-helpers、`test-runtime-mod` LuaJIT+Lua54 各 2865/0、mod-shaders、touch-buttons、settings-locale、roomkind。**GitHub Actions 当前被禁用（422），PR #88 无远端 checks；Windows CI 未跑**——不得写成远程 CI 全绿 |
| `make leak-runtime-mod`（valgrind） | 通过：正常 `2865 checks, 0 failures`；skip-WASM `2421 checks, 0 failures`；valgrind `0 errors from 0 contexts`、`definitely/indirectly/possibly lost: 0`（still reachable 3,845 B/8 blocks 非泄漏） |
| `python3 tools/check_docs_links.py` | 通过：`docs-links: 119 files, 0 broken`（2026-12-31 合并 master 后复跑） |
| `git diff --check` | 通过（无输出，rc0） |

**验证期望（reviewer/CI）**：见证据「复跑命令」；旧 v17/v13 夹具、`test-native-abi`、双后端 `test-runtime-mod`、`rmod_check`/`test_rmod_check`、docs links 必须全过；Windows CI 另需 `check_host_symbols.py`（73 项导出）与 COFF 检查。

**诚实边界（未验证/未包含，不宣称完成）**：

- **未实机（除 Windows 部分项外）**：Android/Android ARM64、OHOS、跨环境联机、旧外部插件（Anime Toon 10.x 等）实机加载、双实例补验之外的柜台/出发/换区场景、`EFFEKSEER=1` Windows 普通版 vs 启用版对照均未验证；Windows x64 已完成 W13/V1 的 v17/v18 ABI 视图、能力查询、环境、setup→ready、`shutdown`(stage=4)、`17..18` 失败防回退与 V2 `compatibility.json` 导出（[证据](evidence/2027-01-01-windows-v18-v1.md) §6）；[V2 Windows 单机补验](evidence/2027-01-02-windows-v18-v2.md)覆盖了映射、冲突、预留与握手开关，不代表其他平台或联机通过；[V6 双实例补验](evidence/2027-01-02-windows-v18-w4-w5-v6-gate.md)仅覆盖 Windows x64 本机原生 LDN 的部分场景 — 本机 Linux 无头/CI 通过不等于实机通过。
- **特效 owner**：B1.1 时 `native_registration_count()` 已含 stage hooks/内容批次/控制器，但**不含 effects owner**；CDD 的“A 取得特效 owner 后失败→按 owner 撤回、B 继续播放、最后客户端退出资源库排空、未完整回滚不换 ABI”**随后由 U32 follow-up 实现（2027-01-01，仅离线；见下文 U32 节）**，Windows `EFFEKSEER=1` 实机仍待验。
- **未包含在 PR #88**：U28a（独立 PR；host-only u32）、U28b（延后；content32 占位 0/0）、U29（icon16 占位 0/0；WPN9/旧 register_icon 保留）、U30（仅环境查询 client；server/headless 未实现）、U31（仅 B4-min 设计；握手未实现）、U33；B1.2 身份/诊断仅设计未实现；B4-min/完整握手、格式 v2 未实现；热重载未实现。
- **验收口径**：Windows x64 已完成 W13/V1 实机验证（见上及证据 §6），W13/V2（Windows x64 原生及 Wine 单机部分）、V8（Windows 部分）、V12（Windows 作者实测）已有实机记录；其余仍以离线/CI 结果为准且不宣称全面“已实机/稳定”，Android/OHOS 与其它场景待验；ABI 与格式分别冻结、≥2 preview、v17 稳定后至少再保留一个完整发布周期。

## Native ABI V18 B1.2 报告部分：`compatibility.json` schema 2（2026-12-31，PR #89 已合入）

**范围**：issue [#85](https://github.com/MHRelink/MHGUXX-Relink/issues/85) 的**机器可读诊断报告**（Akumi）与 CDD 的 effects owner 可见性/能力分离；本次只落 **B1.2 报告部分**，**仅诊断输出**，不改 ABI 表/导出（仍 v18 1016 B、**69** 项导出）、不改 claim/first-claim-wins/内容注册/加载语义。身份映射（逻辑键/`mapping.json`/`mapping_version`/`content_hash`/预留/孤儿/逻辑键冲突）、effects owner 计数/回滚仍为 **B1.2b/后续**。依据：[IDENTITY](RUNTIME-MODS-ABI-V18-IDENTITY.md) §4、[RFC](RUNTIME-MODS-ABI-V18-RFC.md) B1.2、[COMPAT](RUNTIME-MODS-COMPAT.md)、[证据](evidence/2026-12-31-abi-v18-b12-report.md)。

**交付**：

- **文件/动作不变**：仅 F1 显式 `rm.manage:export-compat` 写 `<runtime_mods>/compatibility.json`（`.tmp` + 原子替换；失败保留旧报告；启动不写）；`format` 仍 `mhguxx-rm-compat`，`schema 1→2`；schema-1 键（`launcher`/`platform`/`game`/`api`/`native_abi`/`hook_stats`/`modules`/`registrations`/`claims`/`conflicts`）**名称/顺序/语义全保留**；新增字段全部追加；schema 只在破坏性变更时递增。
- **`host`**：`api`(1)、`native_abi`(18)、`abi_min`(13)、`abi_max`(18)、`platform`、`game`、`effects`（`rm_native_effects_v1` 是否可查）、`capabilities`（`0x0001..0x0006` 的 `{id,supported,version,flags}`，与 `capability_lookup` 同源；**`0x0006` 不硬编码**：本分支 0/0/0，U28a 合入后若宿主返回 1/1/0 自动跟随；`effects` 与 `0x0005` 一致）。
- **`modules[]` 扩展**（追加在 v1 字段/`content` 之后）：`declared_abi {min,max}`（manifest `native_abi_min/max`，单边归一化；未声明或 manifest 未解析 `null`）、`actual_abi`（已加载 native 实际视图；Lua/WASM/失败/禁用 `null`）、`capabilities {required,optional,missing}`（`{id,min}` 对象；`missing` = required→optional 中未满足项，按 `(id,min)` 去重；可选缺失不失败）、`registration {batch,accepted,rejected,rc}`、`reason`（仅失败/内容结果的固定安全码：`missing_capabilities`/`load_failed`/`content_rejected`/`content_unavailable`；不导出自由文本/路径/日志）、`identity {claims}`。`kind`/`version` 原已有。
- **`hook_order`**：活动 `hook`/`insn`/`patch` 按 `seq` 升序：`{seq,owner,target:{region,offset}|null,kind,priority,phase,size}`；`target` 仅 `main`/`sdk` 文本相对偏移，否则 `null`；不含阶段 hook/事件/裸写；`registrations` 不变。
- **`identity`（unkeyed 子集）**：`mapping_version:0`、`digest:""`、`implemented:false`；`entries` 来自活动 claims，按 `kind,id,owner` 排序（`key:null`,`status:"unkeyed"`）；`conflicts` 仅数字 `content_claim` 冲突（`class:"numeric"`,`kind`,`id`,`owners:[earlier,later]`；顶层 `conflicts` 原行保留）；`unresolved:[]`。**不伪造逻辑键/摘要**。
- **`resources`（静态子集）**：`effects_owners:[]`、`guest_blocks`（arena span 数）、`ldn_sockets:[]`、`claims`、`instances`、`stage_hooks`（仍 active 的一次性阶段 hook）、`content_batches`（未 drain 的 pending 批次数）；只给计数/标识。
- **`formats`/`handshake`**：`formats:{"content":1,"wid":2}`（静态当前格式，**不是**格式 v2 能力信号；save/icon/迁移摘要待 B2）；`handshake:null`（B4-min 未实现）。
- **运行时代码**：`runtime/runtime_mod_report.inc` 承担全部报告构建（`report_host`/`report_modules`/`report_hook_order`/`report_identity`/`report_resources`/`report_json_string`/快照排序/OOM 失败不发布）；`runtime/runtime_mod.c` 仅 5 处小改（`RmCapabilityReq` 类型上移、`RmKnown` 增加声明字段、`RmManifest.manifest_ok`、`parse_mod`/`known_manifest` 复制声明），与 claim/内容路径不相交。

**本机验证（Linux 无头，`O=obj`，`TMPDIR=$PWD/.work/tmp`；精确输出见 [`evidence/2026-12-31-abi-v18-b12-report.md`](evidence/2026-12-31-abi-v18-b12-report.md)）**：

| 检查 | 结果 |
| --- | --- |
| `make O=obj test-runtime-mod`（LuaJIT / Lua54） | 通过：各 **2942 checks, 0 failures**（B1.1 基线 2865，**+77**；新增严格 JSON 校验器 + `test_compat_report` 扩展 + `test_compat_report_schema2`）；`0x0006 content32.catalog: supported=0 version=0 flags=0` |
| `make O=obj ci` | 通过（`CI_EXIT=0`）：native-abi OK（v18 1016/v17 992/v13 944…）、layering OK、license-bundle OK、**docs-links 120/0**、audio-pack 57/0 + native audio 2 tests OK、`rmod_check` 15 示例 0/0、`test_rmod_check` 42、`test_rmod_pack` 7、`test_rmod_new` 4、`test_rmod_audit` 3、`test_rmod_list` 18、`hit-settle-csv` 12、effects PASS、xianjue-fx PASS×2、sdk-helpers OK×2、test-runtime-mod 2942/0×2、test-runtime-pcm OK、mod-shaders PASS、touch-buttons OK、settings-locale 2 + bundled fonts 6、roomkind PASS |
| `make O=obj leak-runtime-mod`（valgrind） | 通过：正常 **2942/0**；skip-WASM **2498 checks, 0 failures**（基线 2421，+77）；`ERROR SUMMARY: 0 errors from 0 contexts`、0 definitely/indirectly/possibly lost、still reachable 3,845 B/8 blocks（与 B1 基线相同） |
| 严格 JSON / 确定性 / 原子替换 | 测试内 `json_valid()` 对每次导出生效；6 份实际导出样本外部 `python3 -m json.tool` 通过（52,500–71,631 B；测试目录约 455 个已知 ID，多为禁用夹具）；同状态重复导出逐字节一致；`.tmp` 占用时导出失败且旧报告/`.tmp` 不被破坏 |
| `python3 tools/check_docs_links.py` / `git diff --check` | 通过：`120 files, 0 broken`；无空白错误 |

**诚实边界/未验证**：

- **未实机**：真实游戏、Windows x64、Android/ARM64、OHOS、联机双实例、旧外部插件、`EFFEKSEER=1` 启用版对照——仅 Linux 无头/CI；GitHub Actions 当前禁用，非远端 CI。
- **未实现**：B1.2b 身份映射/逻辑键/`mapping_version`/`content_hash`/预留/孤儿/逻辑键冲突/`identity.mapped`/`unresolved`、`modules[].dependencies`/`error`/`rolled_back`、effects owner 计数/回滚 (`resources.effects_owners` 恒 `[]`)、`ldn_sockets`（恒 `[]`）、`formats` 的 save/icon/迁移摘要（B2）、`handshake`（B4-min，`null`）。
- **schema 兼容**：旧消费者若写死 `schema == 1` 需改为接受 2（或按 `format` + `schema >= 1` 并忽略未知字段）；schema-1 键本身未变。`mapping_version:0`/`implemented:false`/`digest:""`/`handshake:null` 是未实现标记，不代表已实现。
- **U28a 并行**：报告对 `0x0006` 只调用 `capability_lookup`；本分支 0/0/0；U28a 合入后自动反映 1/1/0，无需改报告/测试（测试按查询结果动态断言）。
- **报告大小**：随已知 mod 数线性增长（测试环境约 455 个已知 ID 时 52–72 KB）；F1 显式导出、无固定截断（测试读取缓冲 256 KiB）。

## U28a：catalog-only 32-bit 内容 ID（2026-12-31，PR #90 已合入，仅离线验证）

**决策/范围**：按 issue [#85](https://github.com/MHRelink/MHGUXX-Relink/issues/85)（XiaoWoNiubBo 宽度核对；维护者 U28a 独立 PR 结论），8 个 catalog-only kind 的 host 侧 u32 独立交付：**不改公共 ABI/导出/guest 格式/存档/网络**（`RmNativeContentClaimV1.id`/`RmCatalogV1`/`RmNativeContentQueryV1`/`RmNativeInstanceV1` 原本就是 u32；`RmHostApi` v18 仍 1016 B、导出仍 69 项）；U28b（guest 绑定类 >0xffff/WID3/存档 v4/WPN10）延后，`0x0003 content32` 仍 0/0；U29（u16 图标槽/WPN9）未做，`0x0004 icon16` 仍 0/0；`map` 72 槽另开 issue。

**交付**：

- **范围**：`item`/`equipment`/`trait`/`monster`/`quest`/`map`/`recipe` `0x100..0xffffffff`、`custom` `1..0xffffffff`；`0xffff` 仍是合法显式/旧号（无截断/回绕/静默重映射）；`mhgu` metadata 自动段保持 `0x7000..0xffff`（>0xffff 必须显式）；guest 绑定类范围不变：`weapon_piece` `0x100..0xffff`、`icon_slot` `128..255`、`style_id` `10..0xffff`、`model_id` `0..0xffff`、`weapon_type` `16..0xffff`，>0xffff / >255 仍拒绝并报范围错误。
- **宿主簿记**：`RmClaim.id`/`RmInstance.content_id` → `uint32_t`；`content_kind()` 8 类 `hi=0xffffffff`；`content_claim_used/add/find`、`content_claim_auto`/`content_alloc`（到 `hi/last` 即停，`0xffffffff` 不回绕）、`content_query_get`（去掉 `id > 0xffff`）、meta/at/count、instance create/get/at 全链路保留完整 u32；冲突记录/错误串显示完整 32-bit ID。
- **三端/DK**：Lua `rm.content_claim`/`content_alloc`/`content_meta`/`content_meta_get`/`instance_create` 5 处参数上界 `0..0xffffffff`（guest 类由宿主范围拒绝）；`sdk/runtime-mod/lib/mhgu.lua` 显式 metadata `content_id` → `0x100..0xffffffff`（auto 段不变）；native `rm_native_content_claim_v1`/`meta_set_v1`/`rm_native_content_query_v1`/`rm_native_instance_v1` 与 WASM `rm_catalog_v1` 复用 u32 字段。
- **能力**：`RM_CAP_CONTENT32_CATALOG_V1=0x0006` 现返回 `supported=1/version=1/flags=0`；`0x0003 content32`/`0x0004 icon16` 仍 `0/0/0`；`0x0005 render.effects` 动态不变。`sdk/runtime-mod/rmod_check.py` `CAPABILITIES[0x0006]` 版本 1（`@1`/无版本不告警，`@2` 普通版本 warning；`0x0003`/`0x0004` 仍 reserved warning）；`mod_api.h`/`rmod_wasm.h`/SDK README 同步。
- **测试**：`tests/test_runtime_mod.c::test_u28a_catalog_content32`（Lua 全 8 类 `0x10000`/`0x12345678`/`0xfffffffe`/`0xffffffff` 占号、meta/list 全 u32、自动分配与 `0xffffffff` 耗尽、冲突/释放/复用、实例 `content_id > 0xffff`、guest 类拒绝、`mhgu.lua` 上限/超限）；`tests/native_content_mod.c`（native claim/meta/query/at/instance >0xffff 与 guest 拒绝）；`tests/wasm_monster_mod.c`（WASM `rm_catalog_v1` alloc/meta/get/instance 32-bit 与 guest 拒绝）；`tests/native_abi_mod.c`/`native_v18_mod.c`/`wasm_v18_mod.c`/`test_native_abi.c`（`0x0006`=1/1/0）；`test_v18_capabilities_env`/`test_v18_manifest_capabilities` 增 `0x0006`；`tests/test_rmod_check.py` 更新（`0x0006` 已支持）。

**本机验证（Linux 无头；精确输出见 [`evidence/2026-12-31-u28a-content32.md`](evidence/2026-12-31-u28a-content32.md)）**：

| 检查 | 结果 |
| --- | --- |
| `make test-runtime-mod`（LuaJIT / Lua54，`O=obj`） | 通过：各 **2906 checks / 0 failures**（基线 2865，+41）；含 `test_u28a_catalog_content32`、扩展 `native_content_mod`/`wasm_monster_mod`、`0x0006` 能力/清单用例 |
| `make test-native-abi` | 通过：v18 1016 / v17 992 / v13 944，偏移/结构不变 |
| `make test-rmod-sdk` | 通过：`test_rmod_check` **42 tests OK**、15 示例 0/0、`test_rmod_pack` 7、`test_rmod_new` 4、`test_rmod_audit` 3、`test_rmod_list` 18、`hit-settle-csv` 12/0；`mod_api.h` 两份一致 |
| `make leak-runtime-mod`（valgrind） | 通过：正常 **2906/0**；skip-WASM **2462/0**；`0 errors from 0 contexts`、definitely/indirectly/possibly lost **0**（still reachable 3,845 B/8 blocks） |
| `make ci` / `make test-docs-links` | 通过（本地 Linux 无头）：`docs-links: 120 files, 0 broken`；其余目标同基线通过 |
| `git diff --check` | 通过（无输出） |

**诚实边界（未做/未验证）**：

- **仅离线**：真实游戏、Windows x64、Android/ARM64、联机双实例、旧外部插件及 Windows CI（COFF/`check_host_symbols`）未跑/未实机。
- **不做 guest/存档/网络**：U28a 只影响 host 目录/元数据/实例表；`WID2`/`mAttr`/存档/`WPN9` 未动。**U28b 未实现**：guest 绑定类 >0xffff 仍拒绝（`0x0003` 0/0）；`WID3`/存档 v4（提案）/`WPN10` 均未做。**U29 随后已交付**（`icon_slot` 128..65535、`0x0004` 1/1；见下方 U29 节））。`map` 72 槽另开 issue。
- **自动分配**：`mhgu` 自动段仍 `0x7000..0xffff`（未扩到 32-bit；>0xffff 必须显式）；native `content_claim_auto` 的 32-bit 耗尽路径无法在测试中填满 42 亿号，靠 `content_alloc` 上界测试 + 循环审查覆盖。`rmod_check.py` 不静态校验 `content_id` 数值范围。
- **并行 PR**：B1.2 身份/诊断报告 schema 2 在另一分支（`feat/abi-v18-b12-report`），未包含在本 PR；本 PR 不宣称 v18/格式稳定或已冻结。

## 多语言扩展：繁體中文 / 梗体中文 / 泰文 + V18 协作与本地化文档（2027-01-01，仅离线）

**范围**：宿主菜单（F1 设置/触控/通知/覆盖层）新增 3 种语言，既有 0–7 与游戏/存档/网络不变；不改 ABI（v18 1016 B）/导出（69）/报告 schema 2。同时把 V18 剩余工作与本地化流程文档化，供组织内其他人认领。

- **繁體中文（8，`zh-TW`/`hant`/`traditionalchinese`，`runtime/settings_locale_zh_hant.h`）**：1147 键全量；由简体表经 OpenCC `s2twp` 转换后按台湾用语校对（設定/預設/檔案/伺服器/滑鼠/手把/螢幕/連線/重設/搜尋/品質/類型/帳號…）。
- **梗体中文（9，`meme`/`zh-meme`，`runtime/settings_locale_zh_meme.h`）**：1147 键全量；娱乐变体——约 80 条人工梗改写（设置（迫真）/寄了/润了/喜/悲/大嘘等）+ 其余条目轻量网络用语替换与按英文键哈希稳定的语气后缀；缺键回退简体；**不用于报 bug/正式文档**。
- **泰文（10，`th`/`thai`，`runtime/settings_locale_th.h`）**：全量 1147/1147 键（菜单标签、选项、按钮、短提示 + 349 条长帮助段落全部已译）；格式符与英文键逐条一致、无 CJK 混入、除泰文区块外无其它非 ASCII 字符；机器翻译，仍建议母语审校。
- **回退链/配置**：`settings_text()` 8/9 → 简体 → 英文，10 → 英文；`config.c` choice 串与 `names[]`；`system_language()` 按 `zh`+TW/HK/MO/`Hant` → 8、其它 `zh` → 2、`th` → 10（梗体不自动选）；`services/misc.c` `settings_language()` → `zh-TW`/`zh-CN`/`th`；`settings_panel.cpp` Language 列表追加 `繁體中文`/`梗体中文`/`ไทย`（`language_name` 用 `體`/`梗`/`ไ` 探字形）。
- **字体**：新增随包 `extras/fonts/NotoSansThai-Regular.ttf`（Noto Sans Thai Regular，未修改，37,780 B，SIL OFL 1.1，`LICENSE-NotoSansThai.txt`；`THIRD_PARTY_NOTICES`/`extras/fonts/README.md` 更新）；`overlay.cpp` 启动合并 + 自定义字体回退 + `language_font_merge`（系统 Leelawadee UI/NotoSansThai/TLWG 回退）；`Makefile`（`BUNDLED_FONTS`/`BUNDLED_FONT_SRC`/`OFL-NotoSansThai.txt`）、`tools/dist.py`、`ohos/.../Index.ets`、`android/apk.mk`（随 `BUNDLED_FONT_SRC`）。
- **协作文档**：新增 [RUNTIME-MODS-ABI-V18-HELP-WANTED.md](RUNTIME-MODS-ABI-V18-HELP-WANTED.md)（现状速查、W1–W12 可认领项、认领流程、离线验证命令、代码地图、红线、评审清单）、[LOCALIZATION.md](LOCALIZATION.md)（语言表/回退/字体/翻译规则/新增语种步骤/缺口）；`.github/ISSUE_TEMPLATE/v18_task.yml`；`CONTRIBUTING.md` 扩写；9 份 `README*.md` 语言列表与 `README.md` V18 段落更新；`P2-HELP-WANTED.md`/RFC/ROADMAP 链接。
- **测试**：`tests/test_settings_locale.py`（新表覆盖/键序/格式符/字体归属/泰文完整表规则/dispatch 回退；`unchanged` 加语言名）；`tests/test_settings.c`（8/9/10 采样、泰文长帮助已译、非法编号 11、系统语言 `zh_TW`/`zh-HK`/`zh_CN`/`th_TH`、保存重载与别名往返）；`tests/test_bundled_fonts.py`（泰文字体哈希/许可/覆盖/接线断言）。
- **边界**：仅离线；未实机（F1 菜单在三种语言下的渲染/泰文换行/行高、Windows/Android/OHOS 打包字体启动合并、译文母语审校）；泰文为全量机翻、需母语审校；梗体非正式；既有 7 语表仅改语言列表帮助键。

## U29：u16 私有图标槽 `icon16`（2026-12-31，仅离线验证；未改 ABI/导出/存档/网络）

**范围**：issue #85 的 U29——私有图标槽 128..255 → **128..65535**（u16）。0..127 原生图集不变；图标只在定义 JSON 与注册期使用，不落存档/网络。**WPN9 冻结**（`mhgu::WeaponRegistryV9` 布局、`register_icon(u8)`、`Weapon.icon: u8` 不动，旧外部模块 128..255 行为不变）；u16 外部路径为独立单函数端点 **`mhgu_register_icon_v2`**（magic `ICN2`，`register(slot: u16, path) -> u32`；不新增 WPN10）。

- **host**：`RM_CAP_ICON16_V1 (0x0004)` = `1/1/0`；`content_kind("icon_slot"/"icon")` 128..65535（claim/alloc/meta/instance/identity 共用；`0x10000` 仍拒绝）；报告 `capabilities[]` 自动跟随（0x0004 1/1/0）。注释同步 `runtime_mod_internal.h`/`runtime_mod_lua.c`/`mod_native_content.h`/`mod_api.h`。
- **Lua**：`sdk/runtime-mod/lib/mhgu.lua` `M.ICON_SLOT_RANGE = {128, max}`，`max = rm.capability(0x0004) >= 1 ? 65535 : 255`；`weapon_type`/`weapon` 校验、`claim_id`/`alloc_id`/`alloc_numeric`、native batch `integer(icon_slot, …)` 全跟随。`rmod_check.py` `CAPABILITIES[0x0004] = ("icon16", 1)`（`0x0003` 仍 reserved 占位）；`sdk/runtime-mod/README.md` 能力表更新。
- **GU Rust**：`weapon/icon.rs` `FIRST_PRIVATE: u16`、`ICONS: BTreeMap<u16,_>`、`registered/available/register` u16、`draw` `u16::try_from`、`room_icon`/`member_weapon` `Option<u16>`、`register_u8` 兼容 WPN9、发布 `ICON_V2`；`style/mod.rs` `Entry.icon: u16` + `register_entry_with_icon`（旧 `register_entry` 签名不变）；`inventory.rs` `Presentation.icon: u16`、WPN9 `register_icon: register_u8`；`registry.rs` `Icon.slot`/`WeaponType.icon` u16、`Binding::install` 传 `Some(t.icon)`（`Weapon.icon` 填 `t.icon as u8` 仅遗留字段）、怪物资源拆 `ResourceIcon(u8)`；`equipment/manifest.rs` `icon_slot: Option<u16>` / `ParsedNativeWeapon.icon: (u16, CString)` / `128..=65535`；`equipment/wide.rs` icon 变量 u16；`equipment/grid/management.rs`、`weapon/guild.rs`、`style/manual.rs`、`trade/menu*.rs` 展示/比较 u16；新 `bindings/src/weapon/icon.rs`（`IconRegistryV2`，仅 ARM cfg）。
- **测试**：`tests/test_gu_content.c` 新增 U29 批次（`icons` 127 拒绝、65536 拒绝、256/300/65535 与 `weapon_type.icon=300` 同批注册成功、重放拒绝）；`tests/test_runtime_mod.c` capability `0x0004`=1/1、claim icon_slot 256/0xffff 接受、0x10000 拒绝、meta/instance 保留 u16、`icon256=true`、报告 missing 更新；`tests/native_abi_mod.c`/`native_v18_mod.c`/`native_content_mod.c`/`wasm_v18_mod.c`/`wasm_monster_mod.c` 期望更新；`tests/test_rmod_check.py` 0x0004=v1（42 OK）。
- **验证（Linux 无头）**：`make test-runtime-mod` **3281 checks / 0 failures**（LuaJIT）；`make test-gu-content` exit 0（GU 镜像 cargo 重建，JIT=0/JIT=1/mixed/invalid/full 全过）；`make ci` exit 0（见下方最终验证）；不改 `tools/check_host_symbols.py`（69 导出）、ABI（v18 1016 B）或 `compatibility.json`。
- **未做/边界**：真实游戏图标绘制、Windows/Android、旧外部 WPN9 模块回归未实机；握手 `online.icon_min` 仍 u8（图标仍 DEGRADE，不 BLOCK）；`examples/{p2-panel,regdemo}/lib/mhgu.lua` 旧快照未同步。证据：[evidence/2026-12-31-u29-icon16.md](evidence/2026-12-31-u29-icon16.md)。

## U32 follow-up：effects owner 计数、按 owner 撤回与 `resources.effects_owners`（2027-01-01，仅离线）

**范围**（CDD 场景）：`rm_native_effects_v1` 的 owner 纳入宿主统计/清理——“A 取得特效 owner 后初始化失败”→ A 的 owner 单独撤回、B 继续播放、最后客户端退出后 `fxlab8_release()` 可进入 drain、失败尝试留有 owner 状态时禁止换 ABI；报告 `resources.effects_owners` 可见。不改 ABI/导出（v18 1016 B、69 导出）、报告 schema 2、模块表。

- **宿主桥**：`runtime/effects_owner.h`（`RmEffectsOwnerOpsV1` v1：`owner_count/state_count/revoke_tag/snapshot/set_tag_getter`；`rm_effects_owner_install/set_host_tag/count/state_count/revoke_tag/snapshot`）+ `runtime/effects/owner_bridge.c`（纯 C；无 ops 时全为 0 / -1）。`runtime_mods_init` 设 `rm_effects_owner_set_host_tag(effects_owner_host_tag)`（返回 `g_native_running`）。
- **effects 子系统**：`runtime/effects/owners.inc`（新，`mailbox.inc` 在 `clients.inc` 前 include）：`Client.tag`；`openClient` 捕获标签；`state_count` = 活动 client + `m.busy` + `m.external[]` resident；`revoke_tag` 停止该标签全部 slot、取消该 owner 的在途 staged job（`m.job`/`m.busy`）、清 client 槽，返回撤回数（`NULL` → -1）；committed resident 不立即释放（渲染侧 `hot22` 在 GPU 用完后回收）；静态初始化安装 ops。
- **宿主**：`native_registration_count()` += `rm_effects_owner_state_count()`；`init_native` 的 before/after 采样移入 `g_native_running=m` 窗口并在失败清理调用 `rm_effects_owner_revoke_tag(m)`；`remove_mod_bits` 追加 `rm_effects_owner_revoke_tag(m)`（rollback/卸载/shutdown 共用）；`report_resources` 的 `effects_owners` 由 `report_effects_owners()` 生成：`[{"owner":"<mod id>"|"null","count":N}]`，按 owner 升序、`null` 最后，无 owner 仍 `[]`。
- **Makefile**：`RT_SRC` 加入 `runtime/effects/owner_bridge.c`；`test-runtime-mod`/`bench-runtime-mod` 源列表加入；`test-effects` 以 `-Werror` 编译 `owner_bridge.o` 后链接 `test_effects.cpp`。
- **测试**：`tests/test_effects.cpp` 新增 U32 段（真实 `mailbox.inc` + 合成 EFKE 容器）：A(2 owner + play + staged job)/B(1 owner + play)，`state_count=4` → `revoke_tag(A)=2` → A 的 play `stop`、staged 取消、A 的 poll/edit/result/resident 失败，B 正常可暂停、`release()==-4`；无标签 owner 不受 tag 撤回；最后 owner 关闭后 `release()==0` → `F8_DRAIN`；PASS 行含 `U32 owner tags/revoke`。`tests/test_runtime_mod.c` 新增 `test_effects_owner_bridge`（假 ops）：报告分组/排序（`v18` 2 owner + null、`v18`/`v18b`/null）、shutdown `revoke_tag` 标签一致、`state_count` 递增模拟“失败 v18 尝试取得 owner 状态”→ `abi-17.so`（13..18）报 `not retrying older ABI` 且失败路径撤回该标签；清除后正常回退 v17。
- **验证（Linux 无头）**：`make test-effects` 通过（`test-effects` PASS、`client-off`/`client-on`、`test_effects_sdk.py` 31 tests OK/1 skipped）；`make test-runtime-mod` **3305 checks / 0 failures**（+24）；`make ci` 见下；不改 ABI/导出/schema。
- **未做/边界**：Windows `EFFEKSEER=1` 启用版构建/真实 GPU 排空/CDD 真实双插件/实机未跑；无标签 owner（非 native 回调中打开）不随模组回滚撤回；committed resident 等 `hot22` 回收期间 `state_count` 非零；插件侧“资源加载中/回收中”状态查询仍未定（是否新增独立导出）。证据：[evidence/2027-01-01-u32-effects-owner.md](evidence/2027-01-01-u32-effects-owner.md)。

## V18 B4-min 最小握手核心（2026-12-31，纯协议库 + 离线测试；未接线，门禁未达成）

**范围/口径**：issue [#85](https://github.com/MHRelink/MHGUXX-Relink/issues/85) 的 **B4-min 前置门禁**中**纯协议与离线判定部分**——冻结 wire format（core v1）、`HELLO`/`QUERY`/`ANSWER` 编解码、离线依赖判定与聚合、peer/pending/ANSWER 缓存状态机、限速/自过滤/开关解析与诊断摘要；PR #91 已合入（基于 `origin/master` `5cbe6218`，含 B1.1 + B1.2 报告 schema 2 + U28a）。**仅离线验证（Linux 无头/CI）**；**未接入** LDN/UDP/vsock、游戏线程、F1/UX；`compatibility.json` 的 `handshake` 仍为 `null`；不改 ABI（v18 1016 B）/导出（仍 **69**）/claim/identity/`runtime_mod.c`/`runtime_mod_report.inc`；不改 `ldn.c`/`vsock.c`/`hitsync.c`；核心不写文件、不读环境变量（由调用方传字符串）、无堆分配、无全局可变状态。**B4-min 门禁未达成，B2 格式 v2 仍不得启用。** 设计/冻结口径见 [HANDSHAKE](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) §3.3/§4.1/§5.3/§7/§8.1；证据 [`evidence/2026-12-31-abi-v18-b4min-core.md`](evidence/2026-12-31-abi-v18-b4min-core.md)。

**交付**：

- **`runtime/mod_handshake.h` + `runtime/mod_handshake.c`**（C99；无 OS/网络/时钟/POSIX/游戏/UI 依赖；线程无关；无堆/无全局可变状态；`runtime/*.c` 通配纳入主构建，`obj/rt/mod_handshake.o` 以 `RTFLAGS` 无告警编译）。
  - **冻结 wire format（core v1）**：12 B 小端头（`"RMHS"`、version=1、type 1/2/3、flags bit0=content v2、payload_len≤1012、reserved=0）+ `HELLO`（40 B + LAG_COMP TLV 1）/`QUERY`（10 B 前缀 + 依赖项 `12+key_len` + 跳过未知 TLV）/`ANSWER`（36 B 前缀 + 结果项 `16+key_len` + 升序 reasons + 可选 RESOLVED_DEPS TLV 2）；整帧 ≤1024 B；键 `[A-Za-z0-9._:/-]{1,128}`；未知 TLV 跳过；保留位/未知 magic/version/type/长度不匹配/畸形 TLV/坏 key 拒绝；不截断（超限 `RMHS_ERR_BOUNDS`）。字节表/枚举/上限/黄金字节见 HANDSHAKE §3.3。
  - **离线判定**：`rm_hs_eval_peer`/`rm_hs_eval_peers`/`rm_hs_aggregate`/`rm_hs_answer_from_eval`/`rm_hs_worst_verdict`；legacy（无 HELLO/开关关）v1 `OK+ADVISORY`、v2 `BLOCK+NO_HANDSHAKE`；格式门先于逐项（v2 要求 header flag **且** `content_fmt≥2`；`BLOCK+FORMAT_UNSUPPORTED`）；逐项 `MISSING`/`SAME_ID_DIFF_CONTENT`/`BEHAVIOR_MISMATCH`/`MAPPING_CONFLICT`/`COSMETIC`/`ADVISORY`；opaque unkeyed v1 数字依赖 `OK+ADVISORY`；同 key 跨数字 id OK（T9）；mapping 版本/digest 差异只 ADVISORY；cosmetic/optional 降级不拦；lag_comp 双方 off + 命中/结算 → `DEGRADE+ADVISORY`；聚合任一 BLOCK→BLOCK、否则任一 DEGRADE→DEGRADE、否则 OK；reasons 升序去重。口径见 HANDSHAKE §4.1。
  - **状态机/缓存/限速/开关**：peer 4（HELLO TTL 5 s、duplicate 刷新保缓存、变更失效、同 ip 新 instance 替换、同 instance 新 ip 迁移、满表淘汰）、pending QUERY 4（TTL 5 s）、ANSWER 缓存 8（键 `(request_id, instance, mapping_digest, deps_digest)`、TTL 5 s、lookup 还要求 peer 仍有效）、requery/clear/leave/expire 失效、令牌桶 16 burst/8 per s（每非自 ip 包先扣、限速先于解析、畸形也扣）、自过滤（`from_ip`/instance/`hello.ip`）、伪造来源（`hello.ip != from_ip`）拒绝、`rm_hs_enabled_from_env`（仅精确 `"0"` 关闭）；`rm_hs_deps_digest`（FNV-1a 双 64 位，仅缓存键）。口径见 HANDSHAKE §5.3。
  - **诊断摘要**：`rm_hs_format_peer_summary`/`rm_hs_format_aggregate_summary`（`verdict=BLOCK missing=map:... same_id_diff_content=item:...`、`peers=N`、去重、无 IP/路径/用户数据、snprintf 风格返回所需长度、安全截断）。
- **`tests/test_handshake.c`**：独立 C 测试（`clang -std=c99 -O2 -g -Wall -Wextra -Werror`，只链接 `runtime/mod_handshake.c`；无 runtime harness/网络/游戏文件）：**1380 checks**；黄金 HELLO 52 B/QUERY 58 B 逐字节、ANSWER 148 B 布局、逐字段偏移/小端、边界（61 结果=1024 B、64 结果 BOUNDS、128 B key、64 依赖、RESOLVED_DEPS 64 项）、畸形/截断/超限/坏 magic/version/type/保留位/TLV/坏 key/超上限/未知 TLV 跳过、T1–T13/T15/T16 离线等价、3/4 peer 聚合与缓存失效/离开/requery/淘汰、令牌桶边界（0/124/125/249/250 ms）、自过滤/伪造/重复/变更 HELLO、端到端 `HELLO/QUERY/ANSWER` 字节流与判定一致性、摘要精确字符串/截断、参数校验。
- **`Makefile`**：`test-handshake` 目标（`handshake: N checks, 0 failures` + `OK`/`FAILED`；跨平台 `.exe` 后缀）；加入 `make ci`（`test-native-abi` 之后）。
- **文档**：HANDSHAKE（状态、§3.3 冻结 wire format、§4.1 判定口径、§5.3 状态机、§7 T1–T16 离线覆盖 vs 仍待、§8.1/§9 状态、§10 参考）、RFC（状态/B4-min 行/§7/§9/§10）、ROADMAP（顶部/§2.8/U31/§3 M5/§4）、本 STATUS、API（§11.7/§11.8/§11.9 指针；无运行时 API 变更）、`README.md`、`docs/README.md`、`docs/evidence/README.md`、新证据 [`evidence/2026-12-31-abi-v18-b4min-core.md`](evidence/2026-12-31-abi-v18-b4min-core.md)。

**本机验证（Linux 无头，`O=obj`，`TMPDIR=$PWD/.work/tmp`；精确输出见 [`evidence/2026-12-31-abi-v18-b4min-core.md`](evidence/2026-12-31-abi-v18-b4min-core.md)）**：

| 检查 | 结果 |
| --- | --- |
| `make test-handshake` | 通过：`handshake: 1380 checks, 0 failures` / `OK`（严格 C99 + `-Wall -Wextra -Werror`，只链接 `runtime/mod_handshake.c`） |
| `make ci` | 通过（`CI_EXIT=0`）：native-abi（v18 1016/v17 992/v13 944 OK）、**test-handshake 1380/0**、layering（11 L0 不变）、license-bundle、**docs-links 122/0**、audio-pack、rmod-sdk、effects、xianjue-fx、sdk-helpers、**test-runtime-mod LuaJIT/Lua54 各 2983/0（基线不变；`runtime_mod*` 未改）**、mod-shaders、touch-buttons、settings-locale、roomkind |
| `make test-layering` | 通过：`layering: OK (11 L0 files game-agnostic; runtime/runtime_mod_gameplay.c L1 exports 12; boundary services 2)`（`mod_handshake.c` 为独立纯协议库，无 MHGU 地址/`game.*` 字面量；未改检查脚本） |
| valgrind `test-handshake` | 通过：`ERROR SUMMARY: 0 errors from 0 contexts`；`in use at exit: 0 bytes in 0 blocks`（无泄漏/越界/未初始化；1 alloc/1 free 为 libc） |
| `make leak-runtime-mod`（可选） | 通过：正常 **2983/0**；skip-WASM **2539/0**；valgrind `ERROR SUMMARY: 0 errors from 0 contexts`、definitely/indirectly/possibly lost **0**、still reachable 3,845 B/8 blocks（与基线相同；`runtime_mod*` 未改） |
| `python3 tools/check_docs_links.py` / `git diff --check` | 通过：`docs-links: 122 files, 0 broken`；`git diff --check` 无输出 |

**诚实边界/未做（不宣称完成）**：

- **未接线/未实机**：LDN/UDP 47360（/F_AUX 回退）收发、`vsock_host_*`/`ldn_send_aux`、发送时机（HELLO 2 s 保活、QUERY 重试/超时 1.5–2 s）、hub 成员/离开事件、线程同步与日志；任务依赖 D 的来源与 F 推导、F1/确认/出发前阻断/降级 UX、中途加入 `need_resolved` 回填、换区/重聚/重开清缓存；`MHGU_RM_HANDSHAKE=0`/ini 实际读取与回滚演练；`compatibility.json` `handshake` 节（仍 `null`）。
- **T14 全部未做**：Windows 双实例原生 LDN、Ryu/room crossplay UDP 投递、F_AUX 回退；T1–T13/T15/T16 只有离线等价，真实旧端/新端混房、真实 map 78/3180–3187 夹具、真实 mapping/digest、真实 LagCompensation 设置读取、真实 3–4 人/中途加入/换区/重聚、真实回环/伪造源/高频压测均未验证。
- **依赖未实现**：B1.2b 身份映射（`mapping.json`/`mapping_version`/`digest`/`content_hash`/owner/legacy_ids；核心只消费调用方传入）；B2 格式 v2（WID3/新 `mAttr`/存档 v4/WPN10/u16 图标槽）；effects owner 计数/回滚。
- **门禁**：HANDSHAKE §1 五条门禁中仅第 1 条部分完成；**B4-min 门禁未达成，B2 格式 v2 仍不得启用**；不宣称已实机/可联机/稳定。
- **平台**：仅 Linux 无头；Windows/Android/OHOS 未编译未运行；GitHub Actions 当前禁用，无远端 checks。

## Native ABI V18 B1.2b：身份映射（逻辑键 / `mapping.json` / 预留 / 逻辑键冲突 / 报告 `identity`）（2026-12-31，PR #92 已合入）

**范围**：issue [#85](https://github.com/MHRelink/MHGUXX-Relink/issues/85) 的**内容身份规则**落地（B1.2b）：逻辑键声明（现有 `content_meta` 可选 `logical_key`/`aliases`/字符串 `id`、`content_hash`）、`<runtime_mods>/.identity/mapping.json`（`schema:1`/`mapping_version`/`digest`/entries）、全部映射 `id`+`legacy_ids` 预留、逻辑键冲突（`RM_CONFLICT_IDENTITY`）、报告 schema 2 `identity` 完整视图与顶层 identity/预留冲突行。**不改公共 ABI/API/导出**（仍 v18 1016 B、v17 992 B、69 导出）、不改 `mhgu.lua`/guest 表/存档/网络/U28a 宽度。**未做**：effects owner 计数/回滚、`legacy_ids` 自动创建/迁移、孤儿清理/`unresolved`、F1 身份/映射展示、跨端映射合并、B4-min 握手、B2 格式 v2。依据：[IDENTITY](RUNTIME-MODS-ABI-V18-IDENTITY.md) §2/§4/§7、[RFC](RUNTIME-MODS-ABI-V18-RFC.md) B1.2b、[COMPAT](RUNTIME-MODS-COMPAT.md)、[证据](evidence/2026-12-31-abi-v18-b12-identity.md)。

**交付**：

- **声明/校验**：`content_meta` 顶层可选 `"logical_key":"<local>"`（`[A-Za-z0-9._:-]{1,64}`）→ 完整键 `<owner>/<kind>/<local>`（owner=实际 `RmMod.id`，kind=规范名，≤128 B）；`aliases` + 非数字字符串 `id` 去重/排序/≤8/1..128 B；`content_hash` = 原始 meta 字节 SHA-256 前 16 B；声明错误 `identity: ...` 且不改 meta/映射；**无 key → unkeyed**（非 JSON/私有 meta、`mhgu`/数字/字符串 `id` 均不建键/文件）。
- **映射文件**：`<runtime_mods>/.identity/mapping.json`（隐藏目录；首个成功 keyed 绑定才创建）；紧凑单行+行尾 `
`、固定字段顺序 `schema,mapping_version,digest,entries`（entry：`owner,kind,key,id,legacy_ids,aliases,status,content_hash`）、entries 按 `(kind,id)`/数组排序；`digest`=entries 数组规范字节 SHA-256 前 16 B（空 `[]`=`sha256:4f53cda18c2baa0c0354bb5f9a3ecbe5`）；`mapping_version` 每次持久变更 +1（新建/aliases+hash 更新）；`mkdir .identity` + `.tmp` + rename；保存失败回滚内存/版本并保留旧文件（`identity: mapping save failed: ...`）。
- **加载**：`runtime_mods_init` 在 mods 前加载；文件缺失=空映射可用（version 0、digest of `[]`、不建文件）；严格校验 schema/字段/owner/kind/id 范围/key 格式/唯一 `(kind,id)`/唯一 key/预留 ID 唯一/aliases/legacy/status/`content_hash` 格式并重算 digest；**任何失败：不改写文件、unavailable、日志 `[rm] identity: mapping unavailable: ...`**；keyed meta 报 `identity: mapping unavailable: ...`，unkeyed 照常；报告 `implemented:false`/version 0/digest `""`/仅 unkeyed entries/numeric 冲突。
- **预留**：所有映射 entry（任意 status）`id`+`legacy_ids` 按 kind 预留。显式 claim（`rm_host_content_claim`/native 显式 ID）先范围/活动 claim 检查，再预留检查：他人预留 → 拒绝（错误含 `reserved`/`mapping`/`owner`/`key` + `RM_CONFLICT_CONTENT_CLAIM`；报告数字冲突 owners `[mapping-owner,requester]`、顶层行 `reserved:true,key`）；同 owner 允许。`rm_host_content_claim_auto`/`rm_host_content_alloc` 跳过全部预留（含同 owner）。
- **绑定**（仅 `rm_host_content_meta_set`；成功后才替换 `c->json`）：同 entry（owner+key+id）幂等，别名/摘要变化则更新并 `version++`；`(kind,id)` 已映射不同 owner/key、同 key 不同 id、或 `(kind,id)` 为其它 entry 的 `legacy_ids` → `identity conflict: ...` + `RM_CONFLICT_IDENTITY`（枚举 7；不改映射/meta）；否则新建 `status:"active", legacy_ids:[]`（保存失败回滚）。无 key 且同 owner 已有 entry：保留 key/status，按新 meta 更新 `content_hash`/aliases（非 JSON/非法别名声明保留旧别名）；无 entry 走旧 unkeyed 行为；同 owner claim+无 key 在首次 keyed 绑定前不建映射。`legacy_ids` 不自动创建；disabled/orphan 仅预置/加载；启动不回写文件。
- **报告**（`runtime/runtime_mod_report.inc`，schema 2 内、不升 schema）：`identity` = `mapping_version`/`digest`/`implemented`（空映射 true；unavailable false+降级）/`entries`（映射 entry 含无 claim 项 + 未被 `id`/`legacy_ids` 覆盖的活动 unkeyed claim；有效状态：存 active→owner 已加载 `active`、已知禁用 `disabled`、否则 `orphan`；存 disabled/orphan 原样；按规范 kind→id→owner 排序）/`conflicts`（numeric 后 identity；预留 owners 两方；identity `{class:"identity",kind,id,key,owners}`）/`unresolved:[]`；顶层 `conflicts` 保留旧行并追加 `kind:"identity"` 行与预留 `content_claim` 的 `reserved`/`key`；`resources.claims` 仍是活动 claim 数（映射 entry 可多于 claim）。`RmConflict` 增 `owner_ids`/`identity_key`（owner 名脱离 `RmMod*`，未加载 owner 仍可报告）与 `detail[320]`。
- **代码/构建**：新增 `runtime/runtime_mod_identity.h`、`runtime/runtime_mod_identity.inc`；改 `runtime/runtime_mod.c`（`identity_load` in init、shutdown 释放、claim/alloc/auto 预留、meta 绑定、冲突归因）、`runtime/runtime_mod_report.inc`（快照/`report_identity`/`report_conflicts`）、`runtime/runtime_mod.h`（`RM_CONFLICT_IDENTITY=7`）、`Makefile`（`runtime_mod.o` 依赖；`test-runtime-mod`/`bench-runtime-mod` 链接 `$(O)/updater/sha256.o`，真实构建已有）。
- **测试**：`tests/test_runtime_mod.c::test_identity_mapping`（A–J 10 组、约 25 子场景、**228 断言**）：keyed 绑定/文件精确字节/独立 SHA-256 重算 digest+content_hash/报告 mapped 行；重启幂等（版本/文件不变）；aliases+hash 更新；unkeyed 后继更新（含私有 meta 保留旧别名、合法 JSON 清空 aliases）；无 key（数字/字符串 id）不建文件、先 unkeyed 后 keyed；aliases 去重/排序/数字字符串 id 非别名；非法声明全拒绝；预留（他人显式/同 owner/legacy/auto 跳过含自己/`content_claim_auto` native 自动分配跳过）；预置 disabled/orphan（已知禁用/未知/存储 disabled/orphan 有效状态、无启动回写）；三类逻辑键冲突（映射/meta 不变、报告 identity 行与顶层行/计数）；unavailable（损坏 JSON/digest 不符/重复 `(kind,id)`/重复 key，文件不变、unkeyed 可用、keyed 失败、numeric 冲突仍报）；保存失败创建/更新回滚与重试。`test_compat_report`/`test_compat_report_schema2` 更新为 `implemented:true`+空映射 `[]` digest。既有 2942 断言全部保持通过。

**本机验证（Linux 无头，`O=obj`，`TMPDIR=$PWD/.work/tmp`；精确输出/样本见 [`evidence/2026-12-31-abi-v18-b12-identity.md`](evidence/2026-12-31-abi-v18-b12-identity.md)）**：

| 检查 | 结果 |
| --- | --- |
| `make test-runtime-mod`（LuaJIT / Lua54） | 通过：各 **3170 checks, 0 failures**（B1.2 报告基线 2942，**+228**）；`test_identity_mapping` 全过；`0x0006 content32.catalog: supported=1 version=1 flags=0` |
| `make leak-runtime-mod`（valgrind） | 通过：正常 **3170/0**；skip-WASM（`RM_TEST_SKIP_WASM=1`）**2726 checks/0 failures**；`ERROR SUMMARY: 0 errors from 0 contexts`；`definitely/indirectly/possibly lost: 0 bytes`；`still reachable: 3,845 bytes in 8 blocks`（与基线相同）。映射加载/保存/回滚/解析/报告快照无泄漏 |
| `make ci` | 通过（`CI_EXIT=0`，`.work/ci.log`）：native-abi v18、layering、license-bundle、docs-links、audio-pack、rmod-sdk、effects、xianjue-fx、sdk-helpers、`test-runtime-mod` LuaJIT+Lua54 各 3170/0、mod-shaders、touch-buttons、settings-locale、roomkind。**GitHub Actions 当前禁用（非远端 CI）；Windows CI 未跑** |
| `python3 tools/check_docs_links.py` | 通过：`docs-links: 122 files, 0 broken`（新增证据 +1；B1.2 报告基线 120） |
| `git diff --check` | 通过（无输出） |

**诚实边界（未做/未验证）**：

- **仅离线**：真实游戏、Windows x64、Android/Android ARM64、OHOS、联机双实例/旧外部插件、Effects 启用版对照未实机/未跑；GitHub Actions 禁用，非远端 CI。
- **未实现**（B1.2b 当时；effects owner 已由 2027-01-01 U32 follow-up 交付、U29 已交付）：映射迁移/`legacy_ids` 自动创建或换号工具、孤儿清理与 `unresolved` 引用解析（恒 `[]`）、F1 身份/映射展示、`identity.mapped`、跨端映射合并/同步、per-mod 版本、多存档目录隔离、映射备份/恢复工具、B4-min 握手（`handshake:null`）、B2 `formats`/格式 v2、U28b/U29。
- **语义边界**：`content_hash` 只覆盖 `content_meta` 原始字节（不含资源/定义文件/mod 版本）；`mapping_version` 全局单版本；`legacy_ids`/`status` 只来自预置/加载，B1.2b 不自动写；报告有效状态按加载情况计算、不改写文件；未映射内容的数字 ID 首次归属仍受加载顺序/first-claim-wins/自动分配影响；`.identity` 单进程写，无 fsync/掉电/并发启动保证；映射损坏/越界/上限等校验分支仅 I1–I4 有独立用例，其余由代码路径与审核覆盖。
- **旧行为保持**：无 `logical_key` 的旧/私有/`mhgu` meta 行为不变（unkeyed，不建文件）；v17/v13、ABI、导出、U28a 宽度、guest/存档/网络未动。

## V18 B4-min 接线 Slice 1：HELLO UDP 47360 传输 + 开关 + `compatibility.json.handshake`（2026-12-31，`feat/abi-v18-b4min-wiring`；门禁未达成）

**范围**：issue [#85](https://github.com/MHRelink/MHGUXX-Relink/issues/85) 的 **B4-min 接线 Slice 1**——把纯协议核心（`runtime/mod_handshake.{h,c}`）的 **HELLO** 接到真实 LDN 虚拟网络（UDP 47360 广播/端口拦截）、`MHGU_RM_HANDSHAKE=0` 开关、游戏线程逐帧 tick、B1.2b 身份/格式/LagCompensation 快照与 `compatibility.json.handshake` 对象。基线：`origin/master` `0dc8cedf`（含 B1.1 + B1.2 报告 schema 2 + U28a + B1.2b 身份映射 + B4-min 核心）；分支：`feat/abi-v18-b4min-wiring`。**仅离线/无头验证（Linux 无头 + 纯 C 测试；`make ci` 通过）**；**不改 ABI（v18 1016 B、v17 992 B）/导出（仍 69 项）/claim/identity 映射语义/`rm_native_*`/Lua/WASM 入口/游戏行为**。**QUERY/ANSWER 门禁/UX/F1、T14 双实例/真实联机、F_AUX、`MHGU_RM_HANDSHAKE_LOG`、真实游戏回滚/报告、B2 格式 v2、effects owner 未做；B4-min 门禁未达成、B2 格式 v2 仍不得启用。** 依据：[HANDSHAKE](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) §3.1/§3.3/§5.4/§7.1/§8.1、[COMPAT](RUNTIME-MODS-COMPAT.md)、[IDENTITY](RUNTIME-MODS-ABI-V18-IDENTITY.md) §4、API §11.7/§11.9；证据 [`evidence/2026-12-31-abi-v18-b4min-wiring.md`](evidence/2026-12-31-abi-v18-b4min-wiring.md)。

**交付**：

- **纯宿主层** `runtime/mod_handshake_host.{h,c}`：`RmHsHost`（核心 `RmHsState` + 开关/实例/格式/ABI/发送快照/限速日志时钟/计数）；所有外部效果经 `RmHsHostOps` 注入（`net_up`/`own_ip`/`now_ms`/`send_broadcast`/可选 `log`/`identity`/`lag_comp`）；HELLO 构造/编码/发送节奏（首 tick、每 2000 ms、映射/格式/本机 ip/lag/ABI 变化立即重发）、离线清 peer、发送失败下一 tick 重试、接收经核心 `rm_hs_state_ingest`、限速日志（5 s）、报告 JSON 格式化 + `rm_hs_host_report_bind()`/`rm_hs_host_report_json()`（未绑定→`null`）；无 OS/网络/文件/环境/时钟读取、无堆分配；C99 严格编译。
- **适配层** `runtime/net/handshake.c`（API 声明在 `runtime/net/net.h`）：`getenv("MHGU_RM_HANDSHAKE")` + `rm_hs_enabled_from_env`（仅精确 `"0"` 关闭；启动读一次）；`ldn_net_up`/`ldn_own_ip`；`plat_now_ns` 毫秒；`runtime_mods_identity_snapshot`；`config_runtime_ready`/`config_live_lag_compensation`（未就绪→unknown，不写 TLV）；`vsock_host_open_udp(RM_HANDSHAKE_UDP_PORT)`/`sendto(...,0xFFFFFFFF,47360)`/`close`；进程随机实例（`plat_now_ns`/pid/own_ip/地址/`arc4random` + splitmix64；非零、不落盘）；递归互斥锁（广播回送同步重入接收）；日志 `[rm] handshake: …`。
- **接收/接线**：`vsock_deliver` 最前拦截 `VPROTO_UDP && dst_port==47360` → `handshake_udp_received()` 并 return（先于 XTH sidecar/`quest_B_entry_blocks_native()`/游戏 socket；游戏不感知）；`main.c` 在 `runtime_mods_init` 后 `handshake_init()`；`hle/input.c::fill_state` 每帧 `handshake_tick()`（同 `hitsync_tick`）；`nvn/vulkan/device.c::exit_handler` 在 `runtime_mods_shutdown` 前 `handshake_shutdown()`；无新线程。
- **HELLO 字段**：`instance` 如上；`ip=ldn_own_ip()`；`mapping_version`/`mapping_digest`=B1.2b 快照（`sha256:<32hex>` 前 16 B；不可用→version 0 + 全零 digest）；`abi=18/13/18`；`content_fmt=1, wid_ver=2, save_ver=3, icon_bits=8`；`supports_v2=false`、header flags bit0=**0**（B2 关闭）；`LAG_COMP` TLV on/off/unknown。
- **身份快照** `runtime_mods_identity_snapshot()`（`runtime/runtime_mod.h` 内部声明，非 ABI/导出；实现 `runtime/runtime_mod_identity.inc`）：`identity_mu` 下读映射版本 + 解析 digest 前 16 B；不可用/未初始化/关闭后→available=false、version 0、全零 digest；空映射→version 0、digest `4f53cda18c2baa0c0354bb5f9a3ecbe5`；不改变映射语义/文件/版本。
- **报告**（`runtime/runtime_mod_report.inc`）：`handshake` 由恒 `null` 改为加法取值：未绑定/未初始化/`handshake_shutdown()` 后→`null`（现有 headless `test-runtime-mod` 断言保持）；运行时宿主初始化后→`{"enabled":bool,"protocol":1,"instance":"0x<16hex>","peers":[{"ip":"a.b.c.d","instance":"0x<16hex>","mapping_version":N,"mapping_digest":"<32hex>","abi_actual":18,"abi_min":13,"abi_max":18,"formats":{"content":1,"wid":2,"save":3,"icon":8},"lag_comp":"on|off|unknown","age_ms":N}],"stats":{"hello_tx":N,"hello_rx":N,"drops":N,"malformed":N}}`；禁用→`enabled:false`、`peers:[]`；`peers` 仅 TTL 5 s 内、按数值 IP 升序（并列 instance 升序）；`age_ms` 为导出时 `now-now_seen`（回退按 0）；`drops`=全部被拒入站（disabled/self/限速/畸形/伪造/stale/离线，含 `malformed`）；`malformed`=畸形/未知 type/超长；合法 QUERY 被核心计数并忽略（不计 `drops`）；不写路径/句柄/原始字节；**不含**本地映射/quest/verdict/missing/conflicts（QUERY/ANSWER 未实现，不伪造）；`peers[].ip` 为明文虚拟 IPv4（脱敏策略未定）。schema 仍 2。
- **测试**：`tests/test_handshake_host.c`（`make test-handshake-host`，严格 `-std=c99 -O2 -g -Wall -Wextra -Werror`，只链接 `mod_handshake_host.c`+`mod_handshake.c`；假 ops/时钟/发送/日志/身份）：开关（仅精确 `"0"`；禁用报告/入站）、禁用无发送、离线无发送/入站丢弃/清 peer、HELLO 节奏 0/2000/4000 ms、映射 version/digest/可用性/格式/本机 ip/lag 变化立即重发、2 peer 报告精确 JSON/排序/age/TTL 5 s（边界 4999/5000 ms）、重复/变更/换实例/迁 ip、自 ip 回送/自 instance/伪造、畸形/超长/未知 type/未知 TLV 跳过/QUERY 忽略、限速 16 burst/8 per s（124/125 ms、畸形扣 token、self 不扣）、发送失败重试+限速日志、在线 ip 变化清 peer、离线清 peer/恢复、满 4 淘汰、报告 `null`/对象/禁用/绑定锁/测量/截断、身份不可用归一化、实例 0→1、格式 setter 校验、关闭后 no-op；**472 checks**。`tests/test_runtime_mod.c::test_compat_report_handshake`（+77）：`runtime_mods_identity_snapshot` 未初始化/空映射/关闭后；未绑定→`handshake:null`；绑定假宿主+1 peer→精确对象+严格 JSON 合法+重复导出逐字节一致；解绑→`null`；禁用→`enabled:false`+空 peers。
- **构建/文档**：`Makefile` `test-handshake-host` 接入 `make ci`；`test-runtime-mod`/`bench-runtime-mod` 链接 `mod_handshake_host.c`+`mod_handshake.c`；HANDSHAKE（状态/§3.1/§3.3/§5.1–5.4/§6/§7/§7.1/§8.1/§9/§10）、COMPAT（`handshake` 节/消费者/限制）、IDENTITY（§4/状态）、API（顶部/§11.7/§11.8/§11.9）、RFC/ROADMAP/README/docs README/evidence README、本 STATUS、新证据。

**本机验证（Linux 无头，`O=obj`，`TMPDIR=$PWD/.work/tmp`；精确输出见 [`evidence/2026-12-31-abi-v18-b4min-wiring.md`](evidence/2026-12-31-abi-v18-b4min-wiring.md)）**：

| 检查 | 结果 |
| --- | --- |
| `make test-handshake` | 通过：`handshake: 1380 checks, 0 failures` / `OK`（核心未改） |
| `make test-handshake-host` | 通过：`handshake-host: 472 checks, 0 failures`（严格 C99；valgrind `0 errors`、`0 bytes in 0 blocks`、1 alloc/1 free 4,096 B） |
| `make test-runtime-mod`（LuaJIT / Lua54） | 通过：各 **3247 checks, 0 failures**（基线 3170，**+77**；`test_compat_report_handshake` 全过；现有 `handshake:null` 断言保持） |
| `make leak-runtime-mod`（valgrind） | 通过：正常 **3247/0**；skip-WASM **2803/0**（基线 2726，+77）；valgrind `ERROR SUMMARY: 0 errors from 0 contexts`、definitely/indirectly/possibly lost **0** |
| `make ci` | 通过（`CI_EXIT=0`）：native-abi、test-handshake 1380/0、**test-handshake-host 472/0**、layering、license-bundle、docs-links **124/0**、audio-pack、rmod-sdk、effects、xianjue-fx、sdk-helpers、test-runtime-mod LuaJIT+Lua54 各 3247/0、mod-shaders、touch-buttons、settings-locale、roomkind |
| `make -j12`（主运行时） | 通过：`build/mhguxx-relink` 链接成功（cargo GU/cloud 与 WAMR 缓存因绝对路径重建；修改的 runtime/rt 对象按新源码重建；无新增告警；**未运行真实游戏**） |
| `python3 tools/check_docs_links.py` / `git diff --check` | 通过：`docs-links: 124 files, 0 broken`；`git diff --check` 无输出 |

**诚实边界/未做（不宣称完成）**：

- **未实机/未联机**：仅 Linux 无头 + 假 ops/假发送；真实 UDP 广播、真实 LDN 双实例（T14）、Windows/Android/OHOS、Ryu/room crossplay、原生 LDN hub、旧端混房、真实广播回送/伪造/重放压力均未验证；`make -j12` 只验证编译链接，未启动游戏。
- **QUERY/ANSWER 未实现**：不发送 QUERY、不回 ANSWER、不判定/不拦任务/无 F1/无超时重试/无 `to_hub`/无中途加入/无换区重聚清缓存；`handshake` 没有 `verdict/missing/conflicts`；收到 QUERY 仅 `query_rx++` 并限速记日志；合法 QUERY 不计 `drops`。
- **B-entry 隔离**：接收拦截在隔离门之前；但 `ldn_send` 隔离门仍只放行 47321/47322 → 隔离期本机 HELLO 出站被抑制（mid-join 后续处理）。
- **端口/开关/日志**：47360 写死保留（全部目的 47360 UDP 被握手消费；同端口游戏/mod 套接字收不到；`rm.net_ldn_open(47360)` 被遮蔽）；`MHGU_RM_HANDSHAKE` 启动读一次、无 ini/运行时切换；无 `MHGU_RM_HANDSHAKE_LOG` 明细；真实回滚演练未做。
- **报告隐私**：`peers[].ip` 明文虚拟 IPv4、`instance` 随机会话值、`mapping_digest` 映射摘要；报告本地显式导出、不上传；公开分享前复核；脱敏未定。
- **身份/格式**：映射不可用→HELLO 0/全零 digest（无可用位）；B2 格式 v2 仍未实现/未启用（`content_fmt=1`、flags bit0=0）；`formats` 顶层仍 `{content:1,wid:2}`；`handshake` 的 peer `formats` 为 1/2/3/8 能力上界。
- **门禁**：HANDSHAKE §1 五条门禁未全部满足（QUERY/ANSWER/UX、T14、真实回滚/旧端混房未做）；**B4-min 门禁未达成，B2 格式 v2 仍不得启用**；不宣称可联机/已实机/稳定。
- **平台/CI**：仅 Linux 无头；Windows/Android/OHOS 未编译未运行；GitHub Actions 当前禁用，无远端 checks。

## V18 B4-min 依赖/判定纯模块 Slice 2a：`online` 声明、D/F 构建与 Answer 推导判定（2026-12-31，`feat/abi-v18-b4min-deps`；门禁未达成）

**范围**：基于 `origin/master` `8210426c` 的纯 C99 依赖模型与判定衔接库（`runtime/mod_handshake_deps.{h,c}` + `tests/test_handshake_deps.c` + `Makefile` `test-handshake-deps`）。**仅纯模块与离线测试（Linux 无头）；未接入宿主运行时、网络发送、游戏 hook、F1/UX 或 `mhgu.lua`；不改 ABI/导出（v18 1016 B、69 项）/身份映射/报告/HELLO 接线；B4-min 门禁未达成、B2 格式 v2 仍关闭。** 详见 [HANDSHAKE](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) §4.4 与 [证据](evidence/2026-12-31-abi-v18-b4min-deps.md)。

**交付与验证**：

- `runtime/mod_handshake_deps.{h,c}`：无 OS/网络/文件/时钟/游戏/UI/堆依赖、无全局可变状态，提供 `rm_hs_kind_name`/`rm_hs_kind_from_name`、`rm_hs_online_parse`（`content_meta` 顶层可选 `"online"` JSON 解析，宽容缺失/非 JSON、严格校验已知字段、未知字段跳过）、`rm_hs_provider_lookup`（`guest_id → key → catalog/legacy`，仅 `ACTIVE`）、`rm_hs_build_deps`（确定性规范顺序、task map/species 折叠与去重、保留未解析项、64 上限不截断）、`rm_hs_build_format`（仅合并 `online.formats` 与 `REQUIRED` 提供者）、`rm_hs_online_hit_settlement`、`rm_hs_answer_validate`、`rm_hs_eval_with_answer`（把 ANSWER 逐项 reason 映射为合成 `RmHsPeerDep` 喂给 `rm_hs_eval_peer`，与直接判定表驱动等价）与 `rm_hs_eval_self`。
- `make test-handshake-deps`：`handshake-deps: 739 checks, 0 failures`（clang `-std=c99 -O2 -g -Wall -Wextra -Werror`）；valgrind `0 errors from 0 contexts`、`0 bytes in 0 blocks`；已纳入 `make ci`（`test-runtime-mod` 3247/0 × 2、`test-handshake` 1380/0、`test-handshake-host` 472/0、`docs-links` 125/0 均通过）。

## V18 B4-min 接线 Slice 2b/2c：QUERY/ANSWER 门禁 + 出发/中途加入拦截 + `last_gate`（2026-12-31，`feat/abi-v18-b4min-gate`；仅离线，门禁未达成）

**范围**：在 Slice 1（HELLO UDP 47360）与 Slice 2a（依赖/判定纯模块）之上，把 QUERY/ANSWER 门禁接进宿主层并挂到游戏侧最低限度拦截：host 确认出发（`FN_START 0x5bf934` 主路径，`0x8c02a4` 兜底）、XTH 中途加入（`quest_party_join.h` `phase=8`）、`compatibility.json.handshake.last_gate` 与单行提示。**仅离线验证（Linux 无头 + 假传输 + 主机测试）**：按用户要求不再做实机/双实例复测，**改到 `FN_START` 之后重新编译的 `build/mhguxx-relink` 未再实机**；逐项对话框/F1 面板、`RMHS_MODE_JOIN` 接线、F_AUX、`MHGU_RM_HANDSHAKE_LOG`、B2 格式 v2 不做；不改 ABI/导出（v18 1016 B、69 项）/映射语义。

**交付与验证**：

- `runtime/mod_handshake_host.{h,c}`：`rm_hs_host_gate_begin/poll/cancel`、`RMHS_GATE_IDLE/PENDING/DONE`、`RmHsGateResult`、`RmHsHostGate`；ops 增 `send_unicast/providers/quest_online/participants`，stats 增 `query_tx/answer_tx/answer_rx`；报告 `handshake` 追加 `last_gate{quest,mode,verdict,peers,timed_out,summary}`（仅做过门禁后出现）。
- `runtime/net/handshake.c`/`net.h`：`hs_send_unicast`、`hs_providers`、`hs_quest_online`、`hs_participants`；`handshake_gate_begin/poll/cancel`（递归互斥锁）。`runtime/net/ldn.c`：`ldn_players()` 允许 `ips`/`names` 为 NULL；B-entry 隔离门放行 UDP 47360。
- `runtime/runtime_mod_identity.inc` + `runtime_mod.h`：`runtime_mods_handshake_providers()`（活动 claim + `content_meta.online` + B1.2b 映射 key/legacy_ids/status + `provides[]` behavior，上限 128）、`runtime_mods_handshake_quest_online()`。
- `runtime/hle/handshake_gate.c`（新，315 行）：`handshake_gate_init/tick`；`FN_START` 主拦截（`PENDING`/`BLOCK` 返回 0 走 `0x986a14`，`OK/DEGRADE` 记批准后原函数，返回非 1 清批准）、`FN_SEL_UPDATE` 恢复（重入 `FN_START` 并置 `READY|DEPART`，与 `quickhunt.c` 同一 `request=4` 机制）、`FN_TOWN_DEPART` 兜底（已批准放行；否则查询并 `depart_cancel_restore`）；离线/单人/任务内透传。
- `runtime/hle/quest_party_join.h`：中途加入 `RMHS_MODE_MIDJOIN` 门禁与 `phase=8`；`BLOCK` → 弹 `Mid-Join Blocked (Mod Handshake)` + `pj_stop("handshake_blocked")`，`IDLE` → `pj_stop("handshake_cancelled")`。`runtime/hle/input.c` `fill_state` 调 `handshake_gate_tick()`；`runtime/main.c` 调 `handshake_gate_init()`；`runtime/hle/quest_flow_trace.c` 补 `mod_handshake_host.h`/`overlay.h`；`Makefile` host 测试链接 `mod_handshake_deps.c`。
- `tests/test_handshake_host.c` **551 checks / 0 failures**（+79）：T12 离线/0 参与者立即 OK；双端 HELLO 后 depart gate `OK` + `last_gate`；T7 `MISSING`、T8 `SAME_ID_DIFF_CONTENT`、T10 `COSMETIC`、T11 LagComp `DEGRADE`；本机 v2 自拦 `FORMAT_UNSUPPORTED`；T2/T3 750 ms 重试一次 + 1500 ms 超时 legacy；join `NEED_RESOLVED` 回填后 BLOCK；T13 3 peer 聚合；T16 关闭开关立即 legacy（v1 OK+advisory、v2 BLOCK+no_handshake、0 包）。`tests/test_runtime_mod.c` **3280 checks / 0 failures**（+33）：`test_handshake_providers_and_gate`（`runtime_mods_handshake_providers/quest_online`、真实 `HOST` 回调驱动 depart gate → `BLOCK`、`last_gate` 报告）。
- `tests/test_handshake_gate.c` **326 checks / 0 failures**（后续补测，`make test-handshake-gate` 加入 `make ci`）：把真实 `runtime/hle/handshake_gate.c` 编进测试（`G2H` 重定向到 malloc 假 guest 窗口；桩 `hle_register`/`fnhook_set_outer`/`fnhook_call_original`/`guest_call`/`ldn_*`/`handshake_gate_begin/poll/cancel`/`overlay_notice_for`），模型级覆盖：3 个 hook 安装；`FN_START` 透传（离线/任务内/0 对端/无 ordered/`begin` 失败/非法 `r0`）；`PENDING`/`BLOCK` 返回 0 且选择器/区域/main 逐字节不变、重复确认不二次查询；tick PENDING/BLOCK/IDLE；`PENDING→OK` 恢复（`FN_SEL_UPDATE` 重入 `FN_START`、`0xd65` 置 `READY|DEPART`、`0x8c02a4` 不二次查询直接放行）；同步 OK/DEGRADE/OK-原函数拒绝/BLOCK；`0x8c02a4` 兜底 `depart_cancel_restore`（`request 4→3`、清 `DEPART|READY`、区域 `mode/next` 两分支、`main+0x199`）与 pending/tick OK/DEGRADE/BLOCK/IDLE；恢复中止；换任务重查。**仍是模型不是真游戏**。`phase=8` 的门禁处理已由模型覆盖，真实入场仍待验证。
- 验证：`make ci` 通过（exit 0；native-abi OK、handshake 1380/0、handshake-host 551/0、handshake-deps 739/0、handshake-gate 148/0、layering OK、docs 126/0、audio 57/0、rmod_* 42/7/4/3/18、hit-settle-csv 12/0、test-runtime-mod 3280/0 ×2、settings/midjoin 75/latejoin-xth/roomkind PASS）；`valgrind --leak-check=full`：test-handshake-host 551/0、test-handshake-gate 148/0、0 errors、0 bytes in use；test-handshake/test-handshake-deps 0 errors；`make leak-runtime-mod` 2836/0、0 errors、definitely/indirectly/possibly lost 0、still reachable 3,845 B in 8 blocks；`make -j` 主程序链接通过（`build/mhguxx-relink` 57,598,832 B，`obj/rt/hle/handshake_gate.o` 入链）；`git diff --check` 通过；ASan/UBSan 构建被本机沙盒拦截未运行。
- 实机：同日较早的初版（拦截点 `0x8c02a4`）在 Linux 双实例上观察到 depart `OK`（quest 11401 进图）、缺件 `BLOCK`（`hs-live-block`，日志 `gate done: mode=depart quest=11401 verdict=BLOCK peers=1 missing=quest:hs-live-block/quest/block11401,map:hs-live-block/map/arena advisory`）与 LateJoin 人数镜像；由此发现 `0x8c02a4` 拦截点在 HUD 隐藏/输入锁之后导致 `BLOCK` 后卡死，改为 `FN_START` 主拦截（本版本）但**未再实机复测**。
- **门禁**：B4-min 五条门禁仍未达成（T14 双实例、真实旧端混房、真实回滚演练未做；逐项 UX/F1 未做）；**B4-min 门禁未达成，B2 格式 v2 仍不得启用**。
- 文档：HANDSHAKE（状态/§3.1 B-entry/§4.4/§5.1/§5.2/§5.3/§5.4/§5.5/§6/§7/§7.1/§7.2/§8.1/§9/§10）、COMPAT（`handshake.last_gate`）、RFC、IDENTITY、API、ROADMAP、本 STATUS、`docs/README.md`、`docs/evidence/README.md`、本证据文件 [2026-12-31-abi-v18-b4min-gate.md](evidence/2026-12-31-abi-v18-b4min-gate.md)。

## 联机任务队员快照

游戏线程可通过 Lua `rm.quest_party()`、WASM `rm_quest_party_v1` 和 Native 可选导出 `rm_native_quest_party_v1` 查询本机席位及四位成员。区分已连接与角色就绪，未取得稳定结果时保留原生行为。详见 [Runtime Mods API](RUNTIME-MODS-API.md) 的「查询当前联机任务的猎人」。合并 #76/#77 后宿主导出检查为 63 项（本 PR 的 `rm_native_quest_party_v1` + #77 的 `rm_native_style_query_v1`/`rm_native_style_filter_v1`），v17 表和原有 LDN 表布局不变。

## WASM 读取 LDN 虚拟端口与来源

`rm_net_ldn_open_bound` 和 `rm_net_ldn_recvfrom` 复用现有 LDN 句柄及所有权检查。旧导入保持兼容。用法见 [API M5-6](RUNTIME-MODS-API.md)。
Windows 的 `test-runtime-mod` 在 Lua 5.4 和 WAMR 下从 2177 项增至 2183 项，全部通过。关闭 WASM 后 1769 项通过。新增测试使用真实 WASM 模块和模拟 LDN 队列，覆盖动态端口、按来源回复、空包、空队列及错误输出区。跨设备传输未验证。

## 外部武器风格模块（RMS1）

[Windows 隔离任务记录](evidence/style-routing.md)覆盖两个同类 RMS1 模块共用猎人更新入口、原版对照、私有 LMT 绑定和原生拔刀。菜单、私有动画的实际播放、Android 与联机待验。

[三端入口](RUNTIME-MODS-API.md#外部武器风格模块-rms1)共用启动队列。`test-runtime-mod` 检查三端提交、复制和初始化回滚；`test-gu-content` 在默认 GU 镜像中检查同类两个外部控制器、无效镜像、重复 ID、帧更新与 HUD 调度。离线测试不代表实机菜单、输入、渲染或联机验收。以下历史轮次的数字不含该新增导出。

## Guest call raw 全帧调用层（2026-12-30）

[`rm.guest_call_raw`/`rm.call_point_raw`/`rm_native_guest_call_raw_v1`](RUNTIME-MODS-API.md#guest-call-raw)（P0）与 hook 调用帧扩展（P1）落地：任意栈参数（0..1,048,576 词；`call_arg` 索引 0..4099）、完整 256B VFP/SIMD 文件输入/输出、r0-r3/r12/fpscr 与 r1-r3 结果、`RM_GUEST_RAW_ORIGINAL` 绕过入口全部 hook（Forge/replay 语义）；三端入口 Lua `rm.guest_call_raw`/`rm.call_point_raw`/`call_*_vfp`/`call_result(call[,idx])`、WASM `rm_guest_call_raw`/`rm_call_point_raw`/`rm_call_*` 扩展、Native 可选导出 `rm_native_guest_call_raw_v1`（输入 304B/输出 288B）+ `rm_native_call_frame_v1`（72B）。导出 **63→65**；v17/992B 不变。验证：`make ci` rc0（`test-runtime-mod` LuaJIT+Lua54 各 **2550 checks/0 failures**、`test-native-abi` v17/992B + raw/call-frame 尺寸偏移断言、`rmod_check` 35、docs-links **102 文件 0 断链**、audio 57、settings-locale 2+6、mod-shaders、touch-buttons、layering/license）；`make leak-runtime-mod` **2550/0** 正常 / **2120/0** skip-WASM（valgrind **0 definitely lost / 0 errors**）；`test-gu-content` 通过（474 hooks / 447 originals）。证据 [`docs/evidence/2026-12-30-guest-call-raw.md`](evidence/2026-12-30-guest-call-raw.md)。**仅离线**：真实游戏、Windows/Android、WASM/native 实机未跑；限制见 API §M5-12 与证据。

## 当前状态快照（2026-12-31 03:40 校对；`master = 2284d82b`（PR #83/#84 + `test-sdk-helpers` 接线后；本次证据/文档提交为 `review/pr83-84` 分支头，待 Lead 推送；除 docs 外工作树干净）：run224 后 + PR #71–#75 + 加载器依赖分级/诊断切片 + 上游同步（13 提交 + Android/late-join + 最新 4 提交）+ PR #76–#84 已合入（含 #82 xianjue-fx、#83 monster-attack-trace、#84 precise-roll）；`1.0-preview` 已发布，其后合并尚未发布下一版；PR #56–#67 + 上游 #573 已合入；旧 `0.30.0-preview` 已清理；PR #41/#48 内置 port 与磁斩锤专用接口已清理；Forge 上限保留 fork **1024/1022/4096**）

- **当前 master 测试/CI（2026-12-31 03:40 校对，PR #82–#84 合并后；Linux maintainer 验证；内容注册扩容后 `test-runtime-mod` 为 2650）**：`make ci` = native-abi 守卫（v17/992B；含 `RmQuestPartyV1` 100B / `RmQuestMemberV1` 20B 断言）+ `test-layering` + `test-license-bundle` + `test-docs-links`（**110 文件 0 断链**；含路线图历史归档 + 注册表/加载器/风格路由/guest-call-raw/内容注册/兼容性报告/xianjue-fx/PR #83–#84 帮助头证据）+ SDK/rmod_check（**rmod_check 35 / rmod_list 18 / rmod_pack 7 / rmod_new 4 / rmod_audit 3**；15 示例 0/0，默认列表不变；examples 顶层 22 / 递归 23 个 `mod.ini`；两个新帮助头源目录缺 native 库属预期）+ `hit-settle-csv` 12 + `test-effects`（C++ 状态机 + 31 SDK pin tests）+ `test-xianjue-fx` + `test-sdk-helpers`（PR #83/#84 两个假宿主 C 测试 + 两个示例 `.so` 编译；已纳入 `make ci`/Linux CI）+ `test-runtime-mod` 双后端（LuaJIT + Lua54，各 **2650 checks / 0 failures**；含自动号段边界/释放 + 依赖分级/provides/环/诊断 + quest_party + 风格路由 + raw 全帧/调用帧 + 动态启动批次/实例数扩容 + 离线村庄 + 兼容性报告测试）+ `test-runtime-pcm` + `test-mod-shaders` + `test-touch-buttons` + `test-audio-pack` **57 checks** + `test-settings-locale`（2+6）；`tools/check_host_symbols.py` **67 项导出**（65 + `rm_native_town_query_v1`/`rm_native_town_request_v1`）；`test-gu-content` 通过（JIT=0/1、mixed、invalid、full；**478 hooks / 451 originals**；含 `gu_actor_style`、`motion_banks` 与 towns 校验）；`test-actions` 2,983,536 checks/0 failures；`test-settings-panel`/`test-settings`/`test-touch`(7011)/`test-touch-buttons`/`test-midjoin`(75)/`test-cheats` 通过；Windows 实机/CI 与真机结论以 PR 作者记录（run `52347365025`、#76 2450 checks、#77 2422 checks、#79/#80 作者记录）为准，本次 Linux 合并验证未跑 Windows/Android/OHOS/真实游戏。
- **内容注册上限扩容与游戏内可见边界（2026-12-30）**：`runtime_mod.c` 移除 `ninstances >= 65536` 人工拒绝并优化单调实例 ID 分配；启动期内容批次由固定 `char *batches[8]` 改为动态 `char **batches`，移除「默认 1 批 / controller_v1 后 8 批 / 每 mod 合计 1 MiB」限制（批次数与总量按需分配，仅受内存限制）；单批仍受 `RM_CONTENT_BATCH_MAX`（1 MiB）限制，因为 GU 适配器 `gu_content.c` 的固定 scratch 缓冲即此大小。`RmClaim.id`/`RmInstance.content_id`/物品 ID 当时仍为 `uint16`，ABI v17/992B 与存档/联机位宽不变（**2026-12-31 U28a 更新**：`RmClaim.id`/`RmInstance.content_id` 已为 u32，仅 8 个 catalog-only kind 的目录 ID 可 >0xffff；guest 绑定类与物品 guest ID 仍 u16；ABI/存档/联机位宽不变）。游戏内可见物品硬边界：自定义 `rItemData` ID 2991..65534（65535 为哨兵），56B/行，扩展表最大 65535 行（约 3.67 MB）；物品箱逻辑 10,000 槽/袋 32 槽、旁路存档每槽 2 MiB 为库存可见/持久化边界；`icon_slot` 128..255（128 槽）最窄。证据 `docs/evidence/2026-12-30-content-registration-limits.md`；合入 #79/#80 后 `test-runtime-mod` LuaJIT/Lua54 各 **2650/0**；未实机。
- **加载器依赖分级/诊断（2026-12-30）**：`[recommends]`/`[suggests]`/`[soft_conflicts]` 三档 advisory（不失败）+ `[mod] provides` 别名（用于依赖/冲突/建议/`[load_order] after|before`，精确 id 优先）；同一目标跨六段唯一；排序环报错列出参与者与边（required/optional/after/before/别名）；启动日志追加 `Runtime Mods summary`/`failed mod <id> (fix: ...)`/`skipped mods`/`advisory ...`，F1 新增 `rm.manage.diag.summary`/`rm.manage.diag.fail.<id>`/`rm.manage.diag.warn.<id>.<n>`（旧行/help 前缀保留）。`test-runtime-mod` **2419/0**（+166）；`rmod_check.py`/`rmod_list.py` 静态校验同步支持新段/provides/别名/分级 advisory/环（`test_rmod_check` 34、`test_rmod_list` 18，`mod.ini.example` 更新）。**未实施**：环境/入口拆离、联机 mod 握手、离线生成/热重载（阻塞点见 `docs/evidence/2026-12-30-loader-deps-diagnostics.md` §4）。**2026-12-31 V18 B1.1 更新**：生命周期阶段/就绪已落地（见顶部 V18 节）；环境/入口、联机握手、离线生成/热重载仍未实施。
- **上游同步（2026-12-30 第四批）**：`9706933b` 合并 upstream 13 提交（Forge 上限 256→512/注册回调后缀检测/菜单列出全部插件、Forge live mod reload #623/#624、HybridInput #609、Sheathe+run Valor #606 等）；冲突 15 文件，保留 fork **1024/1022/4096**（`MAX_PLUGINS=1022` 迁入 `forge.h`、`MAX_REGIONS=4096` 静态断言）；live reload 在 1022 插件模块表满/32MiB 重载区满时干净降级 `restart needed`；scoped companion 不热重载且其导入的全局插件不重载；`docs/STATUS.md` 追加同步节；`make -j`/`make ci`/`make leak-runtime-mod` 及 `test-actions` 等均通过；未在 Windows/Android/OHOS/真实游戏验证。
- **注册表上限评估（2026-12-30）**：按 guest 约束核对结论——`content_kind` 全部 `lo/hi` 不改（`weapon_piece`/`icon_slot`/`style_id`/`model_id`/`weapon_type` 已是 guest u16/u8 边界；`item/equipment/trait/monster/quest/map/recipe` 为 RM catalog-only，`content_id` 仅 `content_meta`，native 行用独立 `row.id`/`quest_id`）；16-bit 可扩容量落在 `mhgu` 自动分配段：`WEAPON_ID_RANGE 0x7f00..0x7fff → 0x7f00..0xfffe`（`0xffff` 仅显式；33,023 槽），`METADATA_AUTO_RANGE 0x7000..0x7fff → 0x7000..0xffff`（每 kind 36,864 槽；既有首号 0x7000/0x7f00 不变）；`icon_slot` 128..255 是 guest u8/128 槽硬上限，保留并写入 API；**32-bit ID 路径未实现**（catalog-only 可纯 host 扩 u32，但 guest ID 类受武器/防具/道具/风格/怪物/地图/图标 u16/u8 记录、存档与 WID2/TAG 网络字段限制；阻塞与前置条件见 `docs/evidence/2026-12-30-registry-limits.md`）。**2026-12-31 V18 B1.1 更新**：v18 表已落地但 `0x0003 content32`/`0x0004 icon16` 仍为 0/0 占位；按 issue #85 结论，U28a（8 个 catalog-only kind host 侧 u32、不动公共 ABI）作为独立 PR 并行/紧随（未含在 B1 PR）；U28b/U29 延后并按格式 v2 设计（WID3/存档 v3/WPN10 或独立导出）；见 `docs/RUNTIME-MODS-ABI-V18-RFC.md` §3/§6 与 API §11.7。证据：`docs/evidence/2026-12-30-registry-limits.md`；无头 `test_mhgu_range_limits` 新增 9 断言（自动段跨 0x8000、显式 0xffff、0x10000/icon 256/style 9 拒绝、释放后回 0x7f00/0x7000）；`test-runtime-mod` 2253/0。**2026-12-31 U28a 更新**：8 个 catalog-only kind 已扩 host 侧 u32（`0x100..0xffffffff`，`custom` `1..0xffffffff`），`RmClaim.id`/`RmInstance.content_id` 改 u32，`0x0006 content32.catalog`=1/1/0；`mhgu` 自动段仍 `0x7000..0xffff`（>0xffff 显式）；guest 绑定类仍 u16/u8 并拒绝 >0xffff；U28b/U29 未实现（`0x0003`/`0x0004` 仍 0/0）；见本页 U28a 节与 `docs/evidence/2026-12-31-u28a-content32.md`。
- **PR #78 合并（2026-12-30，slamacraft）**：按模组显示 LDN/UDP TX/RX 数据报、字节、队列积压/峰值、队列满丢弃、截断统计；F1 管理页新增「LDN 数据报」分区（仅统计后端且存在活跃 socket 时出现，旧后端保留共享端口提示）；锁内计数、快照后锁外渲染，诊断不取包/不发包；`MHGU_LOG_NET=1` 关闭前摘要（不含对端地址/内容）；不改 Lua/WASM/Native 接口与 v17/992B。合并 `f092f231`（PR 单 commit `b9a64a95`，13 files +159/−15；验证树与合并树逐字节一致；零冲突）；`make ci`/`test-settings-panel` 通过，`test-runtime-mod` **2550/0** 双后端（较 guest-call-raw 的 2538 +12）；真实 `vsock.c` 计数/close 日志路径靠 fake ops + 作者 Windows 双端实机（Linux 真链路未复测）；PR comment `#issuecomment-8215550135`。
- **PR #82 合并（2026-12-31，xixiyii；合并提交 `34caff4e`）**：`sdk/runtime-mod/examples/xianjue-fx/` 怪物贴身特效原生示例（C11；复用原生 v17 场景图集/提交与 V2 观察回调；可选 Windows Vulkan 深度描边 layer；`build.py` Zig 构建；C 测试/程序化图集；源码仅 Mulan PSL v2，无游戏资产/二进制）。**不改运行时/ABI/动作/默认渲染**，`catalog` 计数不变（67 exports/195 imports/193 lua）；`examples` 递归 21 个 `mod.ini`（顶层 20 + `xianjue-fx/examples/relink` 构建模板；`rmod_check` 默认 15 个列表不变；模板源目录直接 `rmod_check` 报 id mismatch+缺 DLL 属预期，构建产物在 `build/runtime_mods/`）。维护者 Linux 复核（clang，无 Zig）：`tests/test.c`、`tests/relink.c` 均 PASS；`tests/body.c` 为 Windows-only（`windows.h`）；未在 Linux 构建/实机。**后续接线**：新增 `make test-xianjue-fx`（core+Relink C 测试，`obj/xianjue-fx/`）并纳入 `make ci` 与 `.github/workflows/ci.yml`（Linux）；`tests/body.c`/Vulkan 层/Zig 构建仍 Windows-only；`make ci` 复跑 rc0（含 `test-xianjue-fx` 两行 PASS）。**同时发现并修复合并后回归**：`ee74edc1`（Android touch，XTH 0.2.9 归属）更新根 `THIRD_PARTY_NOTICES` 但漏同步 OHOS HAP rawfile 副本，导致 `test-license-bundle`/`make ci` 失败；已同步副本并单独提交 `90125369`；修复后 `make ci` rc0：`test-runtime-mod` 2650×2、`test-effects`（C++ + 31 SDK pin tests）、native-ABI v17/992B、rmod_check 15 示例 0/0、audio 57、hit-settle 12、settings-locale、mod-shaders、touch-buttons、layering、license-bundle、docs-links **109/0** 均通过。未验证：Windows `build.py`/两构建产物 `rmod_check`/实机（作者已验证；PR 自述 Zig 0.15.2 构建、0/0、Windows 实机普通+深度模式）、`tests/body.c`/`vulkan/layer.c`；GCC `-Werror` 下 `xjfx.c` 有 `-Wmisleading-indentation`（clang/Zig 通过，未改示例）。详见 `evidence/2026-12-31-pr82-xianjue-fx.md`。
- **PR #83/#84 合并（2026-12-31，xixiyii；合并提交 `dc557f11` / `46d7cb6c`；CI 接线 `2284d82b`）**：两个只读 C11 SDK 帮助头 + 最小示例，均**仅新增 5 个文件**（`sdk/runtime-mod/lib/<helper>.h` + `examples/<name>/{README.md,mod.ini,*.c}`），不改运行时/宿主 ABI/导出/游戏参数与 `mod_api.h`，无第三方代码/二进制/游戏数据，源码仅 Mulan PSL-2.0：
  - **#83 `monster_attack.h` + `examples/monster-attack-trace`**（+478/−0）：AFTER `0x27dc2c`（GU `7DC2C` 打开内嵌攻击通道）快照动作/行/槽位/物种/set/revision/通道/序列/组/威力/反应；BEFORE `0x378b00`（猎人命中处理入口）按订阅内 `id` 关联首次本地接触；校验本地猎人/区域/稀疏 10 槽 roster/owner/status/物种/set/revision/内嵌双通道/序列；受管 BEFORE/AFTER hooks，安装失败回滚；`unmatched` 计数；不跟踪弹道/几何重叠/HP 结算/预测/远程猎人。
  - **#84 `precise_roll.h` + `examples/precise-roll`**（+685/−0）：BEFORE `0x36b15c`（`16B15C` 命中结算前）读 GU 展开后的形状池（`manager+8240`，32B 行，`+10288` used）与猎人受击胶囊（`hunter+12896`），调 GU 原生球/胶囊/圆柱测试 `0x368198/0x367b5c/0x3683dc` 与已结算历史 `0x36ba4c`；只在 128B `guest_alloc` 私有 scratch（+48/+96）写入；`game.update` 计数 tick、`0x36b15c` 连续采样、`0x378b00` 入口取消；离开 1:6 且 `evade` 计时器到 0、清零 ≥1.95 scene-frame 后发布一次；每源样本数 + 并集 `covered`，上限 20 源；不依赖 #83。
  - **评审结论**：无 ABI/host/导出改动、无阻塞项。按 `runtime/gu/bindings/src/{combat/collision/{attack,shapes,mod}.rs,monster.rs,monster/context.rs,entity/roster.rs,hunter.rs}` 逐项核对固定地址/偏移与参数顺序（`0x7dc2c` 打开参数/返回值、`0x178b00` `(manager, hit, hunter, …)`、`status+2456+184*ch`、`actor+0x1428`、`+0xb5f0`、`status+0x1b6/0x5cc0`、`actor+0x73e0/0x73e1`、`hunter+0x2506/0x250a/0x2b40/0x3260`、`roster+28`、`0x2126764+104`、`0x16ba4c`/`0x168198`/`0x167b5c`/`0x1683dc` 加 `0x200000` base）；整数溢出/边界/指针生命周期/scratch 边界/失败回滚/hook 平衡已检查。非阻塞观察：#83 按「进入 `0x378b00`」语义包含 GU reaction 65 入口（GU 在写 pending record 前返回；README 已声明不能据此认定扣血/格挡/回避成功）；#84 用 `int16_t` 读 `hit+56` 威力（host/字段为 u16，≥0x8000 会因非正被过滤；仅可能漏报，不会误报）；#84 对 `count==0`/`used>64`/非有限值/采样缺口/重复 pass/≥20 源/≥128 接触/超 3.05 帧间隔一律取消观察（保守，宁可漏报）；两者均要求 `game_base()==0x200000` 且 `native_abi_min/max=17`（v13 回退宿主拒绝启动）。
  - **维护者 Linux 独立验证**：clang 23.1.7 `-std=c11 -O1 -Wall -Wextra -Werror`：`monster attack trace: OK`、`precise roll: OK`；`-O2`、`-fsanitize=address,undefined`、gcc 16.2.1 同样 PASS；`-O2 -shared -fPIC -Wall -Wextra -Werror` 构建 `trace.so`/`roll.so` 且 `nm -D` 见 `rmod_init`。两个新示例源目录直接 `rmod_check` 各 1 error：`missing native library 'trace.dll'` / `'roll.dll'`（id 与目录名一致、无 id mismatch；源目录非 drop-in 属预期；`rmod_check` 默认 15 示例列表不变，仍 0/0）。
  - **CI 接线**：新增 `make test-sdk-helpers`（`obj/sdk-helpers/`：两个假宿主 C 测试 + 两个示例 `.so` 编译），纳入 `make ci`（`test-xianjue-fx` 后）与 `.github/workflows/ci.yml`（Linux）；Windows workflow 未加未验证步骤。`examples` 顶层 **22** / 递归 **23** 个 `mod.ini`（新增 2 个顶层；`rmod_list --json` 顶层 22，problems 仅新增两处预期缺库；RM-Tools/`--self-test-authoring` 递归扫描会看到 23，两个源目录缺 DLL 属预期）；`sdk/runtime-mod/examples/README.md` 增两行。`make -j12` 与完整 `make ci` 复跑：`test-runtime-mod` 2650×2、`test-effects`、`test-xianjue-fx`、`test-sdk-helpers`、`rmod_check` 15 示例 0/0、native-ABI v17/992B、audio 57、hit-settle 12、docs-links **110/0**、layering/license/settings-locale/mod-shaders/touch-buttons 均通过（详见 `evidence/2026-12-31-pr83-pr84-monster-helpers.md`）。
  - **未验证/限制**：Linux 真实游戏未跑（两 PR 均无 Linux 实机；作者在 Windows Relink 1.0-preview 离线任务记录：#83 quest 605 5 登记/4 首次接触、quest 639 两怪 43/7、8 组同 tick 双通道、2 个非本体接触被排除；#84 8 次运行、49 次普通翻滚、12 次成功、8 次「先覆盖后无敌外重叠」被拒，双源同时回避仅确定性测试覆盖）；Windows `Zig 0.15.2` 构建、构建产物 `rmod_check 0/0` 与实机为作者验证；30/240fps 实机、联机/远程猎人、弹道作为成功源、特殊回避/延长计时、其他怪物种类未覆盖；`test-gu-content`/`make leak-runtime-mod`/`test-actions` 本次未重跑（两 PR 仅新增 SDK 示例文件，未改 GU/runtime；接线提交仅改 `Makefile`/`ci.yml`）。
- **PR #81 合并 + 后续（2026-12-30，CDD0321；合并提交 `3d47510f`，后续 `534f18be`）**
- **PR #79 合并（2026-12-30，Akumi-xu；合并提交 `bff1890a`）**：新增离线自定义村庄 `towns` 内容字段；按真实 mod ID + 本地键分配会话内槽位，GU 保留原版场景类/村庄号；按需路由私有 `rtown/<mod_id>/<key>/v.arc`、`a00.arc` 与可选 `npc.arc`，缺资源/非法参数/重复键拒绝；原版贝鲁纳与随从广场仍可用，场景切换才切换路由。新增可选 Native 导出 `rm_native_town_query_v1`/`rm_native_town_request_v1`（导出 65→**67**；v17/992B 不变）；离线与未接任务限制、原版移动优先由 GU 侧状态机检查。作者 Windows 实机覆盖贝鲁纳↔测试村庄↔随从广场、两模组同名 key、Yukumo Hall 混装、2–4 号模板/NPC 包与拒绝分支；Linux 合并后 `test-gu-content` **478 hooks / 451 originals**、`test-runtime-mod` 双后端 **2650/0**、`test-native-abi`/`check_host_symbols`/docs 通过；Android 仅编译示例，未实机。
- **PR #80 合并（2026-12-30，slamacraft；合并提交 `58e6476d`）**：F1 → 运行时模组新增「导出兼容性报告」，手动写入 `runtime_mods/compatibility.json`（schema 1，`rm.manage:export-compat`）；记录实际加载顺序、失败/禁用模块、活动 hook/insn/patch、风格过滤 scope、SDK 预留与结构化冲突；主程序/SDK 地址按相对偏移输出；内置 GU 通过私有 `gu:registration` 服务记录成功批次的类型/ID/动作库名，失败批次撤销记录；`MHGU_RM_HOOK_STATS=1` 的计数仅在开启时导出；无自动上传，过滤路径/存档/配置/补丁字节/原始日志等敏感项。与 #79 的私有服务表冲突按 `gu:quest_class` → `gu:town_key` → `gu:registration` 顺序保留两者并重建 GU；`test-runtime-mod` 双后端 **2650/0**，`test-gu-content`、`test-native-abi`、设置面板/本地化、宿主符号与文档链接通过；Windows 实机与 Android ARM64 编译由 PR 作者记录，未在本次 Linux/maintainer 合并后重跑真机。
- **Guest call raw 全帧调用层（2026-12-30，task-63；PR #78 前计数 2538）**：新增可选导出 `rm_native_guest_call_raw_v1`（`runtime/mod_native_guest_raw.h`；`RmGuestCallRawV1` 304B / `RmGuestResultRawV1` 288B；`r[4]`+任意 `stack_words`（0..1048576）+`v[64]` 256B VFP/SIMD；flags bit0 `RM_GUEST_RAW_ORIGINAL` 经 `fnhook_call_original` 绕过全部入口 hook；SP 16B 对齐、小栈用调用方 32KiB 区域/大栈用 guest arena 32KiB headroom 并恢复/释放；输出 r0-r3/r12/fpscr/v[64]；全部错误经 `last_error`）与 `rm_native_call_frame_v1`（72B getter；`call_arg` 索引 0..4099、r1-r3 result、VFP 词 0..63 阶段读写）；Lua `rm.guest_call_raw(addr, frame[, opts])`/`rm.call_point_raw(name, frame[, opts])`（`frame={r,stack,v,f,d,original}`；返回 `{r,r12,fpscr,v}`；`call_point_raw` 默认 original=true）、`rm.call_result(call[, idx])`/`rm.call_set_result(call,value[,idx])`、`rm.call_arg_vfp`/`call_set_arg_vfp`/`call_result_vfp`/`call_set_result_vfp`；WASM `rm_guest_call_raw`/`rm_call_point_raw`（r/stack/v/out 全部 WASM 内存边界校验，`wasm_buffer` 不污染实例）与 `rm_call_result_r`/`rm_call_set_result_r`/`rm_call_*_vfp`；`rmod_wasm.h`/`rmod_check.py` KNOWN_API/`mod_api.h`/`check_host_symbols.py`（导出 63→65）同步；`RmCall` 内部 `result_r[3]`/`track[12]`/`xtrack[64]`、冲突跟踪 r0-r3+栈词 4..71+result r0-r3。无头：`test-runtime-mod` **2550/0** 双后端、native/WASM fixture、`test_native_abi` 断言；`make ci` rc0、`make leak-runtime-mod` **2550/0** 正常 / **2120/0** skip-WASM（valgrind 0/0）；真实游戏/Windows/Android 未实机（限制见 API M5-12 与 `docs/evidence/2026-12-30-guest-call-raw.md`）。
- **PR #76/#77 合并（2026-12-30，maintainer 验证）**：#76（slamacraft）新增只读联机任务队员快照 Lua `rm.quest_party()`、WASM `rm_quest_party_v1`、Native 可选导出 `rm_native_quest_party_v1`（100B `RmQuestPartyV1`，本机席位/连接与就绪掩码/四席成员；游戏线程、身份与连接三重复查，失败不改输出；v17/LDN 表不变）；#77（Akumi-xu）新增按猎人风格路由共享 Hook（Lua `rm.style_query`/`rm.style_filter`、WASM `rm_style_query_v1`/`rm_style_filter_v1`、Native `rm_native_style_query_v1`/`rm_native_style_filter_v1`；`BEFORE`/`AROUND`/`AFTER` 初始化期绑定，REPLACE 不适用，内容注册失败不激活，查询重入返回 0，按入口寄存器缓存/沿用入口选择）与 RMS1 私有动作库（清单可选 `motion_banks` 1..8 条 `player\mot\` 路径 + `RmStyleApiV1.motion` 表尾扩展；旧宿主拒绝未知字段，旧模块忽略扩展；`RmStyleModuleV1` 仍 44B）。合并仅冲突 `docs/RUNTIME-MODS-API.md` 3 处导出计数（#76 写 61、#77 写 62 → 合并后 **63**）；已统一 API/STATUS 计数并核对 `tools/check_host_symbols.py`=63。Linux 验证：`make ci` rc0（`test-runtime-mod` 双后端各 2467/0、rmod_check 35、docs-links 101/0、native-abi v17/992B、layering/license OK）、`make test-gu-content` rc0（474 hooks/447 originals；JIT=0/1/mixed/invalid/full）；原 #76/#77 Windows 真机/隔离任务记录见各自 PR 与本页「联机任务队员快照」「外部武器风格模块（RMS1）」及 `docs/evidence/style-routing.md`；未在本次合并后重跑 Windows/真机/Android/联机。
- **2026-12-30 增量**：PR #71–#75 已合入（WASM LDN 端点、GU 零狩技槽提醒、hook 流量统计、LDN UDP 端口重叠诊断、LDN 状态/虚拟地址/延迟补偿开关；`rm_native_net_ldn_status_v1` 使导出 59→60）；上游再同步 3 提交（`834b001e`/`1839fbc6`/`f60c7d69`，道具栏滚轮/旧合并归档清理）+ `2b59a10b`（装备箱指针/道具箱网格），当前 `master` 含 `827ed104`/`5e455a82` 合并与 `a4184f54`/`a9330ee5`（mhgu-mods 署名/HAP 许可）；`RUNTIME-MODS-ROADMAP.md` 与 `RUNTIME-MODS-API.md` 已按本快照重写/校对（旧 P2/P5 计划正文归档到 `archive/RUNTIME-MODS-ROADMAP-HISTORY.md`）；详见 `docs/evidence/2026-12-30-m4-batch-style-coexist-prs.md`、`2026-12-30-sdk-attribution-sync.md`。
- **内置字体与模组 UI 字体（run187）**：宿主 UI 字体内置 `JetBrainsMapleMono-Regular.ttf` + `mhguxx-relink-cjk.otf` + `NotoEmoji-Regular.ttf`（单色 emoji；ImGui 保持 16 位 `ImWchar`/Forge ABI，`ImTextCharFromUtf8` 将 U+1F000..U+1FAFF 映射 BMP PUA + `tools/remap_emoji_font.py` 给字体加 PUA 别名）；RM 模组可加载自带/内置字体画 `rm.ui_*` 面板/整页/HUD：Lua `rm.ui_font`/`ui_font_raw`/`ui_font_use`，native 可选 `rm_native_ui_font_v1`，WASM `rm_ui_font*`；示例 `examples/ui-font`。
- **宿主 `rm.*` API**：函数入口/命名点钩子、事件、`guest_call/scan/alloc/exec`、代码/数据补丁、F1 设置/面板/HUD/整页、
  输入/键位/鼠标/触控、TCP/UDP、ROMFS/存档/数据、共享状态、内容目录/全局实例、音频 manifest、UI；三后端 LuaJIT/Lua54/WASM
  （WAMR Fast-JIT/AOT/interp）与 native v17 能力对齐；`MHGU_CONTROL`/`MHGU_INPUT` 注入的 Pad 按键并入 RM input snapshot（run148）。
- **注册层 `mhgu.*`**：`weapon/style/setting/hud/audio/item/equipment/trait/effect/monster/quest/map/recipe` + `finalize`；
  宿主内容 ID 占号/元数据/目录字段校验（`rm.content_claim/alloc/meta/get/list`；weapon_piece 0x100–0xffff、icon_slot 128–255、
  style_id 10–65535、model_id、weapon_type 16–65535；**2026-12-31 U28a**：catalog-only item/equipment/trait/monster/quest/map/recipe 0x100–0xffffffff、custom 1–0xffffffff）；`obtain.box` → `data/obtain.json` → `save_custom_weapon.py` → 读档加载（run107/108）；
  全局实例 `rm.instance_*` + `mhgu.give` + native `rm_native_instance_v1`（`obtain.box` 自动建默认实例并写入 obtain.json）。
- **P2.2 风格/动作**：`style_id` 全局数字 ID；`on_damage`/`on_settle`（`game.hit.damage`/`game.hit.settle`）；`art_slots` 经 GU
  `art_capacity`（0x4778AC）覆写、`art_slots=0` 经 `art_ready`（0x4A26C8）禁用、非空 `arts` 数字列表经 `art_compatible`（0x477848）
  过滤；`commands`（run148 实机：两次 `X 6` 各触发一次）；真实怪物结算 run122（on_damage 11→5、HP 2204→2199）、run130
  （HP 2204→2201、loss=3）与猎人自身挥砍 run137（`[plcoll] hit`、on_damage 39→19、dummy damage 19）；**run153**（SUMMON+KEEPHP，无 DUMMY）
验证猎人挥砍真实 HP：on_damage raw=95→47 → HP 2196→2149 loss=47、raw=72→36 → HP 2086→2050 loss=36（keephp 一致）。
- **武器/图标/模型/音频**：武器表/自定义 stats/等级（`weapon_equip{level=...}`）、名称覆盖、独立模型替换与 M5 模型 draw/骨骼 hooks；
  可见图标覆盖 详情/大预览/右侧列表/队伍/通用 `0x76ea38` 行/**公会卡 0x7A41A0（run139/140，详情/列表回归 run141）**；
  `tools/audio_pack.py`（manifest/WAV 校验/ARC 校验/source-ARC+MCA 构建/确定性 overlay zip）+ `tools/arc_archive.py`（MIT 归因）；
  内置 DSP ADPCM 编解码 `tools/mhgu_adpcm.py` + `audio_pack --encode-wav`（完整 WAV→MCA→ARC；真实 15.arc 00/05rev 解码→编码→解码
  SNR 40.3/34.4 dB，17 条目/preserve/确定性全部 PASS）；真实 15.arc 校验（`docs/evidence/p2/audio-pack-real15-report.txt`）与重建 ARC 的
  ROMFS overlay 游戏内冒烟（run151）；**run152 读回**：`rm.romfs_read(.../15.arc)` 返回 `--encode-wav` 重建 ARC 的 len=275504/head/hash4k
  （原版 275777），证明游戏 RomFS 覆盖层确实提供重建 ARC。
- **文档**：RM 文档已合并为 `RUNTIME-MODS-API.md`（唯一 API/规范权威）+ `RUNTIME-MODS-GUIDE.md`（教程）+
  `RUNTIME-MODS-ROADMAP.md`（P2/P5）+ `RUNTIME-MODS-STATUS.md`（本文件）+ `RUNTIME-MODS-NATIVE-ABI-POLICY.md`；
  旧版 RM 文档/阶段报告归档在 `docs/archive/`；README 主介绍/多语言已加入 Runtime Mods（RM API）小节。
- **外部/历史**：PR #14（panel focus + scoped Forge companions）、PR #15（OHOS 功耗优化，`74bd3d6`）、PR #16（Android native
  应用内部暂存加载，`4f002c6`）已合并；PR #4–#13 已合并；上游 0.24.0/0.24.1 已同步；外部模组（Eden/Anime Toon）不打包/不内置。
- **Relink 内置注册后端**（[API §5.3.8](RUNTIME-MODS-API.md)）：Lua、Native、WASM 各自提交同一协议；高编号武器交易、私有图标、
  独立武器类别、道具、防具、护石和预设、物种与奖励、任务、地图、资源预载、风格和狩技无需 Forge 或 SDK NRO。
- **三端控制器与内容服务**：[大型怪物](RUNTIME-MODS-MONSTERS.md)支持逐帧选招、异常规则、动态采集与站立平台。Lua、WASM、Native 可共享内容目录和实例，分别提交 PCM 音效、场景特效和私有图集。离线单人可按 A 拾取和放下场景物件。
- **旧 SDK 共存**：可保留 `mhgu-sdk.nro` 及其内容插件。混用时旧 ABI 与新版注册共用表，须避让 ID。仅在当前槽没有新版扩展档时只读加载旧档；不合并、不回写旧档，切换前备份整个存档目录。
- **自定义招式与新狩技**：三端可声明 `moves`、`motion_banks`、`hunter_arts`。支持拔刀地面按键起手、原版槽替换、私有动画库、多段攻击、按键派生、自动接续与狩技取消。自定义狩技选装独立存档，三个槽分别计量、显示和消耗；另支持空中连段、单次命中弹道和 SP 模板。默认离线，`sync` 可选匹配版本的远端动作回放，不重复结算。
- **工房与动作增量**（参考 `mhgu-mods` 至 `0f76432`）：三端共用 `smithy` 分组、14 种质变、按武器实例绑定的 ZR 战灰。支持缩孔退珠、详情翻页、耗耐、转向、坡地直立和可选 HTS 挥击补判。修复整理后新增原版装备挤走扩展武器的问题。
- **本地验证**：Windows 测试宿主 LuaJIT 和 Lua 5.4 各 1222 checks / 0 failures（含 DLL、WAMR）。Relink 解释器和 JIT 已用模拟游戏环境测试启动、拒绝与回滚；
  正式镜像独立模式 362 个钩子、337 个原函数入口；混用 374 个钩子、349 个原函数入口、75 个旧 ABI 服务。模拟钩子表满后回滚到 0 个钩子。
  三端分别通过 GU 1.4.0 独立与混用回放，含旧 JSON、双向 ID 冲突、真实 `frontier_maps.nro` 回调与新版地图共存。三端怪物批次还在同一次回放中注册，使用模拟实例、宿主决策和采集池验证平台边界、采集点移动与耗尽、按 A 搬运、受伤中断及退场清理。
  回放用合成 LMT/HDP/HTS 和部分模拟服务，执行 GU 动作、碰撞、蓄力和装备详情逻辑；覆盖两套质变倍率、工房退珠、V2/V3 往返、跨页整理及两轮读档。宿主导出检查清单 42 项（PR #40 后 44 项），v17/v13 表布局不变。`test-audio-pack` 57 checks 及 MCA/DSP 混音、Opus 编解码两项测试通过。
- **仍需实机**：怪物行为、交互与音画效果、狩技/换装/工房菜单、战灰操作、贴身挥击、狩技条和实际怪物扣血、交易和图标逐屏显示与恢复、存档往返、真实任务和场景、新编码 Opus 与游戏内 15.arc 语音。
  run171/172 仅验证已有格式 BGM 覆盖。动作/模型/AI 等资源由作者提供，联机收发仅做本地包回放；Windows/Android/OHOS 由项目方或贡献者验收。

## P1–P4 状态校正（2026-12-25；替代历史审计表）

> 2026-12-24 的旧审计把若干已完成项打了 ⚠️/未完成（原生菜单名称/图标、独立模型/数值表、真实 save 读档装备入任务、P1 #15/#16 等）；
> 按当前代码与证据校正如下。旧表见 `archive/RUNTIME-MODS-STATUS-HISTORY.md`。

| Phase | 状态 | 说明 / 剩余 |
|---|---|---|
| P1 | ✅* | 全部验收项已闭环或明确外部/决策：钩子/事件/客机内存/补丁/UI/HUD/整页/输入/键位/网络/ROMFS/存档/数据/崩溃归属/基准；#15 移动端：Android 构建+APK（Lua54/LuaJIT+WASM/native）与原生模组真机加载（PR #16，贡献者设备验证）；OHOS 构建/真机记录见 `PORT-OHOS-MIGRATION.md`；#16 Windows：`windows-runtime` CI 构建通过（Lua5.4+WASM、LuaJIT+WASM）；Windows/OHOS 实机运行仍由项目方（外部）。#17 信任模型（无签名/权限门槛）。 |
| P2 | ✅* | WASM（Fast-JIT/AOT/interp）、指令级钩子、UI 控件/纹理/自绘/HUD/整页、动态上限、性能与三后端对等；实机项见证据。 |
| P3 | ✅* | 工具链（rmod_new/pack/audit/check）、教程/作者文档/审核、CI/valgrind/长跑、冲突合并、动态向量；`rmod_check` 0/0。 |
| P4 | ✅* | **三后端对齐并完成实机闭环**：资源覆盖+三后端枚举、C content 库（native/WASM）、存档事务（三后端 `save_tx_*`）、输入/键位/网络/摇杆触摸/HUD/整页、RomFS/save/data；武器深水区：lookup direct/slot/auto、真实 save 副本读档→装备→进任务（run107/108）、自定义名称/数值表/等级/独立模型/可见图标（含公会卡 run139/140）、`on_hit`/`on_damage`/`on_settle` 真实结算（run122/130/137）、commands（run148）；Windows CI 构建、Android native 真机加载（PR #16）。**剩余外部/边界**：OHOS native 按政策禁用（Lua/WASM）；Windows/Android/OHOS 运行时实机由项目方/贡献者验证；原生商店/工房/强化/派生 UI 与真实内容表注入属于 P2/P5 后续（见路线图），不再算 P4 未完成。 |

## P2 目标轮 1/256：全局内容元数据注册表（P2.1 第一步）

- 宿主 `RmClaim` 增加 JSON 元数据：`rm_host_content_meta_set/get/count/at` + Lua `rm.content_meta/ content_meta_get/content_list`；
  ID 必须由本模组 claim，元数据 ≤8192B，模组回滚/卸载/shutdown 自动释放。
- `mhgu.finalize()` 为每个武器写 `weapon_piece` 元数据（id/name/piece_id/kind/base_id/icon_slot/style/obtain_box/box_level），
  其他模组可在自己的 Lua 状态用 `rm.content_list("weapon_piece")`/`content_meta_get` 枚举/读取（跨模组注册表基础）。
- 无头测试 `test_mhgu_content_meta`：`registry-id-a` + `registry-meta-reader` 跨模组读取 `ok n=1 owner=registry-id-a` +
  `"piece_id":32576`，卸载后 reader 单独 `bad n=0 owner=nil meta=nil`；`make ci` **749 checks** 双后端、valgrind **669/0**。
- 同步更新 `RUNTIME-MODS-API.md` §5.3.3、`RUNTIME-MODS-API.md`、`RUNTIME-MODS-ROADMAP.md`（P2.1 进行中）、`docs/README.md` 快照。
- P2 调研记录：快速验证了任务内暂停菜单（页 1 道具袋/调和/任务确认/随从/猎人笔记/暂停；页 2 能力值/装备详情/动作/选项/放弃任务）与
  营地 `A` 交互（未打开道具箱）——装备箱/商店/工房 UI 不在当前快速任务流程的暂停菜单里，后续需主线/集会所存档或 native 行 hook 定位；
  当前剩余图标行与交易 UI 原型仍待 P2 后续轮次。

## P2 目标轮 1/256：风格全局数字 ID + `style_id` 元数据；据点加载路线

- `mhgu.style` 支持 `style_id=10..65535`（显式占号/自动分配，与 `weapon_piece` 共用宿主 `RmClaim`）；`finalize()` 写 `style_id`
  元数据（`id/name/style_id/base/art_slots/arts/kinds/custom`），与 P2.1 `content_meta` 通道共用；解锁跨模组/后续 native 风格引擎解析。
- 测试：`registry-test` 通知新增 `sid=10`；`registry-meta-reader` 验证 `style_id` 列表与 `{"id":"regtest:valor","name":"Valor Test",
  "style_id":10,"base":5,"art_slots":3,"arts":[],"kinds":[7],"custom":false}`；`make ci` **749 checks** 双后端、valgrind **669/0**。
- 实机路线：确认 `MHGU_QUICKHUNT=town`（停据点）/`MHGU_QUICKHUNT_TOWN=<n>` 与标题自动 A 流程；无 quickhunt 时手工 `A`×5 可依次
  跳过片头→标题→角色选择→确认→进入据点（run114/115，`context: town`，自定义太刀 0x7f31 在据点显示/风格激活）；证据
  `docs/evidence/p2/run115-hub-save-loaded.png`。据点暂停菜单页 1=道具袋/调和/任务确认/随从/好友/对话，页 2 同任务内（能力值/装备详情/动作/选项）。
  商店/工房/装备箱/公会卡仍需据点设施交互或 native 行 hook；后续用 `QUICKHUNT=town`/`QUICKHUNT_TOWN` 继续。

## P2 目标轮 2/256：结算回调 `on_damage`/`on_settle`（P2.2）；据点→Bherna 路线

- `mhgu.style` 新增 `on_damage(ctx, call)`（`game.hit.damage` BEFORE；`rm.call_arg(call,2)` 读原始伤害，`call_set_arg(call,2,n)`
  改写）与 `on_settle(ctx, call)`（`game.hit.settle` AFTER；`rm.hit_context()` 读 hp_before/after/loss）；仅激活风格生效。
- 无头 `test_mhgu_on_damage_settle`：原始伤害 100 → on_damage 改 50 → `game.hit.damage` 累计 50 → `game.hit.settle`
  HP 100→50、on_settle 标记=1、0 错误；`make ci` **749 checks** 双后端、valgrind **669/0**。
- 实机探针 `scripts/real/mods/onhit-real`（存档副本 0x7f31 + 任务 404 + `MHGU_DUMMY=1` + `MHGU_DUMMY_FACE=1` +
  `MHGU_START_AREA=1`）：run119 到达任务、dummy `holding 0c18b9a0`、风格激活；但画面停在营地式区域、X 键 5 次未触发命中日志
  （`[dummy] hit` 未出现），**真实怪物上的 on_damage/on_settle 结算尚未实机确认**；待下轮调整站位/按键或等训练场/任务实测。
- 实机导航（P2 UI 铺路）：`MHGU_QUICKHUNT=town` 停在据点；X 打开村庄移动菜单（Kokoto/Soaratorium/Hunters Pub/Pokke/Bherna/Hub/Hire/Yukumo），
  DOWN+LEFT+A+A → Bherna（`[discord] town 1`）；据点/村庄暂停菜单页 1=道具袋/调和/任务确认/随从/好友/对话（无装备箱/商店/工房入口，
  需设施 NPC/箱子交互或行 hook）；Y=猎人搜索；证据 `docs/evidence/p2/run116-travel-menu.png`、`run118-bherna-village.png`。

## P2 目标轮 3/256：`art_slots` 实际应用（GU `art_capacity` hook）+ 训练场/村庄实机试探

- `mhgu` 在存在带 `art_slots` 的风格时注册 `rm.hook(0x4778AC, rm.AFTER)`（GU `art_capacity(manager, style)`；super-wzk 偏移
  `0x2778AC` + 文本基址 `0x200000`）：激活风格且 `art_slots~=nil` 时 `call_set_result(math.floor(art_slots))`；未激活/未设时
  保留原值。`art_slots` 不再只是元数据（`arts` 列表/狩技表/风格列表仍待 native）。
- 无头 `test_mhgu_art_capacity`：未激活返回原值 `0xABCD`（dispatch stub）→ `hit_call` 触发装备/风格激活 → 返回 2（`art_slots=2`，
  0 错误）→ 卸载后不再覆写；`make ci` **749 checks** 双后端、valgrind **669/0**。
- 实机试探：run120（任务 404 + `START_AREA=4` + `MHGU_DUMMY=1/FACE/FIXED`）到达真实林区（area 4），dummy
  `fixed at 0.0 0.0 240.0, hunter at 0.0 0.0 0.0`、`holding 0c2d0060`，但 X/A 按键 5+ 次仍无 `[dummy] hit` 日志、画面无怪物 →
  **训练场命中与真实 on_damage/on_settle 仍未实机确认**（可能站位/朝向或按键布局原因，待下轮用 dummy 控制命令/其它键位排查）。
- 实机导航：run121 从据点 X→Bherna，`STICK_UP 45` 可向前走向铁匠铺（角色位置变化），仍未能打开道具箱/商店/工房；后续可继续
  走位/交互或直接做 native 行 hook。

## P2 目标轮 4/256：真实怪物上 `on_damage`/`on_hit` 实机验证；on_settle 探针修正

- 实机方法：`MHGU_QUICKHUNT=404 MHGU_START_AREA=4 MHGU_SUMMON=240 MHGU_SUMMON_KEEPHP=1 MHGU_PLCOLL=1` + 存档副本 `save-grant`
  + `scripts/real/mods/onhit-real`（注册 0x7f31、风格 base valor、on_damage 减半、on_hit/on_settle 日志）。
- **run122 成功命中**：`[rm:onhit-real] on_damage raw=11 -> 5 part=3 kind=1` → `on_hit result=0` → `on_settle` 触发；
  `[dummy] keephp: HP 2204/2204` → `HP 2199/2204`（实际扣 5）→ **证明 on_damage 的 `call_set_arg(call,2,n)` 改写了真实伤害结算**，
  且 on_hit/on_settle 在真实怪物命中链路触发；证据 `docs/evidence/p2/run122-ondamage-real.txt`。
- 发现：`rm.hit_context(call)` 需要传 call 句柄；run122 探针写成无参 `rm.hit_context()` → on_settle 的 hp_before/after/loss 为 nil；
  已修正探针并在 run123/124 复测，但这两次 X 挥砍未命中（summon 后站位/时序随机），真实 on_settle 的 HP 上下文待下次命中复测；
  无头 `test_mhgu_on_damage_settle` 已验证 100→50、HP 100→50、on_settle 触发。
- 计数不变：**749 checks / 579 leak**；实机证据入库 `docs/evidence/p2/run122-ondamage-real.txt`。

## P2 目标轮 5/256：P2.3 内容目录 ID/元数据（item/equipment/trait/monster/quest/map/recipe）

- 宿主 `content_kind` 新增 7 个内容命名空间：`item`、`equipment`、`trait`/`effect`、`monster`、`quest`、`map`、`recipe`
  （各 0x100..0xffff；与 weapon_piece/style_id 等共用 `RmClaim`/`content_meta`）。
- `mhgu.item()/equipment()/effect()/trait()/monster()/quest()/map()/recipe()` 新增 `content_id`（显式占号或自动从 0x7000 起按 kind 分配）
  并写 `content_meta`（id/name/kind/content_id；recipe 附 recipe_kind/item/price，equipment/item 附 base_id）；跨模组可 `content_list`。
- 无头 `test_mhgu_metadata_content_ids`：`registry-extras` + `registry-extras-reader` 验证 7 类 ID/meta（item 0x7010、
  equipment/trait/monster/quest/map 0x7000、recipe 0x7011 及 `recipe_kind:"shop"`/`price:120`）；`registry-extras-dup` 同 item 0x7010
  冲突报错 `content id item 0x7010 already claimed by mod registry-extras`，卸载后单独加载成功；`make ci` **749 checks** 双后端、
  valgrind **669/0**。
- 本轮 on_settle 实机复测（run125，SUMMON=240 + 6 次 X）未再命中，真实 on_settle 的 HP 上下文仍待下次命中；无头 100→50 已过。

## P2 目标轮 6/256：P2.4 音频/语音资源管线（manifest + WAV 校验 + 确定性 overlay zip）

- `mhgu.audio` 在 `finalize()` 写 `<runtime_mods>/<mod>/data/audio.json`（id/name/target_arc/mod_folder/slots/preserve/
  preserve_patterns/audio_spec/gain_authority/target_peak_ceiling_dbfs）；修正 `mod_folder` JSON 转义问题（不再把引号替换成 `_`）。
- 新增 `tools/audio_pack.py`：读 `data/audio.json`；`--wav-dir` 逐槽校验 48kHz/单声道/16-bit PCM/峰值≤-1.0 dBFS/非空；
  `--arc` 接收外部工具预构建的目标 ARC；`--out-dir` 生成确定性 zip（固定 2020-01-01 时间戳/0o600/跨平台，条目
  `<mod_folder>/romfs/<target_arc>`）+ `_build_info/build_report.json`（arc/zip sha256、逐槽 WAV 信息、errors/warnings）；
  无 `--arc` 时可作纯 manifest/WAV 校验器；不做 MCA/ADPCM 编码或 ARC 重打包。
- 测试：`tests/test_audio_pack.py` **20 checks**（合法构建/确定性字节一致/zip 内容=ARC/报告、采样率/峰值/缺 WAV、重复 target/
  preserve 重叠/`..`/多级 mod_folder/非正 gain、manifest-only、缺 arc、CLI）；新增 `make test-audio-pack` 并加入 `make ci` 与 CI
  workflow；无头 `test_mhgu_registry` 断言 `data/audio.json` 含 target_arc/槽 target/preserve_patterns（`make ci` 现 **749 checks**
  双后端 + audio-pack 20；`make -j8` 通过；valgrind **669/0**）。

## P2 目标轮 7/256：P2.1/P2.3 交易/获取目录（obtain 摘要 + recipe 元数据）

- `weapon.obtain` 结构校验：`box`/`shop{price,rank,stock}`/`forge{materials,price}`/`upgrade`/`derive`/`notes`；`weapon_piece` meta 新增
  `"obtain":{...}` 摘要（box/shop/forge/upgrade/derive），交易/UI/其他模组可经 `rm.content_list("weapon_piece")` 读取。
- `mhgu.recipe` 校验/元数据：`kind=shop|forge|upgrade|derive`，可选 `content_id`（全局 recipe ID）、`target`、`item`、`price`（≥0）、
  `materials={{item,qty}}`；写 `recipe` meta（含 recipe_kind/target/item/price/materials），跨模组可读。
- 无头 `test_mhgu_trade_catalog`：`registry-trade`（weapon 0x7f60 + recipe 0x7020/0x7021）+ `registry-trade-reader` 验证
  weapon meta 的 obtain 摘要与 recipe 的 target/materials/price（含数字 item id 28673）→ `ok w=true f=true s=true`；
  `registry-trade-bad`（shop.price=-1）报 `obtain.shop.price must be >= 0`；`make ci` **749 checks** 双后端 + audio-pack 20、
  valgrind **669/0**；`make -j8` 通过。
- 边界：交易/获取仍为目录/元数据层；商店/工房/强化/派生真实 UI 行与购买/生产执行待 native 行 hook（P2.1 后续）；`obtain.box`
  维持既有 manifest→save 工具→读档闭环（run107/108）。

## P2 目标轮 8/256：P2.4 ARC 结构校验（audio_pack 二期）

- `tools/audio_pack.py` 新增只读 ARC 校验：解析 MHGU ARC 头/条目表（`ARC\0` + 版本/条目数 + 80B 条目；布局遵循
  MHGUWorkshop ArcTool.py，MIT，(c) 2026 Daze，`tools/licenses/ArcTool-LICENSE.txt`，仅只读解析）、校验条目范围与 zlib 完整性；
  `--arc` 时要求每个 slot target 在 ARC 中存在、显式 preserve 存在、每个 preserve_pattern 至少匹配一条；报告 `arc.version/entries/matched`。
- 测试 `tests/test_audio_pack.py` 扩到 **26 checks**：合成 ARC（含压缩条目）合法构建/确定性/匹配；slot 缺失、preserve 缺失、
  pattern 无匹配、坏 magic 等错误；`make test-audio-pack` 通过；无头计数/valgrind 不变（676/596）。
- 边界不变：不编码 MCA/ADPCM、不重打包 ARC；真实 `15.arc`/录音仍由用户自备、外部 Voice Tools/编码器生成。

## P2 目标轮 9/256：P2.1 native 全局内容目录查询导出 `rm_native_content_query_v1`

- 新增独立导出 `rm_native_content_query_v1`（`runtime/mod_native_content.h`，version 1 `RmNativeContentQueryV1 { size, version,
  meta_get, meta_count, meta_at }`）：native 模组经 dlsym/GetProcAddress 只读查询全局 `RmClaim` 元数据目录（weapon_piece/style_id/
  item/equipment/trait/monster/quest/map/recipe）；字符串 NUL 截断安全；无需 `RmHostApi`；不改变 v17 API 表。
- 导出守卫 `tools/check_host_symbols.py` 26→**27 项**（Windows CI 构建后校验）。
- 测试：新增 native fixture `tests/native_content_mod.c`（dlsym 查询 Lua 注册的 `nativemeta:blade` 0x7f70：count=1、meta_at id/owner/json、
  meta_get 成功、缺失/未知 kind/越界=0、小缓冲截断 NUL 安全）→ notify `native-content/ok`；`tests/test_runtime_mod.c::test_native_content_query`
  断言 loaded=2/failed=0、notify ok、0 错误；`make ci` **749 checks** 双后端 + audio-pack 26、valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-NATIVE-ABI-POLICY.md` 独立导出章节、`RUNTIME-MODS-API.md` §5.3.6、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（679/599、27 导出）。

## P2 目标轮 10/256：P2.1 native 内容 ID 写路径（claim + meta_set 独立导出）

- `runtime/mod_native_content.h` 扩展：`RmNativeContentClaimV1 { size, version, kind, id(0=自动), json, out_id }` +
  `rm_native_content_claim_v1(api, spec)` / `rm_native_content_meta_set_v1(api, kind, id, json)`；native 模组可占号/自动分配/写全局
  内容 metadata，与 Lua `RmClaim` 共用冲突/释放逻辑（metadata 设置失败回滚刚占号）；导出守卫 27→**29 项**。
- 修复内部 `rm_host_content_claim_auto` 对 `rm_host_content_claim` 返回值（1=成功）的判断（此前把成功当失败）。
- 测试：`tests/native_content_mod.c` 扩为只读查询 + 写路径：显式 claim 0x7f71 + metadata、trait 自动分配（0x100..0xffff）、重复占号被拒、
  `meta_set` 更新后读回（weapon_piece 计数=2、owner=native-content、`"updated":true`、trait 计数=1）；`test_native_content_query`
  卸载 native 后启动 `registry-native-free`，Lua 重新占 0x7f71 成功（释放验证）；`make ci` **749 checks** 双后端 + audio-pack 26、
  valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-NATIVE-ABI-POLICY.md`（写路径 + 29 导出）、`RUNTIME-MODS-API.md` §5.3.6、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（681/601、29 导出）。

## P2 目标轮 11/256：真实怪物 `on_settle` HP 上下文实机确认（run130）

- 探针 `scripts/real/mods/onhit-real` 已改为 `rm.hit_context(call)`；环境 `MHGU_QUICKHUNT=404 MHGU_START_AREA=4 MHGU_SUMMON=240
  MHGU_SUMMON_KEEPHP=1 MHGU_PLCOLL=1` + 存档副本 `save-grant`。
- run130 命中：`on_damage raw=6 -> 3`、`on_hit result=1`、`on_settle hp_before=2204 hp_after=2201 loss=3`；`[dummy] keephp: HP
  2201/2204` → **真实结算 HP 前后/损失与 on_settle 读数一致，on_damage 改伤 6→3 生效**；证据 `docs/evidence/p2/run130-onsettle-real.txt`。
- 诚实边界：run122/run130 命中日志 `hate pal` 很高、伤害较小（6/11），攻击来源可能是随从/非玩家挥砍（`kind=0/1`），不是猎人 X 挥砍
  的单独确认；不过走的是真实 `game.hit`/`game.hit.damage`/`game.hit.settle` 怪物结算链路。run129/128 用 `dummy 220/120` 拉到镜头前
  后 X 挥砍仍未命中（待确认攻击键/时机）。计数保持 **749 checks / 601 leak**；文档：REGISTRY §5.3.3、RUNTIME-MODS-ROADMAP.md、evidence README。

## P2 目标轮 12/256：P2.4 source-ARC + 预编码 MCA 构建（audio_pack 三期）

- 新增 `tools/arc_archive.py`（ARC parse/build/replace；改自 MHGUWorkshop ArcTool.py，MIT，(c) 2026 Daze，`tools/licenses/ArcTool-LICENSE.txt`）。
- `tools/audio_pack.py` 新增 `--source-arc FILE --mca-dir DIR`：读源 ARC，按槽读取预编码 `<wav 同名>.mca`（如 `00.mca`/`05rev.mca`），
  替换对应 `target` 条目（zlib 压缩），preserve/preserve_patterns 条目原样保留，校验条目数/替换字节一致，生成新 ARC（不原地改源 ARC）；
  `--out-dir` 写 `_build_info/<target>.arc` 并打包确定性 zip + `build_report.json`（source/output sha256、replaced、zip sha256、mca 信息）；
  无 `--out-dir` 时仅校验/构建并报告 output sha。`--arc` 与 `--source-arc` 互斥；`--mca-dir` 必须配 `--source-arc`。
- 测试 `tests/test_audio_pack.py` **38 checks**（新增 12）：合成源 ARC + MCA 构建成功、替换字节、preserve 不变、源 ARC 不变、条目数、
  确定性、无 out-dir、缺/空 MCA、参数错误；`make test-audio-pack` 通过；runtime 计数/valgrind 不变（681/601）。
- 边界：不编码 MCA/ADPCM（需外部编码器）；真实 `15.arc`/录音由用户自备；游戏内音频替换未实机验证。

## P2 目标轮 13/256：公会卡图标实机证据 + 审查合并 PR #15（OHOS 功耗优化）

- **PR #15**（`fengs2021:port/ohos`，OHOS 功耗优化 28 文件 +822/-50）审查并合并到 master（merge commit `74bd3d6`，PR 提交 `adcb566`/`620ebeb`/`4854fe5`）：
  - 共享改动均在 `MHGU_OHOS`/`__OHOS__` 或移动端守卫内：`ShowPower` 配置（Off/WithFPS/ByItself）、`touch_displays.h` 增加 `display_power` +
    `_Static_assert`、`overlay.cpp` 桌面 `POWER_OFF`、`host_input.c` 的 `power_tier_note_input` 仅 OHOS、`dispatch.c` lr 偏移打印；新文件
    `power_tier.c`/`perfstats.c` 在 Linux 可编译；OHOS 行为由作者 SGT-AL10 真机 + arm64/x86_64/linux/android 构建验证（本地未复测真机）。
  - 合并前本地验证：`make -j8` OK；`make ci` OK（749 checks + audio-pack 38 + docs-links）；`make test-settings test-settings-panel test-touch
    test-touch-hud` OK（touch 7005 checks）。PR CI 在合并时仍 pending（其 branch 基于较早 master，但 merge-tree 干净、本地对应测试通过）。
  - 文档：`docs/PORT-OHOS-MIGRATION.md` 新增“功耗优化 / 性能（PR #15）”章节（LTPO/rate hint/空闲档/ShowPower/推送唤醒/修复/验证边界）。
- **公会卡实机（run136）**：Bherna 菜单页2 含 公会卡片（`run131-village-menu2.png`）；公会卡第 2 页装备行显示自定义名称 `注册测试太刀`，
  图标仍是原版 LS 粉太刀（`run136-guild-card.png`/`run136-guild-card-crop.png`）→ 剩余图标行属 native 行级 hook；`RUNTIME-MODS-API.md`
  增补章节；证据入库 `docs/evidence/p2/`。
- 计数/测试不变：749 checks/601 leak、audio-pack 38 checks、docs-links 80 文件 0 断链。

## P2 目标轮 14/256：P2.1 全局装备/内容实例表（`rm.instance_*` + `mhgu.give`）

- 宿主 `RmInstance`（连续数组 `vec_grow_contig`，自动递增 ID、shutdown 重置）：`rm_host_instance_create/get/count/at/update/delete/release`；
  实例必须引用已占号内容（`RmClaim` 存在）；JSON ≤4096B；level 0..32；update/delete 仅属主；rollback/unload/shutdown 自动释放。
- Lua 绑定：`rm.instance_create(kind, content_id, level, json?)`、`rm.instance_get(id)`、`rm.instance_list([kind])`、
  `rm.instance_update(id, level, json?)`、`rm.instance_delete(id)`；`mhgu.give(weapon_id, {level, meta?})` 为已 finalize 武器创建
  `weapon_piece` 实例（默认 meta `{"weapon":"...","level":L}`）。
- 修复实现期 bug：实例数组最初误用 `vec_new`（指针数组）导致跨模组 count=0，改 `vec_grow_contig` 后正常。
- 无头 `test_instance_registry`：创建 0x7f72 两个实例（level 3 + level 1，ID 1/2）；`registry-instance-reader` 跨模组读 owner/level/meta，
  验证他模组 update/delete 被拒；卸载后 reader 单独列表为空；重启后 ID 重置 1/2；`make ci` **749 checks** 双后端 + audio-pack 38、
  valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-API.md` §5.3.7、`RUNTIME-MODS-API.md`、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（687/607）。实例当前为运行时全局表（不写存档；存档获取仍 `obtain.box`/save 工具）。

## P2 目标轮 15/256：native 实例 API `rm_native_instance_v1`

- 新增独立导出 `rm_native_instance_v1`（`runtime/mod_native_content.h`，version 1 `RmNativeInstanceV1 { size, version, create, get, count,
  at, update, remove }`）：native 模组可创建/查询/更新/删除全局实例，与 Lua `rm.instance_*`/`mhgu.give` 共用 `RmInstance` 表；`create/update/remove`
  传本模组 `api`（`native_api_mod`），`get/count/at` 只读无 api；字符串 NUL 截断安全；属主校验/卸载释放沿用宿主；导出守卫 29→**30 项**。
- 测试：`tests/native_content_mod.c` 为 native 占号 0x7f71 创建 level 2 实例 → count/at/get 校验 kind/content_id/owner/meta → update 到
  level 4 + meta `"up":1` → get 校验 → remove 且 count=0；`test_native_content_query` 随后启动 Lua `registry-inst-free` 断言
  `instance_list("weapon_piece")` 为空（native 卸载释放）；`make ci` **749 checks** 双后端 + audio-pack 38、valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-NATIVE-ABI-POLICY.md`（`rm_native_instance_v1` + 30 导出）、`RUNTIME-MODS-API.md` §5.3.7、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（688/608、30 导出）。

## P2 目标轮 16/256：P2.2 `arts` 允许列表 + `art_slots=0` 禁用（GU `art_compatible`/`art_ready` hook）

- `mhgu.style.arts` 改为**数字狩技 ID 数组**（0..65535，校验）；非空时注册 `rm.hook(0x477848, rm.AFTER)`（GU
  `art_compatible(manager, weapon, art)`；super-wzk 偏移 0x277848 + 基址 0x200000）：激活风格仅列表内 art 兼容（返回 1），其余返回 0；
  空/未设保留原值。`art_slots=0` 时注册 `rm.hook(0x4A26C8, rm.AFTER)`（`art_ready(actor, slot)`）返回 0；其他值保留原值。
- 无头 `test_mhgu_arts_list`：`arts={100,200}` → 100=1、200=1、150=0；`art_slots=2` 时 `art_ready` 不覆写；`art_slots=0` 时
  `art_ready`=0；无 arts 列表时 `art_compatible` 不覆写；卸载后 hook 不再覆写；0 错误；`make ci` **749 checks** 双后端（+audio-pack 38）、
  valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-API.md`（`art_slots`/`arts` 行与 P2.2）、`RUNTIME-MODS-API.md`、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（698/618）。
  仍未做：狩技表/风格列表/换装菜单实际写入（native 风格引擎）、真实狩技菜单实机确认。

## P2 目标轮 17/256：猎人自身挥砍命中实机确认（run137，修复 probe 风格）

- 定位原因：探针 `scripts/real/mods/onhit-real` 之前用 `base="valor", apply=true`；Valor 风格拔刀 X 是 **Guard Point**（不造成伤害），
  所以 run128/129 的 X 未命中；run122/130 的命中来自随从/非玩家挥砍。将探针改为 `base="guild", apply=false`（原生 Guild 拔刀攻击）。
- run137（任务 404 + `START_AREA=4` + `MHGU_DUMMY=1/FACE/FIXED` + `MHGU_PLCOLL=1`）：
  `[plcoll] hit: attack 0c0f6e00 open 10.00` → `on_damage raw=39 -> 19 part=3 kind=1` → `[dummy] hit: part 3, damage 19, kind 1`
  → `on_hit result=0` → `on_settle hp_before=2203 hp_after=2202 loss=1`；**猎人自身挥砍命中并成功改写伤害**。
  说明：`MHGU_DUMMY=1` 固定每击只扣 1 HP 以保持目标耐久（`[dummy] hit` 的 damage 为“本应伤害”）；真实 HP 账本由 run130（SUMMON+KEEPHP）
  证明（on_damage 6→3、HP 2204→2201 loss=3）。
- 证据：`docs/evidence/p2/run137-hunter-hit-real.txt`；`RUNTIME-MODS-API.md` §5.3.3、RUNTIME-MODS-ROADMAP.md、evidence README 同步；
  探针 `scripts/real/mods/onhit-real/main.lua` 已更新 guild 风格。计数不变：749 checks/618 leak、audio-pack 38、docs-links 80 文件 0 断链。

## P2 目标轮 18/256：公会卡装备行图标修复（P2.1 剩余图标行首个闭环）+ 合并 PR #16（Android native 暂存加载）

- **PR #16**（`Akumi-xu:fix/android-native-mod-staging`，3 文件 +65/-11）：Android 上共享存储的原生 Runtime Mod 入口 `.so` 被 linker namespace
  拒绝；`native_open_lib` 仅在 Android 下将入口库暂存到 `SDL_GetAndroidInternalStoragePath()` 临时文件（`O_NOFOLLOW|O_NONBLOCK` 读取常规非空文件、
  `fchmod 0400` 后写入、关闭写句柄再 `dlopen`、随后 `unlink`），不改原始资源路径/ABI、不搬运依赖库；桌面/OHOS 路径不变。作者在 Retroid Pocket 5
  Android 13 实机验证（APK + focused loader harness），本地验证 `make -j8` 与 `make ci`（749 checks/audio-pack 38/docs-links）通过后合并
  （`4f002c6`），PR 已自动关闭。

## P2 目标轮 18/256：公会卡装备行图标修复（P2.1 剩余图标行首个闭环）

- 现象（run136）：Bherna 公会卡第 2 页装备行显示自定义名称 `注册测试太刀`，但图标为原版 LS；原因：公会卡原版绘制路径不经过
  `icon_set` 的通用分支（尝试给 `icon_set` 加 atlas0/part1/group 条件未生效，已移除）。
- 修复：`content.lua` 的 `icon_install` 增加 `rm.hook(0x7A41A0, rm.AFTER)`（super-wzk `weapon/guild.rs` 0x5a41a0 + 文本基址 0x200000）：
  原绘制后取 `group = *(text+0x16310cc)`、`sp = icon_sprite(view, group, 1)`，绑定本武器私有 TEX descriptor（非本武器时 `icon_restore`）。
- 实机：run139/run140 公会卡第 2 页装备行显示 **checker 自定义图标**（`docs/evidence/p2/run140-guild-card-custom-icon.png` 及 crop）；
  run141 同环境复查 装备详情/右侧列表 仍为 checker + `注册测试太刀`/LV3/777/+88/25%/2 孔，无回归
  （`run141-equipment-detail-regression.png`）。
- 测试：`make ci` **749 checks** 双后端 + audio-pack 38、valgrind **669/0**、`docs-links` 74 文件 0 断链（sdk content.lua 改动不改变计数）。
- 文档：`RUNTIME-MODS-API.md` 公会卡章节（已覆盖+证据）、`RUNTIME-MODS-ROADMAP.md`、`evidence/README`、`docs/README`/`STATUS`；仍待实测
  装备箱/商店/工房/强化派生/管理行等独立行绘制路径。

## P2 目标轮 19/256：`obtain.box` 默认实例与 `obtain.json` 联动

- `mhgu`：`weapon.obtain.box` 在 `export_content_meta` 时自动调用 `rm.instance_create("weapon_piece", piece_id, box_level)` 创建默认实例
  （meta `{"weapon":...,"level":L,"source":"obtain.box"}`）；实例 ID 写入 weapon meta 的 `"instance"`；`export_obtain_manifest` 追加
  `"instances":[{"id":N,"level":L}]`；`mhgu.give` 仍可追加实例。
- 无头 `test_mhgu_trade_catalog` 增补：`registry-trade`（0x7f60, obtain.box level 3）生成的 `data/obtain.json` 含
  `"piece_id":32608` 与 `"instances":[{"id":1,"level":3}]`；`make ci` **749 checks** 双后端 + audio-pack 38、valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-API.md` §5.3.5/5.3.7、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（700/620）。

## P2 目标轮 20/256：P2.4 真实 15.arc 数据校验（audio_pack）

- 本机 `build/data/romfs/nativeNX/arc/player/com/f/vo/15.arc`（275,777 B，17 条目，含两个同名 `snd_pl_vo_f15`）为本地 dump（不入库）。
  新增 `scripts/real/audio_pack_real15_check.py`：提取真实 f15_01 体作为 00 的“预编码 MCA”、f15_05rev 作为自身；manifest
  （slot target 用真实反斜杠路径、preserve f15_12/f15_13、preserve_patterns `*snd_pl_vo_f15*`）走 `audio_pack --source-arc --mca-dir`
  manifest-only 构建。
- 结果（全部 PASS）：构建成功；重建 ARC 保持 17 条目；slot 00 体替换为真实 01 体；f15_12/13 preserve 体不变；两个同名
  `snd_pl_vo_f15` 条目体不变；两次构建 zip sha256 相同；zip 条目布局 `<mod_folder>/romfs/nativeNX/arc/player/com/f/vo/15.arc`。
  证据 `docs/evidence/p2/audio-pack-real15-report.txt`（`audio_pack` 报告 unique names=16 / raw entries=17）。
- 边界：manifest-only（无 WAV 解码/编码、无听感验证）；真实 ARC 校验验证了 `arc_archive.py` parse/build 与 audio_pack 的 source-ARC+MCA
  路径在真实数据上可用；`tests/audio_pack` 38 checks 与 runtime 700/620 不变。

## P2 目标轮 21/256：`style.commands` 无头验证（Pad X 边沿）+ 能力值/道具箱界面探查

- 新增 `test_mhgu_commands`：`mhgu.style.commands` 的 `Pad X`（0x2002）在输入快照从空→按下时触发 handler 恰好一次（标记 +1），
  原 `game.update` 仍执行（r0=100）；释放后下一次 update 不再触发；0 错误；`make ci` **749 checks** 双后端 + audio-pack 38、
  valgrind **669/0**、`make -j8` 通过。
- 实机探查（不计为已验证）：run146 用控制文件 `X 6` 按 Pad X 未触发 command 日志（控制文件注入不进 RM input snapshot；物理键盘/手柄输入
  未单独测试）；run143/144 在任务营地尝试走向蓝色道具箱（STICK 相机/移动）未成功打开装备箱；run145 打开 Bherna 暂停菜单页2「能力值」，
  显示自定义武器名称 `注册测试太刀` LV3 但该页无图标（名称/等级路径已覆盖；无新增图标缺口）。
- 文档：`RUNTIME-MODS-API.md` commands 行、`docs/README`/`STATUS` 快照（706/626）。

## P2 目标轮 22/256：脚本注入并入 RM 输入快照 + `style.commands` 实机验证（run148）

- 发现：`MHGU_CONTROL`/`MHGU_INPUT` 的按键只并入游戏输入（`host_input_update` 的 `b`/`script_b`），不在 `host_input_held`（RM input snapshot），
  因此控制文件 `X 6` 无法触发 `style.commands`（run146 未触发）。
- 修复：`runtime/host_input.c` 新增 `host_input_scripted_held()`（当前 presented frame 的脚本/控制文件 Pad 按键 → ACT_PAD+SDL codes，含
  `menu_a_hold` 的 A）；`runtime_mods_frame` 将其去重并入 `H->input_codes`；`runtime/rt.h` 声明。物理手柄/键盘路径不变。
- 无头 `test_mhgu_commands` 增补：脚本注入（stub `host_input_scripted_held`）触发 Pad X command 一次（标记 1→2），释放后不再触发；
  `make ci` **749 checks** 双后端 + audio-pack 38、valgrind **669/0**、`make -j8` 通过。
- 实机 run148（`examples/regdemo`，save-grant，`QUICKHUNT=101`）：style 5 激活后两次 `X 6` → 两次
  `[rm:regdemo] regdemo: command Pad X fired, style=regdemo:valor_ls`；证据 `docs/evidence/p2/run148-command-padx-real.txt`。
- 文档：`RUNTIME-MODS-API.md` commands 行/P2.2、`RUNTIME-MODS-ROADMAP.md`、`evidence/README`、`docs/README`/`STATUS` 快照（708/628）。

## P2 目标轮 23/256：P2.3 目录字段校验/导出（item/equipment/trait 等）

- `mhgu.validate_meta_fields`：数值字段 `base_id`(0..65535)、`rarity/grade/rank`(0..10)、`price`(0..99999999)、`slots`(0..3)、
  `level`(0..32)、`defense/attack`(0..9999)、`duration`(0..999999)、`count/stack`(1..9999)；字符串字段 `category/slot/kind/size`；
  仅对 `METADATA_ID_KIND`（item/equipment/effect/trait/monster/quest/map/recipe）生效。
- `export_content_meta` 将上述字段按原名写入 `content_meta`（如 item `category/price/stack`、equipment `slot/defense/rarity/slots`、
  trait `kind/level/duration`），交易/UI/其他模组可直接 `content_list` 读取。
- 无头：`registry-extras` 增补字段并由 reader 核对 meta；新增 `registry-extras-bad`（`slots=9` → `slots must be a number 0..3`）；
  `make ci` **749 checks** 双后端 + audio-pack 38、valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-API.md` §5.3.4、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（710/630）。

## P2 目标轮 24/256：P2.4 重建 15.arc 的 ROMFS overlay 游戏内冒烟（run151）

- 用 `scripts/real/audio_pack_real15_check.py` 产出的 zip（真实 15.arc，slot 00 替换为真实 01 MCA 体）解出
  `Female15-RealCheck/romfs/nativeNX/arc/player/com/f/vo/15.arc`，放进 `mods/voice15-check/romfs/`（附空 Lua 主文件/`mod.ini`）。
- run151 启动日志：`[romfs] mod .../voice15-check/romfs: 1 files found ... applying them`；
  `1 files in 0.0 s (1 archive(s) checked against the game's, 0 merged)`；`archive checks: 1 read`；游戏正常进标题/读档/进任务
  （`regdemo-save: local piece...`），无 load error。证据 `docs/evidence/p2/run151-voice-overlay-real.txt`/`.png`。
- **未验证**：具体语音播放/替换听感（无音频采集）、"0 merged" 的确切合并语义（仅见 ROMFS 管理器读取并校验我们的 archive 后正常运行）、
  完整语音触发；结论限于 ROMFS overlay 能接收并正常加载我们重建的 ARC。
- 计数不变：749 checks/630 leak、audio-pack 38 checks、docs-links 80 文件 0 断链；文档 `RUNTIME-MODS-API.md` §5.3.2、`RUNTIME-MODS-ROADMAP.md`、`evidence/README`、`docs/README`。

## P2 目标轮 25/256：文档合并与状态校正（用户反馈）

- 原 14 份 RM 文档合并为：`RUNTIME-MODS-API.md`（唯一 API/规范权威）、`RUNTIME-MODS-GUIDE.md`（教程）、`RUNTIME-MODS-ROADMAP.md`
  （P2+P5 路线图）；旧文件移入 `docs/archive/` 并加归档说明；`STATUS` 拆为当前快照+校正审计+P2 记录与
  `archive/RUNTIME-MODS-STATUS-HISTORY.md`；`docs/README.md` 重写索引；`tools/check_docs_links.py` 80 文件 0 断链。
- P1–P4 审计校正：P4 由“部分完成/⏳”改为 ✅*（列明已完成：lookup/真实 save run107/108、名称/数值/模型/图标含公会卡、
  hit 结算 run122/130/137、commands run148、Windows CI、Android native 真机 PR #16）；P1 #15/#16 改为 ✅*；旧审计/Phase 1 表
  仅保留在归档历史中（不再出现当前 `⏳/⚠️` 误导）。
- 项目介绍补 RM API：主 `README.md`/`README.zh-CN.md`/`README.en.md` 增加 Runtime Mods 小节（三后端、可复制示例、能力/证据/边界、
  文档链接），de/es/fr/ja/ko/ru 增加简明英文小节；主表格模组行加入 Runtime Mods 指针。

## P2 目标轮 26/256：P2.4 内置 DSP ADPCM 编解码 + `audio_pack --encode-wav`（完整 WAV→MCA→ARC）

- 新增 `tools/mhgu_adpcm.py`（纯 Python GC/Switch DSP ADPCM；0xD8 头模板 + 8 字节/14 采样体；8 组预测系数；`encode`/`decode`/`snr_db`；
  参考 super-wzk/mhgu-mods `sound/adpcm.rs` 的 MIT 算法，`tools/licenses/super-wzk-LICENSE.txt`）。
- `tools/audio_pack.py`：新增 `--encode-wav`（与 `--source-arc`、`--wav-dir` 联用；以源 ARC target 条目的 0xD8 真实头为模板编码 MCA，
  替换 target、preserve 不变、确定性 zip；`--mca-dir` 仍保留给外部编码器；互斥/缺参校验；report 记录 `encoded/samples`）。
- 测试：`tests/test_audio_pack.py` 38→**57 checks**（合成正弦编解码 SNR 69.8 dB、填充/头字段/模板头/短 MCA；source-ARC+`--encode-wav`
  构建、模板头、解码回 SNR 42.7 dB、preserve/确定性/参数错误/CLI）；`make test-audio-pack` 57/0。
- 真实 15.arc 校验（`scripts/real/audio_pack_real15_check.py`）：把真实 f15_00/f15_05rev 解码为 WAV（28805 samples 等）→ `--encode-wav`
  → 重建 ARC（17 条目/preserve f15_12/13 与两个同名 snd_pl_vo_f15 不变/确定性 zip）→ 再解码与源 WAV 的 SNR **40.3/34.4 dB**；全部 PASS；
  证据 `docs/evidence/p2/audio-pack-real15-report.txt`。
- **未验证**：编码后音频听感/游戏内实际音频播放替换（无音频采集）；内置编码器 SNR 只验证波形误差，不等于实机音频验收。
- 文档：`RUNTIME-MODS-API.md` 音频章节、`RUNTIME-MODS-ROADMAP.md` P2.4、`docs/README.md` 快照、`evidence/README.md`；
  测试 `make ci` **710 runtime checks + audio-pack 57 + docs-links 80 文件 0 断链**、`make leak-runtime-mod` **669/0**。

## P2 目标轮 27/256：重建 ARC 的 RomFS 覆盖读回校验（run152）

- 把 `--encode-wav` 产出（真实 15.arc 解码→内置 DSP ADPCM 编码→重建 ARC，275,504 B，sha256 `24faebf3…fbf`，原版 275,777 B）放入
  `mods/voice15-check/romfs/nativeNX/arc/player/com/f/vo/15.arc`；模组首个 `game.update` 调
  `rm.romfs_read('app:/nativeNX/arc/player/com/f/vo/15.arc')` 并记录 len/head/4KB 校验。
- run152 结果：`romfs_read 15.arc len=275504 head=4152430011001100 hash4k=3417867375`，与 Python 计算的重建 ARC 完全一致；启动日志显示
  `[romfs] mod ... voice15-check ... applying them` / `1 archive(s) checked against the game's, 0 merged`；游戏正常读档进任务
  （`regdemo-save: local piece...`）。证据 `docs/evidence/p2/run152-voice15-romfsread-real.txt`。
- 结论：游戏 RomFS 覆盖层确实以我们重建/编码的 ARC 回应文件读取（补强 run151 的“只检查日志”边界）；**仍未验证**游戏音频解码/播放与
  人耳听感（无音频采集）。
- 文档：`RUNTIME-MODS-API.md` 音频章节、`RUNTIME-MODS-ROADMAP.md` P2.4、`docs/README.md` 快照、`evidence/README.md`、`STATUS`；
  `scripts/real/audio_pack_real15_check.py` 报告增加 encoded arc size/sha256。计数不变：710 runtime + 57 audio + 78 docs/0 broken、630 leak。

## P2 目标轮 28/256：P2.3 recipe 目录交叉引用校验

- `mhgu.finalize()` validate 阶段新增目录交叉引用：`recipe.target`、`recipe.item`、`recipe.materials[].item` 若使用 recipe 自己的
  命名空间（`ns:` 前缀相同），必须指向本模组已注册条目，且类型正确（target=weapon/equipment/item；item/materials=item）；
  数字/原版 ID 与其他命名空间保持开放（跨模组/原版素材）。
- 测试：`registry-trade` 增补 `mhgu.item('trade:ore')` 使 `trade:blade_forge` 的 `materials` 引用成立；新增 `registry-recipe-bad`
  （`recipebad:shop` target=`recipebad:missing`）验证 `recipe.target 'recipebad:missing' is not registered in this mod`；
  `make ci` **749 checks** 双后端 + audio-pack 57 + docs-links 80 文件 0 断链、valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-API.md` §5.3.5、`RUNTIME-MODS-ROADMAP.md` P2.3、`docs/README.md`/`STATUS` 快照（712/632）。

## P2 目标轮 29/256：猎人自身挥砍的真实 HP 账本实机（run153）

- 条件：`onhit-real`（`base="guild", apply=false`，on_damage 减半 + on_hit/on_settle 日志）+ 存档副本（0x7f31）+ `MHGU_QUICKHUNT=404
  MHGU_START_AREA=4 MHGU_SUMMON=240 MHGU_SUMMON_KEEPHP=1 MHGU_PLCOLL=1`（**无 DUMMY**，真实 HP 应用 + keephp 只回血）。
- 实机（run153）：连续 X 拔出攻击 `[plcoll] hit: attack 0c1067f0`：
  `on_damage raw=95 -> 47` → `on_settle hp_before=2196 hp_after=2149 loss=47`（`keephp: HP 2149/2204`）；
  `on_damage raw=95 -> 47` → `on_settle hp_before=2140 hp_after=2093 loss=47`；`raw=72 -> 36` → `hp_before=2086 hp_after=2050 loss=36`；
  后续 `raw=23->11 loss=11` 等也一致。→ **猎人自身挥砍的 on_damage 改写进入真实 HP 结算，HP 前后值/损失与改写值一致**。
- 证据 `docs/evidence/p2/run153-hunter-hit-keepreal.txt`；run122/run130（Palico/其他命中）与 run137（DUMMY）结论保持；
  `RUNTIME-MODS-API.md`、`RUNTIME-MODS-ROADMAP.md`（P2.2/P5 #2）、`docs/README.md` 快照、`evidence/README.md` 同步。
- 计数不变：749 checks / 632 leak、audio-pack 57、docs-links 80 文件 0 断链。

## P2 目标轮 30/256：自定义风格列表/获取目录页面（`examples/p2-panel`）+ `mhgu.equip` 切换修复

- 新示例 `sdk/runtime-mod/examples/p2-panel/`（rmod_check 0 error/0 warning，已加入 `make test-rmod-sdk` 列表）：`rm.ui_page` 全页读取
  `rm.content_list("style_id"/"weapon_piece"/"recipe")` 与 `rm.instance_list("weapon_piece")`，按钮 `mhgu.equip`/`mhgu.give`；F1 Mods
  动作行可打开（演示在启动后自动打开一次便于截图）。
- **发现并修复 `mhgu.equip` 切换 bug**：同模组武器 A→B 切换时 A 的 piece-id 托管补丁仍未释放，B 的 `rm.patch_add` 报
  `patch conflict ... another mod already wrote 63 (wanted 62); first writer kept`。修复：`mhgu.equip` 在应用新武器前先
  `content.weapon_unequip` 释放本模组其他已注册武器仍持有的补丁；无头 `test_mhgu_weapon_switch`（a 0x7f56 → b 0x7f57 → a 0x7f56；0 错误）。
- **实机 run159**（save-grant，`QUICKHUNT=town`，`examples/p2-panel`）：自动装备 0x7f63（style 5 激活）→ F12 截图；`mouseat 272 226 1`
  点 Equip Guild → `equipped Panel Guild Blade (0x7f62)`、`style panel:valor deactivated (base style 5 restored)`；`mouseat 331 267 1` 点
  Equip Valor → `0x7f63`、style 激活；`mouseat 392 376 1` 点 Give → `instance #3 level=5 source=panel-button`；F12 三张截图含 ImGui overlay
  （`docs/evidence/p2/run159-p2-panel-*.png`）与日志 `run159-p2-panel-real.txt`。
- 说明：F12 截图包含 ImGui overlay；`menuat` 在 1280×720 UI 空间映射到游戏画面区域，对于 `ui_page` 上方按钮可用 `mouseat <window_x> <window_y> 1`
  直接点击窗口坐标。`p2-panel` 是 RM 自定义覆盖层页面，不是原生游戏风格/商店/装备箱菜单；原生菜单注入仍待后续。
- 验证：`make ci` **749 checks** 双后端 + audio-pack **57** + docs-links 80 文件 0 断链 + rmod_check 0/0、`make leak-runtime-mod` **669/0**、
  `make -j8` 通过。
- 文档：`RUNTIME-MODS-API.md`（切换修复 + p2-panel）、`RUNTIME-MODS-ROADMAP.md`（P2 自定义 UI 最小闭环）、`docs/README.md` 快照/examples、
  `evidence/README.md`。

## PR 处理记录（2026-12-25 下午）

- **PR #18 已合并（`2c057b6`）**：`Akumi-xu:feat/native-platform-entries`，5 文件 +98/-17；`mod.ini` 支持
  `native_<os>_<arch> = <file>`（windows/android/linux/macos × x86_64/aarch64）按宿主进程 OS/架构选库，显式覆盖优先且与键顺序无关，
  无匹配时回退 `native`；选中入口缺失/非法不重试其他库；SDK 的 `rmod_check` 检查所有声明入口。合并前本地 `make -j8`、`make ci`
  （**749 checks** 双后端 + audio-pack 57 + docs-links 81/0 + rmod_check 0/0）、`make leak-runtime-mod`（**669/0**）通过；PR 分支 CI success；
  已评论并关闭（自动关闭）；保留 `rmod_check.py` 可执行位（额外小提交）。
- **PR #17 / #19 / #20（同一作者 `a3905579045-alt`，Android 自动加载 runtime_mods 尝试）**：实际 diff 是 Android 自动发现
  `runtime_mods/<id>/` + `# off:` 记住停用 + 共享 `runtime_mods_scan()`；但 PR 标题/描述仍写“整合包导入/嵌套包/冲突扫描/自定义集会所 +50% HP”
  与 diff 不符；`test_android_drop_in` 不清理 `drop-in` 目录，重复运行/valgrind 失败（CI 651 checks, 2 failures；内存 0 错误/0 泄漏）。
  - **PR #17**：两轮 review 评论后作者关闭；**PR #19**：与 #17 同 head/commit，重复关闭；**PR #20**（head `9edbf2a`，已 rebase 到新文档）
    **已合并（`cb517f4`）**：维护者本地补了 `test_android_drop_in` 的 per-process `drop-in-<pid>` 目录隔离（修复 `make ci` → `make leak-runtime-mod`
    残留，valgrind 0 内存错误/0 泄漏），并把 PR 标题/描述改为真实改动、在 PR 中注明 Android 自动加载信任策略与旧版迁移；
    `make -j8`、`make ci` **749 checks** 双后端 + audio-pack 57 + docs-links 81/0 + rmod_check 0/0、`make leak-runtime-mod` **669/0** 通过；
    Android 真机自动加载行为未在本机验证（仅 `runtime_mods_scan(1)` 无头路径，外部）。
  - 合并的 PR #20 代码：`runtime_mods_scan()`（Forge/RomFS/loader 共享启动快照，不执行 mod 代码）、Android `runtime_mods/<id>/` 自动发现
    （隐藏目录/`shared/` 跳过，enabled.txt 顺序优先，新目录按名排序）、`# off: <id>` 手动停用优先于自动发现、`load_plans` 重构与
    `runtime_mods_romfs_layers`（仅 boot_enabled 且未失败者）、旧式 enabled.txt/依赖/冲突/回滚语义保持；无头 `test_android_drop_in`
    （桌面显式 opt-in、发现不执行代码、RomFS 层、自动加载/顺序、停用重启、错误版本、BOM/CRLF、坏 enabled.txt）。

## P2 目标轮 33/256：BGM 覆盖播放验证（run171/172）+ 0.25.0-preview 预览版发布准备

- **音频播放验证**：`MHGU_AUDIO_WAV` 捕获最终 48k float 立体声混音；把游戏格式 `sound/bgm/title/wav/bgm_title.opus` 覆盖到 mod romfs
  的 `sound/bgm/map/v0*/wav/*.opus`（38 文件），运行 Bherna 并对比基线 run171/run164 与替换 run172（21–36s 稳态窗口）：
  - 基线两次：log-spectrum corr **0.999**、RMS-envelope corr **0.969**、频段 [0.235,0.557,0.172,0.029] vs [0.239,0.565,0.164,0.027]；
  - 替换后：corr **0.986 / 0.677**、频段 [0.379,0.472,0.091,0.053]、RMS 0.0395→0.0290 → **游戏音频确实解码播放 mod romfs 的 BGM**。
  - 发现：游戏 `.opus` 是自定义容器（头 `2c 4c 0d 00…`，无 `OggS/OpusHead`），raw ffmpeg Ogg Opus 不会被接受（run170 tone 失败）；run165/166
    的 tone 目标（otomo jump / armor 10）在场景中未播放；run162/163/164 的 f/vo tone 也未检测到（目标语音未触发/路径待查）。
  - 证据 `docs/evidence/p2/run172-bgm-swap-audio.txt`；脚本 `scripts/real/audio_bgm_swap_check.py`。
  - 边界：验证的是“以游戏格式文件替换 BGM 的播放路径”，不是自定义 Opus 编码，也不是 rebuilt 15.arc 里 MCA/DSP 语音的直接播放隔离验证
    （15.arc 结构/SNR/romfs 读回 run151/152 仍成立）。
- **发布准备**：新增 `docs/RELEASE-P2-PREVIEW.md`（0.25.0-preview 预览版发布说明：范围/证据/验证基线/升级注意/已知边界）；
  README/API/ROADMAP/evidence/docs/README 同步 BGM 播放验证与预览版链接；`docs-links` 80 文件 0 断链。预览版 scope = P2 基础版
  （原生商店/工房/装备箱 UI 注入、完整风格/狩技表/动作引擎、真实内容表注入、自定义 Opus 编码仍为后续版本）。
- 用户指出的 UI 验证方式更正：道具箱需在村庄走到道具箱处按 A 打开、工房需走到工房 NPC 处交互，不能从任务内/菜单推断；下一轮按此方式
  实际走到道具箱/工房再验证行级图标与交易 UI（本轮未完成）。
- 计数不变：runtime **749 checks**、audio-pack 57、docs-links 81/0、leak 669/0、导出 30。

## P2 目标轮 34/256：0.25.0-preview 预览版发布到仓库（GitHub pre-release + Linux 归档 + Help wanted）

- 按用户要求把预览版直接发布到仓库（不走网盘）：GitHub pre-release `0.25.0-preview`（tag 移至 `dd90527` / tag 对象 `a894ca2`），
  附资产 `Linux-MHGUXX-Relink.0.25.0-preview.tar.gz`（54,046,493 B；sha256 `fdda35f987af6f39cf0155eb4056130b027805b33c510694c8cd57cd91cc336b`）
  与 `SHA256SUMS-0.25.0-preview.txt`；归档含 `mhguxx-relink`、`mhgugame.so`、updater（`0.25.0-preview`）、`libmhgu_cloud.so`、
  pipelines/licenses/CJK 字体与空 data/mods/cheats/bonus，**不含游戏文件**；`sha256sum -c` 验证通过。
- **发布说明/困境招募**：新增 `docs/P2-HELP-WANTED.md`（原生 UI/道具箱/工房行注入、完整风格/狩技引擎、真实内容表、音频 MCA/DSP 播放与自定义
  Opus、Windows/Android/OHOS 打包验证、`generated/` 重生成 + 全量回归、PR 约定）；`docs/RELEASE-P2-PREVIEW.md` 与 GitHub release body 同步
  “当前未完成困境 / 欢迎 PR 帮忙”与发布资产/升级注意；README 全语言加入 `P2-HELP-WANTED` 链接；README 分发政策更新为
  “正式版仍走网盘；预览版可直接在 GitHub Releases 发布（源码+可构建产物）”；自动更新器只跟随正式 latest，预发布需手动安装。
- **构建/打包**：`Makefile` 的 `dist` 版本校验支持预发布后缀（`0.25.0-preview`）；构建二进制/updater 带 `0.25.0-preview` 版本；因
  `generated/gen.id` 与当前 tools 的 `GEN_ID` 不一致（`tools/neon.py` 后续修正），`make dist` 守卫拒绝，本次 Linux 归档用
  `tools/dist.py build dist linux 0.25.0-preview` 直接打包（已在 HELP-WANTED §6 记录；正式版前需重新 `make gen` + 全量回归）。
- 未附 Windows/Android/OHOS 产物：Windows 完整包需 Windows + 游戏文件生成 `mhgugame.dll`；Android 现有 `build-android/MHGUXX-Relink.apk`
  为 12-24 旧构建（早于本次 P2/PR#18/#20），未作为 0.25.0-preview 资产上传；OHOS 需工具链/签名。已在 release/HELP-WANTED 说明并欢迎贡献。
- 文档：`docs/README.md` 索引/快照、`RELEASE-P2-PREVIEW.md`、`P2-HELP-WANTED.md`、README 9 语言链接；`docs-links` **80 文件 0 断链**。
  计数不变：runtime 749 checks、audio-pack 57、leak 669/0；`make -j8`/`make ci`/leak 本地通过；master/tag CI 运行中。

## 预览版资产补充（Windows + Android，2026-12-25）

- 按用户要求把 Windows/Android 版本也发布到 GitHub pre-release（无需网盘）：
  - **Windows**：触发 `windows-runtime.yml`（run 51742193961，ref `0.25.0-preview`）成功，下载 `windows-runtime-no-gamedll`（版本 0.25.0-preview，commit dd90527，
    `gamelib.id=a40a39ccca237293`；`scripts/check_windows_artifact.py` 通过）；本地用 clang/lld 交叉编译 390 个 `generated/{main,sdk}/*.c`
    + `tools/gamelib_entry.c`（`-DGAMELIB_ID='"a40a39ccca237293"'`，`--target=x86_64-w64-windows-gnu`），链接 CI 的 `mhguxx-relink.dll.a`
    生成 `mhgugame.dll`（102,491,648 B；PE32+ x86-64 DLL；导出 `mhgugame_tables`/`mhgugame_cpu_needs`；导入 `mhguxx-relink.exe`+系统 DLL；内嵌 gamelib id）；
    `tools/dist.py` 打包 `Windows-MHGUXX-Relink.0.25.0-preview.zip`（54,917,772 B；sha256 `cefb9fb1…b06a`；`unzip -t` 通过；含 exe/updater/cloud/SDL3/shaderc/libusb/cjk/pipelines/licenses，不含游戏文件与 vulkan-1.dll）。
    未在 Windows/Wine 上启动实测（本机无环境；外部验证）。
  - **Android**：`make PLATFORM=android ABI=arm64-v8a VERSION=0.25.0-preview APP_ID=io.github.morerokk.mhguxxrelink.preview`（NDK 30.0.16248370 + SDK
    build-tools 36 + CMake/Ninja + JDK21）成功；`Android-MHGUXX-Relink.0.25.0-preview-arm64.apk`（149M；versionName `0.25.0-preview`；
    package `io.github.morerokk.mhguxxrelink.preview` 可与正式包并存；**debug 签名** `CN=Android Debug`，不能覆盖正式版；arm64-v8a；
    含 libmain/libmhgugame/libSDL3 + assets）。`apksigner verify --print-certs` 通过；未在 Android 真机安装/实测（外部验证）。
  - **Linux**：`Linux-MHGUXX-Relink.0.25.0-preview.tar.gz`（54,046,493 B；sha256 `fdda35f9…336b`）。
  - 更新 `SHA256SUMS-0.25.0-preview.txt`（3 个资产）；`RELEASE-P2-PREVIEW.md`、`P2-HELP-WANTED.md`、README 分发说明同步。
- 构建说明：Android/Windows 均用仓库现有 `generated/`（GEN_ID 与当前 tools 不一致的遗留问题仍记录在 HELP-WANTED §6；正式版前重生成）；
  Android 构建命令与产物路径已记录；`dist/` 未入库，资产只上传到 GitHub release。

## P2 目标轮 35/256：依赖管理/模组清单 + 统一 Runtime Mods 配置面板（Forge 面板等价物）

用户反馈：参考最多的外部 SDK 原作者已授权使用；Forge 被诟病的“没有依赖管理、没有模组清单”RM 不能有；且 RM 缺少统一的模组配置设置面板（Forge 有 Forge 面板）。本轮把这三块做成 RM 原生的一等功能：

- **统一 Runtime Mods 面板（F1 → 模组 → 运行时模组；`RM_UI_PAGE_MANAGE`）**：`runtime_mod.c` 的 `emit_manage_rows` 重写 + `emit_setting_row` 抽取（与各 F1 页共享同一行 ID/本地化/控件）：
  - 已安装模组清单（含未启用/加载失败）：name/version/kind + 可选清单字段 `author/description/homepage/license` + 每个依赖的实时状态（required: `ok v` / `missing` / `disabled` / `needs range, found v` / `dependency failed to load`；optional: `not installed`/`not enabled`/`ok v`；conflicts: `CONFLICT ACTIVE with id v`/`clear (...)`)；`rm.manage.toggle.<id>` 启停写 `enabled.txt`/`# off:`（重启生效）；失败显示最近错误。
  - 实际加载顺序（`H->mods` 拓扑顺序，`rm.manage.order.<i>`）。
  - **全部 mod 设置按 mod 分组**（`rm.manage.settings.<id>` header + 所有 `rm.<mod>.<setting>` 行；跨 F1 页汇总；调整/保存/重置/选择/文本/浮点行为与页内行一致）。
  - 冲突/错误行保持旧 ID（`rm.manage.conflicts`/`rm.manage.no_conflicts`/`rm.manage.last_error`），旧测试与 F1 入口 `rm.manage` 兼容；旧 F1 页内设置行保留。
  - 新增/更新 8 语言 `settings_locale*.h` 词条（Installed mods/Load order/Mod settings/Settings 及入口 help）。
- **清单元数据**：`mod.ini` `[mod]` 新增可选 `author`(≤63)/`description`(≤255)/`homepage`(≤127)/`license`(≤47)；`RmManifest`/`RmKnown` 解析并显示；`rmod_check.py` 校验长度/控制字符，超长报错；`rmod_new.py` 支持 `--author/--description`；`mod.ini.example`/`dep-lib`/`dep-user` 更新。
- **模组清单/依赖工具 `sdk/runtime-mod/rmod_list.py`**：扫描 `runtime_mods`（或单 mod 目录），输出清单+元数据+依赖状态（`ok/missing/disabled/version-mismatch/absent/clear/conflict`）+确定性拓扑加载顺序+问题；`--json` format 1 机器可读清单；`--check` 有问题退出 1；`enabled.txt` 解析（`# off:`、行内注释）、无 `enabled.txt` 时按全部可加载（对齐 Android 自动发现）；循环依赖由 `rmod_check` 报错并进入 problems。测试 `tests/test_rmod_list.py`（9 用例）；接入 `make test-rmod-sdk`。
- **测试/验证**：`test_mod_panel`（manifest 元数据/依赖状态/加载顺序/全部设置可交互/disabled/错误状态）加入 `tests/test_runtime_mod.c`；`make test-runtime-mod` **773 checks / 0 failures**；`make leak-runtime-mod` **693 checks / 0 failures**，valgrind **0 errors / 0 leaks**；`rmod_check` 0/0；`rmod_list` 对 examples 与测试夹具输出正确。
- **实机截图/证据**：`docs/evidence/p2/run173-runtime-mods-panel.png`（+ `.txt`）：F1 → 模组 → 运行时模组，真实 save 副本 + demo mods（panel-demo 1.2.0 requires dep-lib、optional nicer；disabled-demo 已安装未启用；dep-lib 2.1.0）；截图可见元数据行、`requires dep-lib >=2.0.0, <3.0.0 -> ok 2.1.0` / `optional nicer >=1.0.0 -> not installed`、停用/启用行、加载顺序 Example Library→Panel Demo、按 mod 分组的设置行、未发现冲突；`F1` 打开/点击 Mods tab/Runtime Mods 行后 F12 捕获（含 ImGui overlay）。
- **授权与来源**：API 文档新增“参考与授权”说明：super-wzk `mhgu-sdk`/`mhgu-mods`、Rise-Style 等经原作者授权参考/移植；引用处保留来源；外部模组仍不随仓库打包/内置。
- 文档：`RUNTIME-MODS-API.md`（manifest 字段/统一面板/rmod_list/授权说明）、`RUNTIME-MODS-GUIDE.md`、`sdk/runtime-mod/README.md`（字段表 + §2.2 统一面板与清单）、`docs/README.md` 快照；docs-links 81/0。

## P2 目标轮 36/256：取消 mandatory enabled.txt —— 全平台 drop-in 自动加载 + `# off:` 停用 + 残留行忽略

用户反馈：模组加载列表（`runtime_mods/enabled.txt`）要手写很蠢；删掉模组后还得去改 TXT 删那一行，否则报错。本轮改成与 Android 一致的全平台 drop-in：

- **运行时（`runtime/runtime_mod.c`）**：
  - `RM_AUTO_ENABLE 1` 对所有平台生效：启动扫描 `runtime_mods/`，所有带 `mod.ini` 的文件夹自动加载；**没有 `enabled.txt` 也正常加载**；隐藏目录/`shared/` 跳过。
  - `enabled.txt` 降级为**可选**的停用/排序文件：纯 `id` 行仅保留独立 mod 顺序；`# off: <id>` 停用（F1 统一面板开关在所有平台写入/移除它）；未列出的 mod 默认启用。
  - **删除模组不再报错**：enabled.txt 中指向不存在文件夹、或文件夹已无 `mod.ini` 的条目 → 记日志 `ignored stale enabled.txt entry` 并忽略（不 `set_init_error`、不算 failed）；非法 id/重复条目也只记日志继续。
  - `rm_manage_toggle`：停用写 `# off: <entry>`，启用写普通行；重写 enabled.txt 时顺手丢弃已删除模组的残留行（`known_find` 不存在且非注释则跳过），用户无需手动清理。
  - 依赖/冲突/加载顺序/回滚逻辑不变；`# off:` 停用的依赖不会被强制开启（必需依赖仍报未启用/缺失）。
- **测试**：
  - `tests/test_runtime_mod.c` 的 `start()` 现在为每个未选中的已安装 mod 写 `# off:`（保持各测试精确选择，同时模拟真实 drop-in 语义）；`test_android_drop_in` 改为“全平台 drop-in”验证（默认 `runtime_mods_init` 即加载 2 个，不再要求桌面显式 opt-in）；新增 `test_drop_in_and_stale`：无 enabled.txt 全自动加载、`# off:` 停用、已安装但未列出自动启用、残留 `deleted-mod`/`# off: also-deleted` 行忽略不报错、删除 mod.ini 后残留行忽略、toggle 重写顺带清理残留行；`test_f1_events` 改为断言停用写 `# off: hit-info`、再启用移除；`test_manifest_and_optin` 缺失文件夹残留不再算 failed；`rmod_check` 删除“依赖未列入 enabled.txt”警告并更新测试。
  - `rmod_list.py` 同步：enabled.txt 存在时未列出的 mod 也视为自动启用；新增 `test_off_marker...` 未列出自动启用、`test_stale_enabled_entries_ignored`（10 用例）。
  - `make test-runtime-mod` **785 checks / 0 failures**；`make leak-runtime-mod` **705 checks / 0 failures**，valgrind **0 errors / 0 leaks**；`make test-rmod-sdk` 通过；`rmod_check` 0/0。
- **真实运行验证**：
  - **Linux（master 构建，run175 证据）**：`runtime_mods/gu-levels` 不在 enabled.txt，enabled.txt 只写 `deleted-mod` + `# off: also-deleted` → 日志 `ignored stale enabled.txt entry` 两条、无错误，gu-levels 自动加载 `kind=wasm backend=wasm`，`Runtime Mods: 1 loaded, 0 failed`，`Frontier registry: 543 items, 7513 decoration rows`、`GU skills ready (WASM)`；截图 `evidence/p2/run175-gu-levels-dropin-linux-title.png`。
  - **Windows 版 + Wine 11.23（run174 证据）**：上传的 `MHGU-0.9.4-WASM-点数制-允许免素材.zip`（`runtime_mods/gu-levels`，kind=wasm，MIT super-wzk/mhgu-mods）在 Windows 0.25.0-preview zip 下启动：Vulkan 1896x1014/60fps 正常，`loaded gu-levels ... kind=wasm backend=wasm`、`Runtime Mods: 1 loaded, 0 failed (Lua lua54 + native)`、`Frontier registry: 543 items, 7513 decoration rows`、`GU skills ready (WASM)`、23 romfs 文件/17 archives 合并；F1 → 运行时模组可见 `点数珠·边境 SDK｜允许免素材`；证据 `run174-gu-levels-wine-title.png` / `run174-gu-levels-wine-f1-runtime-mods.png` / `.txt`。仅标题+加载+F1，未走工房/任务；Windows 原生与 Android/OHOS 真机未测。
- **文档**：`RUNTIME-MODS-API.md`、`RUNTIME-MODS-GUIDE.md`、`sdk/runtime-mod/README.md`、`mod.ini.example`、`rmod_new` 模板、`EDEN-BROWSER-COMPAT.md`、`WINDOWS-COEXIST-TEST.md`、根 README（全平台 drop-in/`# off:`/删除模组免改 TXT）；docs-links 81/0。
- **版本说明**：`0.25.0-preview` tag/Release 的 Windows/Android/Linux 资产仍是预览版构建（桌面需 enabled.txt）；新 drop-in 行为在 **master**（本地 Linux 构建与 `make ci` 已验证），下一次构建/预览带出。

## PR #22 审查与合并：native provider 接口发现 + guest arena 统计（Daozaa）

- **审查**：新增 `runtime/mod_native_resources.h`（`RmGuestArenaStats`、`RmInterfaceQuery`、`RmInterfaceHeader`、provider
  `rmod_query_interface`）；两个可选独立导出 `rm_native_query_interface` / `rm_native_guest_arena_stats`，不改 v17/v13
  `RmHostApi`；`tools/check_host_symbols.py` 导出清单 30→32；修复 `rm_host_guest_alloc/free`（best-fit、按地址序、split 前预留
  metadata、free 合并相邻 span 并删除旧项）；`native_p4_mod.c` 导出 `rmod_query_interface` provider；测试覆盖 arena
  split/coalesce/HLE gap/快照与 interface active/failed/disabled/参数/ABI/size/嵌套；文档原为新增 `docs/NATIVE-MOD-RESOURCES.md`。
- **维护者本地处理**：PR 基于旧 master（4f3d6fa），`git merge --no-ff pr22` 自动合并成功（无冲突）；在 master 当前代码（统一面板/
  drop-in 自动加载/785 checks）上重跑 `make -j8`、`make test-runtime-mod` **816 checks / 0 failures**、
  `make leak-runtime-mod` **736 checks / 0 failures**（valgrind 0 errors/0 leaks）；`make ci` 双后端 816 checks、audio-pack 57、
  docs-links 81/0、rmod_check 0/0、native-abi v17 守卫 OK。按文档合并政策把 `NATIVE-MOD-RESOURCES.md` 内容并入
  `RUNTIME-MODS-API.md §9`（删除独立文件，SDK README 改链接），并在 `RUNTIME-MODS-NATIVE-ABI-POLICY.md` 增加独立导出说明；
  导出数/测试计数同步 README/STATUS/ROADMAP。
- **合并**：merge commit `0794627` 已推送 master；PR #22 状态 MERGED（2026-12-25T11:21:47Z）；已评论说明文档并入/本地验证/Windows CI 边界；
  `windows-runtime.yml` 在 master 上手动触发（run 51777173334）验证 32 项 host symbol guard 与 Windows 构建；master CI 运行中。
- **验证边界**：PR 作者在 Windows 实机用 Hunter Wardrobe 3.0.0-beta.6 / Anime Toon 10.0.0-beta.6 / Better Camera
  2.0.0-preview.2（quest 101）验证 interface/arena 读取；本机无 Windows/外部模组二进制，未复现该实机；Windows host symbol guard
  （32 项）由 Windows CI 验证；Android/OHOS native 未验证。PR 将以 merge commit 合并并自动关闭；已评论说明文档并入与本地验证。

## F1 → 模组 → 打开 Forge 菜单按钮修复（2026-12-25）

- **现象/根因**：用户反馈 F1 模组页「打开 Forge 菜单」按钮黑掉不可点；Forge 2.0.0 明明是内置的。`runtime/settings_panel.cpp` 的
  `mods_rows()` 把该 action 的 enabled 绑在 `forge_plugin_titles()>0 || forge_plugins_have(FORGE_IMGUI_RENDER)` 上；干净安装（没有
  已启动的 Forge 插件）两者皆 false → 灰掉。该限制来自上游 `6d81cc3`（controller-only 入口），并非本轮 P2 改动；而 Insert 快捷键
  路径从不检查插件数，Forge 窗口本身（About Forge / Loaded Plugins / Plugin UI）在 0 插件时也能正常打开。
- **修复**：`action(r, "mods.forge", tr("Open the Forge menu"), ...)` 始终可用；移除插件门控。`tests/test_settings_panel.cpp` 在
  无插件 stub（`forge_plugins_have=false` / `forge_plugin_titles=0`）下 `down_to("mods.forge")` + `confirm()` +
  `settings_panel_take_forge()` 断言；`make test-settings-panel` 通过、`make -j8` 通过。
- **实机验证（run176）**：空 `runtime_mods`（0 RM、0 Forge 插件）+ 真实 save 副本；F1 → 模组：「打开 Forge 菜单」白色可点
  （`run176-forge-button-enabled.png`）；点击后日志 `[overlay] forge open, settings open`，F12 截图显示内置 Forge 窗口
  （About Forge / Loaded Plugins / Plugin UI，`run176-forge-menu-open.png`）。证据 `docs/evidence/p2/run176-forge-button-fix.txt`。
- 计数不变：runtime 816 checks、leak 736/0、audio 57、docs 80/0；settings-panel 测试单独通过。

## PR #23 审查与合并：可选场景特效绘制接口（Akumi-xu）

- **审查**：新增可选导出 `rm_native_scene_submit_v1`（`runtime/mod_native.h`：`RmSceneVertexV1`/`RmSceneBatchV1`/`RM_SCENE_*`；`runtime/runtime_mod_scene.h` 队列；
  `runtime/nvn/scene_pass.h` 场景检测；`runtime/nvn/vulkan/scene_fx.h` 管线/绘制；`device.c`/`exec.c` 接入），不改 v17 表/清单/加载器；
  每 mod 16 batches/6144 verts、整帧 64/24576；数据当场复制、每帧最多消费一次、present 丢弃；无着色器/GPU 句柄/回调跨界；
  保守场景检测（同 color/depth 附件、full RGB + 深度写入 >=16 次 + 无深度写入混合绘制、FXAA 前、1280x720 场景尺寸）；导出守卫 32→33。
- **本地处理**：PR 基于 `1f7042f`，`git merge --no-ff` 在 master（含 PR #22/统一面板/drop-in/Forge 按钮修复）上自动合并无冲突；`make -j8` OK；
  `make test-runtime-mod` **983 checks / 0 failures**（LuaJIT；新增 `test_native_scene` 167 checks 与 `native_scene_mod` 真实 native fixture）；
  `make leak-runtime-mod` **903 checks / 0 failures**（valgrind 0 errors/0 leaks）；`make ci` 双后端 983、audio-pack 57、docs-links 81/0、
  rmod_check 0/0、native-abi v17 守卫 OK。文档：PR 在 `RUNTIME-MODS-NATIVE-ABI-POLICY.md` 增加 "Optional depth-tested scene geometry (v1)"
  节；API `§9` 增摘要（单 API 权威），SDK README/导出数/计数同步。
- **实机（Linux，run177 证据）**：用 `tests/native_scene_mod.c` 编译 `scene.so` 作为 drop-in native mod，`MHGU_QUICKHUNT=404 MHGU_START_AREA=4`
  1280x720 1x MSAA：`native-scene-test: native ABI v17` → `[vk] Runtime Mod scene: 3 vertices in 1 batches (1280x720, 1x)`；
  截图可见 `scene accepted` 通知与场景中的白色 additive 三角形；60fps，无错误/崩溃。证据 `evidence/p2/run177-pr23-scene-fx-linux.png/.txt`。
- **合并**：merge commit `bc085c2` 已推 master；PR #23 状态 MERGED（2026-12-25T11:46:37Z）；已评论说明本地 Linux 验证/文档/CI；`windows-runtime.yml`
  （run 51780085238）在 master 上验证 33 项 host symbol guard 与 Windows 构建。
- **边界**：作者在 Windows 1x/4x MSAA 实机验证（含相机移动/恢复/旧宿主回退）；本机未验证 4x MSAA（Linux）、FSR/HDR、菜单/加载跳过路径、
  多 mod 帧预算（headless 覆盖）、Android/OHOS（作者仅编译受影响 C 单元）；PR 分支 CI 成功；合并后 Windows CI 另行触发验证 33 项 host symbol guard。

## 分层架构 Phase 1：底层 Hook/宿主框架（L0）与 MHGU 玩法框架（L1）分开

- 用户建议“把底层 hook 框架跟玩法框架分开”。盘点现状：SDK 已是 `rm.*` 宿主 + `lib/mhgu.lua`/`content.lua`/`registry.lua`/`model.lua` 玩法库两层，但
  `runtime/runtime_mod.c`（6113 行）仍混有 MHGU 专属内容（命名点地址表、`game.hit`/`damage`/`settle` 跟踪与 `hit_context`、`game.equip.icon_rect/icon_set`、
  `game.monster.*`/`reaction.rank`/`net.action`/`equip.lookup` 等），`runtime/mod_native.h` 也混有 `RmHitInfo` 等玩法结构，示例/文档边界不显式。
- **Phase 1（本轮落地，低风险）**：
  - 新增 `docs/RUNTIME-MODS-ARCHITECTURE.md`：三层（Mods→L1→L0）、依赖单向、L0 游戏无关/ABI 冻结、L1 拥有 MHGU 语义与独立版本；当前文件归属表；**Phase 2 抽取清单**
    （`runtime_mod.c` MHGU 点/命中跟踪/图标钩子 → `runtime/runtime_mod_gameplay.c`，L0 只留 `rm_host_point_register`；`mod_native.h` → `mod_native_gameplay.h`；
    `sdk/runtime-mod/lib` 兼容路径不变）；分层守卫建议。
  - `sdk/runtime-mod/examples/README.md` 将 17 个示例按 L0/L1 标注；`lib/{mhgu,content,registry,model}.lua` 文件头标 L1，`lib/forge_snapshot.lua` 标 L0 桥接。
  - API/README（zh/zh-CN/en）/SDK README/docs 索引增加分层链接；本轮只做文档/SDK 边界，**未动 C 代码/ABI**（`rm.*`/v17/manifest/面板保持不变）。
  - 计数：runtime 983 checks、leak 903/0、audio 57、rmod_check 0/0、33 项导出；docs-links 80→**81 文件 0 断链**。
- **Phase 2 待办**：抽 `runtime_mod_gameplay.c` 与通用 `rm_host_point_register`；拆 native gameplay 头；加 L0/L1 分层守卫；如需拆分文档为 Host API +
  Gameplay API 两册再统一迁移链接（当前保留 `RUNTIME-MODS-API.md` 唯一权威 + 架构地图）。

## 分层架构 Phase 2 落地：MHGU 玩法语义抽到 L1（2026-12-25）

- 按计划落地上一步列出的 1–3 项（C 分离 + native 头拆分 + 分层守卫）：
  - 新增 `runtime/runtime_mod_gameplay.c`（382 行）与 `runtime/runtime_mod_gameplay.h`；`runtime_mod.c` 的 MHGU 点名表/地址、
    P5 命中/apply 跟踪状态（原 `RmHost` 中的 `track_*`/`hit_tracks`/`pending_hits`/`apply_*`/`dmg_*`/`inst_cnt_*` 等）与逻辑
    （`hit_player_match`/`hit_context`/`inst_cnt_*`/`hit_sync_pending_args`/hook 前 tracking）全部移入 L1；`rm_host_point_register`/
    `rm_host_enable_tracking` 两个 L0 服务 + `RM_MAX_POINTS`/`H->npoints` 通用点表。
  - host `runtime_mod_hook_enter`/`hook_eligible`/`runtime_mod_hook_has`/`run_terminal`/`rm_host_hit_context`/WASM event kind 改为通用
    分发 + 调用 `rm_gameplay_*`（12 个 L1 入口）；`rm_host_hit_context` 仍找 active call 并转发，v17 槽位/`RmHitInfo` 布局不变；
    `rm_host_point_addr`/`rm.point_addr`/`rm.hook('game.*')` 行为不变（15 个命名点照常注册）。
  - `RmHitInfo` 移到 `runtime/mod_native_gameplay.h`，`mod_native.h`/`runtime_mod_internal.h` 保持兼容 include；`mod_api.h` 移除
    MHGU 点名/地址注释（指向 API/架构文档）。
  - `tools/check_layering.py` + `Makefile test-layering` 接入 `make ci`：11 个 L0 文件禁止 MHGU 点地址/quoted `game.*` 字面量；
    L1 include 白名单/边界头/12 入口/2 服务检查；当前 `layering: OK (11 L0 files game-agnostic; runtime/runtime_mod_gameplay.c L1
    exports 12; boundary services 2)`。
- 验证：`make -j8`；`make test-runtime-mod` **983 checks / 0 failures**；`make leak-runtime-mod` **903/0**（valgrind 0 errors/0 leaks）；
  `make ci`（test-layering + native-abi v17 + docs-links 81/0 + audio-pack 57 + rmod_check 0/0 + 双后端 983）；真实游戏回归
  `docs/evidence/p2/run178-l1-gameplay-hit-regress.txt`（drop-in `onhit-real` + save 副本，quest 404/area 4：on_damage 11→5 → hp
  2204→2199 loss=5；plcoll hit 59→29 → 2199→2170 loss=29；13→6 → 2170→2164；on_hit/hit_context/on_settle 一致）。
- 文档：`RUNTIME-MODS-ARCHITECTURE.md` 更新为 Phase 2 已落地（含归属/清单/验证/未动项）；API 顶部、SDK README §2.3、docs/README、
  ROADMAP/P2-HELP 基线同步；仍保留 `RUNTIME-MODS-API.md` 单一权威（不拆两册）；`lib/` 路径不变。
- 未动/后续：`rm.content_*`/`rm.instance_*` 与 `mod_native_content.h` 仍为 L0 通用内容/实例目录（非 MHGU 表/地址）；Windows CI 需复验
  拆分后的构建（本机 Linux 通过，合并后触发 `windows-runtime.yml`）。

## PR #24 审查与合并：场景图集 / per-mod texture atlases（Akumi-xu）

- **审查**：在 PR #23 场景接口上新增可选 `rm_native_scene_atlas_v1`（`RmSceneAtlasV1`：RGBA8、单 mod 一张、单边≤2048、合计 16 张/16,777,216 像素；
  宿主立即复制；`RM_SCENE_TEXTURED_V1` 仅能采样提交者自己的图集，与 `RM_SCENE_RADIAL_V1` 互斥）；队列加 `atlas` 索引/`RmSceneImage`；
  `scene_shutdown`/`rm_scene_present` 在 present/重启时安全释放图像（不释放被渲染器借用的帧）；Vulkan 首次使用经独立上传命令缓冲 +
  descriptor set/sampler，深测/不写深度/保留目标 alpha 语义沿用；v17 表/清单/加载器不变；导出 33→34。
- **本地处理**：PR 基于 `905309b`，在 Phase 2 master `8c37e10` 上 `git merge --no-ff` 自动合并无冲突；`make -j8` OK；
  `make test-runtime-mod` **1017 checks / 0 failures**（+34 atlas/textured/expiry/shutdown 检查）；`make leak-runtime-mod` **937/0**
  （valgrind 0 errors/0 leaks）；`make ci`（含 test-layering、native-abi v17、docs 81/0、audio 57、rmod_check 0/0、双后端 1017）；
  layering guard OK。文档：PR 的 atlas API/ABI 政策/SDK README 已自动合并，API §9/计数同步（34 项导出）。
- **实机（Linux，run179 证据）**：`tests/native_scene_mod.c` 编译为 `scene.so` drop-in；quest 404/area 4、1280x720 1x：`Runtime Mod scene atlas: 1x1`、
  `Runtime Mod scene: 6 vertices in 2 batches (1280x720, 1x)`、`scene accepted`；无崩溃/错误。证据 `evidence/p2/run179-pr24-scene-atlas-linux.png/.txt`。
- **合并**：merge commit `9b4f571` 已推 master；PR #24 MERGED（2026-12-25T12:40:26Z）；已评论说明本地 Linux 验证/文档/CI；`windows-runtime.yml`（run 51786583981）在 master 上验证 34 项 host symbol guard 与 Windows 构建；Phase 2 拆分本身的 Windows CI（run 51784799077）已 success。
- **边界**：作者 Windows 1x/4x MSAA（1280x908 图集、mesh/billboard/ribbon）为外部验证；本机未验证 4x MSAA/FSR/HDR/Android/OHOS/多 mod 图集预算
  （headless 覆盖）；Windows CI 合并后触发验证 34 项 host symbol guard。

## 0.26.0-preview 第二预览版发布（2026-12-25）

- tag/commit `0.26.0-preview` → `0283af3`（docs 提交；代码=PR #24 合并后的 master `9b4f571`/Phase 2 `8c37e10`）；已推 GitHub pre-release（不靠网盘）：
  - `Linux-MHGUXX-Relink.0.26.0-preview.tar.gz`：54,075,465 B；sha256 `cd20283c46c4f08faedcacf71f8130f80f2997611112f4e59cd1035336cbb4d0`（make -j8 VERSION=0.26.0-preview → tools/dist.py；updater 0.26.0-preview）。
  - `Windows-MHGUXX-Relink.0.26.0-preview.zip`：54,932,871 B；sha256 `3876decbdaaa773664fef75a56c117e92170ad8fa03f29c1c044e88510911cd1`（windows-runtime.yml run 51787850563 on tag success → artifact `windows-runtime-no-gamedll` version 0.26.0-preview、gamelib.id a40a39ccca237293；本地 clang/lld 交叉编译 390 generated C + gamelib_entry → mhgugame.dll 98M；dist.py windows；unzip -t 通过；不含游戏文件/vulkan-1.dll）。
  - `Android-MHGUXX-Relink.0.26.0-preview-arm64.apk`：155,302,529 B；sha256 `d113266a4c37cb12ee3ffd68e6ed2624a9efee1fbe2a267d0f30ba1943d13084`（make PLATFORM=android ABI=arm64-v8a VERSION=0.26.0-preview APP_ID=.preview；versionName 0.26.0-preview、package io.github.morerokk.mhguxxrelink.preview、debug 签名、arm64-v8a；未真机实测）。
  - `SHA256SUMS-0.26.0-preview.txt`；源码 tag 归档由 GitHub 生成。
- 文档：`RELEASE-P2-PREVIEW.md` 重写为第二版（相对 0.25 新增统一面板/依赖/清单、全平台 drop-in、Forge 按钮修复、PR #22–#24、分层 Phase 2、gu-levels Wine/Linux 验证；资产/验证/升级/已知边界/help wanted 链接）；README 示例版本、docs/README、P2-HELP-WANTED 同步为 0.26.0-preview；docs-links 81/0。
- 验证：本地 make ci（1017 checks 双后端 + audio 57 + docs 81/0 + rmod_check 0/0 + test-layering + native-abi v17）、leak 937/0、真实运行 run174–run179；Windows CI（tag）success（5m? 51787850563）；tag/master CI success；无 open PR。
- 边界/未做：generated/gen.id 与当前 tools 不一致的遗留仍沿用现有 generated/ 构建（HELP-WANTED §6，正式版前重生成）；Windows/Android 真机与 OHOS HAP 外部验证；原生商店/工房/装备箱 UI、完整风格/狩技引擎、真实内容表、自定义 Opus/MCA 语音播放仍待后续。

## P2 目标轮 36/256：Bherna 工坊/道具箱实机入口验证（run180，用户实操）

- 用户指出此前 P2.1 道具箱/工坊验证是任务内/暂停菜单推断；本次在 Linux 有头窗口 + 真实存档只读副本（`.work/ui-tour/save`，未改真实存档）+ 空模组（无 mod/Forge/overlay）下，由用户实际操控角色从 Bherna 村口走到工坊→猎人的房子→道具箱；agent 以 `MHGU_LOG_MOVES=1` 日志 + 后台每 2s `shot`（`.work/ui-tour/shots/tour_*.png`）记录，并补按 A 打开道具箱菜单/收纳列表。
- **核验结果**（`docs/evidence/p2/run180-bherna-smithy-itembox-tour.txt` + 8 张截图 + 路线联系表）：
  - 工坊 = 村口左前方着火石棚帐篷；NPC“贝鲁纳村加工商”；A 打开“加工店”：生产武器/生产防具/装备强化/装饰品；B 关闭→告别对话（“下次再来啊”）→A 关对话。
  - 道具箱 = **猎人的房子室内**（床/装备架/随从猫；房子在村口靠近工坊/推车摊位一侧，门外有“贝鲁纳推车摊位老板娘”）；木箱旁出现“道具箱”提示，A 打开 9 项菜单：收纳道具/取出道具/道具的个人组合/调和·出售道具/更改造型/更改·出售装备/装备的个人组合/更改风格·狩技/道具补给队；选“收纳道具”→ “道具袋 1/4”物品列表（RARE 3；帮助“请选择想要收纳的道具。”）。
  - 上下文切换：A 开菜单 `[prompts] context: menus`，B 关回 `town`；`MHGU_QUICKHUNT=town` 当前会自动到 Bherna（21:28:14 `in town`），不必手动 X/DOWN/LEFT/A/A。
  - 修正此前 HELP-WANTED §1 的错误入口假设（道具箱不在村口广场）；§1 更新为“实机入口已核验”，剩余：取出道具 10x10 格（`0x9169dc`）/更改·出售装备、工坊二级列表、行/图标 hook 与交易写入。§2 注明风格/狩技入口为道具箱“更改风格·狩技”。
- 本次未改 C/Lua 代码；`make ci` 1017/937、docs 81、layering 基线不变；仅文档/证据（docs-links 需重跑）。用户操控过程中 agent 的少量 `A`/`STICK_UP` 输入曾与用户操作交错（最终仍完成工坊→房子→道具箱收纳列表）。

## P2 目标轮 37/256：UI hook 参考对照 + 只读探针 + 确定性进家路线（run181）

- 用户指出 agent 不能实时识别视频流做村庄走位；按要求停止实时视觉走位，改为力所能及的三件事：
  1. **确定性入口**：世界地图 `X` → 目的地选 `移动至自己家` → `A` 直接传送进当前村庄的猎人的房子/据点自己的房间（道具箱在身侧，不用从村口走位）；Bherna 时 `X→A→A`；据点时 `X→DOWN→LEFT→A→A` 先到 Bherna 或 `X→A→A` 回当前城镇的家。证据 `run181-bherna-worldmap.png`、`run181-worldmap-dest-home.png`、`run181-home-bherna-room.png`、`run181-home-soaratorium-room.png`。
  2. **只读诊断探针** `scripts/real/mods/ui-hook-probe`（`rmod_check` 0/0；真实游戏加载成功；启动即抓到真实 `icon_set` 调用 `icon_set#13 panel=0xc02d0d0 group=6 part=5 atlas=17 icon=2 …`）；覆盖 super-wzk 参考的 `icon_elem 0x76ea38`、`icon_set`、`grid_name 0x7b973c`、`equip_name 0x76e810`、`open_sale 0x8e9388`、`open_smith 0x8f2b30`、`open_decor 0x8f2fd8`、`shop/smith`、`smith_*/shop_*`、`skill_cmp 0x82a408`、`mgmt_* 0x92c7e0/0x92cec4`。修正：`game.equip.icon_set` 是 named point（abs 0x76e6a8），不是 0x56e6a8。
  3. **参考对照/缺口**：`docs/evidence/p2/run181-ui-hook-map.txt`（super-wzk 文件/offset ↔ abs ↔ 现有 `content.lua` 覆盖 ↔ 缺口）。现有覆盖：行图标 `0x76ea38`、详情 `0x77f468`、概览/列表 `0x830268`/`0x789d50`、公会卡 `0x7a41a0`、队伍 `icon_set`。候选缺口：技能对比 `0x82a408`（icon group 21 part 3/4）、`open_sale`/工坊二级/管理 `0x92cec4`、名称行 `0x7b973c`/`0x76e810`；**不盲加未验证 hook**，先用探针在真实界面确认实际路径再补。
- 本轮未改 C/Lua 核心/0.26 产物；`make ci` 1017/leak 937/0.26.0-preview 不变；新增 mod + 文档/证据（docs 仍 81 文件；rmod_check 探针 0/0）。
- 实机定位尝试如实记录：用世界地图进自己家后多次 `STICK_*`/`A` 仍未触发“道具箱”提示（误触管家/猛喵队），按用户要求停止这类依赖看画面修正的走位；已转为确定性入口 + 探针方案。

## P2 目标轮 38/256：装备详情/替换弹窗图标修复（run182，用户实测）

- 用户实测反馈三连：① 看防具（王座亮铠）时详情面板图标被换成自定义太刀图标；② “选择想要更改的装备”候选为自定义武器时下行为原版粉太刀图标；③ 错修 r2 后连原版候选（真名·耐卜塔杰赛尔）也被换成自定义图标。
- 根因/修复（`sdk/runtime-mod/lib/content.lua` + `regdemo-save` 副本同步）：
  1. `0x77f468` 武器/防具共用详情面板：原逻辑只判断“玩家装备的是自定义武器”，改为按 `r1` 记录的装备 id（u32@record+4 高16位）判断；防具 id=0x42a 不绑，自定义 0x7f31 绑。
  2. 替换弹窗下方面板的 `r1` 是**栈上临时记录副本**（0xefffxxxx，同布局）；`r2` 是“被对比的当前装备记录”，不能用于绑定。`icon_record_id` 原先把 `>=0x80000000` 当无效地址，导致栈记录读不到 0x7f31 → 不绑 → 回退原版职业图标（不是“注册为太刀”导致）。修复为接受 `0x1000..0xff000000`（堆+栈），r2 判断撤销。
  3. 实机验证（run6 日志）：原版候选 `detail_panel#4 record=0xefffcfa0 kind=71 id=0x6f`（不绑）；自定义候选 `#14/15 record=... id=0x7f31`（绑）；防具 `#6..10 id=0x42a`、栈上防具 `#12/13 id=0x42a`（不绑）；用户确认“没问题了 修好了”。
- 探针 `scripts/real/mods/ui-hook-probe`：icon_elem 去重记录所有不同 (panel,group,part,record)（不再刷屏）；icon_set 去重到 150；detail_panel 打印 r1/r2 kind/id 及 r1..r4 前 8 word；新增 compare_weapon/grid_details/grid_draw/grid_draw_sort/skill_cursor/overview/status_list。实机确认：装备箱 `icon_elem ... group=12 part=13 record=0x19c40260 kind=78 id=0x7f31 CUSTOM`（0x76ea38 行图标命中）；替换弹窗 `compare_weapon` 槽 0xa/0xb、`grid_details` 触发；工坊第一趟 `open_smith/smith/smith_page/smith_details` 触发（`smith_rows=0`，自定义武器未进工坊目录）；`open_sale 0x8e9388` 在“更改·出售装备”入口未触发（不是该入口地址）；`skill_cmp/mgmt_*`、道具箱 10x10“取出道具”、更改风格·狩技 未在探针下打开。
- 无头回归：新增 `test_content_icon_record`（`sdk` content 的 `_icon_record_id`：堆 0x7f31→32561、栈 0x6f→111、栈防具 0x42a→1066、零/非法→nil；测试 fake 内存加栈页 0xEFFF0000 映射）。`make test-runtime-mod` **1021 checks / 0 failures**；`make leak-runtime-mod` **941/0**；`make ci` 双后端 1021 + audio 57 + docs 81/0 + rmod_check 0/0 + layering/native-abi 通过。
- 武器类型/WASM 说明（回应用户）：图标按自定义装备 id 绑定，不按“新武器类型”；当前 `register_weapon`/WASM `rm_content_register_weapon` 都只能挂在 GU 现有 kind 7..21（本次 14=太刀）；全新武器类型（独立 WeaponId/私有图标槽）需 native/Forge 类型注册表，写入 HELP-WANTED §1/§2。WASM 能注册武器（`content_c.h`，0x7f01/0x7f02 测试）但不能独立新类型/高层 style/icon 辅助；图标需 `rm_hook_add` 手动挂绝对地址。
- 证据：`docs/evidence/p2/run182-ui-icon-detail-replace-fix.txt`、`run182-bug-armor-detail-icon.png`、`run182-bug-replace-custom-candidate-stock-icon.png`、`run182-bug-replace-native-candidate-custom-icon.png`。

## P2 目标轮 39/256：注册机制完善——武器类型层 + 测试/测试/测试（run183）

- 用户要求：“注册机制本来就是为了方便开发……完善一下，然后注册新风格、新武器类型、该类型下新武器，全叫测试”。
- 实现：
  - `sdk/runtime-mod/lib/mhgu.lua`：`mhgu.weapon_type(id, def)` 一等类型（name；载体 kind/class、base_id/base_kind、icon/icon_slot、model_id、默认 style、stats/levels、layout/size；`type_id` 16..65535 由宿主新 claim kind `weapon_type`（runtime_mod.c kind 12）全局占号/分配，0..15 保留 GU 原生 14 类）；`mhgu.weapon{type=...}` 继承等价字段（显式覆盖；武器 kind 必须等于类型载体）；`mhgu.style{ kinds = {"<type id>"} }` 可按类型 ID 绑定；`style_allows()` 统一校验 weapon.style / type 默认 style / style.weapons；finalize 日志加 weapon_type 计数；style content_meta kinds 带类型 ID。
  - `sdk/runtime-mod/lib/content.lua`：`icon_install` 共享状态（`state.ids`，`icon_state_has`）——同 icon path 多武器共用一个私有 descriptor 与一套钩子；类型 icon_slot 只分配一次并继承给武器。
  - `sdk/runtime-mod/lib/content_c.h`（WASM）：`RmWeaponType` + `rm_content_register_weapon_type`/`rm_content_weapon_type`/`rm_content_register_weapon_under_type`；`tests/wasm_weapon_mod.c` 注册类型 0x20（测试，kind 7/base 2）并把 0x7f02 挂在类型下，hit2 通过。限制：WASM 类型 icon 仅元数据，图标钩子/descriptor 仍由 Lua 侧/宿主后续统一。
  - 测试/示例：`scripts/real/mods/register-test/`：风格 测试（base valor、kinds={"registertest:type"}、art_slots=2、on_equip 日志）；类型 测试（class ls、base_id 0x67、icon GUI\registertest\icon、icon_slot 220、默认 style 测试、默认 stats 777/88/25/2/135/10）；武器 测试（type=类型、data_id 0x7f71、obtain.box lvl3）。
  - 无头：`test_mhgu_weapon_type`（`registry-type`）断言 `测试|测试|testreg:type|16|14|0x67|0x7f71|GUI\testreg\icon|200|200|testreg:style|testreg:style|5|true|2|2`（含共享 icon ids=2）；**1025 checks/0 failures** 双后端、leak **945/0**（见下）。
- 实机（Linux run183；真实存档副本 + 0x7f71 patch；mods 仅 register-test；`QUICKHUNT=town`）：`weapon_type registertest:type (type_id=16, carrier kind=14, base_id=103, icon=GUI\registertest\icon)`、`finalized: 1 weapon(s), 1 weapon_type(s), 1 style(s)`、`cloned base weapon kind=14 -> mod id 0x7f71`、`local piece from save kind=14 id=0x7f71`、`style registertest:style activated ... base style 0 -> 5`、`style 测试 equipped`；截图 `evidence/p2/run183-weapon-type-test.png`；log 存 `.work/wtype-test/run/log-final.txt`。
- **用户实机反馈的边界（如实记录）**：加工店→生产武器只有原版 14 类、道具箱→更改风格·狩技只有原版 6 风格，看不到“测试”。原因：本轮完成的是**注册/运行时身份**层（lookup 克隆、名称/数值/图标绑定、类型/style 元数据与占号、装备时 base 风格应用），未注入 GU 原生菜单：① 更改风格列表是 GU 6 条原生记录+8 行控件（需按 super-wzk `weapon/style/menu.rs`：0x548b7c open/0x5490fc update/0x557d78/0x54edec/0x54ee34/0x557d90/0x5c5500/0x5c55b0/0x637958/0x561270 注入自定义风格行、选择/应用/保存 style_id）；② 生产武器是 GU 14 类类别行 + 原生生产目录（需按 `weapon/trade/menu.rs`+`native.rs`：0x592fe0/0x593514 类别、0x6f2b30 open_smith、0x6f9438/0x6f53e4/0x6f8648/0x6f9b18 目录/行/详情、提交/素材等）；③ 自定义 style_id/type_id 的存档/联机同步（super-wzk profile/multiplayer）亦未接入。文档 HELP-WANTED §1/§2 与 evidence run183 已把“注册层可用 ≠ 原生菜单已显示”和下一步写清。
- 测试计数更新：1021→1025 checks、941→945 leak（新增 `test_mhgu_weapon_type` +4 checks；`test_content_icon_record` 已在 run182）。

## Forge module/plugin 上限 1024（run204，2026-12-28）

- `runtime/rt.h`：`MAX_MODULES` 128→**1024**（`MAX_PLUGINS=1022`）；`runtime/kernel.c`：新增 `MAX_REGIONS 4096` + `_Static_assert(MAX_REGIONS >= 3*MAX_MODULES + 128)`，regions 数组/两处硬编码改用 `MAX_REGIONS`；`runtime/forge.c` 修正过期 hook 文案。未改 hooks 2048 / interp 1024 / kept 2048 / 插件 guest 内存 140 MiB / scoped gates 256。
- 实机（Linux town，`.work/forge-limit` 本地 silent NRO 夹具，不提交）：改造前 130 个插件 → 126 loaded + 4 skipped；改造后 1023 个 → **1022 loaded** + `p1023: skipped, at most 1022 plugins`（1 条），无 `too many regions`/`FATAL`；加载 1022 个 ~156 ms；城镇正常（`run204-forge-1024.png`）；`Runtime Mods: 0 loaded, 0 failed`。
- 验证：`make -j12`、`make ci`（1559 双后端）等；`tests/test_cheats.c` 等模块桩随 `MAX_MODULES` 编译通过。未验证：真实带 hook/回调的 512/1022 插件包、Android/Windows、长时帧率；下一次预览版需重建。证据 `evidence/p2/run204-forge-1024.*`。

## PR #68/#69/#70 审查/合并（run224，2026-12-29）

- 合并 slamacraft 三个 PR：#70 `0165468b`（hit-settle CSV Windows `

` 修复）、#68 `ff930853`（WASM `rm_scene_submit_indexed_v1` 索引场景三角形，复用既有队列/校验，无 ABI 变更）、#69 `c23967e1`（WASM `rm_registration_error_v1` 按 callback/嵌套独立捕获 9 个同步注册错误，无堆/ABI 变更）。
- 分支无 CI checks（org Actions 禁用）；本地 `make ci` **2191** 双后端、docs 97/0、`RM_WASM=0` **1769**、`test-rmod-sdk`、`test-native-abi` v17、`test-hit-settle_csv.py` 12、`test-gu-content`、`test-actions` 2,983,473 全部通过。未验证 Windows/Android/真机/游戏内渲染；证据 `evidence/p2/run224-pr68-pr69-pr70.txt`。

## 1.0-preview 独立编号预览版发布（run223，2026-12-29）

- 版本改为 **`1.0-preview`**（独立编号，不再沿用上游 0.2x；旧 0.30.0-preview 发布后清理）；合入 PR #67 + 上游 `07c95fd0`（#573 加载文件表 15360→61440，`restable.*`/`partmodel.c`，`make gen` 重生成 390 文件、`gen.id 561a9ec084367a09`、`gamelib.id f343ac80bc29280c`）。
- 0.30 之后全部：PR #56–#66、Streamer Mode、触控/安卓输入修复、OHOS GA + 清理、数据补丁 diff3 合并、hook 写诊断、怪物事件 63/操作 63；ABI v17/导出 59 不变。
- 验证：`make ci` 2183 双后端、docs 97/0、rmod_check 24、audio 57、hit-settle 7、native-abi v17、settings-locale 6、`test-gu-content`、`test-actions` 2,983,473；Linux `66,368,751 B`/`29daca7b…`；Android `versionCode 1500`/`1.0-preview` `169,539,829 B`/`e2249f2f…`；Windows CI run `52464988090`（临时镜像）+ 本地 `mhgugame.dll` → `67,278,149`/`eca7b868701ac7f9f5ec82d523301a93444bd5b99ae6c756b429e4f667863e79`；`SHA256SUMS` `334`/`d00168f965f6682e05e011c33069ecc2ef613f6176dce0112201bca8ba58890a`。
- **未验证**：Windows/Android 真机、OHOS 构建、联机/多人、#573 实际大文件集；Mac 版不在本版。证据 `evidence/p2/run223-1.0-preview-release.txt`、[RELEASE-P2-PREVIEW.md](RELEASE-P2-PREVIEW.md)。

## PR #64 审查/合并 + OHOS GA 审查清理（run221，2026-12-29）

- PR #64 fengs2021（OHOS Graphics Accelerate 超帧/XEngine 超分/VRS/HMOS 开关，24 文件 +1422/−474，通用 framegen 未改，导出 59/v17，CI pass）→ merge `d014cebf`。
- 审查修复 `c685d241`：AppScope 名 MHGUXX-FG→MHGUXX-Relink；`MHGU_FRAMEGEN_DUMP` 调试转储改 opt-in（去掉 `|| true` 的默认 prev_image 分配与 30/60/90 帧回读写图；1=30/60/90、n>1=第 n 帧、未设/0 关）；`ohos_framegen.c` 补 `#include "ohos_framegen.h"`（`-DMHGU_OHOS` 语法检查发现 implicit 声明错误，修后 rc=0）；`FrameGen`/`Upscale` default ini 行仅 OHOS；西语 5 条误粘法语改西班牙语；注释修正。
- 保留作者设计：HAP 强制 MHGU_LANGUAGE=8/MHGU_LOCALE=zh（游戏文本简体中文，设置 UI 已存语言优先；多语言需后续启动器选择）；`settings_language` 跟随 `[Application] Language`（MHGU_LANG env 优先）。
- 验证：`make -j2`；`make ci` 2183 双后端、docs **97/0**、rmod_check 24、audio 57、hit-settle 7、native-abi v17、settings-locale 6；`test-settings`/`test-settings-panel`/`test-settings-locale`/`test-actions` 2,983,473 通过。**未验证**：无 OHOS SDK/设备（未本机 OHOS 编译/HAP/真机超帧超分 VRS；作者 SGT-AL10 实测仅超帧 117.2/120Hz 无闪烁、pacing 观感未验证）；Windows/runtime CI 见证据。证据 `evidence/p2/run221-pr64-merge.txt`。

## Android IME/手柄输入修复 + OSX-KVM 部署 + Mac 版评估（run220，2026-12-29）

- **Android 输入**：联机 Hub“仅地图可用”= 内联键盘 IME 收起未取消 → `textinput_active` 卡住 → 动作层 suppress 清空 managed 按钮（原始字地图 R3 仍通）；`host_input.c` Android `SCREEN_KEYBOARD_HIDDEN` 150ms 后 `TI_CANCEL`（Enter 不抢）+ `SDLActivity` 始终上报 shown。重置动作后右摇杆=无 reset→轴代码路径；最匹配 SDL Android `SDLDummyEdit` 缺 `setOnGenericMotionListener` 吞轴（`android/sdl_java_patch.py` 修 3 处 Java + `apk.mk` 编译补丁副本；旧 Relink fork 已有同款修复）。Linux 构建、NDK arm64 `host_input.o`、javac 全量、`obj-android/apk/classes.dex` 重建通过；无 Android 真机完整游戏测试/IME/联机 Hub，未重打包完整 APK。详见 [ANDROID-INPUT-FIXES.md](ANDROID-INPUT-FIXES.md)。
- **OSX-KVM 部署完成**：macOS Sonoma 14.8.10 (23J643, x86_64) 已安装并到桌面；账户 `elite`/`elite123`（sudo）；SSH 密码与密钥均验证，VNC `127.0.0.1:5901`、QMP `.work/OSX-KVM/qmp.sock`；VM 4GB/4vCPU + OOM guard 运行中（6h+）。**CLT 已装并验证**：`xcode-select -p` → `/Library/Developer/CommandLineTools`（clang 16.0.0/Make 3.81/git 2.39.5/Python 3.9.6/Swift 6.0.3；guest 编译运行 Mach-O x86_64/make/swiftc/git commit 通过）；未装 Xcode IDE/Homebrew/Rust/Relink 依赖；x86_64 无 Metal/GPU 直通（编译/无头测试沙箱，不能验证可玩 Metal/MoltenVK Mac 版）。**裸机黑苹果就绪（路线 A，run222，等用户重启）**：Projects 69G 已搬 nvme（校验一致）；sda3 5G macOS Base System、sda4 17G SHARED、sda5 73.3G APFS；OpenCore 1.0.8 入 ESP + Boot0002（Linux 默认优先，ocvalidate 0）；备份/回滚在 `hackintosh/backup/`；OSX-KVM VM 已正常关机。**11:47 首次启动选 macOS Base System 后 ~0.74s panic："panic occurred prior to initialization"**（未到恢复 GUI）；据 1401 `bootfix.py`/`efi_rules.json` 备好 ocvalidate 通过的 `config-debug1/2-nomat/3-bare`（仅 Lilu+VirtualSMC+`ps2rst=0`+Target 65/AppleDebug/ApplePanic/PanicNoKextDump=false+AllowRelocationBlock；MAT=0 组合；bare）+ `apply-oc-config.sh`/`collect-oc-logs.sh`（Downloads 与 `.work/OSX-KVM/hackintosh/`）；用户已应用 debug1 并于 12:22 重启；收集到 boot.efi 日志（ps2rst=0、9.3s 加载 KC、10.053s `EXITBS:START`；无 panic 文件因早期 panic 早于 NVRAM panic 日志）；OC 自身日志未落盘。新增 debug2b-nomat（MAT=0+AppleDebug=false+Target 0x51）/debug3b-bare 与 efivars 日志收集；12:31 debug2b（MAT=0）越过早期 panic，跑过 PCI 后卡 `IONVMeController.cpp` 5006/5935 assert（PM981a）；已备 NVMeFix 1.1.3（debug4-nvmefix）、+nvme=32（debug4b）、Block IONVMeFamily（debug5-block-nvme）；`nvme-fix=1` 无效；12:46 debug4-nvmefix 解决 NVMe panic；新卡点 `[IGPU1] setPowerState`（日志空、无照片）。本机无 Intel iGPU（仅 RTX 2060）；不生成屏蔽 RTX2060/核显 DeviceProperties、不加 SSDT-PNLF（NullMoth 禁止隐藏显卡；1401 单 Discrete 不 disable、非 Integrated 不加 PNLF）；用户确认 BIOS 无 Above4G（BAR1=256M/根端口 32-bit）；1401 guide：笔记本可跳过、安装可能完成，驱动阶段或卡启动文本/小 BAR 慢；先装后实测；IGPU1 卡点缺照片，下一步 npci2000→npci3000→block-nvme。GitHub 检索（详见 `evidence/p2/run222-github-scan.txt`）：无 F117-V/MACHENIKE 专属 EFI；同 GPU 参考 NullMoth #793（10875H+RTX2060 dGPU-only）；无 Above4G 证据 #75 grey screen；#803 XPS(AMI SaSetup) 用 IFR+OpenCore modGRUBShell 开隐藏 Above4G/ReBAR；最匹配 xCuri0/ReBarUEFI wiki《Enabling hidden 4G decoding》+ datasone/setup_var.efi（已下载）；NvStrapsReBar 需刷 BIOS 且本机 BAR1 上限 256MB；计划 BIOS 镜像→IFR→1 次设置重启→1 次安装（若 IGPU1 仍在单次 npci=0x3000）。**已按用户决定清理裸机并恢复原样**（ESP/启动项/NVRAM/分区/Projects/fstab/裸机临时文件；KVM 继续使用，SSH+CLT 验证；详见 `evidence/p2/run222-cleanup.txt`）。CL26 仓库仅 README 且不匹配，不采用。详见 `evidence/p2/run222-hackintosh-prep.txt`、`run222-panic-debug.md`。有头窗口已开（host `remote-viewer`，`.work/OSX-KVM/open-macos-window.sh`；关窗不停 VM）；**GPU**：`nullmoth/nvidia-macos-driver` v3.4.1 支持 RTX 2060 Mobile，但需 macOS 15.5+/26 且 guest 可见 NVIDIA PCI；当前 VM 14.8.10+vmware-svga 用不了；宿主无核显/IOMMU 未开/唯一 N 卡驱动内屏，直通会致宿主无头；仅 vmware-svga 软件渲染（CPU 编译/SSH 可用，Metal/游戏/CUDA 不可用）。路线 A 裸机黑苹果/B 单卡直通/C 换机/D 现状；驱动包/SHA256 已备 `.work/OSX-KVM/nvidia-nullmoth/`；详见 `evidence/p2/run220-osx-kvm-deploy.txt`（09:57 版）与 DEPLOY-NOTES。
- **提交后验证**：Linux `make ci` 2183 双后端/docs 94/0；Windows CI run `52366123014`（`53f57e93`）success：`23/23 COFF + 59/59 exports`、Windows 2169 checks 双后端；runtime-mods CI success；Android NDK `host_input.o`、javac、`classes.dex` 重建通过；未重打包完整 APK。
- **Mac 版**：本 fork 无 Darwin/Metal；上游 PR #59 Apple Silicon OPEN/CONFLICTING，试合 20 文件/61 hunks + fork 特有问题；本机 x86_64 无 Metal 直通，只能编译/无头测试；完整评估 `evidence/p2/run220-mac-port-assessment.txt`。建议独立 `macos` 分支，暂不直接合 master。

## 数据补丁三方合并 + 冲突合并语义完善（run219，2026-12-29）

- `rm.patch_add` 重叠字节 diff3 合并（相对原始字节）：不同字节改动自动合并、相同/当前值合并、后补丁原始字节保留前层、第三值才冲突（整段拒绝+前层保留+`RM_CONFLICT_PATCH_BYTES` 详情+F1/日志）；`[rm] patch merge:`；成功加层后 `patch_recompute()`/移除按原始+剩余改动重算；代码补丁失败回滚也 `patch_recompute()`。
- hook 参数/返回值不自动按位合并（RMW/相同值/绝对写冲突不变）；REPLACE 独占不合并（用 BEFORE/AROUND/AFTER）；怪物多订阅维持首决定。
- 验证：`make test-runtime-mod` **2183**、`make ci` 2183、leak 2183/0 与 1769/0（valgrind 0/0）、rmod_check 24、docs 93/0；Android/Windows 见最终证据。未验证：真实模组组合实机；字节级不推断多字段语义；不能强制改回原值。证据 `evidence/p2/run219-patch-conflict-merge.txt`。

## PR #66/#65 合入 + RM API 架构/防冲突 + 触控 X+A 独立图标（run218，2026-12-29）

- PR #66（hook write slots/分组冲突，merge `7e5ae649`）+ PR #65（怪物事件/操作 50→63、32→63，小怪模板/批次预检/实例 AI/组波次/对等交换，merge `0c11ae2f`）；导出仍 59、v17/992B、64B/128B 布局不变。
- 防冲突/架构：`RM_CONFLICT_CONTENT_CLAIM=6`（重复内容占用记录冲突行并在 F1 可见）；`docs/RUNTIME-MODS-ARCHITECTURE.md` §6（所有权/冲突矩阵/诊断参考/作者共存清单/边界）。
- 触控 X+A：收刀独立图标 `rxa-draw`（`gen.py` 生成 R+X+A 胶囊+特殊拔刀图形；32 套×113；移除 HUD `R+A` 叠加）；`test-touch-icons` 166735 checks/104 resolved、`test-touch-hud` PASS；`docs/TOUCH-CONTROLS.md`/`extras/touch-icons/README.md`/9 README 113 同步。
- 验证：`make test-runtime-mod` 2166 双后端、`make ci` 2166、rmod_check 24、`test-gu-content` 461/461/473/0、`leak-runtime-mod` 2166/0 与 1752/0（valgrind 0/0）、docs 93/0；Android/Windows 见最终证据。未验证：PR #65 实机/混合包/联机；无头 Linux HUD 新图标（纹理未光栅化，已 rsvg+全量光栅测试）；PR #64 OHOS 暂未合并。证据 `evidence/p2/run218-*.txt`。

## PR #62/#63 合入 + Android 手柄自动隐藏触屏（run217，2026-12-28）

- **PR #63**（Akumi-xu，+17/−1，test-only）：解释器重复范围标记计数测试；merge `5a6c2af6`。
- **PR #62**（a3905579045-alt，40 files +2820/−262）：怪物事件 50 hooks + 32 项回调内操作（128B `RmMonsterOpV1`、DRIVE 写限制、预算 64、Lua/WASM/Native；导出 59 `rm_native_monster_op_v1`；v17/992B 不变）、按实例 AI/托管行为/编解码；审查后 merge `d57bad31`。合并后：`make ci` 2018、`rmod_check` 24、`test-gu-content` 460/460/472/0、`leak-runtime-mod` 2018/0 与 skip-WASM 1652/0（valgrind 0/0）；Windows CI `23/23 COFF + 59/59 exports` / 2004 checks。
- **Android 手柄自动隐藏触屏**：`[Touch] HideWithController`（Android 默认 On，PC/OHOS 默认 Off）→ 有手柄打开时 `touch_controls_active()` 为假（触控 HUD/输入/道具栏/锁定按钮停用），断开恢复，不改写 `[Touch] Enable`；`pads_connected` 原子计数、`[touch]` 状态日志、`vpad off` 测试命令；Touch 页新增行 + 7 语言文案；无新导出/ABI。验证：`test-touch` 7011、settings/panel/locale/touch-hud；Linux `MHGU_PAD=Virtual`+`vpad` 热插拔 shown→hidden→shown 截图/日志；Off+实体手柄仍 shown。未验证：真实 Android 插拔/默认 On 实机、OHOS 真机；Linux 图标纹理未光栅化（矢量标记+日志为证）。证据 `evidence/p2/run217-touch-auto-hide.txt`、`run217-pr62-pr63-merge.txt`。

## 主播模式增强三（run216，2026-12-28）

- Custom 主题三色（RRGGBB）、每设备 opacity（30–100，替代全局 `StreamerOpacity`）、鼠标轨迹（默认 On）、KEYS/COMBO 持久化（`<config>.streamer-stats` + 重置行）、云存档面板隐私遮罩（账号/密码/状态路径，按钮仍用真值）；14 新键 + 4 更新键 7 语言；无新导出/ABI（58）。
- 验证：`make ci` 1689 双后端、docs 93/0；`test-settings`/`test-settings-panel`/`test-settings-locale`；真机 Custom 75%+轨迹+统计（stats 5/5→7/5 跨运行）、Controller 55%、云面板 On/Off 对比。未验证：Custom 浅色真机、MouseTrail Off 真机、Reset 真机点击、云状态含路径真机、Hunter 截图、摇杆点、Auto/Label、Android/Windows 实机、译文。证据 `evidence/p2/run216-streamer-extras2.txt`。

## 主播模式增强二（run215，2026-12-28）

- 鼠标移动方向盘；`StreamerTheme`（Dark/Blue/Gold/Hunter/Bright）+ `StreamerOpacity`（30–100）；`KEYS`/`COMBO` 统计（`APM x KEYS y COMBO z`）；每设备 `StreamerControllerPosition/Size` 与 `StreamerKeyboardPosition/Size`（替代 run214 全局 Position/Size）；`StreamerPrivacy` 隐私遮罩（好友码/会话码/存档等路径，设置菜单即时生效；仅本菜单）；无新导出/ABI（58）。
- 验证：`make ci` 1689 双后端、docs 93/0；`test-settings`/`test-settings-panel`/`test-settings-locale`；真机 town 5 组截图（Dark 历史/统计/鼠标盘、Gold 70% TopRight Large Compact、Controller Blue BottomRight Small、Bright 浅色、Privacy On/Off 好友码对比）。未验证：Hunter 截图、路径/会话码真机菜单、摇杆点真机、Auto/Label 实机、Android/Windows 实机、译文母语审校。证据 `evidence/p2/run215-streamer-extras.txt`。

## 主播模式增强（run214，2026-12-28）

- `[Display] StreamerPosition`（BottomLeft/BottomRight/TopLeft/TopRight）、`StreamerSize`（Small/Medium/Large）、`StreamerCompactKeyboard`（无导航/小键盘）、`StreamerHistory`（默认开：最近 8 次按下历史 + APM=最近 5 秒 presses×12；关闭清空）；手柄图新增模拟摇杆位置绿点（`host_input_pad_axes` 原始轴）；隐藏/关闭时清空历史/边沿；`binding_view` 新增 `compact_keyboard`/`stick_l`/`stick_r`；15 条新文案 7 语言；无新导出/ABI（58）。
- 验证：`test-settings`、`test-settings-panel`（Off→Auto→Keyboard、Top right、Large、Compact On、History Off + live + 回归）、`test-settings-locale`、`make ci` 1689 双后端、docs 93/0；真机 town：默认键盘历史/APM 60、TopRight+Large+Compact、强制 Controller 用环境实体手柄 B 高亮 + 历史/APM 24。未验证：摇杆位置点真机、Auto 实机切换、Label 真机、Android/Windows 实机、译文母语审校。证据 `evidence/p2/run214-streamer-overlay.txt`。

## PR #60 / PR #61 合入 + 主播模式（run213，2026-12-28）

- **PR #60**（slamacraft，2 files +21/-0，`057b4c77`，merge `23f701e1`）：`interp_add_range` 对被完全覆盖的区间跳过重复 ownership 标记；独立复核不变量/并发/压力/realloc/Android 编译通过；新增 `test_interp_ranges`；`test-gu-content` 与 PR CI 通过。非阻塞：可再补扩展后重注册被覆盖区间与 realloc 用例。
- **PR #61**（a3905579045-alt，44 files +1827/-194，`6f3497f5` 等，merge `c0746825`）：统一 Runtime Mod 控制器/HUD/怪物事件（Lua/WASM/Native）；Native 独立导出 `rm_native_register_controller_v1`（导出 57→**58**，`RmHostApi` v17/992B 不变）；事件订阅归属、8 批次/1 MiB 启动批次全部成功才激活、GU 响应/AI/intro/复制/扩展 move ID；`test-runtime-mod` **1689 checks**、`test-gu-content` 455/455/467/0、`make ci` 通过；两路独立复核无阻塞问题。非阻塞跟进：重复错误 LOG、重入测试一处 owner 映射空过、文档漂移（claim kind 列表/旧计数/Lua result/hook_slots）、`controller.combat` 与 RM hooks 12..17 互斥说明、部分安装无回滚说明、GU fixture 覆盖与 Windows `check_host_symbols.py` 复核。
- **主播模式**：`[Display] StreamerMode`（Off/Auto/Controller/Keyboard）左下角实时输入显示（键盘+鼠标或手柄；Auto 按最后设备；按住键/按钮/扳机/摇杆方向高亮；背键等列名；F1/触控编辑/屏幕触控时隐藏）；`overlay.cpp` `draw_streamer`、`binding_view` passive/face_labels、`host_input_pad_axes`/`pad_face_labels`、Display 行、7 语言、`docs/STREAMER-MODE.md`；无新导出/ABI。验证 `test-settings`/`test-settings-panel`/`test-settings-locale` + 真机 town 键盘/手柄/Auto/菜单隐藏恢复；未验证实体手柄实时高亮/Auto 切手柄、Android/Windows 实机、译文母语审校。证据 `evidence/p2/run213-pr60-pr61-merge.txt`、`run213-streamer-mode.txt`。

## 触摸组合按键的手柄/键盘触发键（run212，2026-12-28）

- Touch 页 `Combo 1..6` 新增控制器触发键（`ComboNPAD`，含背键/额外按键）和键盘触发键（`ComboNKey`）：一个输入按出多个游戏按键（`C`→`A+B`、背键→`A+X`），Touch 关闭也有效；触发输入被 claim，不再触发原 `[Keybinds]`/`[Actions]` 绑定；菜单/文本输入/布局编辑期间忽略；掩码经 `script_b` 注入（与屏幕组合按键同路径），Game actions 开关都有效。配置 `[Touch] ComboNPad/ComboNKey` + 7 语言文案；无新导出/ABI（57）。
- 验证：`make -j12`；`test-settings`；`test-settings-panel`（键盘 C/左背键捕获 + Clear + 保存 + 回归）；`test-settings-locale`；`test-actions`/`test-touch`/`test-touch-combo`/`test-host-item`；实机 town `keyev c`：`C`→`Plus` 打开游戏暂停菜单、`C=Plus` keybind + `Minus` combo 只按出 Minus（claim）；`make ci` 见 README。未验证：实体手柄/背键实机、Android/Windows 真机、译文母语审校。证据 `docs/evidence/p2/run212-combo-triggers.txt`。

## Game actions 手柄/键盘映射组合键录入（run211，2026-12-28）

- `F1 → 控制 → 游戏按键动作` 的 Controller / Keyboard scheme 在 Set / Add another 支持组合键（最多 3 个输入）：同时按住、全部松开提交；Esc 取消、Controller 8 秒无输入取消、第 4 个输入提示上限；Simple 行 claim chord 每个输入并标记输入相交 clash；Advanced 保留 ini `a+b`。
- 改动：`runtime/host_input.c`（pad 捕获同帧多键排队）、`runtime/settings_panel.cpp`（chord 队列/`action_take_chord`/松开提交/标题）、`runtime/actions.c`（Simple clash 任一输入相交）、7 语言 locale、README/GAME-ACTIONS 文档；无新导出/ABI（57）。
- 验证：`make -j12`；`make test-actions`、`make test-settings-panel`（Controller/Keyboard/Simple 三路径 + 单输入回归）、`make test-settings-locale`；`make ci` **1577** 双后端 + docs 92/0。未验证：真实实体手柄/键盘手动捕获、Android/Windows 真机、译文母语审校。证据 `evidence/p2/run211-action-chords.txt`。

## PR #58 合入（run210，2026-12-28）

- **#58（Akumi-xu，merge `a149ffcb`）**：贴图场景特效可选中心深度采样 `RM_SCENE_CENTER_DEPTH_V1`（128）；center/soft/rim 共享 sampled pass，未 opt-in/MSAA/不支持视图保持硬件深度；图集上传改 staging ring、prewarm 预编译 sprite 管线；零 alpha/零覆盖 discard、非加色写目标 alpha；无结构/ABI/导出变化（导出仍 57）。
- 验证：`make ci` **1577 checks** 双后端（+13）、`test-gu-content` 371/371/383/0、`test_rmod_check` 22、native-abi/layering/docs 92/0；`make leak-runtime-mod` 正常 **1577/0** / skip-WASM **1324/0**；Android 交叉编译通过；作者 Retroid Pocket 5 设备数据（高 overdraw 47.35→57.25/56.70 fps 等）；本机未实机/未 MSAA。证据 `evidence/p2/run210-pr58.txt`。
- 0.30.0-preview 发布早于 #56/#57/#58；下一次预览版需重建。

## 历史发行版本/标签清理（run209，2026-12-28）

- 按用户要求清理堆积的发行版本：删除 4 个旧 preview release（`0.25.0-preview`、`0.26.0-preview`、`0.27.0-preview`、`0.29.0-preview`）及其 tag/资产；删除其余 **95** 个远端旧 tag（上游 `0.9`–`0.23.2` 等），合计删远端 tag **99** 个；删除本地旧 tag **105** 个。
- 清理后：`git ls-remote --tags origin` 仅 `0.30.0-preview`（annotated tag → `ee1682c0`）；`gh release list` 仅 `0.30.0-preview`（pre-release，第六版）；`git ls-remote --heads origin` 仅 `master`。备份名单见 `evidence/p2/run209-removed-tags.txt`；旧版本记录仅历史留档、不再提供下载。
- 后续约定：发布新预览版时顺手清理旧 preview release/tag，只保留当前最新一个发行版；`git describe` 之后按 `0.30.0-preview` + 距离计算。

## PR #56/#57 合入（run208，2026-12-28）

- **#56（Akumi-xu，merge `48c3e100`）**：Android Vulkan 帧时间/场景 FX 预编译/有序退出；4 文件 +131/−37；无 mod ABI/桌面调度变化；作者 Retroid Pocket 5 实测首分钟 44.37→59.69 FPS、显示 P99 33.47→16.92 ms；本机 Android 交叉编译通过（`android_rc=0`）。
- **#57（a3905579045-alt，squash `0a015cba`）**：通用 RMS1 外部武器风格模块（Lua/Native/WASM；`rm_native_register_style_module_v1`，导出 56→**57**；普通 JSON 仍纯数据；清单/重定位/回调范围/init hooks 校验与回滚；独立 frame/draw 通道；可选 guard/remote）；无内置内容/转换器/feature；PR 分支历史含已撤回 #51，已用 squash 避免进入 master 历史（测试树 `4edc9761…` 与 GitHub squash 树一致）。
- 验证：`make ci` **1564 checks** 双后端（+18）、`test-gu-content` 371/371/383/0、`test_rmod_check` 22、native-abi/layering/docs 92/0；`make leak-runtime-mod` 正常 **1564/0** / skip-WASM **1311/0**；SDK 示例构建 RMS1 428 B；Android 交叉编译通过；Windows CI run `52256361301` 验证构建；未做 RMS1 真实游戏/真机/联机验证。
- 0.30.0-preview 发布早于 #56/#57；下一次预览版需重建。证据 `evidence/p2/run208-pr56-pr57.txt`。

## 0.30.0-preview 第六预览版发布（run207，2026-12-28）

- **范围**：0.29.0-preview 之后 master 全部：PR #47–#55、run204 Forge 上限 1024/1022、run205 #41/#48 清理、run206 #54/#55（**发布后 master 又合入 PR #56/#57，下一次预览版需重建；旧 preview 0.25–0.29 的 release/tag 已于 run209 清理**）；导出 52→**56**；ABI 17/992 B 不变；`ports`/内置 port/转换器/磁斩锤专用 API 移除（0.29→0.30 不兼容项见 `RELEASE-P2-PREVIEW.md`）。
- **资产**（`dist/`；见 `RELEASE-P2-PREVIEW.md` 与 `evidence/p2/run207-*`）：
  - `Linux-MHGUXX-Relink.0.30.0-preview.tar.gz`：65,956,279 B；sha256 `074ac26f2a2b7aa961ec078183e50470d53177a558d5796e5788e8e3a1945407`；`tar -tzf` 通过；解包实机 town 冒烟（`MHGUXX-Relink 0.30.0-preview`、`Runtime Mods: 0 loaded, 0 failed`、`run207-linux-smoke.png`）。
  - `Windows-MHGUXX-Relink.0.30.0-preview.zip`：66,814,521 B；sha256 `c67faf5b7731c3a2fa1319a8c6e2e66538e4d79817122d4228a3ea6cc7c7938a`；CI `52247620286` success（tag `0.30.0-preview`，commit `3732fa1b`）+ 本地交叉 `mhgugame.dll`（98 MB；gamelib.id `a40a39ccca237293`；PE 导入 `mhguxx-relink.exe`、导出 `mhgugame_tables`/`mhgugame_cpu_needs`）；`unzip -t` 通过；未实机。
  - `Android-MHGUXX-Relink.0.30.0-preview-arm64.apk`：168,950,725 B；sha256 `5cba20ef7f67028933c27b4e05769129cac6e0ec1ef51d0ac7c3aa6e6b0ca505`；package `io.github.morerokk.mhguxxrelink.preview`、versionCode **1495**、versionName `0.30.0-preview`、debug 签名；未真机。
  - `SHA256SUMS-0.30.0-preview.txt`（自身 sha256 `ca2f6f23066dd755a02cf7836203b1e03d3c9f7397fede1d419727a5e4da1e56`）；GitHub pre-release `0.30.0-preview`；tag 指向最终发布文档提交。
- **基线**：`make ci` 1546 双后端、test-runtime-pcm、gu 371/371/383/0、rmod_check 22、leak 1546/0 正常 / 1298/0 skip-WASM、导出 56、docs 92/0。
- **未验证/限制**：Windows/Android 真机；联机双客户端；#54/#55 作者 Windows 离线/ARM64 编译；run205 后通用内容逐项实机回归；沿用现有 `generated/`（`make dist` GEN_ID 守卫已知差异）。证据 `run207-0.30-preview-release.txt`。

## PR #54/#55 合入（run206，2026-12-28）

- **#54（Akumi-xu）**：V2 怪物控制器可选姿态/相机快照（`pose_joints` ≤64，`rm.monster_pose_v1`/`rm_monster_pose_v1`/`rm_native_monster_pose_v1`；导出 55→**56**；ABI 17 不变；终结动作期间继续采样；packet 6076→9228 仅声明时）。
- **#55（Akumi-xu）**：PCM 可选叠加峰值保护 `RM_PCM_SET_MIX_GUARDED`（11；沿用现有配置/命令/三端入口；无新导出/ABI；约 5ms 联动衰减、考虑相消、不重写已混信号）。
- 冲突：`sdk/runtime-mod/rmod_check.py` 保留 run205 清理结果并加 `monster_pose_v1`。
- 验证：`make -j12`；`make ci` **1546 checks** 双后端（+1）；`test-runtime-pcm` 通过；`test-gu-content` 371/371/383/0；`test_rmod_check` 22；`test-native-abi`、layering、docs 92/0；导出 56；`make leak-runtime-mod` 正常 **1546/0** / skip-WASM **1298/0**。作者 Windows 60fps 离线任务与 ARM64 编译验证；本机未跑 Windows/Android 真机、未联机；详见 `evidence/p2/run206-pr54-pr55.txt`。

## 清理 PR #41/#48 遗留（run205，2026-12-28）

- 按 `PR-AUDIT-GENERAL-API.md` 的审查，删除 PR #41 全部内置 GU 内容 ports（`runtime/gu/src/ports/` 254 文件 + `Cargo.toml` 14 features + `ports` content 字段 + `gu_hud`/伤害数字/overlay 通道 + `sdk/runtime-mod/converters/` 离线 port 管线 + `tests/test_mhgu_ports.py`/`gu_ports.py`/`gu_content_replay.py` + `test-gu-replay`），以及 PR #48 磁斩锤专用公开接口（`game.magnet_spike`、Lua/WASM `magnet_spike_v1`/`magnet_spike_command_v1`、native `rm_native_magnet_spike_v1`/`rm_native_magnet_spike_command_v1`、`RmMagnetSpikeV1`/`RM_MS_*`、`gu:magnet_spike`；导出 57→**55**，WASM 事件号 15 移除）。
- 保留：#48 通用 monster world/hit_detail/flight/probe/target/controller 等 API、#49 通用 combat/pose/action 扩展、#25/#27/#30/#34 通用内容/自定义招式/狩技/工房/怪物回调、#45/#46/#47 通用着色器/场景/HUD；#42 离线导出随 `converters/` 移除。
- 验证：`make -j12`；`test-gu-content` 通过（371/371/383/0 hooks）；`test-runtime-mod` **1545/0** 双后端；`test-rmod-sdk`（`test_rmod_check.py` 22）；`test-native-abi`、`test-layering`、`test-settings`/`panel`/`locale`、`test-cheats`、`make ci`；docs 92/0；`make leak-runtime-mod` 正常 1545/0 / skip-WASM 1297/0；清理后 Linux 实机城镇启动冒烟（`evidence/p2/run205-cleanup-*`）。

## PR #47/#48/#49 合入（run203，2026-12-28；0.29 发布后）

- #47 WASM 前景 HUD；#48 怪物控制器 10–26/磁斩锤/world/Frontier 工具（导出 52→56）；#49 Akumi-xu 战斗回执 + 姿态/命中链扩展（导出 →**57**）。
- #49 与 #48 冲突 13 文件；语义合并（作者随后推送 rebase 合并提交 `8c18cf3c`，master 再按作者最终语义合入）：动作 **27–30**（原 10–13 重映射）、`jump_slain` 新键与 #48 数字 `air_slain` 并存、`on_slain` 多段、`AIR_STEP`/`FLIGHT`/`FOLLOW` 每帧互斥、`combat` 合计复用世界事件伤害入口、`elemental_damage`/`pose_pair`/`air_step`/`reaction_guard`/`grip_joint`/`strike`/`carry`/`impact_from`/`pose_track`/`grip_slam.gravity` 与 #48 flight/world/impact/target 共存；`RmMonsterActions`/`Packet` 内部布局 world@3460/4648、combat@4816/6004（总 4888/6076），`gu_monster` 兼容 actions-only/world-only/full。
- 测试：`make ci` **1559 checks** 双后端（+85）；`make leak-runtime-mod` **1559/0** 正常 / **1299/0** skip-WASM（valgrind 0/0）；`make test-gu-content` 通过（379/379/384/0 hooks，+3）；`test_rmod_check.py` **23**；`test_mhgu_ports.py` **25**（1 skipped）；settings-locale 6；test-settings-panel；native-abi v17；docs 91/0；导出 57。
- 未完成：合并后实机狩猎（PR 作者 Windows x64 单机 Lunagaron 验证；本机 Linux 只做构建/无头/嵌入 GU 测试）；`air_slain` 双形态/combat/element/pose/air/grip 实机复验；Android/联机；`test-gu-replay` 缺 `verify_equipment_registry` 跑不了（既有，CI 不含）；下一次预览版（含 #47/#48/#49）尚未构建。
- 证据：`evidence/p2/run203-pr49-merge.txt`。

## 虚拟按键/触摸 API 通用化（run201，2026-12-28；0.28 撤回，0.29 重新发布）

- **0.28.0-preview 撤回**：release 与 tag 已删除（该版虚拟按键仅 `down/pressed/visible`，无法做轮盘/滑块，且 `visible=false` 同时禁用命中）；0.29.0-preview 重新发布。
- **虚拟按键 v2**：`spec` 新增 `hit`（与 `visible` 分离：`visible=false,hit=true` 隐身触控区、`visible=true,hit=false` 仅展示）；`state` → `down/pressed/released/canceled/visible/hit/inside/pointers/x/y/start_x/start_y/dx/dy`（沿读取后清零；每按钮≤16 捕获指针、主指针=最早仍按住；`dx=(x-start_x)*aspect, dy=y-start_y`）；捕获后移动任意位置、松开任意处释放；菜单/输入/聊天/布局编辑/FocusLost → canceled；`buttons` 仍可选喂游戏键。捕获鼠标移动被按钮消费、不转镜头/游戏。
- **原始触摸/指针流**：`runtime/touch_track.c/.h`（≤10 指针 + 64 事件环；真实手指 source=0 + 桌面左键 source=1；`down/move/up/cancel`；窗口比例 + dx/dy 高度单位；非活动状态清空）；Lua `rm.touch_points()`/`rm.touch_events(max)`；WASM `rm_touch_points/events`（8/9 doubles 每行）；native `rm_native_touch_stream_v1`（24B；point 32B/event 36B；`runtime/mod_native_touch_stream.h`）。
- **Native/WASM**：`rm_native_touch_button_v2`（40B abi=2；spec 56B flags visible/hit；state 40B 轨迹/沿/inside/pointers；0.28 的 v1 移除）；WASM `add/set` 加 `hit`、`state` flags 扩到 bit6、`state2(geo,pointers)`；导出 50→**52**（v2 + stream）。
- **测试**：`tests/test_touch_buttons.c` 重写（轨迹/沿/多指/主指针切换/鼠标捕获/隐身与仅展示/`set`/owner/原始流 64 环/reset）；无头 **1474**（+3）：`touch-button-test` 隐身 `hit=true` 轮盘按钮（press/move/release/cancel/remove）+ `touch-stream-test`（`rm.touch_points/events` 鼠标 down/move/up）+ native/WASM fixture + `test_native_abi` 40/56/40 + 24/32/36；`make ci` 1474、leak **1474/0** 正常 / **1283/0** skip-WASM（valgrind 0/0）、gu 376/376/381/0、settings-panel 通过；导出 52。
- **真实游戏 run201**（Linux town，`.work/wheel` 本地探针，不提交）：`visible=false,hit=true,size=0.8` 隐身触控区 + `rm.ui_panel(hud)` 自绘轮盘；鼠标按下 `wheel OPEN hit=true vis=false raw_points=1 raw_events=1` → 右上 `TRACK x=0.63 y=0.50 dx=0.12 dy=0.00 inside=true pointers=1 sector=right` → 上 `TRACK ... dx=0.00 dy=-0.13 ... sector=up` → F12 截图（`run201-wheel.png`，无宿主默认按钮、轮盘上扇区高亮）→ 松开 `wheel CLOSE sector=up dx=0.00 dy=-0.13`；无 error。
- **未验证/边界**：Android/OHOS 真机多指/触屏；WASM/native 实机；与内置触控/菜单手势重叠；64 事件溢出丢最旧；按钮坐标窗口比例不随 4:3 黑边对齐。
- 证据：`evidence/p2/run201-touch-general.txt`、`run201-wheel.png`、`run201-wheel.log.txt`；`run199` 为撤回的 0.28 旧版记录（已被本项取代）。

## 0.28.0-preview 撤回；0.29.0-preview 第五预览版发布（2026-12-28）

- **0.28.0-preview**：曾发布后按“虚拟按键 API 需更通用”撤回——GitHub release 与 tag `0.28.0-preview` 已删除，不再提供资产。
- **0.29.0-preview**（上一版预览版；release/tag 已于 run209 清理，仅历史留档；代码=`edc9bfd1` + 发布文档提交）：内容 = 0.28 的 PR #37–#46 / run185–199 + **run201 虚拟按键/触摸通用化 + 原始触摸流**（导出 52；基线 1474/1474·1283）。**0.29 之后 master 已合入 #47/#48/#49（run203，导出 57，基线 1559/1559·1299）；下一次预览版待重新构建。**
- 资产（见 `RELEASE-P2-PREVIEW.md`）：
  - `Linux-MHGUXX-Relink.0.29.0-preview.tar.gz`：66,055,815 B；sha256 `d24d9d694464164c9a0cffa302cd6a1bd3faa7cecff0d09660217fe31516f160`；`tar -tzf` 通过。
  - `Android-MHGUXX-Relink.0.29.0-preview-arm64.apk`：169,180,101 B；sha256 `85525d9c57eab890595b89d03fb7a8255f5216dc54dd466687b4d83d86b050b5`；`package io.github.morerokk.mhguxxrelink.preview`、`versionName 0.29.0-preview`、`versionCode 1467`、`arm64-v8a`、debug 签名；`aapt2`/`apksigner` 通过；未真机。
  - `Windows-MHGUXX-Relink.0.29.0-preview.zip`：66,999,418 B；sha256 `7d4238a41c0823da9aade41549f8de48e4cf9471fe7e2783dc4b50b76d94169f`；CI `52167887956` success + 本地交叉 `mhgugame.dll`（同 gamelib.id `a40a39ccca237293`）；`unzip -t`/PE 导入导出/版本串通过；未 Windows 实机（CI run `52167887956` + 本地交叉 `mhgugame.dll`；未 Windows 实机）。
  - `SHA256SUMS-0.29.0-preview.txt`；GitHub pre-release tag `0.29.0-preview`。
- 验证：`make ci` **1474 checks** 双后端 + `test-touch-buttons` + `test-mod-shaders` + audio 57 + docs 91/0 + hit-settle 7 + rmod_check 22 + test_mhgu_ports 20 + settings-locale 2+6 + native-abi/layering；`make leak-runtime-mod` **1474/0** 正常 / **1283/0** skip-WASM（valgrind 0/0）；`make test-gu-content` 376/376/381/0；`make test-settings-panel` 通过；导出 **52**；Linux 冒烟 run202（`MHGUXX-Relink 0.29.0-preview`、town、`Runtime Mods 0/0`）；Android badging/apksigner；Windows `unzip -t`/PE 导入导出/版本串；`runtime-mods` CI（tag/master）见 Actions。
- 说明/边界：4:3 模组 `aspect-43` 仍不随仓库/发布包（单独交付下载目录）；Windows/Android/OHOS 真机未运行；OHOS HAP 未附；`generated/` 沿用现有版本；外部模组不打包；完整未验证项见 `RELEASE-P2-PREVIEW.md`、P2-HELP 与 `run201-touch-general.txt`。

## 0.27.0-preview 第三预览版发布（2026-12-27）

- 同步：`master` fast-forward 到 `60a98e05`（origin PR #31–#36）→ 合并 `upstream/master` `682d7dba`（0.24.2→18 commits），merge commit `e7c3e448`；备份分支 `backup/pre-upstream-0.24.2`。冲突解决见 `docs/STATUS.md` 的 upstream sync 条目（`framegen.c/h` 拆分 `ohos_framegen.c/h`；vk/fsr/config/settings/locale/tests/exec 合并）。
- tag/commit：`0.27.0-preview`（发布说明/资产提交在 tag 上；代码=`e7c3e448` + release docs `f6425eed`）。
- 发布资产：
  - `Linux-MHGUXX-Relink.0.27.0-preview.tar.gz`：55,497,825 B；sha256 `642bdc50f40a7ac1414a58f410f57ada5916685368ed8709b6e9a604062cff91`（`make -j8 VERSION=0.27.0-preview` + `tools/dist.py`，含 `runtime/gu` ARM32 Rust 镜像；updater 0.27.0-preview）。
  - `Windows-MHGUXX-Relink.0.27.0-preview.zip`：56,360,314 B；sha256 `8bf6870d663ba3486ebd088e1188d421ebe64d7bcc051ae2dbc55fc5c0396fe7`（`windows-runtime.yml` tag 0.27.0-preview run 52062340925 success → `windows-runtime-no-gamedll`；`gamelib.id a40a39ccca237293`；本地 clang/lld 交叉编译 generated C + gamelib_entry → `mhgugame.dll` 98M；`dist.py windows`；`unzip -t` 通过；不含游戏文件/`vulkan-1.dll`）。
  - `Android-MHGUXX-Relink.0.27.0-preview-arm64.apk`：158,431,873 B；sha256 `2ffd3cfd52e4bee09913352e60542792b2e00b6122dc049971a0e7f26861d40c`（`make PLATFORM=android ABI=arm64-v8a VERSION=0.27.0-preview APP_ID=io.github.morerokk.mhguxxrelink.preview`；versionName 0.27.0-preview、versionCode 1411、package `.preview`、debug 签名、arm64-v8a；`apksigner verify` 通过；未真机实测）。
  - `SHA256SUMS-0.27.0-preview.txt`；源码 tag 归档由 GitHub 生成。
- 验证：`make ci` **1291 checks** 双后端 + audio-pack 57 + docs-links **89/0** + hit-settle-csv 7 + rmod_check 0/0 + test-layering + native-abi v17；`make leak-runtime-mod` **1136/0**（valgrind 0 errors/0 leaks）；`make test-gu-content` 通过；`make test-settings-panel` 通过；Linux 冒烟 run184（quest 404 出发 area 4、60fps、无错误）；Windows CI run 52062340925 success；Android 构建/apksigner 通过。
- 边界：`test-gu-replay` 未跑（需外部 Unicorn/上游夹具/main.elf）；Windows/Android 未真机；OHOS HAP 未附；`generated/gen.id` 遗留仍沿用现有 generated（dist.py 直打包）；内置注册内容/怪物/风格菜单的真实游戏逐屏验证仍待；旧克隆注册路径菜单注入仍缺（详见 HELP-WANTED）。

## Forge 窄桥实机验证与硬化（run185，2026-12-27）

- 文档：新增 [`FORGE-COEXISTENCE.md`](FORGE-COEXISTENCE.md)（不做全量桥的决定；三座窄桥：Forge 原样共存、`rm_native_forge_v1` scoped companions、旧 SDK 内容共存；F1 Forge/Runtime 分列；`MHGU_DISABLE_FORGE=1` 安全启动；Forge→RM 迁移对照；待补全）。
- 代码：
  - `runtime/loader.c`：`scoped_symbols` 允许标准 Forge 预设的 **DT_INIT**（须对齐且在自身 text 内）；`init_array_sz`、TLS、`onNvn*` 仍拒绝。
  - `runtime/forge_scoped.inc`：首次 tick 先调用 `m->init` 再 `onLoad/onInit/onUpdate`；`forge_finish_staging` 输出 `N companion(s) staged`；`stage/asset/views/tick` 失败路径日志；`asset` 支持 `app:/nativeNX/...` 与 `rom:/nativeNX/...` 并拒绝重复 guest 路径；`views` 强制互不重叠；`MHGU_DISABLE_FORGE` 下拒绝 stage（`-4`）。
  - `runtime/forge.c`：`MHGU_DISABLE_FORGE=1`（`on/true/yes`；`0/off/false/no` 关）跳过全局 Forge `.nro` 插件加载并拒绝 companion stage，保留 Forge 内置菜单/RM/内置 GU 注册；日志 `[forge] MHGU_DISABLE_FORGE=1: ...`。
  - `runtime/mod_native_scoped.h`：注释补 DT_INIT/asset/views/安全启动。
- 实机（Linux，`f1934e4d` + 本轮改动；真实存档副本；测试夹具为本地 `.work`，不提交）：
  - **companion-only**：`stage` `forgebench`/`hookbench` 成功（`staged #1/#2`、`2 companion(s) staged`）；`forgebench` `forge_onInit` 真实运行（`[bench] ... sum=6666686239140`）；`hookbench` 经 scope gate hook `main+0x67254`（`hooked calls=2000000`）；`active #1/#2`、`tick -> 0`、`stopped #1/#2`、`stop -> 0`。
  - **发现/修复**：首跑 `stage bench=-4 hook=-4`——原 `scoped_symbols` 拒任何 `m->init`，标准预设（`_init = init`）全被拒；现放行对齐 text 内 DT_INIT 并调用。
  - **全局 + companion**：`mods/ForgeBench/.../forgebench.nro` 全局加载；companion 同名 `stage` 返回 `-2`（`a global Forge plugin with that name is already loaded`）不覆盖；`hookbench` companion 仍正常。
  - **安全启动**：`MHGU_DISABLE_FORGE=1` → 无 `[forge] plugin`/无 `[bench]`、companion `stage -4`、`Runtime Mods: 1 loaded, 0 failed`，游戏正常到城镇（`quickhunt in town`、59–60 fps）。
  - 证据：`evidence/p2/run185-forge-narrow-bridge.txt`、`run185-forge-*.log.txt`、`run185-forge-companion.png`。
- 边界：仅 Linux + 本地测试 NRO；Windows/Android/OHOS companion 未实测；本地 ForgeBench/hookbench/预设/NRO 不提交（`poc/forge-bench` 仅源码；预设来自外部项目）；仍是窄桥，无全量 Forge 兼容、无热卸载/回滚。
- 附带修复：上游同步合并后 `ja/fr/de/ru` 缺 `Forge menu scale (%)`/`Frame generation`/`Light`/帮助/`Between 50 and 300` 6 个键（`make test-settings-locale` 失败）——补齐四语条目并保持与 es 同序；`tests/test_settings_locale.py` 通过（字体覆盖 OK）。PR #37–#39 后 `make ci` 测试计数为 **1318 checks**（0.27.0-preview 发布时为 1291），leak 为 **1157/0**（发布时 1136）。
- 基线：`make ci` **1318 checks** 双后端 + audio 57 + docs-links **91/0** + hit-settle-csv 7 + rmod_check 0/0 + layering + native-abi v17；`make leak-runtime-mod` **1157/0**；`make test-gu-content`/`test-settings-panel` 通过（本轮重新验证见下）。

## PR #40/#41 合并与验证（run186，2026-12-27）

- 同步 origin：`master` fast-forward `54ba1584`（PR #40，Akumi-xu：scoped monster projectiles / dynamic hit volumes / joint & material controls；`rm_native_monster_action_v1`、`rm_native_monster_action_state_v1`；宿主导出 **44 项**）。
- PR #41（a3905579045-alt）审查并合并：`Runtime Mods: integrate optional GU content ports and offline MH4G and Frontier PC converters`。
  - 351 files（255 Rust / 47 JSON / 15 Python / 10 txt / 10 toml）+85,021/−41；无二进制/游戏数据/存档；MIT notices 更新；PR CI `runtime-mods` run 52109385846 success；本地 `git merge --no-ff pr41` → `28fe8828`（无冲突）。
  - 内容：`runtime/gu/src/ports/` 可选控制器与伤害数字 HUD（默认 `frontier-maps` 70、`mh4u-maps` 60、`frontier-equipment`、`mhgu-utilities`、`tonfa` 17、`magnet-spike` 16；feature-gated `accel-axe`/六极之型/`tarnished`/六个怪物包）；`ports` 清单校验、低编号原版武器/原生派生；`sdk/runtime-mod/converters/` 离线导入与 4G/边境 PC 转换（需自备游戏数据/上游 mhgu-mods；不随包分发资源）。
  - 默认无内容声明 `ports` 时行为保持原版；feature-gated 控制器默认不编译。
- 本地验证（Linux，PR #41 树 + merge）：`make -j8` OK（Rust `relink-gu` 1m16s + 链接）；`make ci` **1340 checks** 双后端 + audio 57 + docs **90/0** + hit-settle 7 + rmod_check 22 + **test_mhgu_ports 18** + layering/native-abi；`make leak-runtime-mod` **1166/0**（valgrind 0/0）；`make test-gu-content` OK（376/376/381 hooks 等）；`test-settings-panel`/`test-settings-locale` OK；真实游戏 run186：无 mod 城镇、60fps、`Runtime Mods 0/0`、无 error（`evidence/p2/run186-pr41-smoke.*`）。
- 边界：PR 作者注明可选游戏数据回放、生成绑定后的控制器构建、完整实机行为未验证；run186 仅无 mod 城镇冒烟；可选 ports/转换产物/伤害数字 HUD 的真机逐项验证、生成绑定/features 重编译、旧内容与新 ports 混用矩阵仍待（见 `P2-HELP-WANTED.md`）。

## 内置字体与模组自定义 UI 字体（run187，2026-12-27）

- **需求**：用户要求启动器/宿主内置字体（不再依赖外部/系统字体导致缺字问号；用 JetBrains Maple Mono + emoji 字体），并补模组加载自定义字体（模组画 UI 用）。
- **实现**：
  - `extras/fonts/JetBrainsMapleMono-Regular.ttf`（18 MB，OFL；Fusion-JetBrainsMapleMono；主 UI 字体：拉丁/中文/日文/西里尔/Nerd 图标/符号）、`extras/fonts/NotoEmoji-Regular.ttf`（887 KB，OFL；Noto Emoji 修改版：单色 emoji + BMP PUA 别名，`tools/remap_emoji_font.py`）、保留 `extras/mhguxx-relink-cjk.otf`（韩文/回退）；`THIRD_PARTY_NOTICES`/`extras/fonts/README.md` 记录许可/修改/哈希。
  - `runtime/overlay.cpp`：主字体优先内置 JetBrains（缺才退回 Forge 模组字体/ImGui 默认）；合并顺序 Forge CJK → 内置 CJK → Noto Emoji → 逐语言系统回退（仅探测缺字时）；`overlay_init_early` 同样先用内置字体；日志打印 bundled 字体/CJK/emoji。
  - Emoji 与 Forge ABI：ImGui 保持 16 位 `ImWchar`（`forge_imgui_thunks.inc` static asserts 全部通过）；`third_party/cimgui/imgui/imgui.cpp` 的 `ImTextCharFromUtf8` 局部补丁把 U+1F000..U+1FAFF 映射到 BMP PUA U+E000..U+EAFF；`NotoEmoji-Regular.ttf` cmap 加同批 PUA 别名（字形/名称/许可不变）。颜色 emoji（CBDT/CBLC）不支持；ZWJ 序列不整形。
  - 打包：`Makefile`（`BUNDLED_FONTS`/`BUNDLED_FONT_SRC`/`cjkfont`/`licenses/OFL-*.txt`）、`tools/dist.py`、`android/apk.mk`（assets）、OHOS `Index.ets`（rawfile → MHGU_HOME 全部拷贝；rawfile 带三字体）、Windows workflow 随 `build/.` 打包。
  - 模组自定义 UI 字体：`runtime_mod.h` `RmUiFontOps`/`rm_ui_font_bind`/`RM_UI_FONT_MAX 16`；`runtime_mod.c` 归属/加载（`rm_host_ui_font_load_file` 直接读模组目录相对路径 ≤64 MiB，不受 `asset_read` 8 MiB 限制）、`rm_host_ui_font_load_mem/load_builtin/use`、`rm_native_ui_font_v1` 可选导出（`RmNativeUiFontV1`: `load_asset/load_builtin/load_memory/use`）；`overlay.cpp` 16 槽位 ImGui 字体（`font_merge_at` 合并 CJK+emoji+ImGui 默认拉丁回退；`PushFont(font,size)`）；`runtime_mods_ui_panel_font` + 面板/HUD 回调前后 push/pop；帧内 draw 回调加载被拒绝。Lua `ui_font`/`ui_font_raw`/`ui_font_use`；WASM `rm_ui_font`/`rm_ui_font_builtin`/`rm_ui_font_memory`/`rm_ui_font_use`；`rmod_check.py` KNOWN_API；`examples/ui-font`；`docs/RUNTIME-MODS-API.md` §3.6.1 + §9；导出 44→**45**。
  - 测试：`tests/test_bundled_fonts.py`（6 tests：哈希/源/许可/覆盖/打包/API 接线，`make ci` 的 `test-settings-locale` 运行）；`tests/test_runtime_mod.c::test_ui_font_api`（fake ops + Lua fixture：`@jetbrains` 20px→#3、200B raw 14px→#4、坏内置/他人句柄拒绝、`ui_font_use` 绑定面板字体、native 导出版本/空 API 错误；+6 checks → 1346）；`tests/wasm_p4_mod.c` 调 `rm_ui_font_use(0)`/`rm_ui_font_builtin("jetbrains")` 验证 WASM import 注册（headless 返回 0）；`rmod_check ui-font` 0/0；`test_rmod_check` 的 bindings/host 校验通过。
- **本地验证**（Linux x86_64，工作树基于 `22b70dc2`）：
  - `make -j8` OK；`make ci`：**1346 checks** 双后端 + audio 57 + docs **90/0** + hit-settle 7 + rmod_check 22 + test_mhgu_ports 18 + settings-locale（2+6）全绿；`make leak-runtime-mod`：**1346/0**（正常）/ **1172/0**（skip WASM；valgrind 0/0）；`test-gu-content`、`test-settings-panel` OK。
  - 真实游戏 run187（保存副本，`MHGU_QUICKHUNT=town`，60 fps）：日志 `font bundled JetBrains Maple Mono, 12 px; ... CJK glyphs bundled mhguxx-relink-cjk.otf; emoji bundled NotoEmoji-Regular.ttf`；`ui-font` 示例 `ui font #3/#4/#5`、`font-asset` 本地模组 `ui font #1/#2`（资产 `assets/emoji.ttf` + `asset_read`+`ui_font_raw`）；`Runtime Mods: 2 loaded, 0 failed`；无 `[rm] ui font:` 错误/FATAL/error。截图 `evidence/p2/run187-mod-ui-font.png`（22px JetBrains：中文/日文/韩文/俄文 + 😀👍✨❤⭐🚀🎮 单色 emoji；14px 正文字体）、`run187-bundled-host-ui.png`（F1 宿主 ImGui 面板中文用内置 JetBrains）；日志 `run187-mod-ui-font.log.txt` / `run187-bundled-host-ui.log.txt`；说明 `run187-fonts-and-mod-ui-fonts.txt`。
- **边界**：Android/OHOS/Windows 实机未跑（仅打包接线；Windows workflow 未触发）；颜色 emoji 不支持；ZWJ 组合序列不整形；U+1F000..U+1FAFF 之外补充平面字符未映射；CJK 生僻字/其他脚本仍可回退系统字体；模组字体仅 RM 自绘 UI（F1 设置行/Forge 插件 UI 用各自字体）、进程内常驻/最多 16、不可热卸载；Forge 插件字体/emoji 文本真实回归未跑（ABI static asserts 通过）。详见 `evidence/p2/run187-fonts-and-mod-ui-fonts.txt`。

## PR #42 合并与验证（run188，2026-12-27）

- **PR**：MHRelink/MHGUXX-Relink#42，a3905579045-alt，`Runtime Mods: export Frontier monster motions and controller timelines, resolve shared weapon timing`；16 files +1000/−43（离线转换器/文档/测试；无运行时/ABI/导出/游戏数据/二进制）。原提交 `9f16f9a9`；作者随后把 master（含 run187 字体/CI 提交）合并入分支 `7fc18b65`（与本地 merge `00cab421` 树内容一致）；PR CI（合并后 head）与本地验证通过后经 GitHub merge 标记 MERGED。
- **内容**：`--frontier-monsters`（明文 PAC→FSKL/LMT/type-2 FX 时序 + 四只怪物 `controller.json`；`build_port_tools.py` 增建 `frontier-monsters` + `frontier-monsters.json`）；磁斩锤 `--frontier-motions --with-parts` 输出 `w13w.json`；`resolve_clocks`（跨片段 `continuation`、1498 不可达、换手/武器片段边界）；`has_parameters` 识别 ECD 封装（`mhfdat.bin` ECD 时不用它）；控制器计数 `em130` 215/44、`em146_b` 84/2、`em095_c` 130/32、`em158` 210/21；MIT 归因（mhgu-mods 增补 weapon part/monster motion）/README/SDK 文档更新；`tests/test_mhgu_ports.py` 18→20（`test_monster_controllers`/`test_monster_pacs`）。
- **本地验证**（Linux x86_64；合并树 `00cab421`）：`python3 tests/test_mhgu_ports.py` **20 tests OK**；`make ci` **1346 checks** 双后端 + audio 57 + docs **90/0** + hit-settle 7 + rmod_check 22 + **test_mhgu_ports 20** + settings-locale(2+6)；`make leak-runtime-mod` **1346/0**（正常）/ **1172/0**（skip WASM；valgrind 0/0）。
- **可选工具编译验证**：从 `super-wzk/mhgu-mods` 固定提交 `0f76432b`（临时仓库）用 PR 的 `build_port_tools.py` 构建 → `frontier-monsters`/`frontier-motions`/`mh4u-stage-port`/`dalamadur-assets` 编译成功（27.83s；本机 cargo cache 缺 `mhgu-forge-sys` 索引元数据，临时去掉 `--offline` 联网解析；非 PR 缺陷）；`frontier-monsters.json` 控制器计数与测试/文档一致；非 PAC/无参数错误路径正确；生成二进制未提交。
- **未验证/边界**：真实 Frontier PC / HY5 归档导出、`--with-parts` 真实 `w13w.mot`、`--frontier-media` 重建、实机蒙皮/粒子/音效/行为均未在本仓库复现（无游戏数据；作者亦注明未在本次提交重建/实测）；导出物为离线中间数据，非完整怪物包。
- 证据：`evidence/p2/run188-pr42-merge.txt`、`run188-build-port-tools.log.txt`、`run188-frontier-monsters.json`；`evidence/README.md` 已登记。
- 上游 PR 观察（未合并）：`morerokk/MHGURecomp#613`（Forge 上限 128→512 / regions 2048）仍 open，maintainer 评论暂缓等待 mod 改动；`#59` macOS 仍 open/冲突。**本 fork 已在 run204 实现 1024 模块/1022 插件/4096 regions**；若上游合并 #613，同步时保留更大值并对账 `FORGE-COEXISTENCE.md`。

## PR #43 合并与验证（run189，2026-12-27）

- **PR**：MHRelink/MHGUXX-Relink#43，Akumi-xu，`Share monster hit history, prioritize damage and query live terrain`；`feat/monster-hit-groups-terrain`，head `26cabc16`（父 `8c7ab5a2`；base `00cab421`）；26 files +800/−32；CI `runtime-mods` run 52120617058 success；无评论/review；GitHub mergeable CLEAN；经 `gh pr merge 43 --merge` 合并为 **`f94cb071`**（2026-12-27T14:22:11Z，mergedBy MEKCCK）。
- **内容**：GU Rust `world.rs`（显式攻击 priority/预置排序，GU 前插语义；共享 GU 攻击序号；非显式槽保持位置）、`actions.rs`（group 位 8..15 / priority 位 16..23；同 tick 交接、RESHAPE 保留、动作/受击重置；`RM_ACTION_CLIP_TERRAIN` 截断中心线）、`stage/capsule.rs`（`TerrainProbe` filter/contact sweep）、`stage.rs`（`trace_surface` 法线）、`terrain.rs`（`gu_monster_trace` 线段/球体/重叠、初始重叠、法线/表面、比例/距离）、`layout.ld`（GU 头第 8 字）；host `gu_content.c`（`gu_trace` 桥：受检查 exchange 临时区 + 完整 Cpu 保存恢复 + image.trace 校验）、`mod_native_monster.h`（flags/`rm_monster_hit_group`/`RmMonsterTraceV1` 44B/`RmMonsterTraceResultV1` 64B）、`runtime_mod.c`（`monster_scope.terrain/trace_budget/tracing`、校验/预算 16/重入、`rm_native_monster_trace_v1`、`rm_monster_actions` terrain 参数、`valid_monster_action` 白名单）、Lua/WASM 导入/常量/`rmod_check`；测试 `test_gu_content`/`test_runtime_mod`/native/WASM/Lua/`test_native_abi`/`test_rmod_check`；文档 `RUNTIME-MODS-MONSTERS.md`/API/ABI-POLICY。**无游戏资产/私有控制器**；`RmHostApi` v17/992B、V2 exchange/500B、`RmMonsterActionV1`/80B 不变；导出 45→**46**。
- **本地验证**（Linux x86_64；临时 merge 树 `e5272507`，内容 = GitHub merge `f94cb071`）：`make -j8` OK（新 GU Rust 镜像 + host）；`make test-gu-content` 通过（synthetic floor/sweep、filter/contact、CPU 寄存器恢复）；`make ci` **1379 checks** 双后端（PR 作者报 1365 为其基线；合并后含 run187/188 测试共 1379）+ audio 57 + docs **90/0** + hit-settle 7 + rmod_check 22 + test_mhgu_ports 20 + settings-locale(2+6) + layering/native-abi；`make leak-runtime-mod` **1379/0**（正常）/ **1194/0**（skip-WASM；valgrind 0/0）；真实游戏无 mod 城镇启动冒烟正常（`MHGU_QUICKHUNT=town` 60fps、`Runtime Mods 0/0`、无 error；`evidence/p2/run189-pr43-smoke.png`/`.log.txt`）。
- **审查要点**：已核对 GU 前插排序方向（低优先级先入队→高优先级最终先检测）、同值保序、非显式槽 `enqueue_index` 不变、`RESHAPE` 提前返回保留组/序号与 CLIP、`groups[]` 预填处理同 tick 取消/到期交接、`monster_trace` 失败保留输出/预算/重入保护、`gu_trace` Cpu 恢复与交换区边界、`rm_monster_hit_group` 仅 ATTACK/LAUNCH 且 ≤255、ABI 尺寸断言、导出清单 46。
- **边界（未验证）**：新 group/priority/CLIP_TERRAIN/地形查询的**实机行为**未在本机复验（需自定义控制器；作者 Windows Recomp 离线实测与 Android 交叉编译；本机仅构建 + synthetic GU + API 测试 + 无 mod 启动）；GU 固定地址/结构在 Linux 未触发；Android 真机/多人/跨版本镜像未测。证据：`evidence/p2/run189-pr43-merge.txt`、`run189-pr43-smoke.png`/`.log.txt`、`run189-pr43-ci-summary.txt`。
- 上游 PR 观察不变：`morerokk/MHGURecomp#613`（Forge 128→512/regions 2048）open、maintainer 暂缓；`#59` macOS open/冲突。

## Shader/Render 接口与视觉同步参考（run190，2026-12-27）

- **需求**：用户指出没有正式通用 shader API，要求补全；并给出 `XDfield/MHGURecomp-Multiplayer-Visual-Sync`（Forge 2.0 AArch32 NRO，MIT，v0.1.0）作为参考，按既有做法用外部模组补接口。
- **参考模组分析**：该插件**不使用 shader/NVN/材质 API**；它 hook `draw_model`（+0x93b124）、`pose_a/b`（+0x955c84/0x956aa0）、`actor_draw`（+0x539da4）、道具效果（+0x2fafc4）、资源管理器 vtable+0x30；读/写 actor 部件、model kind→record 骨架、root 矩阵；用 `_ZN2nn6socket*` 走 vsock/LDN UDP 广播（47350，mod 8）做纯 CPU 表现同步。其 hook 地址在当前 `generated/main` 全部存在；在本 fork 作为**全局 Forge 插件**实测可加载/初始化（`mirror init base=00200000 start_clip=00b54640 draw=1 eval=1/1 fx=1 actor=1`；`channel open port=47350 mod=8`；单机，双端同步未测）。
- **新接口 `rm_native_render_v1`**（可选 native 导出，46→**47**；`runtime/mod_native_render.h`）：
  - `shader_transform_add/remove`：在宿主编译游戏 NVN shader 的 Vulkan GLSL（VS/FS/CS）前，按 stage + code 地址/FNV 哈希回调改写；链式、1 MiB、失败保原、复用原 `ShaderInfo`/管线/缓存；`rmod_init` 注册；保持原绑定接口；native-only。
  - `route_hook/unhook`：按 `nvn*` 名称包装 NVN HLE 路由（含游戏尚未 `nvnDeviceGetProcAddress` 解析时的提前注册：host 预建 slot，游戏拿到 wrapper；`original` 宿主原实现；LIFO/失败/卸载恢复）；辅助 `nvn_args("iiiil")`/`arg_*`/`ret_*` 解码/写返回；不依赖裸 `hle_*`/guest call-site 补丁。
  - 实现：`runtime_mod.c` 注册表/所有权 + `dispatch.c` `hle_route_replace/restore`（原子 slot）+ `nvn/vulkan/exec.c` 编译前变换 + `nvn/nvn_args.c`/`main.c` 绑定（headless 不链接）；`test_native_abi` 88B 布局断言；`test_render_api`（+14 checks）；`native_p4_mod` 真实 fixture 导出/错误路径。
- **视觉同步参考补全**：命名点 `game.model.draw_model`/`game.model.pose_a`/`game.model.pose_b`/`game.actor.draw`/`game.item.effect`/`game.model.start_clip`；`model.lua` 增 `skeleton/apply_skeleton/kind_* /root_words/set_*` 与 `actor_for_slot/local_slot/actor_for_local/actor_parts`（kind map +0x498、record +0x10、root +0xb0；sPlayer +0x1c+4*slot、actor+0x2384 parts；town/quest 有效，存档选择/预览为 0）。
- **本地验证**（Linux x86_64，master 工作树；本地夹具 `.work/render-hook` 不提交）：`make -j8` OK；`make ci` **1393 checks** 双后端 + audio 57 + docs **90/0** + hit-settle 7 + rmod_check 22 + test_mhgu_ports 20 + settings-locale(2+6) + layering/native-abi；`make leak-runtime-mod` **1393/0**（正常）/ **1208/0**（skip-WASM；valgrind 0/0）；`test-gu-content` OK。真实游戏 run190（native `render-hook` + Lua `model-probe`，town 60fps）：`[shader] mod GLSL transform` VS/FS 生效并编译；`nvnCommandBufferDrawElementsBaseVertex` wrapper 转发 50 万+次画面正常；frame1500 `draws=52288/actor.draw=51633/pose=6911/start_clip=55/item=0`；`probe TOWN actor=203096448 path=player\mod\f\pl734\f_body734 parts=9 kinds=19 root_words=16 apply=19`；截图 `evidence/p2/run190-render-shader.png`（Bherna 正常）。外部视觉同步插件证据 `run190-visual-sync-forge-load.*`（单机加载/初始化；双端未测）。
- **边界/未补**：shader/route 仅 native；GLSL 变换须保持原绑定/varying（不能增删绑定），已编译 shader 不回改；仅注释追加验证了编译/缓存路径，未验证着色效果，未与 Anime Toon 同场；compute 未实机；route 仅 `nvn*`、每 mod 每路由 1 个、最多 64；视觉同步还缺**代理模型/资源创建绘制**、**LDN/vsock 广播 API**（`rm.net_*` 是 OS socket，不走 vsock/LDN）、**道具效果调用重放 helper**；自定义新几何 GLSL pipeline 未做。文档：API M5-5/§9、NATIVE-ABI-POLICY、GUIDE §7.4.2、ANIME-TOON-COMPAT、FORGE-COEXISTENCE。

## 视觉同步接口第 1 步：LDN/vsock 虚拟局域网广播网络（run191，2026-12-27）

- **需求/参考**：外部视觉同步插件用游戏 `_ZN2nn6socket*`（vsock/LDN）UDP 广播做 MSYNC（47350、mod 8）；RM 原有 `rm.net_*` 是宿主 OS socket，无法跨 LDN。用户在确认 Lua/WASM 也需要 shader 接口后，要求先做完视觉同步、一步步来（本 Goal 第 1 步）。
- **新增**：
  - `runtime/net/ldn_mod.h`：`RmNetLdnOps`（open_udp/sendto/recvfrom/close/own_ip/broadcast_ip）+ `vsock_host_*`；`runtime/net/vsock.c` 在 `VSock` 表中直接创建/绑定 UDP socket、经 `ldn_send` 广播/单播、非阻塞读队列、关闭；`main.c` 启动时绑定。
  - `runtime/runtime_mod_net.c`：`rm_host_net_ldn_open/send/sendto/recv/close` + 每 mod 16 句柄 owner 表 + `rm_net_ldn_drop_owner`（`remove_mod_bits` 调用）；广播用 `ldn_broadcast_ip()`/0xFFFFFFFF；`sendto` 点分 IPv4；错误走 `rm_host_set_error`。
  - Lua：`rm.net_ldn_open/send/sendto/recv/close`（`runtime_mod_lua.c`）；WASM：`rm_net_ldn_open/send/sendto/recv/close`（`runtime_mod_wasm.c` + `rmod_wasm.h`）；native：`rm_native_net_ldn_v1`（`runtime/mod_native_net.h`，getter、48B、导出 47→**48**）；`rmod_check.py` KNOWN_API；`tools/check_host_symbols.py`。
- **验证**：`make test-runtime-mod` **1400/0**（+7；`test_net_ldn_api`：假 ops 绑定后真实 Lua fixture `net-ldn-test` 得到 `1/5/hello/169.254.1.2/47350/2/true/nil`，广播 dst `ffffffff:47350`、单播 `7f000001:1234`、close 1 次；错句柄 close 报错）；`native_p4_mod`（导出/ABI/headless 错误路径）、`wasm_p4_mod`（import 解析）、`test_native_abi`（48B/偏移）；`make leak-runtime-mod` **1400/0** 正常 / **1215/0** skip-WASM（valgrind 0/0）；`test-gu-content` 通过；真实游戏 run191（town）：`open(47350)=1`、`send=4`、`sendto=6`、`recv=nil`（单机离线无大厅）、`close=true`、重复 close 报错，城镇渲染正常（`evidence/p2/run191-ldn-net.*`）。
- **未验证/边界**：双实例或真实联机的跨进程 LDN 交付未实测（底层就是游戏的 `ldn_send`/`vsock_deliver`；离线 send 返回长度但被丢弃、广播会回送本机需自过滤）；WASM recv 未暴露发送方 IP/port；Windows/Android 实机未测；`rm.net_ldn_*` 与 `rm.net_*` 并存但用途不同。
- **下一步（Goal）**：代理模型/资源创建与绘制 API → 道具效果调用/重放 → shader/render 扩到 Lua/WASM（静态 shader override 等）。

## 视觉同步接口第 2 步：代理模型/资源 API（run192，2026-12-28；帕利科副本已可见）

- **需求/参考**：视觉同步需要额外模型代理（随从/坐骑/远端玩家等）；参考插件的 `get_resource` + 模型初始化/绘制/销毁序列。用户要求先做视觉同步接口、再扩 Lua/WASM shader/render（Goal 第 2 步）。
- **新增**：
  - `runtime/mod_native_proxy.h` + `runtime/runtime_mod_proxy.c`：`rm.proxy_create(name[, {type, deps}])`、`ready`、`model`、`draw(h, ctx[, masks])`、`destroy`；资源管理器 `mgr=[0x2326a64]` vtable+0x30 `get_resource(mgr,type,name,2)`（资源 `+0x50 & 1` 就绪）；0xfd0 guest 模型存储 `0x9396a8`→`0x939da4`（校验 `+0xf0==res && +0x490!=0`）；`0x93b124(obj,ctx)` 绘制；`0x93992c` 销毁 + `0x887660` 释放；依赖 0..4；每 mod 8 句柄；`remove_mod_bits`→`rm_proxy_drop_owner`；ready/draw 仅游戏线程（`rm_host_guest_call`），create/destroy 可在 rmod_init。
  - Lua/WASM 包装（`rm_proxy_*`；WASM deps blob `<u32 LE type><u8 len><name>`）；native 可选导出 `rm_native_proxy_v1`（48B，导出 48→**49**）；`lib/model.lua` `masks/set_masks`；`rmod_check` KNOWN_API；`test_native_abi` 48B/偏移。
- **验证**：无头 **1405/0**（+5；`proxy-api-test` 3 项：create/model/ready pending/未 ready draw 错误/错参数/destroy/type+deps；model.lua `plain_skeleton/apply_plain_skeleton/shift_words/float_from_bits` 2 项）；native_p4/wasm_p4 fixture；`make ci` 通过、leak **1405/0** 正常 / **1220/0** skip-WASM（valgrind 0/0）、`test-gu-content` 通过。
  - 真实游戏 run192（town，最终日志无 unmapped/error）：帕利科 `otomo\mod\ot147\o_body147` 代理（14 joints、同资源指针、基类 vtable、普通 joint 骨架、+1.5 x、真实 Palico draw_model ctx）→ **画面出现第二个帕利科**（`run192-proxy.png`/`-crop.png`：左代理副本、右原帕利科；`P drawn=900`）；玩家 body 代理（19 joints、kind 骨架、-1.5 x）`B drawn=900` 但截图中未单独辨认；`proxy_destroy` best-effort。
- **根因修正**：早先“不可见”是测试 helper 误用——`model.float_from_u32` 是**读地址**接口（矩阵词值被当地址传入，把平移改成绝对值 1.5/原点的偏移并刷 unmapped 日志）；应用 `float_from_bits`/`shift_words`；且帕利科无 hunter kind map，应用 `plain_skeleton/apply_plain_skeleton` 而非 `skeleton/apply_skeleton`。
- **剩余/下一步**：玩家 body 等 actor 类模型代理可见性单独确认（可选）/真实多玩家；**道具效果重放 helper**；双实例 LDN 交付验证；之后 Lua/WASM shader/render。详情 `evidence/p2/run192-proxy.*`。

## 视觉同步接口第 3 步：道具效果调用/重放（run193，2026-12-28）

- **需求/参考**：视觉同步 ITEMFX：hook `game.item.effect` 保存 `(actor,b,c,d)`，本地槽位正常调用，远端槽位扣住原生调用，事件到达后用**原始函数**重放一次（绕过自己的 AROUND hook）。
- **新增**：
  - `runtime_mod.c`：`rm_host_guest_call_original`（`fnhook_call_original` + `t_guest_cpu` 上下文；绕过入口所有 hook）与 `rm_host_call_point`；`rm.call_point(name,args[,{original=true}])`（Lua，返回 r0）；WASM `rm_call_point(name,nl,args*,argc,original,out*)`；native 可选导出 `rm_native_call_v1`（`runtime/mod_native_call.h`；24B；`call_point`/`call_addr`；导出 49→**50**）。
  - `rmod_check.py` KNOWN_API 加 `call_point`；`test_native_abi` 24B/偏移；native_p4/wasm_p4 fixture 错误路径；`test_runtime_mod.c` `call-point-test` fixture。
- **验证**：无头 **1409/0**（+4；fixture 在 `host.frame` 中：`original=true`→0xABCD 且 `g_original_calls==1`；`original=false`→走 `rt_dispatch`；未知点名/9 参数报错）；`make ci` 通过、leak **1409/0** 正常 / **1224/0** skip-WASM（valgrind 0/0）、`test-gu-content` 通过。
  - 真实游戏 run193（quest 101；`wheel -1`×2 选道具 + `act ItemUse 4`，`game.item.effect` 实际触发）：`itemfx #1 actor=0c0f3220 slot=0 local=true args=00200001/00200001/00000000`，`original result=0`；
    hook 内 inline `call_point(..., original=true)` → result=0、`events_after=1`；`host.frame` 延迟一帧 replay → result=0、`events_after=1`（不重入）；第 2 次使用后 `call_point(..., original=false)` → `events_after=3`、`itemfx #3 in_replay=true`；无 error/崩溃，任务内用药正常（截图 `run193-itemfx-replay.png`）。
- **剩余/下一步**：真实双玩家 ITEMFX 同步/双实例 LDN 交付（尚未自动化联机）；WASM/native `call_point` 实机；浮点/超过 8 参数函数未支持；Windows/Android。之后把 shader/render 扩到 Lua/WASM（静态 shader override 等）。

## Shader/Render 扩到 Lua/WASM：脚本 shader override/patch（run194，2026-12-28）

- **需求**：用户确认 Lua/WASM 也需要 shader 接口，可在视觉同步接口之后做；视觉同步三接口（run191/192/193）完成后本轮落地。
- **新增**（无新宿主导出，仍 50 项）：
  - Lua：`rm.shader_override(stage, code_addr, glsl)`（1..1MiB；code=0 该 stage 全部）、`rm.shader_patch(stage, code_addr, old, new[, {all=true}])`（old 1..64KiB→new 0..64KiB）、`rm.shader_clear(handle)`。
  - WASM：`rm_shader_override` / `rm_shader_patch` / `rm_shader_clear`（`rmod_wasm.h`）。
  - 宿主：`runtime_mod.c` 脚本 action 表（≤16，每 mod 归属，`rm_render_drop_owner` 清理）+ 重写 `rm_render_transform_glsl`：脚本 action 按注册顺序应用（override/patch 可叠加）→ native 回调链 → 原有 HDR/FSR/`MHGU_GLSL_OVERRIDE`/编译；日志 `[shader] mod script override/patch ...`。
  - 发现 shader：`MHGU_SAVE_GLSL=1` → `<cwd>/build/glsl/<code>_<vs|fs|cs>.glsl`。
- **验证**：无头 **1420/0**（+11；`shader-script-test`：patch+wildcard+override+不匹配+clear 后失效；错误路径；WASM fixture；`rmod_check` KNOWN_API）；`make ci` 通过、leak **1420/0** 正常 / **1235/0** skip-WASM（valgrind 0/0）、`test-gu-content` 通过；真实游戏 run194（town，纯 Lua `shader-probe`）：
  - `shader_probe registered patch=1 override=2 src_len=5113`；`[shader] mod script override: stage 1 code 7af72800 -> 5145 bytes`；`[shader] mod script patch: stage 1 code 7af34100 (1 occurrence, 4564 bytes)`；`frame=1200 clear=true/true`；无 shader/render/hook error，城镇截图正常。
  - **未验证**：所选 shader 在当前镜头无明显可见变化（脚本改色的可见效果未单独验证）；compute 路径；脚本与 native 回调叠加实机；route hook 仍仅 native；Windows/Android。
- **Goal 现状**：LDN 广播（单实例实机，双实例未测）、代理模型（帕利科副本可见；body 副本调用成功但未单独辨认）、道具效果重放（quest 101 实测 original=true/false）三接口已三端开放；Lua/WASM shader 静态 override/patch 已做；native 回调/route hook 保持。剩余未验证项：真实双人/双实例 LDN/ITEMFX 同步、Windows/Android 实机、玩家 body 类代理可见性、脚本可见着色效果、浮点/>8 参数调用；objective 是否收尾见下轮评估（或继续双实例 LDN 验证）。

## PR #45 合入与 shader 接口整合（run195，2026-12-28）

- **合并**：PR #45（Daozaa，`73e7500a`）→ `9d0acd4a`，与当前 master 无冲突；+348/−12、15 文件；PR CI success；无 review/comment。
- **功能**：文件式 shader stage（`shaders/<16hex shader-id>.<vert|frag|comp>.<after|replace>.glsl`；内容寻址 ID；`relink_shader()`/`relink_stock_main()`；保留 stock 声明；binding/编译失败回退 stock；后加载 mod 优先、同 mod replace 优先；vertex 文件替换跳过 FSR capture；Lua/WASM/native 通用；`MHGU_SAVE_GLSL=1` 额外 dump `<id>.<stage>.<variant>.glsl`、`dump` 打印 `shader-id`）。
- **整合**：
  - 将 `test-mod-shaders` 接入 `make ci`、`.github/workflows/ci.yml`、`scripts/ci.sh`（此前只在 `test-runtime-mods` 聚合目标，CI 不跑）。
  - 核对合并后 `compile_program` 顺序：run190 native 回调 + run194 脚本 patch 先改 stock → PR45 文件 stage 包装改后 stock（`relink_stock_main()`=改后 stock）→ `MHGU_GLSL_OVERRIDE`/HDR/FSR/编译；文档 `RUNTIME-MOD-SHADERS.md` + API M5-5/M5-9 已说明共享/优先级/双命名 dump。
  - 推荐：Lua/WASM 需要保留 stock 声明+回退的 stage 入口改造用文件 stage；按 code 地址运行期快速 patch/override 用 `rm.shader_*`；任意 GLSL 逻辑用 native 回调；route hook 仍仅 native。
- **验证**：
  - `make test-mod-shaders` 通过（first/second 注册、after/replace/vert/frag/comp、覆盖优先级）；合并后 `make ci` **1426 checks** 双后端（含 PR44 +6）、audio 57、docs **91/0**、hit-settle 7、rmod_check 22、test_mhgu_ports 20、settings-locale 2+6、native-abi/layering；`make leak-runtime-mod` **1426/0** 正常 / **1235/0** skip-WASM；`make test-gu-content` 通过（376/376/381/0）。
  - 真实游戏 run195（town）：`39bb9565677735a6.frag`（pass 012 最终合成，`7b8df200_fs.glsl`）：
    - `.after` 红色乘色 → `[shader-mod] after-test 39bb...frag applied`，`run195-pr45-after.png` 整屏红色（中心平均 RGB `(101,105,79)`→`(100,26,19)`）；
    - `.replace` 绿色乘色（`relink_stock_main(); c0.rgb *= vec3(0.4,1.0,0.4)`）→ `applied`，`run195-pr45-replace.png` 整屏绿色（约 `(42,109,31)`）；
    - 组合 `stage-test`（文件 `.after` 39bb + `.replace` 0b91 + `rm.shader_patch(1,0x7af34100,...)`）→ 三条日志同时 applied、无 shader error（组合截图未保留）。
  - 说明：pass 012 是最终合成 shader，故 HUD/菜单也随 tint 变色（作用域正常）；其他 pass 按 `dump` 的 `shader-id` 选择。
- **未验证**：compute 文件 stage 实机；Android/Windows 实机；`rm.shader_*` 的可见改色（其 patch 在该镜头不单独可见）；同 stage 同时用脚本 override 与文件 stage 的优先级实机；PR45 文件 hash 的跨版本稳定性（按字节码内容）。
- 证据：`docs/evidence/p2/run195-pr45-merge.txt`、`run195-pr45-after.png`、`run195-pr45-replace.png`、`run195-pr45-merge.log.txt`、`run195-pr45-after.log.txt`、`run195-pr45-replace.log.txt`、`run195-pr45-test-mod-shaders.txt`。

## PR #44 合入（run196，2026-12-28）

- **合并**：PR #44（Akumi-xu，4 提交：`64d89f5c`/`ef0a4249`/`cf1415cc`/`b28db47e`）→ `a00dc9dc`，与 PR #45/run190-194 无冲突；+605/−91、18 文件；PR CI success；无 review/comment。
- **定位**：**通用怪物控制器接口扩展**（不是私有控制器补丁）。任何第三方控制器可按文档使用：`observations.offsets`（关节局部点 -4096..4096、允许重复关节、本帧动画矩阵）、`ACTION_HIT_ZONE`（备用肉质行）、`ACTION_BREAK_HP`（独立破坏耐久 1..32767）、`ACTION_TRAP_BONUS`（新陷阱曲线首次加时 1..7200）、`CONTROL_GRIP_TUMBLE=16384`、`HUNTER_GUIDED=16384`、`HUNTER_STUNNED=32768`（气绝子集）、`encounter.enraged_attack`、`rewards.min_stage`/`any_part`、`wide_moves`（opt-in 2–1024 节点、ID 0–1023）、`grip_frames`（1..600）、`grip_hits`（≤16 严格升序）、`grip_slam`（地形检查、落点结算）、`drop_watch`；仅本地单人已确认命中+扣血、逐帧请求、不强制玩家动作/不改无敌/不写他人；伤害走 GU 环境扣血。私有 Lunagaron 控制器只是作者验证载体，不随 PR 合理。
- **ABI/兼容**：`RmHostApi` v17/992 不变；`RmMonsterActionV1` union 加 `part.value`（大小仍 80，`test_native_abi` 未改）；observation/command 布局不变；新枚举/标志；旧宿主拒绝未知字段/动作。
- **审查/验证**：新增字段/动作均 opt-in；默认行为不变；Lua/WASM 命令测试、manifest 拒绝（grip 参数、offsets 范围/长度、wide_moves）、GU content（`batch.count 4→7` 等）覆盖；合并后 `make ci` 1426 双后端、leak 1426/0 正常 / 1235/0 skip-WASM、gu-content 通过。**未验证**：Android 设备/多人；作者私有控制器实机无法在我方复现；wide_moves/连续拘束在非作者控制器上的兼容性。
- 证据：`docs/evidence/p2/run196-pr44-merge.txt`。

## PR #46 合入（run197，2026-12-28）

- **合并**：PR #46（Akumi-xu，`b2a83a47`）→ `5e5e4b50`；+188/−17、7 文件；PR CI success；无 review/comment；与 cbfcbf6a 无冲突。
- **功能**：native scene 逐片元边缘光：可选 `RmSceneRimV1`（56B；`RmSceneIndexedV1` + `power,gain,inv_projection[2]`）经既有 `rm_native_scene_submit_v1`；flags 必须恰为 `ADDITIVE|INDEXED|RIM`（RIM=64u）；uv 存有符号八面体视角法线（[-1,1]）；VS 解码、FS 归一化后 `rgb*alpha*gain*(1-|N·V|)^power` 加法混合；不写深度/目标 alpha；ABI 17/992 与 `RmSceneVertexV1` 28B 不变；无新宿主导出（仍 50）。
- **校验/路径**：size/flags/power(0,128]/gain(0,64]/inv_projection[0,64]/uv[-1,1]/有限值/索引/预算；旧宿主或非法输入拒绝整批；`RmSceneDraw` 内部加字段；`rm_scene_can_filter/continue` 允许 RIM；`scene_fx` pipeline cache 键加 `rim`，`rim_vert/rim_frag`（含 `SAMPLED_DEPTH` 版）；push constants 28B（布局 range 32B，已核对）；纯 RIM 队列走 sampled-depth 过滤 pass（`abs(z-depth)>tol` 丢弃），混合/旧队列走普通附件深度测试；preflight 分开处理 atlas/rim 以保留回退。
- **验证**：合并后 `make ci` **1450 checks** 双后端（+24，PR46 新断言；含 `test-mod-shaders`、audio 57、docs 91/0、hit-settle 7、rmod_check 22、test_mhgu_ports 20、settings-locale 2+6、native-abi/layering）；`make leak-runtime-mod` **1450/0** 正常 / **1259/0** skip-WASM（valgrind 0/0）；`make test-gu-content` 通过；导出 50。
  - Linux 实机 run197（town；本地 native 探针 `.work/pr46/rim_glow.c`，不提交）：`rim-test: native ABI v17 (size=992)`、`rim submit rc=0 (sizeof RmSceneRimV1=56)`；每帧另提交非法 flags 请求，无 “unexpectedly accepted” 日志。
    - 纯 RIM 队列：`[vk] Runtime Mod scene: filtered depth edges (1280x720)`、`6 vertices in 1 batches`；四边形 z=0 与场景深度差超 tol → 被丢弃，截图 `run197-pr46-sampled-discard.png` 无叠加（sampled-depth 保护生效，不是渲染失败）。
    - 混合队列（RIM + 普通 additive 小三角，使 `rm_scene_can_filter` 为 false）：`9 vertices in 2 batches (1280x720, 1x)`；截图 `run197-pr46-rim.png` 可见中左明亮白色加法边缘光四边形（左亮右渐隐）与左侧小三角，城镇/HUD 正常、无 shader/render 错误（主 pass 普通深度测试路径可见生效）。
- **未验证**：Linux 上 sampled-depth 路径贴合已有表面的可见边缘光；4× MSAA（作者 Windows 已测 1×/4×）；Android 设备/多人；`RmSceneRimV1` 与其他 flags 混用（按校验应拒绝）；其他 GPU 驱动。
- 证据：`evidence/p2/run197-pr46-merge.txt`、`run197-pr46-rim.png`、`run197-pr46-sampled-discard.png`、`run197-pr46-rim.log.txt`、`run197-pr46-sampled-discard.log.txt`。

## 画面比例自适应（1:1..10）+ 4:3 模组交付（run198，2026-12-28）

- **宿主/启动器改动**：
  - `runtime/config.c`/`config.h`：画面比例下限 16:10 → **1:1**（`AspectRatio`/`MHGU_ASPECT` 输入 0.5..10，实际 1:1..10；`Auto` 跟随窗口/屏幕比例；>10 钳到 10；窄于 16:9 时 3D 保持 16:9 宽度并上下扩展、HUD 压扁/贴边，1:1 仍可用）；新增 `config_set_startup_aspect()`；`config_load()` 在环境覆盖后、尺寸解析前应用 mod 启动比例；无运行期改比例（渲染目标/UI 画布/GPU 池/FSR 需启动前确定）。
  - `runtime/settings_panel.cpp`：**F1 → Display → Aspect ratio** 改为 `Auto / 4:3 / 16:10 / 16:9 / 21:9 / Custom` 预设（Custom 显示 0.05 步进数值行，可设 5:4/3:2/32:9 等）；启动器自带比例设置更完整。
  - `runtime/runtime_mod.c`/`runtime_mod.h`/`main.c`：manifest `[mod] startup_aspect`（`Auto`/`N:M`/`N/M`/0.5..10；非法值报 `bad startup_aspect`）；`runtime_mods_startup_aspect()` 在配置/窗口前复用 `runtime_mods_scan()` 读取已启用 mod，后加载者生效并打 `[rm] startup_aspect ...`；`main.c` 在 `ui_init()` 前应用；全平台同一路径；无新导出/ABI/rmod_check 变更（仍 50 项、v17/992）。
- **4:3 模组**：按用户要求**不放到仓库/发布包**；单独交付 `~/Downloads/aspect-43/` 与 `aspect-43.zip`（`startup_aspect = 4:3` + 仅日志的 `main.lua` + README）。仓库文档只给通用 manifest/预设用法。
- **验证**：无头 `test-runtime-mod` **1454/0**（+4；`test_startup_aspect`：4:3 → 1.3333；`aspect-bad=16:0` → 报 `bad startup_aspect`）；`make test-settings-panel` 通过（覆盖 F1 Display 行变化）、`make test-settings-locale` 通过；`make ci` 1454 双后端、`test-mod-shaders`、audio 57、docs 91/0、hit-settle 7、rmod_check 22、test_mhgu_ports 20、settings-locale 2+6、native-abi/layering；leak **1454/0** 正常 / **1263/0** skip-WASM（valgrind 0/0）；gu-content 376/376/381/0；导出 50。
  - Linux 实机 run198（`.work` 临时夹具不提交）：4:3 模组/town 1280x720 → `startup_aspect 1.333 requested by mod aspect-43`、`3D 960x720 shape 1.333`，截图内容框比 1.332（居中左右黑边）；quest 101 内容框 1.335、HUD/HP/迷你地图/狩技/道具栏/名单全在 4:3 内；`MHGU_WINDOW=1024x768` → `3D 1024x768` 内容框 1.335 铺满；无 error。
  - **Auto 自动适配奇怪比例**（无 mod、`AspectRatio = Auto`、`MHGU_WINDOW=...`）：`1280x1024`（5:4）→ `3D 1280x1024 shape 1.250`、内容框 1.256；`1024x1024`（1:1）→ `3D 1024x1024 shape 1.000`、内容框 1.000，HUD 仍可用；`1280x800`（16:10）→ `shape 1.600`、内容框 1.609。截图/日志 `evidence/p2/run198-auto-*`。
- **未验证/边界**：Windows/Android/OHOS 真机；触控布局随 5:4/1:1/4:3 的位置；装备/商店/过场/FMV/预览窗；FSR/HDR+窄比例；F1 预设仅 headless 测试通过（未实机点击）；`rm.ui_panel` HUD 固定 1280x720 逻辑坐标；1:1 以下钳到 1:1。
- 证据：`evidence/p2/run198-aspect43-mod.txt`、`run198-aspect43-*.png/.log.txt`、`run198-auto-*.png/.log.txt`。

## 虚拟按键 API（run199，2026-12-28；0.28 已撤回，已被 run201 通用化取代）

- **新增**：Lua `rm.touch_button_add/set/remove/state`；WASM `rm_touch_button_*`；native 可选导出 `rm_native_touch_button_v1`（`RmNativeTouchButtonV1` 40B、abi=1；`RmTouchButtonSpecV1` 56B、`RmTouchButtonStateV1` 16B；`runtime/mod_native_touch.h`；导出 50→**51**）。
  - 规格：窗口比例中心 `x,y`、`size` 直径/窗口高（0.02..0.90）、`opacity`、`visible`、`label`（1..63B）、`buttons`（`A/B/X/Y/L/R/ZL/ZR/Plus/Minus/Up/Down/Left/Right/L3/R3`，`+`/`,` 连接；空=仅轮询）、`id` 可选；Lua `set` 部分更新、WASM/native `set` 全量。
  - 语义：按住 `buttons` 即持续喂对应游戏手柄键（作为 scripted 输入进 `b/script_b`、`host_input_scripted_held`，所以动作层/style.commands/`rm.input_*` 都可见）；`pressed` 为按下沿（state 读取后清零）；多指可同时按多按钮；重叠时新按钮在上；不可见不命中/不绘制；每模组句柄，卸载/回滚自动删除并释放捕获；菜单/输入/聊天/布局编辑/FocusLost 时 reset。
- **实现**：`runtime/touch_buttons.c/.h`；`host_input.c`；`touch_hud.cpp` `touch_buttons_draw()`；`overlay.cpp`；`runtime_mod.c`（`rm_host_touch_button_*`、native 导出、`remove_mod_bits` drop）；Lua/WASM 包装；`rmod_check` KNOWN_API；`tools/check_host_symbols.py` 51。
- **验证**：`make test-touch-buttons`（C 单测）通过并纳入 `make ci`/workflow/`scripts/ci.sh`；无头 `test-runtime-mod` **1471**（+17；`touch-button-test` Lua fixture + `native_p4` + `wasm_p4` + `test_native_abi` 40/56/16B）；`make ci` 1471 双后端、`test-mod-shaders`、audio 57、docs 91/0、hit-settle 7、rmod_check 22、test_mhgu_ports 20、settings-locale 2+6、native-abi/layering；leak **1471/0** 正常 / **1280/0** skip-WASM（valgrind 0/0）；gu-content 376/376/381/0；`test-settings-panel` 通过；导出 51。
  - Linux 实机 run199（town，本地探针 `.work/vbtn` 不提交）：`VBTN ZL`（x=.15,y=.5,size=.14,buttons=ZL）与 `R`（x=.85,y=.5,size=.12,buttons=R）；鼠标点按→`vbtn state down=true pressed=true h2down=false gameZL=true gameR=false`；松开→`down=false`；第二按钮→`h2down=true ... gameR=true`；F12 截图 `run199-vbtn-buttons.png` 可见两按钮；按 R 触发游戏连接菜单；`shot` 不含 ImGui overlay，F12 才含。
- **未验证/边界**：Android/OHOS 真机多指/触屏；WASM/native 实机；与内置触控/菜单手势重叠实机；无图标/摇杆/连发/长按/回调；`buttons` 仅游戏手柄键；坐标窗口比例不随 4:3 黑边对齐。
- 证据：`evidence/p2/run199-vbtn.txt`、`run199-vbtn-buttons.png`、`run199-vbtn.log.txt`。

## Goal 收尾

- Goal（视觉同步参考接口 → Lua/WASM shader/render）已完成并标记 complete；剩余仅是文档中列明的未验证边界（真实双人/双实例 LDN/ITEMFX 同步、Windows/Android 实机、玩家 body 代理单独可见、`rm.shader_*` 可见效果、compute、浮点/>8 参数 call_point、自定义新几何 pipeline、route hook native-only）。
- 本轮之后 master 新增 PR #45/#44/#46 合并与 run195/196/197 整合/验证提交；后续 PR 请继续保持"接口通用性/文档/拒绝用例/CI 必跑测试"（`test-mod-shaders` 已纳入 CI）。
