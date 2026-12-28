# 往期 PR 通用模组 API 审查（对照 PR #51，2026-12-28）

> 背景：PR #51 试图把 3 把武器的 Frontier 极之型控制器（+8491 行、91 文件）以 feature + 私有交接 ZIP 的方式编进核心 GU 镜像，被判定不符合「通用模组 API」方向并关闭（见 PR #51 评论）。本文按同一标准回溯已合入的 PR。
>
> 审查基线：master `b5aff22e`（PR #53 后）；范围：已合入 PR #22–#53，以及 #1–#18 中涉及平台/API 的 PR。

## 判定标准（「#51 同样的问题」）

满足任一即视为同类问题：

1. **把特定游戏内容硬编码进核心**：具体武器/风格/怪物/地图/装备的控制器或数据，以核心代码 / Cargo feature / 重编客户端方式内置；要用户自备本地归档或 converter 才能构建；普通模组无法直接安装。
2. **为单个具体武器/内容新增专用公开 API**：为一把武器/一个内容单独增加 `rm.*` / WASM / native 导出或事件，而不是提供可被任意模组复用的通用机制。

仅「体积大」或「换了 GU 内部实现」不算；通用内容注册 API、通用怪物/场景/着色器/输入接口、UI/平台/配置修复不算。

## 结论总览

| PR | 作者 | 主要内容 | 判定 |
|---|---|---|---|
| **#41** | a3905579045-alt | 351 文件 / +85,021；`runtime/gu/src/ports/` 254 个文件：内置 tonfa、magnet-spike、accel-axe、tarnished、6 个极之型（great-sword/dual-blades/long-sword/sword-shield/switch-axe/gunlance）、6 个怪物包、frontier/mh4u maps、frontier-equipment、mhgu-utilities（伤害数字）+ 74 个 converter 文件；`Cargo.toml` 新增 accel-axe/tarnished/6 极之型/6 怪物 feature（`extreme` 聚合 6 风格） | **同样的问题（源头）**：具体内容端口直接编进核心 GU 镜像，feature/本地 mhgu-mods 转换输入；不是模组 API |
| **#48** | a3905579045-alt | 69 文件 / +5,370；扩展 `runtime/gu/src/ports/magnet_spike`，新增 **磁斩锤专用公开 API**（Lua `rm.magnet_spike_v1`/`rm.magnet_spike_command_v1`、WASM `rm_magnet_spike_v1`/`rm_magnet_spike_command_v1`、native `rm_native_magnet_spike_v1`/`rm_native_magnet_spike_command_v1`、`game.magnet_spike` 事件）；另加通用 monster controller/world/flight/probe/target/hit_detail 与 Frontier 离线工具 | **部分同样的问题**：磁斩锤 port + 单武器专用 API 属于同类；其余 monster world/action/hit_detail 是通用 API，离线工具不是运行时问题 |
| **#42** | a3905579045-alt | 16 文件 / +1,000；只改 `sdk/runtime-mod/converters`（`--frontier-monsters`、磁斩锤部件曲线、共享时钟解析）与测试/文档；**不改运行时** | 不是同类问题；离线内容转换工具（不新增运行时内容/API） |
| **#51** | a3905579045-alt | 91 文件 / +8,491；新增 hammer/hunting-horn/lance 三个极之型内置 C/Rust port（feature + ARM clang + 私有交接 ZIP），无新导出/API | **同样的问题 → 已关闭**（见 PR #51 评论） |
| #25 | a3905579045-alt | 269 文件 / +68,170；建立内置 GU 内容注册后端（Lua/native/WASM 共用 `register_content`）、绑定层、音频工具 | 不是同类问题：通用内容注册基础设施；无具体武器 port/专用导出 |
| #27 | a3905579045-alt | 52 文件 / +3,159；自定义招式、狩技、工房质变、武器战灰（通用注册与 GU 后端） | 不是同类问题：通用自定义内容机制，无内置具体武器 port |
| #30 | a3905579045-alt | 87 文件 / +8,707；遗产 SDK 注册共享、扩展装备/道具/任务/怪物注册、空中招式/弹体/SP 狩技/远程回放 | 不是同类问题：通用内容/战斗 API（无 `ports/` 内置内容、无单武器导出） |
| #34 | a3905579045-alt | 40 文件 / +1,712；怪物回调/场地交互统一到 Lua/WASM/native、状态累积、gather/walkable/carry | 不是同类问题：通用怪物 API |
| #22–#24、#26、#28、#29、#31–#33、#35–#40、#43–#47、#49、#50、#52、#53 | 多位 | 场景/着色器/怪物/输入/触控/平台/UI/配置/修复等 | 不是同类问题：通用接口、平台支持、UI/配置或缺陷修复；#47（WASM 前景 HUD）本身是通用绘制 API |
| #1–#18 | 多位 | 平台适配、native/guest/Forge/面板/场景等基础能力 | 不是同类问题（未见内置具体武器/怪物 port 或单武器公开 API） |

