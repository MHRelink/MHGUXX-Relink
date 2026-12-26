# MHGUXX-Relink 文档索引

> 最后整理：2026-12-25。本页是全项目文档导航；**当前实现/测试数字以本页末尾快照与各权威文档为准**，历史文档已归档到
> [`archive/`](archive/README.md)，不要按归档里的旧数字/旧计划判断现状。
> 链接检查：`python3 tools/check_docs_links.py`（当前 78 个 Markdown 文件、0 断链）。

## 1. 入门与构建

| 文档 | 内容 |
| --- | --- |
| [README.md](../README.md)（及 `README.en/zh-CN/...`） | 项目介绍、平台支持、构建/安装、鸿蒙/HarmonyOS、**Runtime Mods（RM API）总览** |
| [FAQ.md](../FAQ.md)（多语言 `FAQ.*.md`） | 常见问题（含鸿蒙手机/PC、模组、存档等） |
| [RELEASE-P2-PREVIEW.md](RELEASE-P2-PREVIEW.md) | **0.26.0-preview 预览版发布说明（第二版）**：相对 0.25 新增/验证/发布资产/升级注意/已知边界（0.25 为上一版） |
| [P2-HELP-WANTED.md](P2-HELP-WANTED.md) | **预览版待补全的困境 / 欢迎 PR 帮忙**：原生 UI、风格/狩技引擎、内容表、音频、平台打包、generated 重生成、PR 约定 |
| [STATUS.md](STATUS.md) | 上游移植状态与工作笔记（引擎/图形/系统服务/已知问题；随上游同步） |
| [PORT-OHOS-MIGRATION.md](PORT-OHOS-MIGRATION.md) | OHOS（HarmonyOS 手机 arm64 与 PC x86_64/2in1）构建/签名/安装/验证 |
| [PARITY-ANDROID-OHOS.md](PARITY-ANDROID-OHOS.md) | Android 与 OHOS 功能对齐表 |
| [WINDOWS-CI.md](WINDOWS-CI.md)、[WINDOWS-COEXIST-TEST.md](WINDOWS-COEXIST-TEST.md) | Windows 构建/共存测试 |
| [RELEASE-V3.md](RELEASE-V3.md)、[EXIT-CODES.md](EXIT-CODES.md) | 发布说明 / 退出码 |
| [ohos/docs/PORT-VALIDATION.md](../ohos/docs/PORT-VALIDATION.md) | OHOS 真机/平台验证记录 |

## 2. Runtime Mods（RM API）

2026-12-25 起 RM 文档已合并。**日常只需要看下面这几个入口**：

| 文档 | 用途 |
| --- | --- |
| [RUNTIME-MODS-API.md](RUNTIME-MODS-API.md) | **唯一 API/规范/参考权威**：`rm.*` 宿主 API、`mhgu.*` 声明式注册层、内容目录/实例/交易元数据、武器表/图标/存档获取、模型 hooks、共享状态、原生导出、审核与发布清单、限制与边界 |
| [RUNTIME-MODS-GUIDE.md](RUNTIME-MODS-GUIDE.md) | **制作教程**：从最小 mod、F1/钩子/事件/补丁/UI、输入/网络/存档/资源，到 WASM/native、武器/风格/命中/图标/整页、调试/性能/迁移 |
| [RUNTIME-MODS-ROADMAP.md](RUNTIME-MODS-ROADMAP.md) | **路线图**：P2 原生引擎（全局装备/交易/风格/狩技/内容/音频）与 P5 开发者反馈（Windows、命中结算、模型、共享状态、独立武器） |
| [RUNTIME-MODS-STATUS.md](RUNTIME-MODS-STATUS.md) | **当前状态快照 + P2 逐轮记录**（含测试/证据/限制）；P1–P4 历史记录在 [`archive/RUNTIME-MODS-STATUS-HISTORY.md`](archive/RUNTIME-MODS-STATUS-HISTORY.md) |
| [RUNTIME-MODS-MONSTERS.md](RUNTIME-MODS-MONSTERS.md) | **大型怪物控制器**：动作图、三端回调、异常规则、采集和站立平台、独立音效与场景特效 |
| [RUNTIME-MODS-NATIVE-ABI-POLICY.md](RUNTIME-MODS-NATIVE-ABI-POLICY.md) | **Native ABI 政策**：v17 冻结、v13 兼容视图、协商/回退安全、独立导出、各版本新增能力、外部 Forge/原生模组共存边界 |
| [RUNTIME-MODS-ARCHITECTURE.md](RUNTIME-MODS-ARCHITECTURE.md) | **分层架构**：底层 Hook/宿主框架（L0，游戏无关/ABI 冻结）vs MHGU 玩法框架（L1，mhgu.*/地址/内容/结算）职责、当前混合点、Phase 2 抽取清单与守卫 |
| [evidence/README.md](evidence/README.md) | 实机证据索引（`evidence/registry/`、`evidence/m4-3/`、`evidence/p2/`，截图/日志/报告） |
| [`sdk/runtime-mod/examples/`](../sdk/runtime-mod/examples/) | 可运行示例：`regdemo`（武器+风格+图标+commands+gauge+setting）、`p2-panel`（自定义风格列表/获取目录页面）、`mod-weapon`、`model-shift`、`hud-panel`、`wasm-hello`、`wasm-rust`、`f1-page` 等 |

