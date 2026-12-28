# 往期 PR 通用模组 API 审查（对照 PR #51，2026-12-28）

> 背景：PR #51 试图把 3 把武器的 Frontier 极之型控制器（+8491 行、91 文件）以 feature + 私有交接 ZIP 的方式编进核心 GU 镜像，被判定不符合「通用模组 API」方向并关闭（见 PR #51 评论）。本文按同一标准回溯已合入的 PR。
>
> 审查基线：master `b5aff22e`（PR #53 后）；清理完成：run205（2026-12-28）。范围：已合入 PR #22–#53，以及 #1–#18 中涉及平台/API 的 PR。

## 判定标准（「#51 同样的问题」）

满足任一即视为同类问题：

1. **把特定游戏内容硬编码进核心**：具体武器/风格/怪物/地图/装备的控制器或数据，以核心代码 / Cargo feature / 重编客户端方式内置；要用户自备本地归档或 converter 才能构建；普通模组无法直接安装。
2. **为单个具体武器/内容新增专用公开 API**：为一把武器/一个内容单独增加 `rm.*` / WASM / native 导出或事件，而不是提供可被任意模组复用的通用机制。

仅「体积大」或「换了 GU 内部实现」不算；通用内容注册 API、通用怪物/场景/着色器/输入接口、UI/平台/配置修复不算。

## 结论总览

| PR | 作者 | 主要内容 | 判定 |
|---|---|---|---|
| **#41** | a3905579045-alt | 351 文件 / +85,021；`runtime/gu/src/ports/` 254 个文件：内置 tonfa、magnet-spike、accel-axe、tarnished、6 个极之型（great-sword/dual-blades/long-sword/sword-shield/switch-axe/gunlance）、6 个怪物包、frontier/mh4u maps、frontier-equipment、mhgu-utilities（伤害数字）+ 74 个 converter 文件；`Cargo.toml` 新增 accel-axe/tarnished/6 极之型/6 怪物 feature（`extreme` 聚合 6 风格） | **同样的问题（源头）→ 已清理（run205）**：具体内容端口直接编进核心 GU 镜像，feature/本地 mhgu-mods 转换输入；不是模组 API |
| **#48** | a3905579045-alt | 69 文件 / +5,370；扩展 `runtime/gu/src/ports/magnet_spike`，新增 **磁斩锤专用公开 API**（Lua `rm.magnet_spike_v1`/`rm.magnet_spike_command_v1`、WASM `rm_magnet_spike_v1`/`rm_magnet_spike_command_v1`、native `rm_native_magnet_spike_v1`/`rm_native_magnet_spike_command_v1`、`game.magnet_spike` 事件）；另加通用 monster controller/world/flight/probe/target/hit_detail 与 Frontier 离线工具 | **部分同样的问题 → 已清理（run205）**：磁斩锤 port + 单武器专用 API 已移除；其余 monster world/action/hit_detail 等通用 API 保留 |
| **#42** | a3905579045-alt | 16 文件 / +1,000；只改 `sdk/runtime-mod/converters`（`--frontier-monsters`、磁斩锤部件曲线、共享时钟解析）与测试/文档；**不改运行时** | 不是同类问题（离线内容转换工具）；其 `converters/` 已在 run205 随 port 管线一并移除 |
| **#51** | a3905579045-alt | 91 文件 / +8,491；新增 hammer/hunting-horn/lance 三个极之型内置 C/Rust port（feature + ARM clang + 私有交接 ZIP），无新导出/API | **同样的问题 → 已关闭**（见 PR #51 评论） |
| #25 | a3905579045-alt | 269 文件 / +68,170；建立内置 GU 内容注册后端（Lua/native/WASM 共用 `register_content`）、绑定层、音频工具 | 不是同类问题：通用内容注册基础设施；无具体武器 port/专用导出 |
| #27 | a3905579045-alt | 52 文件 / +3,159；自定义招式、狩技、工房质变、武器战灰（通用注册与 GU 后端） | 不是同类问题：通用自定义内容机制，无内置具体武器 port |
| #30 | a3905579045-alt | 87 文件 / +8,707；遗产 SDK 注册共享、扩展装备/道具/任务/怪物注册、空中招式/弹体/SP 狩技/远程回放 | 不是同类问题：通用内容/战斗 API（无 `ports/` 内置内容、无单武器导出） |
| #34 | a3905579045-alt | 40 文件 / +1,712；怪物回调/场地交互统一到 Lua/WASM/native、状态累积、gather/walkable/carry | 不是同类问题：通用怪物 API |
| #22–#24、#26、#28、#29、#31–#33、#35–#40、#43–#47、#49、#50、#52、#53 | 多位 | 场景/着色器/怪物/输入/触控/平台/UI/配置/修复等 | 不是同类问题：通用接口、平台支持、UI/配置或缺陷修复；#47（WASM 前景 HUD）本身是通用绘制 API |
| #1–#18 | 多位 | 平台适配、native/guest/Forge/面板/场景等基础能力 | 不是同类问题（未见内置具体武器/怪物 port 或单武器公开 API） |