## 已合入的遗留例外

1. **`runtime/gu/src/ports/` 内置内容包（#41 起，约 254 文件）**：`tonfa`、`magnet-spike`、`accel-axe`、`tarnished`、6 个极之型、6 个怪物包、`frontier`/`mh4u` maps、`frontier-equipment`、`mhgu-utilities`。默认镜像包含 tonfa/magnet-spike/maps/equipment/utilities；accel-axe/tarnished/6 极之型/6 怪物需 `Cargo.toml` feature 重编，并依赖本地 mhgu-mods/转换器输入。**与 #51 同一模式**。
2. **磁斩锤专用公开接口（#48）**：`game.magnet_spike` 事件、`rm.magnet_spike_v1`/`rm.magnet_spike_command_v1`、WASM 同名、native 两个导出；文档 `docs/RUNTIME-MODS-API.md` §磁斩锤战斗接口。它是目前唯一一组单武器专用公开导出/事件（57 项导出中的 2 项）。#41 已有 magnet-spike 基础 port，#48 扩展并暴露了控制面。**与 #51 的「为具体武器单独加接口」同类，但已经合入并可能被现有模组使用**。
3. **`ports` 内置名清单**：`docs/RUNTIME-MODS-API.md` 将 `frontier-maps`/`mh4u-maps`/`frontier-equipment`/`mhgu-utilities`/`tonfa`/`magnet-spike` 列为默认，`accel-axe`/`tarnished`/6 极之型/6 怪物列为选装；#51 关闭后仍是这些，无新增。

## 处理建议（尚未改动已有功能，避免破坏兼容）

- **立刻生效**：冻结内置内容 port 与单武器专用 API 的扩展；后续类似 PR 默认拒绝（#51 已按此关闭）。新武器/风格/怪物应通过通用机制交付：通用内容注册（#25/#27/#30/#34 已有基础）+ 通用控制器/事件/渲染 API，或作为独立 mod/内容包。
- **#41/#48 的存量**：
  - 不回滚已有代码（#41/#42/#44–#46 已进入 `0.29.0-preview`；#48 在 0.29 之后的 master）；回滚会破坏现有 `ports` 配置、存档/内容 ID 与 magnet-spike 模组。
  - 文档上把 `ports` 内置内容与磁斩锤接口标为 **legacy built-in content / 历史例外**，不推荐新模组依赖；新能力走通用 API。
  - 中期迁移（另开 issue/PR，不在本次改动）：(a) 将 `ports` 各内容包从核心 feature 拆为独立外部内容包/模块或数据驱动资源；(b) 用通用武器/动作控制器事件替换 `game.magnet_spike` 与两个 magnet-spike native 导出，保留别名过渡；(c) 迁移完成后收缩 `runtime/gu/src/ports/` 与相关 converter 核心依赖。
- **#42**：仅离线工具，可保留；与通用 API 不冲突。
- 审查记录：本文件；PR #51 已关闭并留评论，PR #53 已合入，master `b5aff22e`。