**权威顺序**：行为/API/规范以 `RUNTIME-MODS-API.md` 与 `RUNTIME-MODS-GUIDE.md` 为准；Native ABI/导出以
`RUNTIME-MODS-NATIVE-ABI-POLICY.md` 为准；测试数字与实机证据以 `RUNTIME-MODS-STATUS.md` 顶部快照、`evidence/README.md` 与 CI 为准；
`archive/` 下的旧版本文档（原 REGISTRY/TUTORIAL/MOD-SPEC/AUTHORING/REVIEW/SHARED-STATE/NATIVE-RESOURCES/SAVE-OBTAINABLE/
WEAPON-TABLES/WEAPON-ICONS/MODEL-HOOKS/M4-M5-REAL-PLAN/RUNTIME-MODS-ROADMAP.md/P5-ROADMAP）只作历史参考。

## 3. 兼容与外部模组

- [ANIME-TOON-COMPAT.md](ANIME-TOON-COMPAT.md)：Anime Toon 10.x 静态审计/共存（外部 Windows 渲染模组，不打包）
- [EDEN-BROWSER-COMPAT.md](EDEN-BROWSER-COMPAT.md)：Eden Browser 外部模组兼容说明（不打包/不内置/不自动启用）
- 外部 Native 模组/Forge 共存边界见 [RUNTIME-MODS-NATIVE-ABI-POLICY.md](RUNTIME-MODS-NATIVE-ABI-POLICY.md) 与 [RUNTIME-MODS-API.md](RUNTIME-MODS-API.md)

## 4. 平台、图形、输入与联机

| 文档 | 内容 |
| --- | --- |
| [SETTINGS_UI.md](SETTINGS_UI.md)、[TOUCH-CONTROLS.md](TOUCH-CONTROLS.md)、[GAME-ACTIONS.md](GAME-ACTIONS.md) | 设置界面/触控/按键动作 |
| [CUSTOM-DRIVERS.md](CUSTOM-DRIVERS.md) | Android 导入 Vulkan 驱动 |
| [FSR-PORT.md](FSR-PORT.md)、[HDR.md](HDR.md)、[SGSR2-PORT.md](SGSR2-PORT.md) | 超分/HDR/帧生成 |
| [FEDERATION.md](FEDERATION.md)、[FEDERATION-V3.md](FEDERATION-V3.md)、[MIDJOIN.md](MIDJOIN.md)、[CLOUD-UI-PARITY.md](CLOUD-UI-PARITY.md) | 联机/中途加入/云存档 UI |
| [ENGINE-MODULES.md](ENGINE-MODULES.md)、[PIPELINE_LIST.md](PIPELINE_LIST.md)、[SWITCH_COMPARE.md](SWITCH_COMPARE.md)、[PORT-OHOS-MIGRATION.md](PORT-OHOS-MIGRATION.md) | 引擎模块/渲染管线/与原版对照/移植记录 |

## 5. 历史归档