## 清理结果（run205，2026-12-28）

已按通用模组 API 原则把 #41/#48 的问题处理干净（不再保留 legacy 内置内容）：

1. **删除内置内容 port 与机制**：`runtime/gu/src/ports/` 整个目录（254 文件，tonfa/magnet-spike/accel-axe/tarnished/6 极之型/6 怪物包/frontier-maps/mh4u-maps/frontier-equipment/mhgu-utilities/伤害数字 + `tables`/`maps`/`frontier`/`mhxr_sdk`/`damage_numbers`）；`runtime/gu/Cargo.toml` 的 14 个 port feature；`ports` content 根字段（16→15）与 Rust/C 校验；`gu_hud`/`gu_damage_draw` 伤害数字 HUD/overlay 通道；`PortCheck`/`replay` 测试特性与 `GU_REPLAY`/`test-gu-replay`；`sdk/runtime-mod/converters/`（import_ports.py、ports.json、plugins/、frontier_* 等离线 port 管线）；`tests/test_mhgu_ports.py`、`tests/gu_ports.py`、`tests/gu_content_replay.py`。
2. **删除 #48 单武器专用接口**：`game.magnet_spike` 事件、Lua `rm.magnet_spike_v1`/`rm.magnet_spike_command_v1`、WASM `rm_magnet_spike_v1`/`rm_magnet_spike_command_v1`（事件号 15 同时移除）、native `rm_native_magnet_spike_v1`/`rm_native_magnet_spike_command_v1`（导出 57→**55**）、`RmMagnetSpikeV1`/`RM_MS_*`/`RmNativeMagnetSpike*`、`gu:magnet_spike` HLE、`gu_content`/`overlay`/`runtime_mod` 对应代码，以及三端测试夹具里的磁斩锤用例。通用 `rm_native_monster_world_v1`、`rm_native_hit_detail_v1`、`rm_native_monster_combat_v1`、monster float/probe/target/controller 等保持。
3. **保留通用能力**：#25/#27/#30/#34 的通用内容注册/自定义招式/狩技/工房质变/战灰/怪物回调、#40/#43/#44/#48 的通用怪物/世界/命中/飞行 API、#45/#46/#47 的通用着色器/场景 HUD，以及其余平台/UI/配置修复不受影响。
4. **#42 说明**：#42 的离线导出器位于 `sdk/runtime-mod/converters/import_ports.py`，仅服务 port 内容管线，随 `converters/` 一并移除；若将来需要独立离线数据导出工具，按独立工具重新提交，不重新引入核心内置 port。

验证基线见 `docs/README.md`、`docs/RUNTIME-MODS-STATUS.md` run205 与 `docs/evidence/p2/run205-cleanup-41-48.txt`：`test-runtime-mod` **1545**、`test-gu-content` **371/371/383/0** hooks、`test_rmod_check.py` **22**、导出 **55**、`docs-links` 92/0。

## 后续政策

- 冻结内置具体内容 port 与单武器专用 API：后续类似 PR 默认拒绝（#51 已按此关闭）。
- 新武器/风格/怪物/地图内容走通用内容注册 + 通用控制器/事件/API，或作为独立 mod/内容包，而不是核心 feature + 重编客户端。
- 若未来做外部内容包，只允许通用可加载机制；不得为核心增加具体武器/怪物实现或专用导出。