[archive/README.md](archive/README.md)：旧 RM 文档（原 REGISTRY/TUTORIAL/MOD-SPEC/AUTHORING/REVIEW/SHARED-STATE/NATIVE-RESOURCES/
SAVE-OBTAINABLE/WEAPON-TABLES/WEAPON-ICONS/MODEL-HOOKS/M4-M5-REAL-PLAN/RUNTIME-MODS-ROADMAP.md/P5-ROADMAP）、Phase 1/1.5/2/3/4 阶段报告、
`RUNTIME-MOD-API.md` 研究草案、`RUNTIME-MODS-VS-FORGE.md`、`RUNTIME-MODS-REPLAY-SOURCE-NOTES.md`、旧验证记录等。
归档文件保留历史内容与当时数字，不再维护。

## 6. 当前快照（2026-12-26，详见 `RUNTIME-MODS-STATUS.md`）

- **接入前 master 测试/CI**：`make ci` = native-abi 守卫 + `test-docs-links`（81 文件 0 断链）+ SDK/rmod_check + `test-runtime-mod` 双后端
  （LuaJIT + Lua54，**1025 checks**）+ audio-pack **57 checks**；`make leak-runtime-mod` **945/0**；`tools/check_host_symbols.py`
  **34 项导出**（含 PR #22 `rm_native_query_interface`/`rm_native_guest_arena_stats`、PR #23 `rm_native_scene_submit_v1`、PR #24 `rm_native_scene_atlas_v1`）；`rmod_check` 0/0；docs-links **81/0**。
- **宿主 API**：`rm.*`（钩子/事件/客机调用/guest 内存/补丁/UI 面板/HUD/整页/输入/键位/网络/ROMFS/存档/数据/共享状态/内容/实例/音频/setting）；
  LuaJIT、Lua 5.4、WASM（WAMR Fast-JIT/AOT/interp）与 native（v17）能力对齐；脚本/注入输入并入 RM input snapshot（run148）。
- **注册层 `mhgu.*`**：声明式 `weapon/style/setting/hud/audio/item/equipment/trait/effect/monster/quest/map/recipe` + `finalize`；
  全局内容 ID 占号/元数据/目录字段（`rm.content_claim/alloc/meta/get/list`，weapon_piece 0x100–0xffff、icon_slot 128–255、
  style_id 10–65535、model_id）；`obtain.box` → `data/obtain.json` → `save_custom_weapon.py` → 读档加载（run107/108）；
  全局实例表 `rm.instance_*` + `mhgu.give` + native `rm_native_instance_v1`；交易/获取元数据（obtain 摘要 + recipe + 同命名空间交叉引用校验）。
- **P2.2 风格/动作**：`style_id`、`on_damage`/`on_settle`、`art_slots`/`arts`（GU `art_capacity`/`art_compatible`/`art_ready` hooks）、
  `commands`（run148 实机）；自定义风格列表/获取目录页面 `p2-panel`（run159 F12 截图+按钮实测）；真实怪物结算 run122（on_damage 11→5）/run130（HP 2204→2201 loss=3）/run137（猎人挥砍 39→19）/run153（猎人挥砍真实 HP：95→47 → HP 2196→2149 loss=47）。
- **武器/图标/模型/音频**：武器表/自定义 stats/等级、名称覆盖、独立模型替换与 M5 模型 hooks；可见图标覆盖 详情/大预览/右侧列表/
  队伍/通用 `0x76ea38` 行/**公会卡（0x7A41A0，run139/140）**；音频 pack 工具（manifest/WAV 校验/ARC 校验/source-ARC+MCA 构建；
  内置 DSP ADPCM 编解码 `tools/mhgu_adpcm.py` + `--encode-wav` 完整 WAV→MCA→ARC，真实 15.arc 编码/解码 SNR 40.3/34.4 dB；真实 15.arc
  校验 + 重建 ARC 的 ROMFS overlay 游戏内冒烟 run151；**run152 `rm.romfs_read` 读回**证明覆盖层提供 `--encode-wav` 重建 ARC（275,504 B/原版 275,777 B）；
  **run171/172 BGM 覆盖播放验证**：`MHGU_AUDIO_WAV` 捕获 Bherna 混音，基线 corr 0.999/0.969 → 替换 BGM 后 0.986/0.677
  （频段/RMS 变化）→ 游戏音频确实播放 mod romfs 的 BGM）。
- **run183 注册机制完善：武器类型层 + 测试/测试/测试（2026-12-26）**：`mhgu.weapon_type`（`type_id` 16..65535 经宿主 `content_claim("weapon_type")` 全局占号；载体 kind/base/icon/icon_slot/model/默认 style/stats 由类型拥有；`mhgu.weapon{type=...}` 继承）、同类型多武器共享一个私有图标 descriptor（`icon_install` 按 icon path 合并 ids）、风格 `kinds` 可按类型 ID 绑定（`style_allows`）；WASM `content_c.h` 对等 `RmWeaponType`/`rm_content_register_weapon_type`/`rm_content_register_weapon_under_type`；`scripts/real/mods/register-test` 注册风格/类型/武器全叫 **测试**（载体 ls/base 0x67/icon_slot 220/piece 0x7f71），实机加载 `weapon_type type_id=16`、`cloned 0x7f71`、`style 测试 activated base 0→5`；无头 `test_mhgu_weapon_type` **1025 checks / leak 945/0**；**边界**：原生菜单（加工店 14 类/更改风格 6 风格）尚未注入，见 HELP-WANTED §1/§2 的下一步（风格菜单 + 工坊目录/配方）。
- **run182 图标详情/替换弹窗修复（用户实测反馈）**：`0x77f468` 装备详情 hook 改为按 record 装备 id 绑定（防具/原版候选不再被自定义图标覆盖）；支持替换弹窗候选的**栈上临时记录**（`0xefffxxxx`，修正 `icon_record_id` 地址范围）；真实日志 `detail_panel#4` 原版候选 id=0x6f 不绑、`#14/15` 自定义候选 id=0x7f31 绑、防具 0x42a 不绑，用户确认修好；新增无头回归 `test_content_icon_record`（堆/栈/零/非法），**1021 checks / leak 941/0**；证据 `evidence/p2/run182-ui-icon-detail-replace-fix.txt`、`run182-bug-*.png`；P2-HELP §1/§2 补独立武器类型/WASM 说明。
- **PR #24 合并（场景图集）**：`rm_native_scene_atlas_v1`（每 mod 不可变 RGBA8 图集，单边≤2048、最多 16 张/16,777,216 像素；`RM_SCENE_TEXTURED_V1` 只采样自己的图集，径向互斥；上传走独立命令缓冲，present/重启安全释放）；导出 **34 项**；headless `test_native_scene` 扩到 **1017 checks / leak 937/0**；本地 Linux 1280x720 1x quest 404 实机 `Runtime Mod scene atlas: 1x1` + `6 vertices in 2 batches`、`scene accepted`（`evidence/p2/run179-pr24-scene-atlas-linux.png`）；作者 Windows 1x/4x MSAA 1280x908 图集验证为外部验证。
- **分层架构 Phase 2 落地（2026-12-25 master）**：MHGU 命名点/命中跟踪/`hit_context`/图标钩子/事件 kind 抽到 `runtime/runtime_mod_gameplay.c` + `runtime_mod_gameplay.h`；`RmHitInfo` 移 `runtime/mod_native_gameplay.h`（`mod_native.h` 兼容 include）；L0 `runtime_mod.c` 仅保留通用点表/注册/分发 + 调用 12 个 `rm_gameplay_*` 入口；新增 `tools/check_layering.py` 接入 `make ci`（`test-layering`）；headless **983/903** 不变；真实游戏 P5 回归 `evidence/p2/run178-l1-gameplay-hit-regress.txt`（11→5/2204→2199；59→29/2199→2170；13→6/2170→2164）。
- **分层架构 Phase 1（底层 Hook 框架 vs MHGU 玩法框架，2026-12-25 master）**：新增 `docs/RUNTIME-MODS-ARCHITECTURE.md`（L0 宿主/Hook 通用框架：`rm.*`/ABI/loader/hooks/events/UI/ROMFS/save/input/资源，游戏无关、ABI 冻结；L1 MHGU 玩法框架：`mhgu.*`/内容目录/武器风格狩技/获取配方/命中结算/图标模型表；依赖严格向下）；`sdk/runtime-mod/examples/README.md` 示例分层；`lib/{mhgu,content,registry,model}.lua` 标 L1、`forge_snapshot.lua` 标 L0 桥接；列出 Phase 2 抽取清单（`runtime_mod.c` 的 MHGU 命名点/命中跟踪/装备图标钩子 → `runtime_mod_gameplay.c`、`mod_native_gameplay.h`）；docs-links **81 文件 0 断链**。
- **PR #23 合并（可选场景特效接口）**：`rm_native_scene_submit_v1`（native mod 提交有界、深度测试的三角形批次；复用场景 color/depth 附件，不写深度/模板/目标 alpha；v17 表/清单/加载器不变；导出清单 32→33）；`scene_pass` 保守场景检测 + `scene_fx` Vulkan 管线/缓存；headless `test_native_scene`（限制/过期/通道掩码/附件/真实 native fixture）使 **test-runtime-mod 983 checks / leak 903/0**；本地 Linux 实机 1280x720 1x quest 404 验证 `Runtime Mod scene: 3 vertices in 1 batches` + 白色 additive 三角可见（`evidence/p2/run177-pr23-scene-fx-linux.png`）；Windows 1x/4x MSAA 验证来自作者，FSR/HDR/Android/OHOS 未验证。
- **F1 Forge 按钮修复（2026-12-25 master）**：`mods.forge` 不再被“已启动 Forge 插件”门控；干净安装（0 插件）下「打开 Forge 菜单」亮起可点，点击打开内置 Forge 窗口（About Forge / Loaded Plugins / Plugin UI）；`test_settings_panel` 加回归断言；实机证据 `evidence/p2/run176-forge-button-*.png`。
- **PR #22 合并（native 接口发现 + guest arena 统计）**：`rm_native_query_interface`（native provider 导出 `rmod_query_interface`，查询只读接口表并校验 ABI/size）与 `rm_native_guest_arena_stats`（RM arena live/reusable 快照）；修复 guest arena metadata 增长/split/coalesce 记账；导出清单 **30→32 项**，v17/v13 表不变；`tests/test_runtime_mod.c` 新增 arena/接口测试；**816 checks 双后端 / leak 736/0**；PR 文档并入 `RUNTIME-MODS-API.md §9`（不保留单独 `NATIVE-MOD-RESOURCES.md`）。
- **全平台 drop-in 模组（2026-12-25 master）**：取消 mandatory `enabled.txt`：`runtime_mods/<id>/` 放入即自动加载（Windows/Linux/Android/OHOS 一致）；`enabled.txt` 可选，仅 `# off: <id>` 停用/纯 id 行排序；**删除模组文件夹即卸载**，残留行自动忽略不报错，F1 开关重写时顺带清理；`gu-levels 0.9.4` 在 Linux（run175）与 Windows 版+Wine 11.23（run174，`kind=wasm`、Frontier registry 543/7513、GU skills ready）实机加载成功；测试当时 785/705，当前基线见上 **816/736**。
- **统一模组面板 / 依赖管理 / 模组清单（2026-12-25 master）**：F1 → 模组 → **运行时模组** 升级为统一配置面板：已安装模组清单（含未启用/失败）、`author/description/homepage/license` 清单元数据、每个依赖的实时状态（`ok/missing/disabled/need x found y/not installed/CONFLICT ACTIVE/clear`）、实际加载顺序、**按 mod 分组汇总全部 `rm.setting_*` 设置**、冲突与错误；`rmod_list.py [--json] [--check]` 离线输出清单/依赖状态/加载顺序/问题；`rmod_new.py --author/--description`；`mod.ini.example`/SDK README/API/GUIDE 同步；测试 `test_mod_panel` + `tests/test_rmod_list.py`（runtime **773 checks**/leak **693/0**）；实机证据 `evidence/p2/run173-runtime-mods-panel.png`。
- **预览版发布（第二版 0.26.0-preview）**：作为 GitHub pre-release 发布（源码 tag + **Linux 归档、Windows 包、Android arm64 APK + `SHA256SUMS-0.26.0-preview.txt`**；无需网盘）；相较 0.25.0-preview 增加统一面板/依赖清单/全平台 drop-in/Forge 按钮修复/PR #22–#24/分层 Phase 2（详见 `RELEASE-P2-PREVIEW.md`）；Windows 包由 CI 无 game-DLL 产物 + 本地交叉 `mhgugame.dll` 组成（未在 Windows 启动实测），Android APK 为 `.preview` 包名 + debug 签名（未真机实测）；OHOS HAP 与 P2 待补全项见 [`P2-HELP-WANTED.md`](P2-HELP-WANTED.md)。
- **外部/历史**：PR #14（panel focus + scoped Forge companions）、PR #15（OHOS 功耗优化，`74bd3d6`）、PR #16（Android native
  应用内部暂存加载，`4f002c6`）、PR #18（按宿主平台选择原生库入口，`2c057b6`）、PR #20（Android `runtime_mods/` 自动加载 + `# off:`
  停用 + 共享 scan 快照；维护者补测试隔离提交，`cb517f4`）已合并；PR #17（作者关闭）与 #19（重复）已关闭；PR #4–#13 已合并；
  上游 0.24.0/0.24.1 已同步；外部模组（Eden/Anime Toon）不打包/不内置。
- **平台**：Windows / Linux / Android / HarmonyOS 手机（`PLATFORM=ohos`, arm64）与 HarmonyOS PC（`PLATFORM=ohos-x86_64`, 2in1 窗口+键鼠）；
  Windows CI（`windows-runtime`）构建通过；Android native 加载由贡献者真机验证（PR #16）；OHOS 真机验证记录见 `PORT-OHOS-MIGRATION.md`。
- **Relink 内置注册后端**（[API §5.3.8](RUNTIME-MODS-API.md)）：Lua、Native、WASM 各自提交同一协议；高编号武器交易、私有图标、
  独立武器类别、道具、防具、护石和预设、物种与奖励、任务、地图、资源预载、风格和狩技无需 Forge 或 SDK NRO。
- **三端控制器与内容服务**：[大型怪物](RUNTIME-MODS-MONSTERS.md)支持逐帧选招、异常规则、动态采集与站立平台。Lua、WASM、Native 可共享内容目录和实例，分别提交 PCM 音效、场景特效和私有图集。离线单人可按 A 拾取和放下场景物件。
- **旧 SDK 共存**：可保留 `mhgu-sdk.nro` 及其内容插件。混用时旧 ABI 与新版注册共用表，须避让 ID。仅在当前槽没有新版扩展档时只读加载旧档；不合并、不回写旧档，切换前备份整个存档目录。
- **本地验证**：Windows 测试宿主 LuaJIT 和 Lua 5.4 各 1222 checks / 0 failures（含 DLL、WAMR）。Relink 解释器和 JIT 已用模拟游戏环境测试启动、拒绝与回滚；
  三端分别通过 GU 1.4.0 独立与混用回放，含旧 JSON、双向 ID 冲突、真实 `frontier_maps.nro` 回调与新版地图共存。三端怪物批次还在同一次回放中注册，使用模拟实例、宿主决策和采集池验证平台边界、采集点移动与耗尽、按 A 搬运、受伤中断及退场清理。宿主导出检查清单 41 项，v17/v13 表布局不变。`test-audio-pack` 57 checks 及 MCA/DSP 混音、Opus 编解码两项测试通过。
- **仍需实机**：怪物行为、交互与音画效果、狩技/换装菜单、交易和图标逐屏显示与恢复、存档往返、真实任务和场景、新编码 Opus 与游戏内 15.arc 语音。
  run171/172 仅验证已有格式 BGM 覆盖。动作/模型/AI 等资源由作者提供，联机收发仅做本地包回放；Windows/Android/OHOS 由项目方或贡献者验收。

## 7. 文档维护规则

- Runtime Mods 的 API/规范/参考**只维护 `RUNTIME-MODS-API.md`**，教程只维护 `RUNTIME-MODS-GUIDE.md`，路线图只维护 `RUNTIME-MODS-ROADMAP.md`，
  状态/逐轮记录只维护 `RUNTIME-MODS-STATUS.md`；不要再新增平行的 RM API 文档；旧文档如需保留请放 `archive/`。
- 新增/修改功能时更新对应权威文档 + 本文索引 + `RUNTIME-MODS-STATUS.md`；测试/计数变化同步快照与 README 对应小节。
- 链接检查：`python3 tools/check_docs_links.py`（已纳入 `make ci`）。
- 平台状态声明以代码/构建脚本/验证记录为准（例如 OHOS PC：`PLATFORM=ohos-x86_64` + `ohos/ohos-x86_64.mk` + `c7bf137`），
  README/FAQ 多语言必须同步。
