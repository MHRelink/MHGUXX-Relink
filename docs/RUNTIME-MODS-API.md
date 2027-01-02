# Runtime Mods API 参考（唯一权威）

> 2026-12-25 合并整理：原 `RUNTIME-MODS-REGISTRY.md`、`RUNTIME-MODS-MOD-SPEC.md`、`RUNTIME-MOD-AUTHORING.md`、`RUNTIME-MOD-REVIEW.md`、
> `RUNTIME-MODS-SHARED-STATE.md`、`RUNTIME-MODS-NATIVE-RESOURCES.md`、`RUNTIME-MODS-SAVE-OBTAINABLE.md`、`RUNTIME-MODS-WEAPON-TABLES.md`、
> `RUNTIME-MODS-WEAPON-ICONS.md`、`RUNTIME-MODS-MODEL-HOOKS.md` 已合并为本文档；原 `RUNTIME-MOD-TUTORIAL.md` 合并为
> [`RUNTIME-MODS-GUIDE.md`](RUNTIME-MODS-GUIDE.md)；路线图合并为 [`RUNTIME-MODS-ROADMAP.md`](RUNTIME-MODS-ROADMAP.md)。

> **分层架构**：本文件是 API/规范唯一权威，同时覆盖 L0 底层 Hook/宿主框架（`rm.*`/native ABI/loader/UI/资源）与 L1 MHGU 玩法框架（`mhgu.*`/内容/武器/风格/获取/结算）；两层职责、代码归属与 Phase 2 落地记录见 [RUNTIME-MODS-ARCHITECTURE.md](RUNTIME-MODS-ARCHITECTURE.md)（MHGU 命名点/命中/图标钩子已抽到 `runtime/runtime_mod_gameplay.c`；`RmHitInfo` 在 `runtime/mod_native_gameplay.h`，`mod_native.h` 兼容 include）。

> **状态口径（2026-12-30 校对）**：本文仍是 Runtime Mods **API/规范/ABI 契约的唯一权威**；“某能力现在到哪一步”以 [`RUNTIME-MODS-STATUS.md`](RUNTIME-MODS-STATUS.md) 顶部快照与 `docs/evidence/` 为准。各节标题/注记里的 `P0`/`P1`/`P2`/`P5`/`P2.1`–`P2.4`、`M4`/`M5`、`runNN`、`目标轮` 是**历史里程碑/轮次名**，不代表当前进度；正文里的旧测试计数（如 `749 checks`/`669/0`）也是当时轮次记录，当前计数见 STATUS 顶部快照。
>
> - **已实机**：有 `docs/evidence/` 下的真实游戏日志/截图（如 run122/130/137/153 结算、run139/140 公会卡图标、run148 commands、run187 模组字体、run190/194/195 shader、run201 触控、run192/193 代理模型/道具重放等）。
> - **仅离线验证**：当前只有无头/回放/嵌入式 GU 测试或工具链验证，真实游戏尚未逐项验收（典型：§5.3.8 的原生注册/动作/狩技/工房/战灰/交易/原生菜单行/内容表、RMS1 菜单和私有动画播放、旧 SDK 混用、空中/弹道/SP、联机包回放；`art_capacity`/`art_compatible`/`art_ready` 钩子；§5.3.2 的 MCA/DSP 混音与新 Opus 编解码）。
> - **待实机**：已实现且离线/回放通过，但缺逐屏或实际操作验收；清单见 STATUS“仍需实机”与 [P2-HELP-WANTED.md](P2-HELP-WANTED.md) §1–§4（狩技/换装/工房菜单逐屏、战灰操作、贴身挥击、狩技条、狩猎中的实际扣血、交易与图标逐屏显示/恢复、存档往返、真实任务/场景、新编码 Opus 与 15.arc 语音；Windows/Android/OHOS 由项目方/贡献者验收）。
> - **未实现**（边界，勿按已支持开发）：自定义武器模型网格与对 VB/IB 内容的实质修改/上传（dirty/GPU 同步；`rm.nvn_draw` 只提供读取与安全同字节写回，已实机）；Forge 侧共享状态写入适配器；Prowler/猫的装备、风格与成长 API；全局游戏语言表替换；默认（非 `native=true`）注册路径的 GU 原生菜单注入。各节明列的其它接口限制（旧 `guest_call`/`call_point`/`rm_native_call_v1` 仅 ≤8 个 u32；Opus 仅接受游戏自有容器格式等）继续有效；任意栈参数/完整 VFP/SIMD/多返回请用 §M5-12 的 raw 全帧层（`rm.guest_call_raw`/`rm.call_point_raw`/`rm_native_guest_call_raw_v1`）与 hook 调用帧扩展（`rm.call_arg` 4..4099、`rm.call_arg_vfp`/`rm.call_result_vfp`、`rm_native_call_frame_v1`）。
>
> 证据引用：可入库的实机证据统一在 `docs/evidence/`（索引 [evidence/README.md](evidence/README.md)）；文中早期 `.work/p5-real/...` 为当时工作区日志（未入库，仅作历史记录）。STATUS 顶部快照时点为 run224/`1.0-preview`（59 导出）；其后合并的 PR #71–#75 补充了 WASM LDN 端点/状态、hook 与 LDN 诊断、`rm_native_net_ldn_status_v1`，随后新增只读任务队员查询 `rm_native_quest_party_v1`（PR #76）与按猎人风格分发 Hook 的 `rm_native_style_query_v1`/`rm_native_style_filter_v1`（PR #77），随后又新增 raw 全帧调用与 hook 调用帧导出 `rm_native_guest_call_raw_v1`/`rm_native_call_frame_v1`（§M5-12）以及离线村庄查询和切换（§5.3.8），当前导出 **67** 项。**2026-12-31 V18 B1.1**：Native ABI 升到 **18**（`RmHostApi` 1016 B；新增 `rm_mod_ready_v1`/`rm_mod_state_v1` 两项独立导出 → 共 **69** 项），新增能力查询/生命周期/就绪/环境/manifest 能力协商与三端入口，详见 §11；**2026-12-31 U28a**：8 个 catalog-only kind 的 host 侧 32-bit 内容 ID 落地（不改 ABI/导出数；`0x0006 content32.catalog` = 1/1；§5.3.1/§11.2/§11.7），见 [证据](evidence/2026-12-31-u28a-content32.md)；**2026-12-31 B1.2 报告部分**：`compatibility.json` schema 2（诊断输出，无 ABI/导出版本变化，§11.9）。**2026-12-31 B4-min 核心**：最小握手纯 C 协议库 `runtime/mod_handshake.{h,c}` 离线落地（冻结 wire format/判定/状态机；`make test-handshake` 接入 `make ci`；**未接入 LDN/UDP/游戏线程/F1/报告，不改 ABI/导出/运行时 API，`handshake` 仍 `null`，B4-min 门禁未达成**；§11.7）。**2026-12-31 B1.2b 身份映射**：`content_meta` 可选 `logical_key`、`<runtime_mods>/.identity/mapping.json`、`mapping_version`/`digest`/`content_hash`、预留、`RM_CONFLICT_IDENTITY` 与报告 `identity` 完整视图（仍无 ABI/导出/API 变化；§5.3.3、§11.7、§11.9），见 [证据](evidence/2026-12-31-abi-v18-b12-identity.md)。**2026-12-31 B4-min 接线 Slice 1**：HELLO 经 LDN 虚拟网络 UDP 47360 广播收发、`MHGU_RM_HANDSHAKE=0` 开关、游戏线程逐帧 tick、B1.2b 身份/格式/lag 快照与 `compatibility.json.handshake` 对象（运行时宿主初始化后输出对象，禁用为 `enabled:false`+空 peers，未初始化/关闭后仍 `null`）；**无 ABI/导出/运行时 API 变化（仍 v18 1016 B、69 项导出）**；QUERY/ANSWER 门禁/UX、F1、T14 双实例与 B2 格式 v2 仍未实现，**B4-min 门禁未达成**；§11.7/§11.9，[证据](evidence/2026-12-31-abi-v18-b4min-wiring.md)。**2026-12-31 U29（icon16）**：u16 私有图标槽 128..65535 全链落地（host `content_kind`/claim/alloc、Lua `mhgu.lua` 按 `0x0004` 能力门控、GU `ICONS`/`draw`/`weapon_type`/native `icon_slot`/展示 u16，`0x0004 icon16`=1/1/0），WPN9 `register_icon(u8)` 与 `Weapon.icon: u8` 保留，外部 u16 路径为独立单函数端点 `mhgu_register_icon_v2`；**不改 ABI/导出/存档/网络**（仍 v18 1016 B、69 项导出；仅离线验证，未实机），见 [证据](evidence/2026-12-31-u29-icon16.md)。**2027-01-01 PR #108（native stage services）**：新增 4 个独立可选导出 `rm_native_stage_translate_v1`/`rm_native_arc_check_v1`/`rm_native_scene_key_v1`/`rm_native_town_arrival_v1`（SDK `sdk/runtime-mod/rmod_stage.h` 经 `rm_native_lookup` 探测；客户端实现与 `sdk/runtime-mod/lib/{arc_order,scene_tracks,town_arrival}.h` 共用 `runtime/stage/*` 头文件；不改 `RmHostApi` v18 1016 B/v17 992 B；导出 69→**73**；仅离线/Windows PR 自测，Linux 无头 `make ci` 通过；未改存档/网络），见 PR #108。ABI/格式后续阶段（effects owner/B4-min 接线与联机/B2/B3/B4）状态见 §11.7。导出清单见 `tools/check_host_symbols.py` 与 §M5-6、§M5-12、§5.3.8（RMS1），验收状态仍以 STATUS/证据为准。若本文与 STATUS/代码/测试不一致，改本文并保留上述状态用词。
## 目录

1. [Runtime Mod 作者入门（Lua / WASM / native）](#1-runtime-mod-作者入门lua--wasm--native) — 原 `RUNTIME-MOD-AUTHORING.md`
2. [Runtime Mods 注册规范：武器注册、风格注册与通用注册项](#2-runtime-mods-注册规范武器注册风格注册与通用注册项) — 原 `RUNTIME-MODS-REGISTRY.md`
3. [MHGUXX-Relink 模组制作规范（Runtime Mods）](#3-mhguxx-relink-模组制作规范runtime-mods) — 原 `RUNTIME-MODS-MOD-SPEC.md`
4. [武器基础/等级数据表与自定义数值（M4-1）— 参考模组数据 + 本机实机验证](#4-武器基础等级数据表与自定义数值m4-1-参考模组数据--本机实机验证) — 原 `RUNTIME-MODS-WEAPON-TABLES.md`
5. [M4-3 可见武器图标替换（参考 super-wzk/mhgu-mods，2026-12-24 实机通过）](#5-m4-3-可见武器图标替换参考-super-wzkmhgu-mods2026-12-24-实机通过) — 原 `RUNTIME-MODS-WEAPON-ICONS.md`
6. [M4-5 可获取：用存档把自定义武器放进装备箱/当前装备（2026-12-24 实机验证）](#6-m4-5-可获取用存档把自定义武器放进装备箱当前装备2026-12-24-实机验证) — 原 `RUNTIME-MODS-SAVE-OBTAINABLE.md`
7. [模型/骨骼/顶点缓冲钩子（M5）— 调研与实现状态](#7-模型骨骼顶点缓冲钩子m5-调研与实现状态) — 原 `RUNTIME-MODS-MODEL-HOOKS.md`
8. [Forge ↔ Runtime Mods 共享状态（opt-in，RM 侧/文件快照）](#8-forge--runtime-mods-共享状态opt-inrm-侧文件快照) — 原 `RUNTIME-MODS-SHARED-STATE.md`
9. [Optional Runtime Mods host exports: native resource interfaces, panel focus & scoped Forge companions](#9-optional-runtime-mods-host-exports-native-resource-interfaces-panel-focus--scoped-forge-companions) — 原 `RUNTIME-MODS-NATIVE-RESOURCES.md`
10. [Runtime Mod 审核清单与 `rmod_audit.py`（P3）](#10-runtime-mod-审核清单与-p3) — 原 `RUNTIME-MOD-REVIEW.md`
11. [V18 能力、生命周期、就绪与环境（B1.1）](#11-v18-能力生命周期就绪与环境b11) — Native ABI 18 / U28–U33 状态

---

## 1. Runtime Mod 作者入门（Lua / WASM / native）

> **定位**：本节只做速查入门；完整分步教程见 [`./RUNTIME-MODS-GUIDE.md`](./RUNTIME-MODS-GUIDE.md)，声明式注册/规范见本文 §2–§9，历史对比见
> [`./archive/RUNTIME-MODS-VS-FORGE.md`](./archive/RUNTIME-MODS-VS-FORGE.md)；发现重复/不一致时以本文（API/规范权威）、[`RUNTIME-MODS-NATIVE-ABI-POLICY.md`](./RUNTIME-MODS-NATIVE-ABI-POLICY.md)、STATUS/代码为准。
>
> 信任模型：**运行 mod = 信任 mod**（类似 MC Java 版）。没有沙箱/权限门槛；Lua 有 `pcall` 错误隔离与 3 次错误禁用（不是安全边界）；native 崩溃归因退出码 25。当前状态先看 [`./RUNTIME-MODS-STATUS.md`](./RUNTIME-MODS-STATUS.md) 与 [`evidence/README.md`](./evidence/README.md)；历史阶段记录在 [`RUNTIME-MODS-PHASE2.md`](./archive/RUNTIME-MODS-PHASE2.md)。

### 0. 推荐入口：声明式注册（武器 / 风格 / 通用注册项）

做自定义武器/风格时，优先用 `lib/mhgu.lua` 的注册表 API，而不是手写 `content.register_weapon` + 图标/模型/风格钩子：

```lua
local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()
mhgu.style("mymod:valor_gs", { name = "勇气大剑", base = "valor", kinds = { "gs" },
    gauge = { x = 900, y = 96, w = 150, h = 10, segments = 3, get = function() return gauge, 30 end } })
mhgu.weapon("mymod:fang", { class = "gs", base_id = 1, data_id = 0x7f20,
    stats = { attack = 777, defense = 88, affinity = 25, slots = 2, kire_type = 135, kire_level = 10 },
    icon = "icon", style = "mymod:valor_gs", obtain = { box = true } })
mhgu.finalize()
```

- 详情/规范：[`./RUNTIME-MODS-API.md`](./RUNTIME-MODS-API.md)（参考 super-wzk/mhgu-mods、Rise-Style、Free-Transmog 等源码与 Minecraft 注册表对照；注册项清单、ID 规则、生命周期、API、限制）。
- 制作规范：[`./RUNTIME-MODS-API.md`](./RUNTIME-MODS-API.md)。
- 原生注册（菜单行/动作/狩技/工房/交易/内容表）：见 §5.3.8；上面的 `mhgu` 声明默认走旧克隆/元数据路径，不会自动进入 GU 原生菜单；需要原生行时用 `custom=true`/`native=true`/`mhgu.native_rows`（离线回放验证，逐屏实机待验收）。
- 可运行示例：[`sdk/runtime-mod/examples/regdemo/`](../sdk/runtime-mod/examples/regdemo)（武器+风格+图标+gauge+setting；run105 实机）、
  [`examples/p2-panel/`](../sdk/runtime-mod/examples/p2-panel)（自定义风格列表/获取目录页面；run159 实机截图+点击）。
- 低层 `content.lua`/`rm.*` API 仍可用，见下文与 [`./RUNTIME-MODS-GUIDE.md`](./RUNTIME-MODS-GUIDE.md)。

### 1. 最小 Lua mod

```
runtime_mods/hello/
  mod.ini
  main.lua
```
```ini
[mod]
id = hello
name = Hello
version = 1.0.0
kind = lua
api = 1
game = 1.4.0
lua = main.lua
# 可选清单元数据（显示在统一面板 / rmod_list / 发布物）：
author = Your Name
description = One line about what this mod does
homepage = https://example.com/my-mod
license = MIT
# 可选：启动画面比例（见下）
# startup_aspect = 4:3
# 可选（V18 B1.1）：能力协商；缺必需能力在实例化前失败，可选缺失记日志并允许降级
# requires_capabilities = 0x0001, 0x0005@1
# optional_capabilities = 0x0005
```
```lua
rm.setting_bool{ id='enabled', page='mods', label='Hello enabled', default=true }
local h, e = rm.hook('game.hit', rm.AROUND, 0, function(call)
    rm.call_next(call)
    rm.call_set_result(call, rm.call_result(call) + 1)
end)
if not h then error(e) end
rm.log('info', 'hello loaded')
```
**启动画面比例 `startup_aspect`（run198）**：`mod.ini` 的 `[mod]` 可写 `startup_aspect = 4:3`（也接受 `16:10`、`16:9`、`21:9`、`N:M`、`N/M` 或 0.5..10 的比例数；`Auto` 表示不指定）。**4:3 只是其中一种比例**，任何比例都走同一路径；普通用户/奇怪屏幕比例优先用 `AspectRatio = Auto`（跟随窗口/屏幕比例）或 F1 → Display → Aspect ratio 预设。
宿主在读取配置、创建窗口、初始化渲染器/FSR/HDR 之前扫描已启用 mod 的清单并应用它（`runtime_mods_startup_aspect()` → `config_load()`），所以渲染目标、2D HUD 画布、
GPU 池和所有平台（Linux/Windows/Android/OHOS）的尺寸解析一致，**不是运行期改分辨率**。规则：
- 比例支持 **1:1 .. 10:1**（更窄钳到 1:1；`AspectRatio` 输入范围 0.5..10，但 HUD 能排布的下限是 1:1）；`Auto` 直接跟随窗口/屏幕比例，所以 5:4、3:2、16:10、16:9、21:9、32:9 等都会自动得到对应画面；更窄于 16:9 时 3D 相机保持 16:9 的宽度并上下扩展（Vert+），HUD 按 16:9 设计压扁/贴边（`nvn/vulkan/exec.c` 的既有逻辑，1:1 仍可用）；更宽于 16:9 时向两侧扩展。
- **F1 → Display → Aspect ratio**（启动器自带设置，run198 完善）：`Auto`（窗口/屏幕比例）/ `4:3` / `16:10` / `16:9` / `21:9` / `Custom`（0.05 步进，可设 5:4=1.25、3:2=1.50、32:9=3.55 等任意比例）；`[Display] AspectRatio = 4:3` 或 `1.25` 同样有效。4:3 窗口/屏幕（`Resolution = 1024x768`、`MHGU_WINDOW=1024x768`）铺满；窗口/屏幕比例与图片不一致时按图片比例居中留黑边（present 既有 fit 逻辑）。
- 优先级：`MHGU_ASPECT` 环境变量（调试）> 已启用 mod 的 `startup_aspect`（按启用/目录顺序，后者生效）> `[Display] AspectRatio`（含 F1 预设/自定义）> `Auto` 跟随窗口比例。非法 `startup_aspect` 使该 mod 校验失败并报 `bad startup_aspect`。
- 启用/停用后需重启（清单/设置重启生效）。用法示例：在 `mod.ini` 写 `startup_aspect = 4:3`（不需要 Lua/native 调用）；验证范围见 `evidence/p2/run198-aspect43-mod.txt`（Windows/Android/OHOS 真机、触控布局、装备/过场等未验证）。

把可信的 `hello/` 目录放入 `runtime_mods/`：**所有平台（Windows/Linux/Android/OHOS）下次启动自动加载（drop-in）**，无需手动创建/编辑 `enabled.txt`；删除模组文件夹即卸载，`enabled.txt` 残留旧行会被自动忽略、不报错。`enabled.txt` 现在只用于可选的停用/排序：纯 `id` 行保持独立 mod 顺序，`# off: <id>` 停用（F1 面板开关写入它）；F1 → 模组 可见行与 **运行时模组** 统一面板入口。依赖写在 `mod.ini`：
```ini
[dependencies]
dep-lib = >=2.0.0, <3.0.0
[optional_dependencies]
extra = >=1.0.0
[conflicts]
bad-mod = >=0.1.0
[recommends]
recommended-mod = >=1.0.0
[suggests]
hint-mod = *
[soft_conflicts]
maybe-bad = >=0.1.0
[load_order]
after = dep-lib
```
`[mod]` 可写 `provides = alias1, alias2`；所有段与 `[load_order]` 可用别名。**能力协商（V18 B1.1，2026-12-31）**：`[mod]` 的 `requires_capabilities`/`optional_capabilities`（`ID[@最小版本]`，逗号/空格分隔，每列表最多 16 项）在实例化前校验；缺必需能力 → `missing required capabilities: ...` 加载失败，可选缺失 → `[rm] <id>: optional capabilities unavailable: ...` 日志并继续；旧模组/旧宿主忽略新键。详见 §11.6。**依赖分级（2026-12-30，已实现/离线验证）**：`[dependencies]` 硬依赖（缺失/禁用/失败/版本不符→失败）；`[optional_dependencies]` 可选（缺席 OK，存在须满足 range，否则失败）；`[conflicts]` 硬冲突（启用且匹配→失败）；`[recommends]` 可选建议（缺席/禁用/不符→advisory/F1+日志，不失败）；`[suggests]` 提示级（仅 advisory）；`[soft_conflicts]` 软冲突（匹配→advisory，加载继续）。同一目标名跨段唯一；`provides` 别名解析见下；排序环报错 `dependency/load-order cycle among: <ids> (<edges>)`，别名同样参与。启动诊断为 `[rm] Runtime Mods summary: loaded/failed/skipped/advisory` + 每失败 `failed mod <id>: <reason> (fix: <hint>)` + skipped/advisory 行；F1 运行时模组页新增 `rm.manage.diag.summary` / `rm.manage.diag.fail.<id>` / `rm.manage.diag.warn.<id>.<n>` 行（旧行/help 前缀保留）。详见 [`evidence/2026-12-30-loader-deps-diagnostics.md`](evidence/2026-12-30-loader-deps-diagnostics.md)。**未实施**：环境/入口拆分（U30/B3）、联机 mod 握手门禁/UX（U31：B4-min 已落 HELLO 传输/开关/报告，QUERY/ANSWER 与联机验证仍待）、离线生成/热重载等（阻塞点见证据 §4）；**生命周期阶段/就绪**（U32）已由 V18 B1.1 落地（§11）。

**统一 Runtime Mods 面板（F1 → 模组 → 运行时模组）**：一个入口同时承担 Forge 面板式的**模组清单 + 配置中心**，不再把 mod 设置散落在各 F1 页里：
- **已安装模组清单**：每个已安装 mod（含未启用/加载失败的）显示 `name`、`version`、`kind`、`author`、`description`、`homepage`、`license`，以及每个依赖的**实时状态**（`requires dep = range: ok 2.1.0` / `missing` / `disabled` / `needs >=3.0.0, found 2.1.0`；`optional` 缺失显示 `not installed`；`conflicts` 命中显示 `CONFLICT ACTIVE with ...`）；`rm.manage.toggle.<id>` 开关写 `enabled.txt`/`# off: <id>`（全平台一致；重启生效；删除模组后残留行自动忽略/清理）。
- **实际加载顺序**：按依赖/可选依赖/`[load_order]` 拓扑排序后的真实 `H->mods` 顺序列出（`1. dep-lib 2.1.0`…），独立 mod 保持 `enabled.txt`/目录顺序。
- **全部 mod 设置**：按 mod 分组列出所有 `rm.setting_*` 行（跨 F1 页），行 ID 与各页里的 `rm.<mod>.<setting>` 相同、控件/保存/重置行为一致；未启用/失败 mod 没有设置行。
- **冲突与错误**：`Mod conflicts` / `No conflicts found` / `Last error` 与旧管理页一致。
- 选择 **导出模组兼容性报告** 可将本次加载顺序、注册状态、挂钩、补丁、可用计数及结构化冲突记录保存到运行时模组根目录的 `compatibility.json`（**schema 2**，2026-12-31 V18 B1.2 报告部分；schema 1 字段全部保留，新增 `host`/`hook_order`/`identity`/`resources`/`formats`/`handshake` 与模块扩展；B1.2b 补全 `identity` 的映射/逻辑键/冲突视图与顶层 identity/预留冲突行；B4-min 接线 Slice 1 使 `handshake` 在运行时宿主初始化后为 HELLO/peer/stats 对象、禁用为 `enabled:false`+空 peers、未初始化/关闭后仍 `null`）。仅在手动导出时写入，覆盖上次报告。详见[字段、范围与隐私说明](RUNTIME-MODS-COMPAT.md) 与 §11.9。
- 按需排查函数挂钩时，启动前设置环境变量 `MHGU_RM_HOOK_STATS=1`。默认关闭。F1 的运行时模组诊断页在 `Hook statistics` 下按注册项显示本次会话有活动的挂钩。选中行可看详情，正常关闭时日志输出同样的 `[rm:hook-stats]` 摘要。
  - 模组 ID 后的编号是本次加载的挂钩句柄。按阶段和入口区分。`calls` 是实际回调次数，`errors` 是回调报错次数。统计不包含指令挂钩和事件。
  - AROUND 的一次调用最多计一次 `next`，重复读缓存不重复计数。仅在成功短路时区分调用过 `call_skip` 的 `skip` 和直接返回的 `no_next`。报错后由宿主继续执行的情况不算主动短路。
  - `missed` 是这一项因前面的 AROUND 短路而未执行的次数，仅统计当时仍有效的后续 AROUND 和 REPLACE。`last` 表示最近一次造成跳过的模组与挂钩编号。AFTER 仍会执行。短路也可能是有意替换，计数本身不能证明冲突。运行时读数为并发采样，不表示耗时。
- 旧 F1 页里声明的设置行仍保留（向后兼容）；F1 模组页的 `Runtime Mods` 入口打开这个统一面板。
- 清单元数据字段长度上限：`author` ≤ 63、`description` ≤ 255、`homepage` ≤ 127、`license` ≤ 47 字符（超出由 `rmod_check` 报错；运行时按固定缓冲区截断）。

**模组清单 / 依赖工具**：`python3 sdk/runtime-mod/rmod_list.py [--json] [--check] [MOD_ROOT ...]` 扫描 `runtime_mods`（或单个 mod 目录）输出：每个 mod 的清单元数据、依赖状态（`ok`/`missing`/`disabled`/`version-mismatch`/`absent`/`clear`/`conflict`）、确定性加载顺序、问题列表；`--json` 生成 format 1 的机器可读清单（供启动器/打包/审核用），`--check` 在缺失依赖/版本不符/冲突/循环/清单错误时退出 1。测试 `tests/test_rmod_list.py`；`rmod_new.py` 已支持 `--author`/`--description`；`mod.ini.example` 带全部字段。

> **参考与授权**：我们参考最多的外部 SDK（super-wzk `mhgu-sdk`/`mhgu-mods`、Rise-Style 等，见下文各节引用）经原作者授权可供本项目参考/移植；依赖管理、清单/面板等设计也对照其 Forge 侧短板做了 RM 原生补齐。引用/移植处保留来源说明；外部模组仍不随仓库打包/内置（Eden Browser、Anime Toon 等），详见 `THIRD_PARTY_NOTICES` 与各节引用。

### 2. Lua API 速查

- **场景主相机** 在注册期调用 `rm.camera_watch()`，之后 `rm.camera()` 返回只读快照的副本或 `nil`。WASM 可选导出 `rmod_camera_v1`，Native 查询 `@host` 的 `render.camera`。字段、失效条件和示例见[三端相机指南](SCENE-CAMERA.md)。

- **F1 行**：`rm.setting_bool/int/choice/text/float/action{ id, page='mods', key, label, help, label_key, help_key, default, choices, min, max, step, fn }`；`rm.config_get_bool/int/choice/text/float(key)`。 `rm.reset_settings()` 把**调用模组自己**的全部设置恢复为注册时的默认值（跨 F1 页，不影响其它模组，仍遵循普通 Save/Discard 语义；Lua action 里可直接调用）。
- **F1 浮点控件** 给 `rm.setting_float` 设置有效的 `min`、`max` 和正数 `step` 后，桌面端在空间足够时显示滑块。拖动从下限按步长取值，也能到达上限。点击数值或按确认可输入范围内的精确值，输入不受拖动步长限制。右侧回转箭头恢复这一项的注册默认值，悬停可查看默认值。方向键与手柄左右键仍按步长调节，触屏保留加减键。未指定边界时使用的下限 -1000000 或上限 1000000 保留原步进显示。沿用原有保存与放弃操作。
- **F1 设置分类** Lua、WASM 和原生模组都可以在 `mod.ini` 旁放一个 UTF-8 的 `settings_groups.ini`。每行定义一个分类，格式为 `分类ID = 显示名称 | 设置ID, 设置ID前缀*`。匹配的是注册设置时使用的 `id`，保留大小写。分类按文件顺序显示，重复命中的设置归第一个分类。空分类省略，未分组设置按注册顺序显示在顶部。可在 `locales/<语言>.ini` 用 `settings.group.<分类ID>` 翻译标题。文件最多 16 KiB、32 个分类，每类最多 48 个匹配项。旧宿主直接显示平铺设置，分类配置无效时也会回退到平铺设置。

  ```ini
  presets = Presets | apply_style, preset_*
  advanced = Advanced lighting | shadow_bias, light_*
  ```
- **入口钩子**：`rm.hook(point_or_addr, phase, priority, fn [, flags]) -> handle`，`rm.hook_remove(handle)`；phase：`rm.BEFORE`/`rm.AROUND`/`rm.AFTER`/`rm.REPLACE`；命名点（共 21 个，注册于 `runtime/runtime_mod_gameplay.c`；run190 新增的 6 个见 §M5-5）：`game.update`、`game.hit`、`game.hit.damage`、`game.hit.settle`、`game.monster.apply`、`game.monster.aggro`、`game.reaction.rank`、`game.net.action`、`game.equip.lookup`、`game.equip.icon_rect`、`game.equip.icon_set`、`game.model.draw`/`before_draw`/`after_draw`/`stage_draw`/`draw_model`/`pose_a`/`pose_b`/`start_clip`、`game.actor.draw`、`game.item.effect`；任意函数入口用 `rm.hook(addr, ...)`。
- **调用控制**（hook 回调收到整数 `call`）：`rm.call_arg(call, idx)` / `rm.call_set_arg(call, idx, v)`（0..3 = r0-r3；4..4099 = 入口栈词 `entry_sp+4*(idx-4)`，逐次 `kernel_mapped` 校验，最多 4096 词）、`rm.call_result(call[, idx])` / `rm.call_set_result(call, v[, idx])`（idx 0..3 = r0-r3，默认 r0）、`rm.call_arg_vfp(call, idx)` / `rm.call_set_arg_vfp(call, idx, word)`（VFP/SIMD 原始 32 位词 0..63；BEFORE/AROUND 调 `call_next` 前/REPLACE）、`rm.call_result_vfp(call, idx)` / `rm.call_set_result_vfp(call, idx, word)`（AFTER/AROUND 调 next 后/REPLACE；AROUND 调 next 前只写）、`rm.call_next(call)`（AROUND）、`rm.call_skip(call, value)`；语义/限制见 §M5-12。
- **事件**：`rm.event(name, fn) -> handle`，`rm.event_remove(handle)`；`host.frame`、`host.settings_save`，以及全部已注册的 `game.*` 命名点（含 `game.hit.damage`/`game.hit.settle`/`game.equip.icon_rect`/`game.equip.icon_set`/`game.model.*`/`game.actor.draw`/`game.item.effect`，按名称订阅）；回调收到 `{name, dt}`；普通 `game.*` 在点执行后发出（`dt=0`）。WASM 的数值事件号见 §1.3（仅 1..14；run190 新增的 6 个模型/actor 点无 WASM 数值事件映射，WASM 可用 `rm_hook_add("game.…")` 按名称挂钩或改用 Lua/native 事件）。
- **补丁**：`rm.patch_add(addr, bytes, label) -> handle`、`rm.patch_remove(handle)`；数据区叠加/冲突保留先到者/恢复；代码区（同一函数内）自动 `dispatch_interpret` 解释执行（移除后函数保持解释）。
- **客机访问**：`rm.point_addr(name)`、`rm.game_base()`、`rm.guest_read_u32/write_u32`、`rm.guest_read_bytes/write_bytes`、`rm.guest_call(addr, a0..a7)`（旧 8 参接口：r0-r3+栈；仅钩子/事件/动作的游戏线程回调）、`rm.guest_call_raw(addr, frame[, opts])` / `rm.call_point_raw(name, frame[, opts])`（raw 全帧：任意栈参数 + 完整 VFP/SIMD + r0-r3/r12/fpscr/多返回；§M5-12）、`rm.guest_scan(pattern [, start [, size]])`；**P4**：`rm.guest_alloc(size)`/`rm.guest_free(addr)`（HLE 堆 arena 复用）、`rm.guest_exec(addr, a0..a7)`（执行 `guest_alloc` 块内 ARM 代码，解释/JIT）。
- **指令级钩子**：`rm.hook_insn(addr, rm.BEFORE|rm.AFTER, priority, fn)` / `rm.insn_remove(h)` / `rm.insn_skip(call, new_pc)`；含 PC 的函数切解释器；有指令钩子时解释器 JIT 关闭（性能注意）；优先用入口/命名点。
- **自定义 UI**：`rm.ui_panel(title, function() ... end)` / `rm.ui_remove(h)`；控件 `ui_text`、`ui_button`、`ui_checkbox`、`ui_slider`、`ui_input`、`ui_select`、`ui_table`、`ui_tree`/`ui_tree_end`；**P4 自绘/资源**：`asset_read`、`ui_texture`/`ui_texture_raw`/`ui_texture_destroy`、`ui_space/rect/line/text_at/image/image_at/progress/content_w/h`；**自定义 UI 字体（2026-12-27）**：`ui_font(source[, size])`、`ui_font_raw(bytes[, size])`、`ui_font_use(handle)`（见 §3.6.1）；面板存在时自动捕获 overlay 输入（不打开 Forge 窗口）；`rm.ui_panel(title, fn, {hud=true,x=,y=,w=,h=})` 为只读 HUD（不捕获输入、无标题栏、固定坐标）。
- **其它**：`rm.notify(title, text)`、`rm.log(level, msg)`、`rm.mod_loaded(id)`、`rm.mod_version(id)`、`rm.api_version()`；完整列表见 [`sdk/runtime-mod/README.md`](../sdk/runtime-mod/README.md)。
- **V18 能力/生命周期/就绪（B1.1，2026-12-31）**：`rm.capability(id)` → 能力版本整数（0=不支持/未知/非法）；`rm.capability_flags(id)` → flags（bit0=experimental）；`rm.stage()` → `"pre_register"|"register"|"setup"|"ready"|"shutdown"`；`rm.mod_ready(id)` → bool；`rm.mod_state(id)` → `"absent"|"registering"|"setup"|"ready"|"failed"|"disabled"`；`rm.on_stage("setup"|"ready"|"shutdown", fn)` → handle（仅 mod 初始化/加载期间；回调 `fn(stage)` 收到阶段名字符串，无参函数可忽略；每阶段只触发一次、错误 pcall 记日志）；`rm.stage_hook_remove(handle)` → bool。能力 ID/错误文本/状态映射见 §11。

#### 可选的 Lua 特效播放（实验 V1）

用 `rm.fx and rm.fx.version == 1 and rm.fx.available()` 检查宿主。在 `main.lua` 注册期调用 `rm.fx.load`，在事件回调里用 `ready` 与 `play` 请求世界空间特效。`alive`、`move`、`inputs`、`trigger`、`pause`、`resume`、`tail` 和 `stop` 只操作本模组的实例。启动器负责相机、时钟与卸载回收。见 [Lua 接入指南](LUA-EFFECTS.md) 和 [命中示例](../sdk/runtime-mod/examples/lua-hit-fx/main.lua)。

### 3. WASM（`kind=wasm`，Linux/Windows 桌面与 Android 默认启用；OHOS 默认关闭）

```ini
[mod]
id = wasm-hello
name = WASM Hello
version = 1.0.0
kind = wasm
wasm = wasm-hello.wasm
api = 1
game = 1.4.0
```
- 头文件 [`sdk/runtime-mod/wasm/rmod_wasm.h`](../sdk/runtime-mod/wasm/rmod_wasm.h)；`clang --target=wasm32 -O2 -nostdlib -Wl,--no-entry -Wl,--export=rmod_init -Wl,--export=<cb> ...`。
- import 模块 `rm`；导出 `rmod_init() -> i32`、hook `fn(i32 call_id)`、event `fn(i32 kind)`（1 host.frame、2 host.settings_save、3 game.update、4 game.hit、5 monster.apply、6 monster.aggro、7 reaction.rank、8 net.action、9 equip.lookup、10 hit.damage、11 equip.icon_rect、12 equip.icon_set、13 hit.settle、14 model.draw；run190 新增的 `game.model.draw_model`/`pose_a`/`pose_b`/`start_clip`、`game.actor.draw`、`game.item.effect` 无 WASM 数值事件映射，可用 `rm_hook_add` 按名称挂钩）、ui panel 无参 `fn()`、action 无参 `fn()`。
- **V18 新增只读导入（B1.1，2026-12-31；旧宿主拒绝含这些导入的模块，旧模块不导入不受影响）**：`rm_capability_version(capability_id) -> i32`（版本或 0）、`rm_capability_flags(capability_id) -> i32`（flags 或 0）、`rm_stage() -> i32`（`RM_STAGE_*` 0..4）、`rm_mod_ready(id_ptr, id_len) -> i32`（1/0）、`rm_mod_state(id_ptr, id_len) -> i32`（`RM_MOD_STATE_*` 0..5；不返回 reason）。字符串一律 `(ptr,len)`；WASM 本批不提供 stage hook 注册（只有查询/降级）。详见 §11 与 [`rmod_wasm.h`](../sdk/runtime-mod/wasm/rmod_wasm.h)。
- 示例：[`examples/wasm-hello`](../sdk/runtime-mod/examples/wasm-hello)；当前限制：无 WASI libc；Linux/Windows 桌面与 Android 默认启用 WAMR（Linux 桌面 Fast-JIT/interp，Android interp/AOT，Windows 亦随测试构建 WAMR），OHOS 默认关闭（`RM_WASM=0` 构建）。
- **AOT（可选，推荐移动端/启动性能）**：`sdk/runtime-mod/fetch_wamrc.sh` 取预编译 wamrc 2.3.0；`wamrc -o mod.aot mod.wasm`（Android：`wamrc --target=aarch64 -o mod.aarch64.aot mod.wasm`）；manifest 同时给 `wasm = mod.wasm` 和 `aot_x86_64 = mod.x86_64.aot` / `aot_aarch64 = mod.aarch64.aot`（或通用 `aot`）；运行时按主机架构选 AOT，缺省回退 wasm。`rmod_check` 校验 `\0asm`/`\0aot` magic；`rmod_pack` 会把 `.aot` 一起打包。

#### 可选的 WASM 特效播放（实验 V1）

启用 Effekseer 的宿主在 `rmod_init` 成功后查找可选导出 `rmod_fx_port_v1() -> i32`，每个实例只保存自己的 WASM 缓冲区偏移。
`host.frame` 事件回调成功返回后处理一个新序号的批次，写入回执，并对非空批次调用可选的 `rmod_fx_complete_v1(i32) -> void`。
每批最多 8 条实例命令。端口、实例、待提交的资源和回收都按模组归属。宿主不向 WASM 传递 Native 函数表、全局资源键或 GPU 句柄。
没有新增导入。旧宿主或未提供服务的构建保留零初始化的 `RM_FX_OFF`。`0x0005` 仍然只查询 Native 播放入口。
模组需要检查 `reply.ready_ports`、当前序号和逐条接受结果。字段、状态和接入顺序见 [协议头](../sdk/runtime-mod/wasm/rmod_wasm_effects.h) 与 [接入示例](WASM-EFFECTS.md)。

### 4. native（`kind=native`，Linux/Windows 桌面；Android 经 PR #16 暂存加载可用；OHOS 按政策禁用；macOS 未提供）

- **按宿主平台选择入口库（PR #18）**：`mod.ini` 的 `[mod]` 可写 `native_<os>_<arch> = <file>`（os = `windows`/`android`/`linux`/`macos`，
  arch = `x86_64`/`aarch64`；如 `native_windows_x86_64 = example.dll`、`native_android_aarch64 = libexample.so`）。精确匹配优先且与键顺序无关；
  未声明当前平台时才回退 `native = ...`；选中的入口缺失/非法/加载失败时模组直接失败，不会回退到其他库；`rmod_check` 检查所有声明的入口
  （同目录纯文件名、1–127 字节、文件存在）；旧宿主只识别 `native`。
- 头文件 [`runtime/mod_native.h`](../runtime/mod_native.h)，导出 `rmod_init(const RmHostApi*)`、可选 `rmod_shutdown`；**可选导出 `rm_native_ui_font_v1`**（`RmNativeUiFontV1`，自定义 UI 字体，见 §9）；`RM_NATIVE_API_VERSION` **18**（v6：`guest_alloc/guest_free/guest_exec`；v7：`asset_read/asset_free`、`ui_texture_*`、自绘 `ui_*`；v8：`romfs_read/romfs_exists`；v9：`input_*`、`keybind_*`、`net_*`、`ui_panel_add_ex`；v10：`save_*`、`data_*`；v11：`*_list_*` 枚举；v12：`input_sticks/touch`；v13：`save_tx_*`/`ui_page_add`；v14：`guest_call_fp`；v15：`hit_context`；v16：`shared_set/get/delete/exists`；v17：`RmHitInfo` 增 hp_confirmed/settled/positive/aggregate/pending_count/pending；**v18：`RmHostApi` 1016 B = v17 992 B 前缀 + `capability_query`/`lifecycle_register`/`environment_get` 三指针；新增 `RmCapabilityQueryV1`/`RmLifecycleOpsV1`/`RmEnvironmentV1`/`RmModStateV1` 与独立导出 `rm_mod_ready_v1`/`rm_mod_state_v1`，详见 §11**）（F1 六类 + locale、钩子/事件/指令钩子、调用控制、guest、补丁、UI 面板、`game_base`/`point_addr`/mod 查询）。**旧模组**：未声明 `native_abi_min/max` 仍按 v17（必要时 v13）协商、零重编；仅声明范围含 18 的模组拿 v18 表（§11.2/§11.6）。
- 回调运行在游戏线程；native 崩溃归因 exit code 25；Lua 错误不会杀进程。

### 5. 错误、调试与打包

- 错误：Lua `pcall` 捕获；WASM trap 捕获；同一 mod 3 次错误禁用其钩子/事件/面板；管理页显示最近错误与 `kind=`。
- 调试：`rm.log('info', ...)`；F1 → 模组 → 运行时模组（冲突/失败）；进程日志 `log.txt`；native 崩溃看 backtrace 与 exit 25；解释器统计 `MHGU_INTERP_STATS=1`。
- 静态检查：`python3 sdk/runtime-mod/rmod_check.py runtime_mods/<id>`（未知 API/事件、locale 缺键、manifest/依赖、WASM magic 等）。
- 脚手架（P3）：`python3 sdk/runtime-mod/rmod_new.py my-mod --kind lua|native|wasm [--dest DIR]`；native/wasm 会生成 `build.sh`（C 与 Rust 示例：[`examples/wasm-rust`](../sdk/runtime-mod/examples/wasm-rust)）。
- 发布密钥/索引/安装（P3）：`rmod_pack.py keygen --out keys`（ed25519 密钥对）→ `pack ... --ed25519-key keys/ed25519.key` → `index repo/ --ed25519-pub keys/ed25519.pub` → `install repo/index.json my-mod --dest runtime_mods --ed25519-pub keys/ed25519.pub`（`--force` 覆盖；安装前校验 sha256/签名/rmod_check）。
- 打包/校验（P3 starter）：
  ```sh
  python3 sdk/runtime-mod/rmod_pack.py pack runtime_mods/hello -o hello.rmod
  python3 sdk/runtime-mod/rmod_pack.py verify hello.rmod
  python3 sdk/runtime-mod/rmod_pack.py keygen --out keys
  python3 sdk/runtime-mod/rmod_pack.py pack runtime_mods/hello -o hello.rmod --ed25519-key keys/ed25519.key
  python3 sdk/runtime-mod/rmod_pack.py verify hello.rmod --ed25519-pub keys/ed25519.pub
  ```
  详见 [`RUNTIME-MODS-PHASE3.md`](./archive/RUNTIME-MODS-PHASE3.md)。

---

## 2. Runtime Mods 注册规范：武器注册、风格注册与通用注册项

> 面向模组作者的设计 + 现行实现（`sdk/runtime-mod/lib/registry.lua`、`mhgu.lua`；原生内容注册见 §5.3.8，旧 SDK/Forge 共存见 §5.3.8 与 §9）。
> 目标：把“注册（registration）”变成**声明式、可校验、有生命周期、可组合**的模组开发入口，而不是每个模组
> 自己重复写钩子、克隆、补丁、图标、HUD 和存档流程。本文先说清楚参考模组和 Minecraft 的做法，再给出
> MHGUXX-Relink 的注册表清单、规范与 API。

### 1. 参考模组审阅结论（用户提供的源码）

#### 1.1 `super-wzk/mhgu-mods`（历史对照；Relink 注册转换数据见 §5.3.8 的 `0f76432`）

Rust 编写的 Forge/NRO 内容 SDK（`crates/mhgu-sdk` + `plugins/mhgu-sdk-runtime`），目前最完整的 MHGU 模组
注册体系，值得直接借鉴：

| 注册/服务 | 作用 | 关键约定 |
| --- | --- | --- |
| `WeaponRegistry` / `WPN9` | 注册独立武器类型、风格、图标、装备条目、等级、模型、商店/工房/强化/派生 | `Weapon { id, ranged, icon }`；`Style` 与武器类型绑定；`register_icon(slot, path)` 把 128–255 私有槽绑定到独立 64×64 GU TEX（WPN9 布局冻结；U29 的 128..65535 u16 路径走独立单函数端点 `mhgu_register_icon_v2`，见 §11.7）；`register_equipment(&Equipment, &[Level], name, desc, model)` |
| `StyleRegistry` / `StyleRegistryV4` | 注册风格、动作、控制器、规则、HUD、预载、联机回放 | `Style { id(10..65535), weapon, art_slots, actions, commands, guard, rules, ... }`；`when_ready` 回调节点；独立控制组/动作组槽位、风格 ID 写存档并联网 |
| `EquipmentManager` / `EQM1` | 装备实例、原生行/高编号原生武器、防具/护石、特效/词条模板、预设、商店/工房交易 | 全局 `EquipmentId`：`0..255` 给原生低编号行，`256..65535` 给独立武器与高编号原生武器，同号只能登记一次；模型号自动分配（`w14` 150 起，其余 200 起，防具 800 起）；`StoredWeapon` 按实例保存等级/珠子/弩配件/猎虫（V2/V3 存档） |
| `ItemRegistry` / `ITM1`、`IMS1` | 追加式自定义道具/素材、多语言名称/说明、图标、堆叠、箱/袋侧车 | 道具 ID 高编号写角色侧车；不覆盖原生行 |
| Monster / Quest / Map 注册 | 自定义怪物/变种、任务、报酬、地图、场景 | 独立物种/任务 ID 与资源归档；任务 ID `>= 10000000`；与原生回退隔离 |
| 内容编号规范（`docs/content-ids.md`） | 保护 GU 原生编号；给风格、动作、控制器、地图、任务、物种、道具、装备划段 | “保留 GU 受保护编号和已发布内容的身份”；新运行时必须能拒绝旧号段/冲突；有 `verify_*` 回归脚本 |
| 数据驱动清单 + 代码描述符 | 装备/道具/任务/地图走 JSON 清单；武器类型、风格、控制器、回调走 Rust 插件 | 清单先静态校验（字段、引用、ID、资源），插件在 `when_ready` 注册一次；SDK 无内容时完全走 GU 原生行为 |

**当时版本（`92d9118`/`57538a3`/`4914d60`/`003fd1e`）新增的、与本规范直接相关的变化：**

- **统一高编号原生武器与独立武器的装备管理**：原生武器的低编号（`≤255`）仍追加 GU 表；高编号（`256..65535`）
  与独立武器共用全局 `EquipmentId` 注册表和实例模型；同号只能登记一次；原生类别仍只用 `0..255` 的 `mNo`/派生槽；
  高编号原生武器支持自动模型号、装备箱/工房/强化/派生/名片/联机资料，以及弩改装/猎虫参数（存档 V3）。
- **图标规则**：高编号原生武器沿用 GU 同类武器图标——按类别 `7 + kind` 查 GU 图标表 `0x0162E7DC`（与原版
  `0x560C5C` 一致）；装备箱/商店/工房/强化派生列表共用查到的图集 0 槽位；独立武器沿用各自登记的图标
  （64×64 TEX，私有槽 128–255；U29 起 128–65535）。这解释了为什么“图标绑定武器类型”：原生/高编号原生绑定的是**类别**，
  独立类型绑定的是 `Weapon.icon`。
- **统一猎人攻击结算生命周期**（`4914d60`，`crates/mhgu-sdk/docs/combat.md`）：把命中/受击/部位/词条/动作事件
  收敛到统一生命周期；内容插件通过声明式规则和回调参与，而不是各自复制结算入口。提示：风格/词条类的“注册”
  应当尽量声明规则与回调，而不是直接改共享结算函数。
- 文档清理（`003fd1e`）：`docs/porting/*`、`docs/design/*`、SDK 文档成为规范入口；旧怪物接口被移除，体现
  “注册表要能演进/废弃旧入口”的 ABI 思路。

#### 1.2 `MHGU_Voice_Tools`（语音工坊 / Voice Mod Exporter）

用户提供的语音 Mod 制作工具包（Python + PySide6 + 打包的 ArcTool/AdpcmEncoder/vgmstream），面向 Windows Recomp 的**猎人语音 ARC 覆盖 Mod**，是“资源/音频包”类模组的成熟范式：

- **槽位注册表**（`exporter/core/slots_def.py`）：`SLOTS` 13 条声明（`slot_id`、`display_name`、`file`、`target_mca`、`gain_factor`、`reverb_tail_ms`）+ `ARC_PATH_PREFIX`、`TARGET_ARC=nativeNX/arc/player/com/f/vo/15.arc`、`MOD_FOLDER_NAME`、`PRESERVE_PATTERNS`（`*.sbkr`/`*.srqr`）、`PRESERVE_EXPLICIT`（`f15_12/13.mca`）。换槽位 = 改这组声明并跑 `--validate-only`，槽位/路径不散落在 UI/编码逻辑。
- **清单 + 校验**（`manifest_builder.py`）：`manifest.json` 记录 schema/package version、generator、`target_arc`、源 ARC SHA256、`entry_count`、`preserve_from_source`、`audio_spec`（48k/单声道/16bit/ADPCM）、`target_peak_ceiling_dbfs=-1.0`、`gain_authority=gain_factor`、soft_tanh limiter、`mod_folder_name`、toolchain、slots 的 WAV 探测/时长/峰值；构建前 10+ 步断言（preserve 展开非空、preserve 与 slots 互斥、target 唯一且存在、条目数一致、SHA256、WAV 格式/峰值/时长、混响尾），失败即中止并输出 `AssertionReport`。
- **确定性产物**（`build_pipeline.py`）：按源 ARC 模板替换目标 MCA，DSP→增益→软限幅→ADPCM 编码→回包→重新解析校验 preserve/条目数→vgmstream 回解校验→输出**固定时间戳/权限/跨平台一致的确定性 zip**；根为 `<MOD_FOLDER>/romfs/nativeNX/arc/player/com/f/vo/15.arc`，`_build_info/` 放 wav、manifest、build_report、解码试听 wav。
- **边界与合规**：分发包**不含游戏原始 ARC/素材/成品 Mod**；源 ARC 与录音由使用者自备；第三方工具（ArcTool MIT、vgmstream ISC、AdpcmEncoder 未附明确许可）列出来源/许可/替换方式；文档提醒换槽位需同步槽位定义、preserve、`entry_count`。
- **启示**：资源/音频类模组适合“**声明式槽位表 + manifest + 构建前断言 + 确定性打包 + 构建报告**”，不需要运行时 Lua；Runtime Mods 注册层应把这类内容作为**资源包/音频包注册项**（`audio` kind 仅校验/保留 manifest，构建仍由工具/ARC 管线完成），而不是塞进 `style/weapon`；同时保留“不改真实存档/不内置游戏文件/外部工具许可清单”的规范。

#### 1.3 `CatGrowth-RE148`（Prowler/猫成长 Native C 模组，2026-12-25 收到）

另一个作者提供的源码（`cg148117/`，310 文件、5.9 MB；**无 README/LICENSE**，仅作参考阅读，不要直接复用其代码/素材）：

- **形态**：单文件 `cat.c`（47 KB）+ 90 个 `.inc`/32 个 `.h`（`gear.h`/`styles.h`/`profile146.h`/`elements.h`/`fusion_map.h` 等）+ 178 个 Python
  脚本（资产/夹具生成 + `terrain_test`/`v19_test`/`dlc_test`/`stress`/`bench`/`barrel_stress`/`check_all` 等离线验收）+ 4 个 JSON/CSV 数据
  （`fixtures32.json`、`profile82.json`、`themes.json`、装备/地图/异常 CSV）。内容围绕猫（Prowler）等级/装备/风格/技能/FX/HUD 的完整玩法系统。
- **构建**：`build.py` 用 `zig cc -target arm-linux-gnueabihf -mcpu=cortex_a9 -marm -mfpu=vfpv3 -ffreestanding -Os` + `ld.lld -T link.ld`
  生成裸 ARM ELF，再手工拼 NRO 头/`.rodata`/`data`/`mod` 元数据与导入表（仅 `forge_onLoad/onInit/forge_mem_getMainTextAddr/
  forge_hook_create/forge_log` 等 Forge 导出），可选 `-DCAT_HUD` 编出 HUD 变体；产物 `CatGrowth/romfs/nativeNX/plugins/z_cat_growth.nro`。
  无外部 SDK/运行时，完全 Forge 插件 ABI；与 Runtime Mods 的 `RmHostApi` 不兼容。
- **可借鉴**：① 最小 Forge NRO 启动/确定性构建/可选 HUD 双变体（与 super-wzk 的 SDK 路线互补）；② 玩法逻辑用大量静态数据表 + Python 离线
  夹具/压力测试（`check_all.py`）验证，不依赖每次进游戏；③ 猫/Prowler 的玩法面（猫装备/风格/技能/成长）仍未覆盖——§5.3.8 的原生注册只覆盖猎人武器/风格/招式/狩技/工房/任务/怪物/道具/防具/护石等，没有猫装备或猫风格注册 API；现有相关能力仅代理模型/资源绘制（`rm.proxy_*`，run192 可画帕利科副本），不含 Prowler 游玩逻辑；
  属 P2/P3 研究范围；④ 无 README/许可，参考价值 > 复用价值，若要吸收任何代码需先向作者确认许可。

#### 1.4 其它模组源码

- **Rise-Style Charge Blade / Switch Axe / Long Sword（Akumi-xu）**：风格（“凌光风格/崛起风格”）是**重型内容**：
  不仅是一个名字，而是一整套动作/输入派生/移动/音效/特效/狩技/替换技/设置/猎人笔记，需要 NRO 插件 + ARC 差分合并 +
  菜单/风格列表/动作表/狩技（`style.c`、`refmap`、`build_*.py`、`package_*.py` 等）。这验证了两点：
  1. **风格注册 ≠ 只写一个描述符**；Relink 内置的动作图、狩技和风格入口见 §5.3.8；
  2. 风格注册必须有**明确的玩家可见入口**（装备箱风格列表/狩技界面/手册）和**可卸载/恢复原生**的边界。
- **Free-Transmog**：外观预设/配色按角色保存、可扩展预设组、旧预设兼容、“卸载前先解除原生幻化”；对应
  “注册项要有持久化身份与卸载清理”。
- **Rise-Sharpness-HUD**：HUD 资源/插件覆盖；对应 HUD/资源类注册与冲突（同一 HUD 只能一个覆盖）。
- **Seikret、外观工具 12.3、LS Stride 等**：分别是坐骑/动作资源、ARC 资源/改名工具、单点钩子；说明除“内容注册”外，
  还有**资源/工具类**和**轻量钩子类**模组，不应被重型注册表强迫改造。
- **`mhgu-mod-port` SKILL**：强调“先确认范围/底包/GU 可复用项；逐招验收；保留原生回退；工具/资源/实机证据分开”；
  注册规范也应输出可验证的声明（ID、动作、资源、验收项），而非隐藏副作用。

### 2. Minecraft 模组注册表对照

Minecraft（Java 版 Forge/NeoForge/Fabric）把“注册”作为模组与游戏引擎的正式契约：

- **命名空间 `ResourceLocation` / `Identifier`**：所有注册项都有 `namespace:path`，模组默认命名空间就是 mod id；
  同名注册项不能重复注册，注册表在所有模组加载完成后冻结（`Registry` 冻结；Forge 用 `RegisterEvent` /
  `DeferredRegister`，Fabric 用 `Registry.register`）。
- **类型化注册表**：物品 `ITEM`、方块 `BLOCK`、方块实体 `BLOCK_ENTITY_TYPE`、实体 `ENTITY_TYPE`、菜单 `MENU`、
  配方序列化器/类型 `RECIPE_SERIALIZER`/`RECIPE_TYPE`、战利品表 `LOOT_TABLE`、附魔/药水/状态效果
  `ENCHANTMENT`/`POTION`/`MOB_EFFECT`、属性 `ATTRIBUTE`、粒子/声音、创造模式标签页 `CREATIVE_MODE_TAB`、
  数据包注册表（生物群系/结构/维度/画/伤害类型/结构处理器等）。
- **生命周期**：mod 构造期只登记 `DeferredRegister`；`RegisterEvent` 把延迟项填进注册表；随后 `commonSetup`/
  `FMLCommonSetupEvent` 做跨引用与运行期初始化；客户端 `clientSetup`；数据包重载（`AddReloadListenerEvent`/
  `SimpleJsonResourceReloadListener`）处理数据驱动注册表；注册表冻结后不允许再注册。
- **标签/数据生成**：`TagKey` 给注册项分组（工具类型、可生产配方、可接受附魔等）；`DataGenerator` 生成配方/战利品/
  标签/模型/语言文件；`assets/<namespace>/...`、`data/<namespace>/...` 与代码注册一一对应。
- **可组合的注册项**：一个物品通常同时登记 item、creative tab（分组）、recipe（数据）、loot table（数据）、
  语言键、模型/贴图；方块还有 block、block item、block entity、渲染类型等。模组作者只写声明，引擎负责注册/校验/
  客户端资源/网络同步。
- **创造模式标签页（“物品栏”）**：它是**分组/导航**注册，不改变物品本体身份；对应 MHGU 的商店/工房/装备箱分类、
  武器类别（GS/LS/…）与“获取方式”；应作为“获取/展示分组”声明，而不是把每件武器硬编码到某个菜单。

### 3. MHGUXX-Relink 的注册模型

MHGU 没有引擎级通用注册表，但 Runtime Mods 已有可复用宿主原语（武器 lookup 克隆、图标 sprite/descriptor、模型/骨骼、
输入、HUD/UI、设置、存档、native ABI、ARM detour）。因此采用**声明式 facade + 宿主应用器**：

```
模组 main.lua
  ├─ mhgu.style("ns:id", {...})      ─┐
  ├─ mhgu.weapon("ns:id", {...})     ─┼─> Registry (lib/registry.lua)
  ├─ mhgu.setting/hud/...            ─┘      │
  └─ mhgu.finalize()                          ▼
        ① validate/resolve（纯校验、跨引用、数字 ID 分配、聚合报错）
        ② apply（style: HUD/回调/原生 base style；weapon: content.register_weapon+图标；
                 setting/hud: rm.setting_*/rm.ui_panel；安装 game.update/game.hit 运行时钩子）
        ③ ready hooks（可安全使用已应用句柄）
        ④ freeze（之后 define 报错）
```

- **一个模组一个 Lua 状态**：当前 `registry.lua` 是 mod 本地注册表；跨模组的全局数字 ID/命名空间冲突由宿主
  （hook 优先级、`record_conflict`、patch 冲突、导出/设置 ID）兜底。可选原生注册见 §5.3.8；游戏表由 Relink 内置注册器校验。
- **失败即失败（fail fast）**：重复 ID、非法命名空间、未知字段、非法数值、未知风格引用、风格/武器类别不匹配、
  `custom=true` 缺少合法控制器等会让 `finalize()` 报错；模组初始化失败则不交付原生批次。
- **模组编号即命名空间**：`mod.ini` 的 `id` 应等于命名空间（示例 `regdemo`），条目 ID 形如 `regdemo:rune_ls`。

#### 3.1 为什么是这些注册项（“常用东西都封装好”）

按“MC 注册项 → MHGU 对应物 → 宿主现状”列出应封装的清单：

| MC 概念 | MHGU 对应物 | Runtime Mods 状态 |
| --- | --- | --- |
| `ITEM` / 物品栏 tab | 武器条目 + 获取方式（箱/商店/工房/强化/派生） | **weapon 已实现**（数据/名称/等级/图标/模型/风格/obtain 元数据）；`native=true` 经内置注册器接入商店/工房/装备箱与管理行（§5.3.8；离线回放验证，逐屏实机待验收） |
| `BLOCK` / block entity | 防具系列/护石/装饰品、装备实例 | 防具（`armor`）、护石（`amulets`）、效果/特性预设经 §5.3.8 原生行（离线回放；实机待验收）；`equipment` 元数据已校验；装饰品/完整装备管理器参考 super-wzk |
| 附魔/效果/属性 | 武器/防具效果、词条、技能、风格规则 | `effect`/`trait` 元数据 + §5.3.8 `effect_presets`/`trait_presets`（仍需对应模板提供者）；Lua 侧可用 `game.hit`/`on_hit` 等回调做轻量逻辑 |
| 实体/生物 | 怪物/变种、随从/坐骑外观 | `monster` 元数据 + §5.3.8 `monsters`/`monster_overrides`（离线回放；实机与资源待验收）；随从外观可走代理模型 API（run192） |
| 配方/战利品表 | 商店购买、工房生产、强化、派生、素材 | `recipe` 元数据 + `weapon.obtain`；**`obtain.box` 已接最小闭环**（manifest → `save_custom_weapon.py --manifest` → 存档副本读档即加载，run107/108）；§5.3.8 原生 `shop`/`forge_recipe`/`upgrade_recipe`/`derivations`/`rewards` 已做离线回放，逐屏实机与购买/生产流程待验收（`P2-HELP-WANTED.md` §1） |
| 创造模式标签页 | 武器类别/商店分类/装备箱顺序 | weapon 的 `class/kind`、`sort_id`、`obtain` 元数据；§5.3.8 支持独立武器类别与私有图标槽（离线回放；逐屏实机待验收） |
| 数据包/标签 | 任务/地图/素材池/风格适用类别 | `quest`/`map` 元数据 + §5.3.8 原生任务/地图行（离线回放）；`style.kinds`/`style.weapons` 即过滤标签 |
| 语言文件 | 武器/风格/设置/手册的多语言名称与说明 | `locale` 表 `{zh,en,ja,...}` + `mhgu.locale` 选择用于自有 UI/日志/手册；`setting` 支持 `label_key/help_key`；§5.3.8 地图 `names` 支持 9 语言；**全局游戏文本表替换仍未提供** |
| 资源包/模型/贴图 | 64×64 图标 TEX、模型 ARC、romfs overlay | weapon 的 `icon`（自动规范化 + 私有 descriptor 绑定）与 `model_id/patches`；资产放 `romfs/nativeNX/...` |
| 配置 | F1 设置行/按键/选项持久化 | **setting 已实现**（自动调 `rm.setting_*`，配置写 `runtime_mods/<id>/config.ini`） |
| HUD/UI | 风格槽 HUD、自定义覆盖层、页面 | **style.gauge / hud 已实现**（`rm.ui_panel` HUD）；`ui_page` 仍可直接用 `rm.*` |
| 注册事件/生命周期 | `define → finalize → ready → frozen` | **已实现**；`on_ready` 在宿主应用之后执行 |
| 数据驱动清单（JSON/RON） | 武器/风格/装备/交易/任务数据 | Lua 声明或三后端原生内容 JSON 批次（§5.3.8） |
| 资源包/音频包（ARC overlay） | 语音槽位、BGM/SE、模型/贴图 ARC 覆盖 | **`audio` kind + 工具链已实现**：`mhgu.audio` 写 manifest；`tools/audio_pack.py` + `mhgu_adpcm.py` + `arc_archive.py` 完成 WAV→MCA→ARC 与确定性打包（离线/SNR 验证；听感/游戏内播放待实机；BGM 覆盖播放已 run171/172 验证）；`tools/mhgu_opus.py` 可生成游戏自有容器 Opus；外部 Voice Tools/ArcTool 仍可用；`asset` 元数据；资源包通常是无 `mod.ini` 的 `mods/<name>/romfs/...` overlay |

**实现优先级（本仓库落地策略）**

- **P0（已做，Lua 宿主可用）**：`weapon`、`style`（原生基础风格 + 元数据 + gauge + commands + 回调）、`setting`、
  `hud`、`locale`/文本解析、`icon` 自动绑定、`command`、`recipe/item/...` 元数据校验与保留。
- **内置原生注册（§5.3.8）**：Lua、Native、WASM 共用游戏表、装备实例和交易逻辑，支持独立武器类别、风格、招式和狩技、怪物与奖励、任务和地图等。可与 `mhgu-mods` 的 SDK 内容插件一起使用。旧版临时覆盖接口不会自动转换为原生行。**当前属“仅离线验证/待实机”：逐屏与实操实机验收见 STATUS“仍需实机”与 `P2-HELP-WANTED.md` §1–§4。**

### 4. 注册规范（模组作者必须遵守）

1. **命名空间 ID**：`<mod-id>:<path>`，小写；`mod-id` = `mod.ini` 的 `id`；`path` 用 `[a-z0-9_./-]`；
   长度 ≤96；发布后不要改 ID（存档/联机/引用会断）。同 kind 内 ID 唯一；重复注册直接失败。
2. **数字 ID**：
   - 自定义武器行 `data_id`（piece id）：`0x100..0xffff`，必须 ≠ `base_id`（`0..255` 保留给 GU 原生行；与 super-wzk
     新版全局 `EquipmentId` 256–65535 对齐）。显式 `data_id` 通过宿主 `rm.content_claim("weapon_piece", id)` 全局占号，
     与其它模组（或本模组另一注册项）冲突时 `finalize()` 报 `already claimed by mod <id>`；省略时由
     `rm.content_alloc("weapon_piece", 0x7f00, 0xfffe)` 跨模组分配最低空闲号（`0xffff` 仅接受显式 `data_id`/`content_claim` 以兼容旧定义，不自动分配；旧范围 0x7f00..0x7fff）。模组失败/卸载/shutdown 时宿主自动释放占号。
   - 风格：Lua 层用命名空间字符串；GU 原生风格索引 `0..5`（guild/striker/alchemy/aerial/adept/valor）；
     自定义风格 ID `10..65535` 可用 `rm.content_claim("style_id", ...)` 占号，`custom=true` 须显式指定并选择原生控制器（§5.3.8）。
   - 图标：每模组用独立 64×64 TEX 路径 `GUI\<namespace>\<name>`（放 `romfs/nativeNX/GUI/<namespace>/<name>.tex`）；
     带 `icon` 的武器自动通过 `rm.content_alloc("icon_slot", 128, 上限)` 占用一个私有 64×64 槽（上限按宿主能力 `0x0004`：v1=65535，旧宿主=255；也可显式
     `icon_slot = 128..上限` 占号），跨模组冲突/耗尽在 `finalize()` 报错；普通 Lua `content.register_weapon{icon=...}` 仍按 TEX 路径/descriptor 工作，
     `icon_slot` 同时供 §5.3.8 原生行（`icons`/装备记录槽）使用与占号。
   - 动作和独立狩技 ID 以自定义风格为作用域，跨风格可复用。三端共用 §5.3.8 的内置注册表；普通 Lua 元数据不登记游戏行。
3. **资产布局**：`mod.ini`、`main.lua`、`lib/{content,registry,mhgu}.lua`（整目录复制）、`assets/`（自定义 UI 贴图 PNG）、
   `romfs/nativeNX/...`（图标 TEX、模型/ARC overlay）；不要内置/打包 Eden Browser、Anime Toon 等外部模组。
4. **性能与副作用**：`finalize()` 之前只声明、不写 guest 内存/不装钩子；`apply` 由注册表统一做；模组失败时宿主回滚。
   回调不要阻塞；背包/存档修改一律用托管 patch/API，并使用存档副本验证。
5. **兼容与降级**：不破坏 `RmHostApi` v17、`RmHookFn`、`RmUiOps`；新宿主能力用独立导出或 Lua 内部实现；未知/缺失
   原生数据时回退原版行为；风格 `base` 原生索引越界/未知会校验失败，`apply=false` 可只做元数据/回调。
6. **文档/测试/证据同步**：每个注册项变更同时更新 README/本文档、示例、`rmod_check`、无头测试（`tests/test_runtime_mod.c`
   的 `registry-test`/`registry-bad`）与实机日志/截图（save 副本；`docs/evidence/`）。

### 5. API 速查（`lib/mhgu.lua`）

```lua
local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()   -- loads lib/content.lua + lib/registry.lua
```

#### 5.1 `mhgu.style(id, def)`

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `name` | string / locale 表 | 必填；HUD/手册/日志显示 |
| `description` / `manual` | string / locale 表 | 说明/操作手册；`mhgu.manual(id)` 可读取并附命令列表 |
| `base` | `"guild"|"striker"|"alchemy"|"aerial"|"adept"|"valor"` 或 0–5 | 原生 GU 风格索引；装备该风格武器时写入 hunter record `+0x4d9`（托管 patch），卸下/换武器自动恢复 |
| `apply` | bool（默认 `base~=nil`） | `false` = 只做元数据/回调/HUD，不改原生风格字节 |
| `kinds` | 数组（kind 7–21 或别名） | 风格允许的武器类别；武器 `style` 绑定与 `style.weapons` 都校验 |
| `weapons` | 数组（武器 ID） | 额外/显式绑定武器（与 weapon.style 可同时用；冲突会报错） |
| `style_id` | 10..65535 | 可选：全局自定义风格数字 ID（GU 原生 0..5；省略时自动从 10 分配，跨模组占号）；写入 `style_id` 全局元数据 |
| `art_slots` / `arts` | 0–3 / 数组 | **`art_slots` 实际应用**：激活风格时经 `rm.hook(0x4778AC, AFTER)` 覆写 GU `art_capacity(manager,style)`；`art_slots=0` 时经 `rm.hook(0x4A26C8, AFTER)` 禁用 `art_ready(actor,slot)`；**`arts` 为数字狩技 ID 数组**（0..65535），非空时经 `rm.hook(0x477848, AFTER)` 覆写 `art_compatible(manager,weapon,art)`：仅列表内 ID 兼容（1），其余 0；空/未设保留原值。以上为普通 Lua 风格，`custom=true` 使用原生菜单和更严格的 ID 范围 |
| `gauge` | `{x,y,w,h,segments=1..8,get=function() return cur,max[,segs] end,label,visible,color,bg,gap}` | 自动创建 `rm.ui_panel(..., {hud=true})` 分段 HUD；`get` 每帧绘制时调用 |
| `commands` | `{ {id,buttons={"Pad X",...},handler=function(ctx),when=function(ctx),hold=false} }` | 每个游戏帧检测按键（默认 `input_pressed` 边沿；`hold=true` 用 `input_down`）；匹配则调用 `handler(ctx)`。`host_input_scripted_held` 把 `MHGU_CONTROL`/`MHGU_INPUT` 注入的 Pad 按键并入 RM input snapshot（run148 实机：两次 `X 6` → 两次 `command Pad X fired`）；无头 `test_mhgu_commands` 验证物理快照与脚本注入两条路径的边沿触发/释放/原 `game.update` 仍执行 |
| `on_frame` / `on_hit` / `on_equip` / `on_unequip` | function(ctx[, call]) | `on_frame` 每帧激活时；`on_hit` 为 `game.hit` AFTER 回调（可读 `ctx`/call 修改结果）；`on_equip/unequip` 在武器切换时 |
| `on_damage` / `on_settle` | function(ctx, call) | P2：`on_damage` 在 `game.hit.damage` BEFORE（args `enemy, part, damage, kind`，用 `rm.call_set_arg(call, 2, n)` 真正改写该次伤害）；`on_settle` 在 `game.hit.settle` AFTER（HP 已应用，用 `rm.hit_context()` 读 hp_before/after/loss）；仅激活风格生效 |
| `custom` / `controller` | boolean / `stock`、`swap_x_a` 或 `registered` | `custom=true` 走 §5.3.8 原生风格；不能混用 `base`、`apply`、`weapons`、`commands`、`gauge`、`rules`、Lua 回调 |
| `moves` / `hunter_arts` / `motion_banks` | 数组 | 仅限 `custom=true`：招式、独立狩技与私有动作库；字段与 Native/WASM 相同，见 §5.3.8 |

`ctx` 字段：`frame, player, weapon, style, style_id, weapon_id, content, pressed(name), down(name), sticks(), frame_name()`。

#### 5.2 `mhgu.weapon(id, def)`

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `name` | string / locale 表 | 必填；原生名称覆盖（vtable+0xbc AFTER hook，已验证） |
| `description` | string / locale 表 | 元数据（`mhgu.description(id)`）；原生说明 vtable+0xc0 覆盖仍未实现/未验证（见 §3.9 与 §8 限制） |
| `type` | string | 可选：所属 `mhgu.weapon_type` ID；继承载体 `kind`、`base_id`/`base_kind`、`model_id`、`icon`/`icon_slot`、默认 `style`、`stats`/`levels`、`layout/size`；显式字段优先，kind 必须等于类型载体 |
| `kind` / `class` | 7–21 / 0–14 或别名 `gs,ls,hbg,lbg,gl,bow,cb` | 必填其一；`kind = 7 + class`（class 5 保留）；别名仅列已验证项；其余用数字 |
| `base_id` | 1..65535（默认 1） | 克隆的底装 ID（同 kind）；高层显示/模型/图标以克隆为准 |
| `data_id` / `piece_id` | `0x100..0xffff`（旧 `content.lua` clone/raw JSON 路径仍接受 1..65535；低 1..255 按类为原生行） | 自定义行号；省略则从 `0x7f00..0xfffe` 自动分配（`0xffff` 仅显式）；必须 ≠ base_id |
| `stats` / `levels` | 表 / 表数组 | 单 `stats` 按 base 等级数重复（GS/kind7 修复）；显式 `levels` 按给定行；可用键：`attack, defense, affinity, slots, kire_type, kire_level, element_value, element_value2, arc_shot`（范围校验） |
| `icon` | string | `"icon"` → `GUI\<namespace>\icon`；或完整 nativeNX 无扩展名路径；64×64 TEX 放 `romfs/nativeNX/...`；自动安装详情/大预览/列表/队伍图标钩子，并自动占用一个私有图标槽（128–255；宿主 `0x0004` icon16=1 时为 128–65535，见 §11.7） |
| `icon_slot` | 128..255（U29 宿主 128..65535） | 可选：显式声明私有图标槽；省略且带 `icon` 时自动分配；冲突/耗尽在 `finalize()` 报错；上限按 `rm.capability(0x0004) >= 1` 取 65535 |
| `model_id` | 0..65535 | 替换 entry+0x08 模型号（已有模型） |
| `patches` | 数组 `{offset, u32/u16/u8/bytes}` | 克隆后的额外数据补丁 |
| `layout` / `slot_size` / `size` | `"auto"|"direct"|"slot"` / 4..64 / 字节 | 覆盖底装 lookup 布局/克隆大小（默认 auto/8/0x200） |
| `style` | 风格 ID | 绑定风格；必须在同模组内已注册（或先定义）；类别需匹配 |
| `native` | boolean | `true` 将高编号武器交给内置注册器，不克隆底装、不走临时装备补丁（§5.3.8） |
| `obtain` | `{box=true, shop=true, forge={...}, upgrade={...}, derive={...}}` | 默认元数据/`box` 存档工具；原生模式只接 `shop/forge/upgrade/derive` |
| `hooks` | `{on_equip=fn(ctx), on_unequip=fn(ctx)}` | 武器级回调（与 style 回调同时可用） |
| `rarity/price/sort_id/element/element2/slots/max_level/notes` | 元数据 | 供交易/UI/native 注册消费（原生行的价格/交易字段见 §5.3.8；其余为元数据） |
| `locale` | 表 | 文本备选（也可直接写 `{zh=...,en=...}`） |

返回注册项 entry（`entry.id`, `entry.def`, `entry.values.{piece_id,kind,base_id,icon}`, `entry.reg`（finalize 后））。

#### 5.2.1 `mhgu.weapon_type(id, def)`（新武器类型层，run183）

类型是武器之上的一等注册项（参考 super-wzk `WeaponId`/`RegisteredEquipment` 类型层）；**`mhgu.weapon_type` 的载体仍是 GU 的 15 类之一**，运行在旧克隆/元数据路径；真正独立的武器类别、招式与交易引擎走 §5.3.8 的原生行（离线回放验证，实机逐屏待验收；联机仍仅有限动作回放）。

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `name` | string / locale | 必填；类型显示名（如“测试”） |
| `kind` / `class` | 7–21 / 0–14 / 别名 | 载体 GU 武器类（决定记录布局/动作/模型/基础类别） |
| `base_id` | 1..65535 | 克隆底装 ID（默认 1） |
| `icon` / `icon_slot` | string / 128..255（U29 宿主 128..65535） | 类型共享图标；`icon="icon"` → `GUI\\<namespace>\\icon`；类型只占一个私有槽，同类型所有武器共享 descriptor 与 icon_slot |
| `model_id` / `stats` / `levels` / `layout` / `slot_size` / `size` / `base_kind` | — | 同 weapon，作为类型默认值被武器继承 |
| `style` | 风格 ID | 类型默认风格；武器省略 `style` 时继承；风格 `kinds` 可写类型 ID（如 `kinds={"mymod:type"}`） |
| `type_id` | 16..65535 | 可选：全局类型 ID；省略自动从 16 分配（0..15 保留 GU 原生类）；经宿主 `content_claim("weapon_type", id)`/`content_alloc("weapon_type", 16, 0xffff)` 跨模组占号 |

- 同类型武器：`mhgu.weapon("mymod:w1", { type="mymod:type", name="测试", data_id=0x7f71 })`；`weapon{type=...}` 继承类型字段（kind 必须等于类型载体），显式字段优先。`mhgu.style{ kinds={"mymod:type"} }` 按类型 ID 绑定。
- 示例：`scripts/real/mods/register-test/`（风格/类型/武器全叫 **测试**）与 `evidence/p2/run183-weapon-type-registration.txt`；无头 `test_mhgu_weapon_type`。
- **WASM 对等**：`content_c.h` 的 `RmWeaponType` + `rm_content_register_weapon_type()`/`rm_content_weapon_type()`/`rm_content_register_weapon_under_type()`（`tests/wasm_weapon_mod.c` 注册 0x20 并挂 0x7f02）；这个临时覆盖助手的 icon 仅为元数据；要在游戏表中使用私有图标，三端均可用 §5.3.8 的 `icons`。
- **重要边界**：`weapon_type` / 普通 `mhgu` 声明层提供运行时身份/查找克隆/图标/数值/风格绑定/占号，**不会自动加入 GU 原生菜单**——run183 的 `register-test` 仍只在运行时生效（`加工店→生产武器` 只显示原版 14 类、`道具箱→更改风格·狩技` 只显示原版 6 风格）；原生菜单行需显式走 §5.3.8（`styles[].weapon_type`/独立武器类别、`native=true` 武器、`smithy` 等），其已做离线/回放验证但逐屏实机验收仍待（见 STATUS“仍需实机”、`P2-HELP-WANTED.md` §1/§2 与 `evidence/p2/run183-weapon-type-registration.txt` 的 run183 历史边界）。

#### 5.3 `mhgu.setting(id, def)` / `mhgu.hud(id, def)`

- `setting`：`type` = `bool|int|float|text|choice|action`；`page`（默认 `"mods"`）、`key`、`label`、`help`、`default`、
  `min/max/step`、`choices`、`fn`（action）、`label_key/help_key`；`finalize()` 时自动调用对应 `rm.setting_*`。
- `hud`：`draw(ctx)` 必填（在 `rm.ui_panel` HUD 内用 `rm.ui_*` 画）；`x,y,w,h`、`label`、`visible`。

#### 5.3.2 `mhgu.audio(id, def)`（语音/音频资源包 manifest，元数据注册）

```lua
mhgu.audio("mymod:voice_f15", {
    name = "女性15号语音",
    target_arc = "nativeNX/arc/player/com/f/vo/15.arc",
    mod_folder = "Female15-MyVoice",
    slots = {
        { id = "00", file = "00.wav", target = "sound/se/pl/vo/f15/wav/f15_00.mca", gain_factor = 8 },
        { id = "05rev", file = "05rev.wav", target = "sound/se/pl/vo/f15/wav/f15_05rev.mca",
          gain_factor = 4, reverb_tail_ms = 650 },
    },
    preserve_patterns = { "*.sbkr", "*.srqr" },
    preserve = { "sound/se/pl/vo/f15/wav/f15_12.mca" },
    audio_spec = { sample_rate = 48000, channels = 1, bit_depth = 16 },
})
```

- 校验（`finalize()`）：`target_arc` 相对路径、`mod_folder` 单级名、slots 非空且 `id`/`target` 不重复、`preserve` 不与 slot target 重叠、`gain_factor/gain > 0`、`reverb_tail_ms >= 0`、`audio_spec` 正数。
- **声明 → 离线构建（P2.4）**：`finalize()` 写 `<runtime_mods>/<mod>/data/audio.json`（`mhgu: wrote audio manifest ...`）；`tools/audio_pack.py`
  读取该 manifest：`--wav-dir` 校验每个槽 WAV（48kHz/单声道/16-bit PCM/峰值 ≤ -1.0 dBFS/非空）；ARC 支持三种模式：
  * `--arc FILE`：校验/打包外部工具（Voice Tools/ArcTool）预构建的目标 ARC；
  * `--source-arc FILE --mca-dir DIR`：复制源 ARC，按槽把 `<wav 同名>.mca`（外部编码器预编码）替换进对应 `target` 条目（zlib 压缩）；
  * `--source-arc FILE --wav-dir DIR --encode-wav`：**内置 DSP ADPCM 编码**（`tools/mhgu_adpcm.py`，GC/Switch DSP ADPCM：0xD8 头 +
    8 字节/14 采样；以源 ARC 对应 target 的 0xD8 字节头为模板；标准 8 组预测系数），把每个槽 WAV 编成 MCA 后替换 target；无需外部
    `AdpcmEncoder.exe`。`--mca-dir` 与 `--encode-wav` 互斥，`--encode-wav` 需 `--source-arc` 与 `--wav-dir`。
  preserve/preserve_patterns 条目保持不变，校验条目数/替换结果，生成新 ARC（不原地改源 ARC）；`--out-dir` 写
  `_build_info/<target>.arc`（供检查）并打包确定性 zip（固定时间戳/权限/跨平台，条目 `<mod_folder>/romfs/<target_arc>`）+
  `_build_info/build_report.json`（arc source/output sha256、replaced、zip sha256、逐槽 WAV/MCA 信息、`encoded`/`samples`、errors/warnings）；
  两次构建字节一致。
  ARC parse/build 在 `tools/arc_archive.py`（改自 MHGUWorkshop ArcTool.py，MIT，(c) 2026 Daze；`tools/licenses/ArcTool-LICENSE.txt`）；
  MCA 编解码在 `tools/mhgu_adpcm.py`（参考 super-wzk/mhgu-mods 的 DSP ADPCM 算法，MIT，(c) 2026 super-wzk and mhgu-mods contributors；
  `tools/licenses/super-wzk-LICENSE.txt`）。
- 资源包作为 overlay 安装到 `mods/<mod_folder>/romfs/nativeNX/...`（不要求 `mod.ini`，与 Runtime Mods 的 `mod.ini` 运行时代码模组区分）。
- **真实数据校验（2026-12-25）**：本机 `build/data/romfs/nativeNX/arc/player/com/f/vo/15.arc`（275,777 B / 17 条目，本地 dump 不入库）经
  `scripts/real/audio_pack_real15_check.py` 验证：
  * 预编码 MCA 模式（`--source-arc 15.arc --mca-dir`：真实 f15_01 体作为 00、f15_05rev 作为自身）：输出 ARC 保持 17 条目（两个同名
    `snd_pl_vo_f15` 条目也保留）、f15_12/13 与 `*snd_pl_vo_f15*` preserve 体不变、00 被替换为 01 体、两次构建 zip 字节一致。
  * **完整 WAV→MCA→ARC**：把真实 f15_00/f15_05rev 解码为 WAV（`mhgu_adpcm.decode`，28805 samples 等）→ `--encode-wav`（以真实 target
    0xD8 头为模板）→ 重建 ARC（17 条目、preserve 不变、确定性 zip）→ 再解码重建后的 target，与源解码 WAV 的 SNR 为 **40.3 / 34.4 dB**。
  * 证据 `docs/evidence/p2/audio-pack-real15-report.txt`。（真实 15.arc 的条目名用反斜杠 `sound\se\...`，与示例 manifest 的 `/` 写法均按原样匹配。）
  * **未验证**：编码后音频的实际听感与游戏内音频播放/替换效果（无音频采集）；内置编码器 SNR 验证的是“解码→编码→解码”与源 WAV 的
    波形误差，不替代人耳/实机音频验收。
- **游戏内 overlay 冒烟（run151）**：把上述 zip 的 `Female15-RealCheck/romfs/nativeNX/arc/player/com/f/vo/15.arc` 放进 `mods/voice15-check/romfs/`
  （加空 Lua 主文件）；启动日志显示 `[romfs] mod .../voice15-check/romfs: 1 files found ... applying them` 与
  `1 files in 0.0 s (1 archive(s) checked against the game's, 0 merged)`，游戏正常进标题/读档/进任务（`regdemo-save: local piece...`）无报错；
  证据 `docs/evidence/p2/run151-voice-overlay-real.txt`。**未验证**：具体音频播放/替换听感（无音频采集，且 "0 merged" 的确切合并语义未深究）、
  未跑完整语音触发；仅证明 ROMFS overlay 管理器读取并校验了我们的重建 ARC、游戏带该 overlay 正常运行。
- **overlay 读回校验（run152）**：把 `--encode-wav` 重建的 15.arc（275,504 B，sha256 `24faebf3…fbf`）放入 `mods/voice15-check/romfs/`，
  模组在首个 `game.update` 里 `rm.romfs_read('app:/nativeNX/arc/player/com/f/vo/15.arc')`：返回 `len=275504`、头 `4152430011001100`、
  4KB 校验 `3417867375`，与 Python 计算的重建 ARC 完全一致（原版 15.arc 为 275,777 B）→ 游戏 RomFS 覆盖层确实提供我们重建的 ARC。
  证据 `docs/evidence/p2/run152-voice15-romfsread-real.txt`。仍**未验证**音频解码播放/人耳听感。
- **BGM 覆盖播放验证（run171/172，2026-12-25）**：`MHGU_AUDIO_WAV=<file>` 捕获最终 48k float 立体声混音。把游戏格式的
  `sound/bgm/title/wav/bgm_title.opus` 覆盖到 mod romfs 的 `sound/bgm/map/v0*/wav/*.opus`（38 个文件）后运行 Bherna：
  基线两次捕获 log-spectrum corr **0.999** / RMS-envelope corr **0.969**；替换 BGM 后变为 **0.986 / 0.677**，频段能量 low
  0.235→0.379、high 0.172→0.091，RMS 0.0395→0.0290 → **游戏音频确实解码播放 mod romfs 覆盖的 BGM**。
  证据 `docs/evidence/p2/run172-bgm-swap-audio.txt`，分析脚本 `scripts/real/audio_bgm_swap_check.py`。
  **边界**：游戏 `.opus` 是自定义容器（头 `2c 4c 0d 00…`，无 `OggS/OpusHead`），raw ffmpeg Ogg Opus 不会被接受（run170 tone 失败）；
  因此这里验证的是“以游戏格式文件替换 BGM 的播放路径”，**不是**自定义 Opus 编码，也**不是** rebuilt 15.arc 里 MCA/DSP 语音的直接播放
  （run162/163/164/165/166 的 tone 目标音效/语音在测试场景中未触发，未检测到 tone；15.arc 的结构/SNR/romfs 读回验证 run151/152 仍然成立）。
- **自定义 Opus**：`python tools/mhgu_opus.py input.wav new.opus [--loop START END] [--stqr bank.stqr INDEX new.stqr]`。
  输入自有 48 kHz 双声道 PCM16 WAV；需要 libopus（可设 `MHGU_LIBOPUS` 为动态库绝对路径）。输出为 GU 自定义头 + Switch Opus，
  96 kbps CBR、每 20 ms 240 字节、pre-skip 120。循环用每声道采样位置，结束不含、至少 960 个采样；可选 STQR v8 从 0 计行，保留其余条目。
  只新建文件，不覆盖源文件。输出资源按原路径放入自有 RomFS 覆盖层，不是 Ogg 文件。**状态**：编解码与逐帧校验在 `test-audio-pack`
  通过（离线）；新编码 Opus 的游戏内播放/听感与 15.arc 语音替换仍待实机验收（STATUS“仍需实机”；`P2-HELP-WANTED.md` §4；run171/172 仅验证已有游戏格式 BGM 覆盖）。
- **隔离回放**：`make test-audio-pack` 的 `tests/test_native_audio.py` 用合成信号重建 ARC，提取 MCA，经 `runtime/services/audio.c`
  的 DSP 混音和设备格式转换逐样本比较双声道，检查截断、末尾与静音；有 libopus 时还逐帧解码并核对 final range。没有触发游戏内 15.arc 或物理声卡。
- 测试：`tests/test_audio_pack.py`（**57 checks**，`make test-audio-pack` 已入 `make ci`）覆盖合法构建、确定性 zip、峰值/采样率/缺文件、
  重复 target/preserve 重叠/`..` 路径/多级 mod_folder/非正 gain、manifest-only、缺 arc、ARC 解析/匹配（含合成 ARC：slot 缺失、
  preserve 缺失、pattern 无匹配、坏 magic）、source-ARC + MCA 替换构建（替换字节/preserve 不变/源 ARC 不变/条目数/确定性/缺/空 MCA/
  `--mca-dir` 无 source/互斥参数）、DSP ADPCM 合成正弦编解码（SNR > 30 dB/填充长度/头字段/模板头/短 MCA 拒绝）、
  source-ARC + `--encode-wav` 构建（模板头、编码体长度、解码回 SNR > 25 dB、preserve 不变、确定性、缺 source/wav/参数互斥、CLI）；
  无头 `test_mhgu_registry` 还断言 `data/audio.json` 含 target_arc/槽 target/preserve_patterns。
- 参考：`MHGU_Voice_Tools/exporter/core/{slots_def,manifest_builder,build_pipeline}.py`。

#### 5.3.1 宿主全局内容 ID：`rm.content_claim` / `rm.content_alloc`

```lua
rm.content_claim(kind, id)              -- true，或 nil, err（已被其他/本模组占用、越界）
rm.content_alloc(kind, first, last)     -- 最低空闲 id，或 nil, err（区间耗尽/非法）
```

- `kind`：guest 绑定类保持 u16 范围：`weapon_piece`/`weapon`（0x100..0xffff）、`icon_slot`/`icon`（128..65535，U29 起；旧宿主 128..255）、
  `style_id`/`style`（10..65535）、`model_id`/`model`（0..65535）、`weapon_type`（16..65535）。U28a 后 8 个
  **catalog-only** 类使用 host 侧完整 u32 范围：`item`、`equipment`、`trait`/`effect`、`monster`、`quest`、`map`、`recipe`
  （各自 0x100..0xffffffff）、`custom`（1..0xffffffff），按 kind 独立命名空间；`0xffff` 仍是合法的显式/旧号（不重映射）。
  `mhgu` 目录自动段仍为 **0x7000..0xffff**（旧 u16 号段与首号不变；>0xffff 必须显式 `content_id`）；`weapon_piece` 自动段
  **0x7f00..0xfffe**。宿主 `rm.content_alloc` 按 kind 范围分配，catalog-only 可分配至 0xffffffff（到 `last` 即停，不回绕）。
- 占号表由宿主 `RmHost` 维护（`runtime_mod.c`：`RmClaim`），同一 ID 对任何模组（包括同一模组）只允许一次；模组
  `rollback_mod`/卸载/shutdown 时自动释放（`rm_host_claims_release`）。`mhgu.weapon` 的 `data_id`/`icon_slot` 自动使用它；
  低层 `content.register_weapon` 仍不强制占号（保持旧行为）。旧宿主没有这两个函数时 `mhgu` 回退到模组内分配器。
- 测试：`tests/test_runtime_mod.c::test_mhgu_content_ids` 覆盖跨模组显式冲突报错（`... 0x7f40 already claimed by mod
  registry-id-a`）、卸载后释放、跨模组自动分配（0x7f00/0x7f01）、重载后重用；`test_u28a_catalog_content32` 覆盖 8 个
  catalog-only 类的 >0xffff 占号/元数据/列表/实例/自动分配/冲突与释放、guest 绑定类 >0xffff 拒绝、`mhgu.lua` 上限与
  0x10000/0x12345678/0xfffffffe 全 u32 保留；无头 `make ci`（2026-12-31 U28a 后 `test-runtime-mod` **2906** 双后端；含 `test-runtime-pcm`/`test-mod-shaders`）、
  `make leak-runtime-mod` 见证据。
- **编号空间与上限（2026-12-30 核对；详见 `docs/evidence/2026-12-30-registry-limits.md`）**：
  - `content_kind` 的 guest 绑定类范围：`weapon_piece` 0x100..0xffff、`style_id` 10..0xffff、`weapon_type` 16..0xffff、`model_id` 0..0xffff（不变），`icon_slot` 自 U29 起 128..0xffff；U28a 把 8 个 RM catalog-only 类的 `hi` 抬到 `0xffffffff`（`item`/`equipment`/`trait`/`monster`/`quest`/`map`/`recipe` 0x100..0xffffffff，`custom` 1..0xffffffff）。这些 `content_id` 只写 `content_meta`，guest 不消费；native 行使用独立 `row.id`/`quest_id`。
  - 自动分配段扩展：`mhgu` 武器 `0x7f00..0xfffe`（33,023 槽；`0xffff` 仅显式；自动号超过 ~0x9c3f 后可能与旧 `mhgu-mods` 项目高位号段 40000+ 重叠，guest 注册时同表冲突会拒绝，显式 `data_id` 优先）；metadata catalog `0x7000..0x7fff → 0x7000..0xffff`（每 kind 36,864 槽，既有首号 0x7000/0x7f00 不变）。`content_alloc` 线性扫描，极端大量 claim 时成本上升（后续可加位图/哈希索引）。
  - **U29 已实现（2026-12-31，仅离线验证）**：`icon_slot` → 128..65535（`0x0004 icon16` = 1/1/0）。host `content_kind`/claim/alloc 抬到 u16；Lua `mhgu.lua` 按能力门控（旧宿主仍 128..255）；GU `icons[].slot`/`styles[].weapon_type.icon`/native `icon_slot`/`ICONS`/`draw`/`room_icon`/`member_weapon`/`equipment`/trade/guild/manual 展示全 u16（`Entry.icon`/`Presentation.icon`）；WPN9 `register_icon(u8)` 与 `Weapon.icon: u8` 保留（旧外部模块零影响），u16 外部路径为独立单函数端点 `mhgu_register_icon_v2`（magic `ICN2`）；0..127 原生图集不变；图标不落存档/网络，不改 ABI/导出/格式。
  - **U28a 已实现（host 内部 u32；公共 ABI 不变）**：`RmClaim.id`/`RmInstance.content_id` 现为 `uint32_t`；`content_kind()` 对 8 个 catalog-only 类返回 `0x100..0xffffffff`（`custom` 1..0xffffffff）；`content_claim_used/add/find`、自动分配/`content_alloc`（到 `0xffffffff` 不回绕）、`content_query_get`（不再硬编码 `id > 0xffff`）、meta/at/count、instance create/get/at 都保留完整 u32；guest 绑定类仍按上表范围拒绝 >0xffff / >255 并给出范围错误；`content_query_get` 对 guest 类 >0xffff 仍返回 0。公共结构 `RmNativeContentClaimV1.id`/`RmCatalogV1.id/content_id/first/last`/`RmNativeContentQueryV1`/`RmNativeInstanceV1.create/get` 原本就是 u32，v18 表仍 **1016 B**、导出数仍 **69**、`RmCatalogV1` 仍 8296 B、v17 992 B/v13 944 B 不变。能力信号为 **`0x0006 content32.catalog` = `1 / 1 / 0`**（U28a 起宣告）；`0x0003 content32` 继续 0/0 留给 U28b。Lua `rm.content_claim/content_alloc/content_meta/content_meta_get/instance_create` 参数上界改为 `0..0xffffffff`（guest 类由宿主范围校验拒绝）；`mhgu.lua` 显式 metadata `content_id` 改为 `0x100..0xffffffff`（auto 段仍 `0x7000..0xffff`）。详见 [证据](evidence/2026-12-31-u28a-content32.md)。
  - **U28b 未实现（延后）**：guest 绑定类（`weapon_piece`/`style_id`/`model_id`/`weapon_type`；`icon_slot` 自 U29 起为 u16 128..65535 且仅用于定义/注册期）与 guest 表/存档/WID2/TAG 仍是 u16/u8；>0xffff 需格式 v2（WID3/新 `mAttr` 编码/存档 v4（提案；当前 `VERSION=2`/`PARAMETERS_VERSION=3` 已占用）/WPN10 或独立导出）。等具体案例再立项；`0x0003 content32` 保持 0/0 占位；`map` 72 槽另开 issue、不并入 V18。详见 §11.7 与 [RFC](RUNTIME-MODS-ABI-V18-RFC.md)。

#### 5.3.3 全局内容元数据（P2，跨模组）：`rm.content_meta` / `rm.content_meta_get` / `rm.content_list`

```lua
rm.content_meta(kind, id, json)          -- true | nil, err；要求该 ID 已由本模组 claim
rm.content_meta_get(kind, id)            -- json, owner_mod_id | nil
rm.content_list(kind)                    -- { {id=..., owner=..., meta=...}, ... }（只列带 metadata 的已占号项）
```

- 宿主 `RmClaim` 的 `json` 字段保存归属模组的 JSON 描述（≤8192B）；跨模组/跨 Lua 状态可查，用于原生注册表/交易/UI/其他模组解析
  其他模组注册的内容；模组回滚/卸载/shutdown 自动释放（`rm_host_claims_release`）。
- U28a 起 `rm.content_meta`/`content_meta_get`/`content_list` 的 `id` 跟随 kind 范围：catalog-only 类可到 `0xffffffff`（`content_list` 返回
  完整 u32 `id`，不截断）；guest 绑定类仍受 u16/u8 上限约束（`content_meta_get` 越界返回 nil；`content_meta` 报 `invalid args`）。
- `mhgu` 对每个武器在 `finalize()` 后自动写 `weapon_piece` 元数据：
  `{"id":"<ns:path>","name":"...","piece_id":N,"kind":K,"base_id":B,"icon_slot":S|null,"style":"<style id>"|null,"obtain_box":true|false,"box_level":L}`；
  日志 `mhgu: content meta set for weapon_piece 0x...`。
- 无头 `test_mhgu_content_meta`：`registry-id-a` 注册 0x7f40 后，`registry-meta-reader` 只读 `content_meta_get`/`content_list` 得到
  `ok n=1 owner=registry-id-a` + JSON（含 `"piece_id":32576`）；卸载后 reader 单独加载得到 `bad n=0 owner=nil meta=nil`；
  `registry-test` 再验证 `style_id` 元数据 `{"id":"regtest:valor","name":"Valor Test","style_id":10,"base":5,"art_slots":3,
  "arts":[],"kinds":[7],"custom":false}`；`make ci` **749 checks**、leak **669/0**。这是 P2.1 全局装备/内容注册表的“跨模组元数据”基础。
- **内容身份映射 / 逻辑键（B1.2b，2026-12-31，已实现；无新 API/ABI/导出）**：`rm.content_meta` 的 JSON 可用**可选顶层字段**声明稳定身份；未声明 `logical_key` 的旧/私有 meta（包括 `mhgu` 写出的元数据与数字/字符串 `"id"`）保持 unkeyed，不创建键或文件。
  - `"logical_key":"<local>"`（字符串，`[A-Za-z0-9._:-]{1,64}`）→ 完整键 `<owner>/<kind>/<local>`（`owner` 为宿主实际 mod id；`kind` 为规范 kind 名；完整键 ≤128 B）。
  - `"aliases":[...]`（可选字符串数组，每项 1..128 B）+ 非数字字符串 `"id"` 作为额外别名；合并去重、按字节序排序、最多 8 个。`mhgu.lua` 保持写 `"id":"<ns:path>"` 但不写 `logical_key`（仍 unkeyed；B1.2b 未改 SDK）。
  - `content_hash` = `"sha256:"` + 原始 meta JSON 字节的 SHA-256 前 32 hex（不规范化；空白变化会变摘要）；不含资源/定义文件/mod 版本。
  - 示例：`rm.content_meta("item", 3540, '{"logical_key":"scale","id":"ident-a:scale","name":"Scale"}')` → entry `owner=ident-a, kind=item, key=ident-a/item/scale, id=3540, aliases=["ident-a:scale"], status="active", content_hash="sha256:…"`。
  - 声明错误（非字符串/非法 local/超长/`aliases` 非数组或非字符串/别名长度/唯一别名 >8）→ `content_meta` 返回 `nil, err`（`identity: ...`），`c->json` 与映射均不更新。没有 `logical_key` 时旧 meta 行为不变（含非 JSON/私有文本）。
  - **映射文件**：`<runtime_mods>/.identity/mapping.json`（隐藏目录；仅首个成功 keyed 绑定才创建）。紧凑单行：`{"schema":1,"mapping_version":N,"digest":"sha256:<32hex>","entries":[{"owner","kind","key","id","legacy_ids","aliases","status","content_hash"}]}`；entries 按 `(kind,id)` 排序、数组排序、固定字段顺序、无多余空格；`digest` = entries 数组规范字节的 SHA-256 前 32 hex（空数组为 `sha256:4f53cda18c2baa0c0354bb5f9a3ecbe5`）；`mapping_version` 每次持久变更 +1。保存用 `.identity/mapping.json.tmp` + 原子替换；失败恢复内存/版本并报 `identity: mapping save failed: ...`，旧文件保留。
  - **加载**（`runtime_mods_init`，任何 mod 之前）：文件缺失 = 空映射（version 0、digest of `[]`、`implemented:true`、不建文件）；严格校验 schema/字段/owner/kind/id 范围/key 格式/唯一 `(kind,id)`/唯一 key/预留 ID 唯一/aliases/legacy 上限/`content_hash` 格式并重算 digest。**任何失败：不改写文件、映射 unavailable**（日志 `[rm] identity: mapping unavailable: ...`；unkeyed claim/meta 照常；keyed meta 报 `identity: mapping unavailable: ...`；报告 `implemented:false`/version 0/digest `""`/仅 unkeyed entries 与 numeric conflicts）。
  - **预留**：所有映射 entry（任意 status）的 `id` + `legacy_ids` 按 kind 预留。显式 `rm.content_claim`/native 显式 ID 命中他人预留 → 拒绝并记 `RM_CONFLICT_CONTENT_CLAIM`（错误含 `reserved`/`mapping`/`owner`/`key`；报告数字冲突 `owners:[mapping-owner, requester]`、顶层行带 `reserved:true,key`）；同 owner 允许显式 claim 自己的预留号。`rm.content_alloc` 与 native `content_claim_auto`（`id=0`）跳过全部预留（即使属于自己）。
  - **绑定**（仅 `rm_host_content_meta_set`，claim 属主检查之后；成功后才替换 `c->json`）：同 entry（owner+key+id）幂等，别名/摘要变化则 `version++` 保存；`(kind,id)` 已映射到不同 owner/key 或同一 key 已映射到不同 id → `identity conflict: ...` + `RM_CONFLICT_IDENTITY`，映射与 meta 不变；`(kind,id)` 是另一 entry 的 `legacy_ids` → 预留/逻辑键冲突；否则新建 `status="active"`、`legacy_ids=[]` 的 entry。无 `logical_key` 且 `(kind,id)` 已有同 owner entry：保留 key/status，按新 meta 更新 `content_hash`/别名（非 JSON/非法别名声明保留旧别名）；无 entry 则旧 unkeyed 行为。`legacy_ids` 不自动创建；`status` 新建为 `active`，预置 disabled/orphan 保持且不自动改写；`disabled`/`orphan` 的“有效状态”由报告按加载情况计算。
  - **逻辑键冲突** `RM_CONFLICT_IDENTITY`（`runtime_mod.h` 枚举 7）：同 id 不同 key/owner、同 key 不同 id、legacy 预留；不静默改号、不修改映射；报告 `identity.conflicts[]` `{class:"identity",kind,id,key,owners}` 与顶层 `{kind:"identity",earlier,owner,type,id,class:"identity",key,owners}`。`runtime_mods_conflicts_count(RM_CONFLICT_IDENTITY)` 可数。
  - **报告**：`compatibility.json` schema 2 的 `identity`（`mapping_version`/`digest`/`implemented`/`entries`/`conflicts`/`unresolved:[]`）见 §11.9 与 [COMPAT](RUNTIME-MODS-COMPAT.md)；顶层 `conflicts` 保留旧行并追加 identity/预留行。`resources.claims` 仍是活动 claim 数（映射 entry 可多于活动 claim）。
  - **B1.2b 边界**：不自动给旧内容补 key/legacy；无迁移/换号/备份恢复工具；无删除/孤儿清理 API；`unresolved` 恒 `[]`；无跨端合并/同步、无 per-mod 版本、无多存档目录隔离；真实游戏/Windows/Android/联机未验证。详见 [IDENTITY](RUNTIME-MODS-ABI-V18-IDENTITY.md) §2/§4/§7 与 [证据](evidence/2026-12-31-abi-v18-b12-identity.md)。无头 `test_identity_mapping` 覆盖 keyed/unkeyed/重启幂等/更新/预留/自动分配/冲突/预置 disabled+orphan/不可用/保存失败回滚/报告，并确认既有 unkeyed 用例不创建映射文件。
- 风格也走全局数字 ID（`style_id` 10..65535，自动/显式经 `content_claim`；P2.2 基础）：`mhgu.style{style_id=...}` 分配/占号并写
  `style_id` 元数据（id/name/style_id/base/art_slots/arts/kinds/custom），供其他模组/工具解析；原生菜单/风格引擎由 §5.3.8 单独提交（离线回放；逐屏实机待验收）。
- P2.2 结算回调：`style.on_damage(ctx, call)`（`game.hit.damage` BEFORE，可 `call_set_arg(call,2,n)` 改写伤害）与
  `style.on_settle(ctx, call)`（`game.hit.settle` AFTER，读 `rm.hit_context()`）；无头 `test_mhgu_on_damage_settle`：
  原始伤害 100 经 on_damage 改 50 → `game.hit.damage` 累计 50 → `game.hit.settle` 扣 HP 100→50，on_settle 标记触发。
- P2.2 `art_slots` 实际应用：`install_runtime_hooks` 在存在带 `art_slots` 的风格时注册
  `rm.hook(0x4778AC, rm.AFTER)`（GU `art_capacity(manager, style)`，对应 super-wzk 偏移 `0x2778AC`）；激活风格时
  `call_set_result(art_slots)`，未激活/未设该字段保留原值。无头 `test_mhgu_art_capacity`：未激活返回原值 `0xABCD`（dispatch stub），
  激活（`art_slots=2`）返回 2，卸载后不再覆写；`make ci` **749 checks** 双后端、leak **669/0**。
  **实机验证（任务 404 + `MHGU_START_AREA=4` + `MHGU_SUMMON=240 MHGU_SUMMON_KEEPHP=1`，存档副本 0x7f31）**：
  - run122：`on_damage raw=11 -> 5`、`on_hit result=0`、`on_settle` 触发（探针当时误写无参 `rm.hit_context()` → hp 字段 nil）；
    怪物 HP `2204→2199`（实际扣 5）→ 证明 `call_set_arg(call,2,n)` 改写进入真实结算；证据 `docs/evidence/p2/run122-ondamage-real.txt`。
  - run130（探针修正为 `rm.hit_context(call)`）：`on_damage raw=6 -> 3`、`on_hit result=1`、`on_settle hp_before=2204 hp_after=2201
    loss=3`，`keephp HP 2201/2204` → **真实 HP 前后值/损失全部对上**；证据 `docs/evidence/p2/run130-onsettle-real.txt`。
  - **猎人自身挥砍实机（run137）**：探针改为 `base="guild", apply=false`（之前 `base="valor", apply=true` 时 X 拔刀是 Valor 的 Guard Point，
    不造成伤害，故 run128/129 的 X 未命中）；任务 404 + `START_AREA=4` + `MHGU_DUMMY=1/FACE/FIXED` + `PLCOLL=1`：
    `[plcoll] hit: attack 0c0f6e00` → `on_damage raw=39 -> 19` → `[dummy] hit: part 3, damage 19, kind 1` → `on_hit result=0` →
    `on_settle hp_before=2203 hp_after=2202 loss=1`（DUMMY 模式固定每击只扣 1 HP、用于耐久，实际 HP 账本以 run130 的 SUMMON 为准）；
    证据 `docs/evidence/p2/run137-hunter-hit-real.txt`。run122/run130 的命中（hate `pal` 高、damage 6/11）则来自随从/非玩家挥砍，
    走同一真实 `game.hit`/`game.hit.damage`/`game.hit.settle` 链路。
  - **真实 HP 账本（run153，猎人自身挥砍 + SUMMON/KEEPHP，无 DUMMY）**：`MHGU_QUICKHUNT=404 MHGU_START_AREA=4 MHGU_SUMMON=240
    MHGU_SUMMON_KEEPHP=1 MHGU_PLCOLL=1`；`base="guild", apply=false`；连续 X 拔出攻击：`[plcoll] hit: attack 0c1067f0` →
    `on_damage raw=95 -> 47` → `on_settle hp_before=2196 hp_after=2149 loss=47`（`keephp: HP 2149/2204`）；下一次 `raw=95 -> 47`、
    `HP 2140→2093 loss=47`；`raw=72 -> 36`、`HP 2086→2050 loss=36` → **猎人自身挥砍的改伤进入真实 HP 结算，前后值与损失完全一致**；
    证据 `docs/evidence/p2/run153-hunter-hit-keepreal.txt`。run137（DUMMY 模式）的 HP loss=1 只是 DUMMY 保耐久行为。
  - `rm.hit_context(call)` 必须传 call 句柄；`art_capacity`/`art_compatible`/`art_ready` 在真实装备/狩技菜单中的表现仍待实机验收（run180 已核验道具箱→更改风格·狩技入口；§5.3.8 原生菜单已做离线回放，见 `P2-HELP-WANTED.md` §2）。
- P2.2 输入/命令：`host_input_scripted_held` 将控制文件/`MHGU_INPUT` 的 Pad 按键并入 RM input snapshot（`runtime_mods_frame` 去重合并）；
  实机 run148（`examples/regdemo`，`QUICKHUNT=101`）：两次 `X 6` 各触发一次 `regdemo: command Pad X fired, style=regdemo:valor_ls`
  （`docs/evidence/p2/run148-command-padx-real.txt`）；无头 `test_mhgu_commands` 同时覆盖物理快照与脚本注入边沿（749 checks/628 leak）。
- P2.2 `arts` 列表应用：非空数字 `arts` 数组时注册 `rm.hook(0x477848, rm.AFTER)`（GU `art_compatible(manager, weapon, art)`，对应 super-wzk
  偏移 `0x277848`），激活风格仅允许列表内 art ID；`art_slots=0` 时注册 `rm.hook(0x4A26C8, rm.AFTER)`（`art_ready(actor,slot)`）返回 0；
  无列表/未配 0 时保留原值。无头 `test_mhgu_arts_list`：`arts={100,200}` 时 100/200→1、150→0；`art_slots=0` 时 ready→0；卸载后不再覆写；
  `make ci` **749 checks** 双后端、leak **669/0**。

#### 5.3.4 P2.3 内容目录 ID：`item`/`equipment`/`trait`/`monster`/`quest`/`map`/`recipe`

- `mhgu.item()/equipment()/effect()/trait()/monster()/quest()/map()/recipe()` 现在除校验/保留元数据外，还会：
  - 为每个条目分配/占号 `content_id`（U28a：显式 `content_id=0x100..0xffffffff` 经 `content_claim` 全局占号，>0xffff 的 catalog ID
    必须显式；省略时仍从 `0x7000..0xffff` 按 kind 自动分配（旧 u16 自动段不变）；`trait`/`effect` 共用 trait 命名空间；每 kind 独立命名空间）；
  - 写对应 `content_meta`：`{"id":"ns:path","name":"...","kind":"item|equipment|...","content_id":N[, "recipe_kind":"shop",
    "item":"<id>","target":"<id>","materials":[...]][, catalog 字段]}`；`rm.content_list(kind)` 可跨模组枚举；卸载自动释放。
- **目录字段校验/导出**（`validate_meta_fields`）：数值字段 `base_id` 0..65535、`rarity`/`grade`/`rank` 0..10、`price` 0..99999999、
  `slots` 0..3、`level` 0..32、`defense`/`attack` 0..9999、`duration` 0..999999、`count`/`stack` 1..9999；字符串字段 `category`/`slot`/
  `kind`/`size`；校验通过后按原字段名写入 `content_meta`（供交易/UI/其他模组解析；如 item `category/price/stack`、equipment
  `slot/defense/rarity/slots`、trait `kind/level/duration`）。
- 无头 `test_mhgu_metadata_content_ids`：`registry-extras` 声明 item 0x7010 / equipment 0x7000 / recipe 0x7011 / trait 0x7000 /
  monster 0x7000 / quest 0x7000 / map 0x7000；`registry-extras-reader` 跨模组核对 id/meta（`content_id:28688`、
  `recipe_kind:"shop"`、`price:120`）→ `ok item=0x7010 equip=0x7000 trait=0x7000 recipe=0x7011`；`registry-extras-dup` 声明同 0x7010
  时失败 `content id item 0x7010 already claimed by mod registry-extras`，卸载后 dup 单独加载成功；`make ci` **749 checks**、
  leak **669/0**。
- 默认仅登记元数据。显式 `native={...}` 的道具、防具、怪物变种、任务和地图见 §5.3.8。

- 字段校验/导出测试：`registry-extras` 的 item（category/price/stack）、equipment（slot/defense/rarity/slots）、trait（kind/level/duration）
  均写入 `content_meta` 并由 reader 核对；`registry-extras-bad`（`slots=9`）报 `slots must be a number 0..3`；`make ci` **749 checks**、
  leak **669/0**。

#### 5.3.5 交易/获取目录：`obtain` 摘要 + `recipe` 元数据（P2.1/P2.3）

- **目录交叉引用校验（P2.3）**：`recipe.target`/`recipe.item`/`recipe.materials[].item` 若使用 recipe 自己的命名空间（如 `trade:`），
  必须指向本模组已注册条目，且类型正确（target = weapon/equipment/item；item/materials = item）；数字/原版 ID 与其他命名空间留给运行时。
  例：`recipebad:shop` 的 `target='recipebad:missing'` → `recipe.target 'recipebad:missing' is not registered in this mod`；
  `registry-trade` 注册 `trade:ore` 后通过（`trade:blade_forge` 的 `materials={{item='trade:ore',qty=2},{item=0x7001,qty=1}}`）；
  无头 `test_mhgu_trade_catalog` 含 `registry-recipe-bad`（错误断言）；`make ci` **749 checks**、leak **669/0**。
- **`weapon.obtain`** 校验并写入 `weapon_piece` 元数据；其中 `obtain.box` 在 `finalize()` 时为该武器自动创建一个默认全局实例
  （level = box level，meta `{"weapon":...,"level":L,"source":"obtain.box"}`），实例 ID 记入 `weapon_piece` 元数据 `"instance"` 与
  `data/obtain.json` 行 `"instances":[{"id":N,"level":L}]`；`mhgu.give()` 可再建额外实例。
  - `box`：boolean 或 `{level=1..32}`；`shop`：boolean 或 `{price,rank,stock}`（≥0）；`forge`：boolean 或 `{materials={{item,qty}...}, price}`
    （`item` 为命名空间 ID 或数字 item id，`qty>=1`）；`upgrade`/`derive`：boolean 或表；`notes` 字符串。
  - `weapon_piece` meta 新增 `"obtain":{...}`（box/shop/forge/upgrade/derive 摘要），供交易/UI/其他模组读取（`rm.content_list("weapon_piece")`）。
- **`mhgu.recipe`**：`kind=shop|forge|upgrade|derive`；可选 `content_id`（0x7020 等全局 recipe ID；U28a 后可到 0xffffffff）、`target`（命名空间内容 ID，如武器/装备）、
  `item`（命名空间或数字 item ID）、`price`（≥0）、`materials={{item,qty}...}`；写 `recipe` 元数据
  `{id,name,kind,content_id,recipe_kind,target,item,price,materials}`。
- 无头 `test_mhgu_trade_catalog`：`registry-trade`（weapon 0x7f60，obtain box/shop/forge/upgrade/derive + 两条 recipe 0x7020/0x7021）
  + `registry-trade-reader` 跨模组核对 weapon meta 的 `obtain` 摘要、recipe 的 `recipe_kind/target/materials/price` →
  `ok w=true f=true s=true`；`registry-trade-bad`（`obtain.shop.price=-1`）失败 `obtain.shop.price must be >= 0`；
  `make ci` **749 checks**、leak **669/0**。
- 默认目录/元数据不改游戏；`obtain.box` 有 save 文件闭环（run107/108）。原生武器和配方按 §5.3.8 接入交易。

#### 5.3.6 native 侧全局目录查询：`rm_native_content_query_v1`（P2.1）

- 独立导出（`runtime/mod_native_content.h`；无需 `RmHostApi`，dlsym/GetProcAddress）：`RmNativeContentQueryV1 { size, version=1,
  meta_get(kind,id,owner,json), meta_count(kind), meta_at(kind,index,&id,owner,json) }`；只读查询 `RmClaim` 元数据目录；字符串截断安全。
  U28a 后 `id` 为完整 u32（此前 `meta_get` 对 `id > 0xffff` 直接返回 0；catalog-only 类现可查 >0xffff，guest 绑定类越界仍返回 0）。
- 写路径（v1，传 `api`）：`rm_native_content_claim_v1(api, {kind,id(0=自动),json,out_id})` 与 `rm_native_content_meta_set_v1(api,
  kind,id,json)`；与 Lua 共用 `RmClaim`（显式/自动/冲突/释放），metadata 失败回滚；native 模组可直接注册并描述自己的武器/风格/内容 ID。
- 测试：`tests/native_content_mod.c` + `test_native_content_query`（Lua 注册 `nativemeta:blade` 0x7f70，native fixture 经 dlsym 读到
  owner/json、缺失/未知 kind/越界返回 0、小缓冲截断 NUL 安全；随后 claim 0x7f71 + trait 自动分配、重复占号被拒、`meta_set` 更新并
  读回、卸载后 Lua 模组重新占用 0x7f71）；`tools/check_host_symbols.py` 导出 26→**29**；
  `make ci` **749 checks**、leak **669/0**。详见 `RUNTIME-MODS-NATIVE-ABI-POLICY.md`。

#### 5.3.7 全局装备/内容实例：`rm.instance_*` + `mhgu.give`（P2.1）

```lua
rm.instance_create(kind, content_id, level, json?)  -- id | nil, err（content 必须已在全局目录占号/注册；level 0..32；json ≤4096B）
rm.instance_get(id)                                 -- {id, kind, content_id, level, owner, meta} | nil
rm.instance_list([kind])                            -- 数组（可按 kind 过滤；跨模组可见）
rm.instance_update(id, level, json?)                -- true | nil, err（仅属主模组）
rm.instance_delete(id)                              -- true | nil, err（仅属主模组）
mhgu.give(weapon_id, {level=1..32, meta=json?})     -- 为已 finalize 的武器创建 weapon_piece 实例并返回实例 id
```

- 宿主 `RmInstance`（`runtime_mod.c`）：自动递增实例 ID（shutdown 重置）、属主模组、kind、content_id（U28a 起 `uint32_t`，catalog-only 可 >0xffff）、
  level、JSON 属性；内容必须已由 `RmClaim` 占号（保证实例引用有效）；跨模组可读/可枚举，但 update/delete 仅属主；模组回滚/卸载/shutdown 自动释放（`rm_host_instances_release`）。
- `mhgu.give` 默认 meta 为 `{"weapon":"<id>","level":L}`；实例不写存档，属于运行时全局实例表（存档获取仍走 `obtain.box`/`save_custom_weapon.py`）。
- native 侧（P2.1）：独立导出 `rm_native_instance_v1`（`runtime/mod_native_content.h`，version 1 `RmNativeInstanceV1{size,version,create,get,count,at,update,remove}`）
  与 Lua 共用同一实例表；create/update/remove 传 `api`，get/count/at 只读；native fixture 通过 dlsym 创建/查询/更新/删除并将卸载释放交给 Lua 侧检查。
- 无头 `test_instance_registry`：`registry-instances` 创建 0x7f72 的 level 3（更新 meta `upgraded:true`）与 level 1 两个实例（ID 1/2）；
  `registry-instance-reader` 跨模组 `instance_list` 校验 owner/level/meta，并验证它模组 update/delete 被拒；卸载后 reader 单独 `instance_list`
  为空；重启后 ID 从 1 重新分配；`obtain.box` 武器自动生成的实例出现在 `obtain.json`（`"instances":[{"id":1,"level":3}]`）；
  `make ci` **749 checks**、leak **669/0**。

#### 5.3.8 Relink 内置原生内容注册（Lua / Native / WASM）

**离线自定义村庄**可在内容批次中提交 `{"towns":[{"key":"terrace","name":"Azure Terrace","carrier":1}]}`。宿主按真实模组 ID 和本地键分配本次启动的逻辑槽，原版村庄编号仍用于游戏内部表和存档。每个村庄需要独立的 `rtown/<mod_id>/<key>/v.arc` 和 `a00.arc`。Native 在游戏线程调用可选导出 `rm_native_town_query_v1` 枚举或查询当前位置，用 `rm_native_town_request_v1` 请求切换。可选 `"counter":{"quests":[101,103,201]}` 只允许本村柜台显示列表中已解锁的任务，并在离线狩猎返回同一载体的室外时恢复本村。详见[接口约定和可操作示例](../sdk/runtime-mod/examples/town/README.md)。

三个入口共用宿主队列和 [Relink GU 注册后端](../runtime/gu/README.md)。**新版不依赖 Forge 或 `mhgu-sdk.nro`，已安装旧 SDK 的玩家也不必停用它**。先备份整个存档目录。旧内容 NRO 和资源保留在原位置，新模组放在 `runtime_mods/<id>/`，重启即可。[三端示例](../sdk/runtime-mod/examples/README.md)是同一批内容的三种写法，ID 完全相同，**只装一个**。

> **状态（2026-12-30）**：本节的注册/交易/动作/狩技/工房/原生菜单行/内容表逻辑已实现，并由 `test-gu-content`（GU 1.4.0 嵌入回放）、`test-runtime-mod` 与三端 fixture 覆盖，**当前属于“仅离线验证 / 待实机”**（见文首“状态口径”）。真实游戏逐屏与实操验收清单见 `RUNTIME-MODS-STATUS.md`“仍需实机”与 [P2-HELP-WANTED.md](P2-HELP-WANTED.md) §1–§4（狩技/换装/工房菜单、战灰操作、贴身挥击、狩技条、实际怪物扣血、交易与图标逐屏显示/恢复、存档往返、真实任务/场景、联机等）。`test-gu-content` 使用合成 LMT/HDP/HTS 与模拟服务，不代替实机；模型/动画/贴图/音频等资源由作者自备。

**两套注册入口、一套游戏表**：

1. 仅有旧模组时沿用原 SDK。仅有新版时不扫描旧清单、不发布旧服务。混用检测依据是旧运行时文件名 `mhgu-sdk.nro`、未打包名 `mhgu_sdk_runtime.nro`，或导出 `relink_content_v1` 的兼容运行时。不要把运行时改成其他文件名。
2. 混用时，先预检旧服务名，读取 `romfs/nativeNX/table/` 下 `item`、`monster_reward`、`equipment`、`quest` 的旧清单，再按加载顺序处理新批次。等待武器类别的旧装备也会占号。至少一批成功并装好钩子后，Relink 才发布旧 ABI 服务（含 `WCM1` 和 `WCM2`），并跳过重复的 SDK 运行时初始化。**旧内容 NRO 仍正常执行加载和注册回调**。日志包含 `legacy registrations now share Relink's GU tables`。若旧服务名冲突、首批挂钩失败或没有成功的新批次，则保留原 SDK。
3. 两个入口不是两个 ID 空间。同表重复 ID 不会自动改号或替换已有行；后注册方会失败。旧 NRO 的动态回调在新批次之后执行，请事先分配不同的装备 ID、风格 ID、地图 ID、私有图标槽等。只兼容支持的服务版本；自改 SDK、直接改写相同地址的插件仍需分别核对。

| 入口 | 调用方式（仅初始化阶段） | 入队成功 / 失败 |
| --- | --- | --- |
| Lua 5.4 / LuaJIT | `rm.register_content(json)`，或用 `mhgu.lua` 声明后 `mhgu.finalize()`（二选一） | `true` / `nil, err` |
| Native C/C++ | 用 `runtime/mod_native_content.h` 的 `RmNativeRegisterContentFn` 按名解析 `rm_native_register_content_v1(api, json, len)`，传本次 `rmod_init` 的 api | `0` / `-1` |
| WASM | 导入模块 `rm` 的 `rm_register_content(ptr,len) -> i32`，签名 `(ii)i`，见 `sdk/runtime-mod/wasm/rmod_wasm.h` | `0` / `-1` |

WASM 的注册入口同步返回失败时，可以在同一次初始化或回调中调用 [`rm_registration_error_v1(out, capacity)`](../sdk/runtime-mod/README.md) 读取原因。传 `(0, 0)` 可查消息字节数，另留一字节给 NUL。下一次受支持的注册会覆盖或清空消息。此接口不预测入队后才会产生的错误。

独立武器控制器使用[外部武器风格模块 RMS1](#外部武器风格模块-rms1)入口，代替普通提交，不是 `register_content` 里的文件名或指针。

需要[怪物逐帧决策](RUNTIME-MODS-MONSTERS.md)时，下表的“怪物 V2”一行替代上述普通提交。`controller.observations` 开启观察快照，`controller.actions` 开启世界快照、三维飞行、动态战斗与外观指令。两者可以独立启用，均限本模组的 V2 回调。

| 功能 | Lua | WASM（`rm` 导入） | Native（独立导出） |
| --- | --- | --- | --- |
| [通用控制器 V1](#rm-通用控制器-v1) | `rm.register_controller_v1(update,hud,monster_hook)` | `rm_register_controller_v1(flags,exchange)` | `rm_native_register_controller_v1(api,&spec)` |
| [怪物回调操作 V1](RUNTIME-MODS-MONSTERS.md#回调内怪物操作-v1) | `rm.monster_op_v1{op=rm.MOP_ACTION,slot=9}` | `rm_monster_op_v1(&op,json,len)` | `rm_native_monster_op_v1(api,&op,json,len)` |
| 怪物 V2 | `rm.register_monsters_v2(json, think)` 或 `mhgu.native_rows(rows, think)` 后 `mhgu.finalize()` | `rm_register_monsters_v2(ptr,len,exchange)`，导出 `rmod_monster_think_v2` | `rm_native_register_monsters_v2`，保留只读 V1 |
| 时间轴、额外关节与听者 | `rm.monster_observation_v1()`、`rm.monster_cue_v1`、`rm.monster_spatial_v1` | `rm_monster_observation_v1(out)`、`rm_monster_cue_v1`、`rm_monster_spatial_v1` | `rm_native_monster_observation_v1` 和 `mod_native_monster.h` 内联函数 |
| 独立弹体、动态攻击、骨骼与材质 | `rm.monster_action_v1`、`rm.monster_action_state_v1` | `rm_monster_action_v1`、`rm_monster_action_state_v1` | `rm_native_monster_action_v1`、`rm_native_monster_action_state_v1` |
| [世界快照与战斗事件](RUNTIME-MODS-MONSTERS.md#世界快照与战斗事件) | `rm.monster_world_v1()` | `rm_monster_world_v1(out)` | `rm_native_monster_world_v1(api,view,out)` |
| [命中上下文的可选细节](RUNTIME-MODS-GUIDE.md)（仅命中钩子） | `rm.hit_context(call)` | `rm_hit_detail_v1(call,out)` | `rm_native_hit_detail_v1(api,call,out)` |
| [共享命中、优先级与地形查询](RUNTIME-MODS-MONSTERS.md#实时查询当前区域的地形) | `group`、`priority`、`rm.monster_trace_v1` | `rm_monster_hit_group`、`rm_monster_trace_v1` | `rm_monster_hit_group` 内联函数、`rm_native_monster_trace_v1` |
| [怪物战斗回执 / Combat reports](RUNTIME-MODS-MONSTERS.md#怪物战斗回执) | `rm.monster_combat_v1()` | `rm_monster_combat_v1(out)` | `rm_native_monster_combat_v1` |
| [关节变换与相机 / Attachment transforms and camera](RUNTIME-MODS-MONSTERS.md#关节变换与相机) | `rm.monster_pose_v1()` | `rm_monster_pose_v1(out)` | `rm_native_monster_pose_v1(api,view,out)` |
| 独立 PCM、空间声源与总线 | `rm.pcm_v1{...}` | `rm_pcm_v1` | `rm_native_pcm_v1` |
| 私有图集、场景三角形 | `rm.scene_atlas_v1`、`rm.scene_submit_v1` | `rm_scene_atlas_v1`、`rm_scene_submit_v1`、`rm_scene_submit_indexed_v1` | `rm_native_scene_atlas_v1`、`rm_native_scene_submit_v1` |
| 内容目录、运行时实例 | `rm.content_*`、`rm.instance_*` | `rm_catalog_v1` | `rm_native_catalog_v1`，兼容原查询和写入接口 |
| 面板焦点、客机内存统计 | `rm.ui_panel_focus`、`rm.guest_arena_stats` | `rm_ui_panel_focus`、`rm_guest_arena_stats` | `rm_native_panel_focus_v1`、`rm_native_guest_arena_stats` |
| 枚举共享键 | `rm.shared_keys()` | `rm_shared_list_count`、`rm_shared_list_at` | `rm_native_shared_key_v1` |

设置本地化可用 Lua `rm.setting_locale(id,label_key,help_key)`、WASM `rm_setting_locale`、Native `api->setting_locale`。WASM `rm_config_get_choice(key,len,out,cap)` 读当前选项，`rm_api_version()` 返回 RM 脚本 API 版本，不是 Native ABI 号。

Native 和 WASM 不经过 Lua。旧名 `rm.forge_content`、`rm_native_forge_content_v1`、`rm_forge_content` 是同一队列的兼容别名，不会调用 Forge。
每批 UTF-8 JSON 非空且不含 NUL，宿主复制数据。**单批**最多 1 MiB（1,048,576 字节）；这是 GU 适配器固定 scratch 缓冲区的传输上限，不是模组总量上限。初始化期间可提交任意数量的批次，批次数和合计字节数不设固定上限（按需分配，仅受内存限制）；不再要求先注册控制器，也没有「默认一批 / 最多 8 批 / 合计 1 MiB」的限额。**入队不等于注册**：仅将初始化成功且未回滚的模组交给 `sApp::run`，在 GU 游戏线程上按加载顺序处理一次；无批次不启动适配器。

- 成功看 `[rm] register_content <id>: registered (rc=0)`。`rejected` 时查 `[gu]`：`rc=1` 为参数、线程或钩子安装错误，`2` 为解析或登记失败，`4294967295` 为未交付。
- 每个模组最多一个 V1 或 V2 怪物决策批次、一个 RMS1 批次，其余为普通批次。引用要求同批的记录不能拆开。按提交顺序处理，失败后跳过本模组剩余批次，不影响下一模组。先前已登记的 GU 行、V2 或 RMS1 不回滚；该模组的通用控制器不激活。`mhgu.finalize()` 仍只调用一次，不会自动拆批。
- 先预检再追加；跨表提交中途出错不保证全批撤销。遇错不要保存，修正后重启，不支持热卸载。
- 角色扩展档为 `save_0/relink-content-<slot>.json`（槽 0..2，最大 2 MiB；迁移备份 `.v1.bak` / `.v2.bak`）。**仅混用且此槽的新版文件不存在时**，尝试只读加载 `save_0/mhgu-sdk-<slot>.json`。已有、损坏、空、过大或不可读的新版文件都不会触发旧档回退。两个文件不合并，后续保存只写新版扩展档；改回仅旧 SDK 不会看到这些更新。游戏自身仍会保存装备等变化，回退前请还原配套的整套备份。

**JSON**：参见 [C/WASM 完整示例](../sdk/runtime-mod/examples/forge-content-c/content.json)、[等价 Lua 声明](../sdk/runtime-mod/examples/forge-bridge/main.lua)
和 [仅回放用额外行](../tests/forge_rows.lua)。根对象只接受 15 个字段：`items`、`armor`、`weapons`、`amulets`、`effect_presets`、`trait_presets`、`quests`、`maps`、`monsters`、`monster_overrides`、`rewards`、`icons`、`resources`、`styles`、`controllers`，至少一项有效内容。交易、招式及狩技随对应装备或风格提交，不是额外的顶层表。Lua 也可在 `mhgu.finalize()` 前用 `mhgu.native_rows({...})` 提交与 Native/WASM 一样的行：数组追加到声明式内容，`amulets`、`effect_presets` 和 `trait_presets` 各只传一个对象。`items/armor/quests` 和 `weapons` 的行沿用 mhgu-mods 的清单字段，由内置代码解析。
裸 JSON 不会自动申请 RM `content_id`，游戏 ID 需自行避让原版、其他模组和已发布存档，不能把目录 ID 当表索引。

- PR #41 引入的内置内容 `ports`（`frontier-maps`/`mh4u-maps`/`frontier-equipment`/`mhgu-utilities`/`tonfa`/`magnet-spike`/`accel-axe`/`tarnished`/6 个极之型/6 个怪物包）与离线转换器已在 run205 按通用模组 API 原则移除；`ports` 不再是合法字段，未知字段会被拒绝。自定义风格/动作/控制器走 `styles`/`controllers`/`moves`/`hunter_arts`；怪物走 `monsters` + 通用控制器回调；具体武器/怪物内容由模组自备数据与代码，不再编进核心镜像或要求按 feature 重编。


**RM 目录与实例**：WASM `rm_catalog_v1(&row)`、Native `rm_native_catalog_v1(api,&row)` 和 Lua §5.3.1/§5.3.3 共用目录。用 [RmCatalogV1](../runtime/mod_native_content.h) 清零后设 `size=sizeof row`、`op`、`kind`，字符串须以 NUL 结束。成功返回 0，失败或未找到返回 -1。

- `kind="custom"`（U28a：1..0xffffffff；`0xffff`/旧值保持有效）供模组定义自己的数据，三端共享占号规则，跨模组重号会拒绝。Lua 示例：`assert(rm.content_claim("custom", 23)); assert(rm.content_meta("custom", 23, '{}'))`。它不是新的 GU 表或 `register_content` 顶层字段。
- `RM_CONTENT_CLAIM` 占指定 `id`，`RM_CONTENT_ALLOC` 取闭区间 `first..last` 最低空号，结果写回 `id`。`RM_CONTENT_META` 只允许占号方写 `json`（≤8192 字节）。`GET` 按 ID 读取，`COUNT/AT` 仅枚举带元数据的项。
- `RM_INSTANCE_CREATE` 对已占号的 `content_id` 新建实例，返回实例 `id`。`UPDATE/DELETE` 只允许实例所有者调用；`level` 为 0..32，`json` ≤4096 字节。`GET/COUNT/AT` 可跨模组读取，实例 `COUNT/AT` 的 `kind` 留空表示全部种类。占号表与实例表都是动态向量，不设条数上限（旧 `65536` 实例上限已移除）；实例 `id` 为 `u32` 单调递增；`content_id` 受各 kind 的占号范围约束（U28a：catalog-only 类 `0x100..0xffffffff` / `custom` `1..0xffffffff`；guest 绑定类仍为 u16/u8 上限），内存不足时返回错误。
- `COUNT` 写回 `count`；`AT` 按从 0 开始的 `index` 读，返回的 `kind` 可能改变。目录和实例是运行时数据，不等同于游戏装备箱或扩展存档。


- `styles`：`{id,weapon,name,details,controller,art_slots,arts?,moves?,hunter_arts?,motion_banks?,weapon_type?,sync?}`。`id=10..65535`，原版 `weapon=0..14` 排除 5，独立类别见下，`art_slots=0..3`；
  `arts` 为空或省略保留原版兼容性，非空为不重复的 `1..190`，只缩小原版可用列表，不解锁狩技。零槽禁止本地 ready。本地猎人当前生效的注册风格确实没有狩技槽时，任务柜台跳过空狩技提醒。接取确认和装备计数不变。旧接口沿用原版槽数的风格仍按原版处理。
  `stock` 保留原版输入；`swap_x_a` 在拔刀、允许输入且道具选择器未接管时交换 X/A，X+A 保持。未声明接管的动作继续使用原版。Lua 使用 `custom=true, style_id=..., kinds={"gs"}`，从道具箱「更改风格·狩技」选择。
- `controllers`：仅供 `controller="registered"` 引用。示例 `{"id":60002,"weapon":0,"art_slots":0,"input":"stock"}`。必须同一批次、同 ID、同武器、同槽数，`input` 仅接受 `stock` 或 `swap_x_a`；缺少、重复或未绑定均拒绝。Lua 用 `controller="registered", controller_input="stock"` 生成对应行。不查 NRO，不接收指针或回调。
- `weapons`：按 `{"weapon":0,"equipments":[...]}` 分组；原版类别 = Lua `kind`（7..21，排除 12）减 7。`id=256..65535` 全局唯一。原版猎人类别另接受该类原版行数至 255 的空闲低编号，按类判重，不能覆盖原版，不支持 `smithy` 或私有图标。可直接将上游 `equipment.json` 作为数组元素，类级 `archive` 由未单设路径的行继承，`effect_presets` / `trait_presets` 在批次内合并并判重，支持类级 `derivations`。穿龙棍须同时指定 `model` 和 `offhand_model`。
  `levels` 按等级排列。`shop`、`forge_recipe`、等级行 `upgrade_recipe`、`derivations` 进入原生交易；派生目标须同批同类。
  私有图标成对传 `"icon":"GUI\\my_mod\\edge","icon_slot":201`（路径无后缀，1..63 字节，槽 128..255 不重复；U29 宿主 128..65535），
  配 `romfs/nativeNX/GUI/my_mod/edge.tex`（64×64）；装备箱、商店/工房和管理行共用 Relink 装备记录的槽，不只依赖 `0x76ea38`。
  Lua `native=true` 须固定 `data_id`、每级给 `attack`；`obtain.upgrade/derive` 是数组，`level` 为从 1 起的源等级，`to` 指同模组武器；
  也可用 `mhgu.recipe(...,{native=true,kind="forge",target="mod:edge",materials={{item=100,qty=1}}})`。价格来自武器，材料可引用本模组原生道具。
  不混用 `type`（`weapon_type`）、`obtain.box`、`give/equip`、底装克隆、Lua 风格绑定或临时补丁。`custom=true` 的 `kinds` 只接受一个原版猎人武器种类，不能写注册类型 ID。独立类别使用下面的原生行。
- **独立武器类别**：在一条风格上指定 `"weapon":200,"weapon_type":{"name":"Spear","icon":202,"ranged":false}`。类型号 `16..65535` 全局唯一，图标槽须已注册或在同批 `icons` 中提供。`weapons[].weapon` 和 `controllers[].weapon` 用对应类型号；装备可以引用已注册或同批定义的类型。独立类别与原版类别共享装备 ID，不能使用 5、15 等保留类别。
- `items`：`id=2991..65534`；`armor`：`id=1287..65535, part=0..4`；`quests`：`quest_id>=10000000`，含分类、分组和解锁信息。Lua 可用 `mhgu.item/equipment/quest/map/monster` 的 `native={...}`。
- `amulets`：`tiers`（`id,name,details,price,rarity` 等）、`skill_pools`（`pool,skill_type,min_value,max_value`）、`slot_pools`（`pool,probs`，四个概率合计不超过 100）。`effect_presets`、`trait_presets` 用名字映射到 `{template,params?}`。预设不是模板实现；效果/特性仍需匹配的模板提供者，不能在 JSON 中传函数指针。完整示例见 [forge_rows.lua](../tests/forge_rows.lua)。
- `maps`：`{id:28..99, areas:1..13, name, names?}`。`names` 按日、英、法、西、德、意、韩、繁中、简中给出 9 项，JSON 的 `null` 项回落到 `name`。
- 自定义任务的村任务血量和部位耐久倍率、集会所额外地图补给按清单的 `category` 判断。移植怪物使用 `"category":"hub"` 时无需按任务编号的数位选择 ID。资源、完成记录和单任务倍率仍使用原 `quest_id`。
  For registered custom quests, the manifest category determines Village HP and part scaling and extra supply maps in the Hub. A custom monster hunt with `"category":"hub"` can use any valid custom ID. Resources, progress and per-quest multipliers still use the original `quest_id`. Unregistered IDs keep the existing numeric rules.
- `quests[].intro` 可为自定义任务登记开场。必填 `map`（0..99，与 `required_map` 一致）、`area`（0..12）、`player_slot`（0..15）、`archive`、`scheduler`、`player_motions`（4 个路径）、`stream` 和 `cue`（0..996）。可选 `player_sounds`（4 个路径，仅槽 15）、`player_effects`、`voices`（最多 64 组 `[原声库,场景声库]`，原声库不重复）、`multiplayer`（默认 false）。路径与 `resources` 同规则。登记不提供演出资产。
- `monsters` 的 `id` 必填；默认需要 `name`，只有[继承原生行](RUNTIME-MODS-MONSTERS.md#最小动作图)时省略。`template` 指同类原生模板。大型省略时可用独立物种；[小型独立 ID](RUNTIME-MODS-MONSTERS.md#小型模板和批次预检)要求原生小型模板和 `inherit_row:true`。独立物种通常提供 `resources:[{slot:0,path:...}]` 主模型和图标，可选 `no_terrain`。每种[资源槽](../runtime/gu/bindings/src/monster/species/resources.rs)最多一条。图标二选一：`atlas=0..195` 或 `texture={code,path}`（唯一编号 ≥197）。可设 `hunter_rank_points`、`alerts_hunters`、`bgm={path,track}`。`behavior=true` 允许按游戏类名读取 `nativeNX/enemy/<stem>/main.em` 或 `main.emc`；混用时沿用旧运行时的资源查找规则。
- 独立物种还可通过 [`controller` 动作图](RUNTIME-MODS-MONSTERS.md)驱动通用大型怪物，设置 `resource_template` 继承资源。动作图和 `behavior: true` 互斥。三端都能用 `monsters[].ailments` 设置异常规则；`controller.callback=true` 选择本批 V2 回调，可按帧控制 `gather`、`platform` 和本地单人 `carry`。这里的 `controller` 与顶层风格表 `controllers` 无关。
- `monsters[].note` 定义图鉴。`controller.moves[].flight`、`air_reaction`、`air_slain` 和 `moves[].camera` 可直接写入动作图。`actions:true` 需配合 `callback:true`，可逐帧调整目标、仇恨、肉质、部位、异常、攻防和关节判定。离线单人任务可请求[预留行增援、召唤物撤退及原生换区](RUNTIME-MODS-MONSTERS.md#单人增援撤退与换区)。`sync` 和 `sync_effects` 是可选的动作与表现同步，不同步完整战斗状态。
- `monsters[].hooks` 和 `monster_overrides[].hooks` 可向本模组的通用控制器订阅[生命周期、AI、战斗和同步事件](RUNTIME-MODS-MONSTERS.md#rm-事件与决策)。三端共用 64 字节 `RmMonsterHookV1`（1..63）。42 是初始化后通知，43 可主动选招，44 是每物种独占的 `DRIVE`，45..50 允许通用大型物种自定义动作包和快照。51..63 提供模型、逐击与合并结算、捕获、骑乘、组、增援、注册预检和联机回执。参见[63 项回调操作及权限](RUNTIME-MODS-MONSTERS.md#回调内怪物操作-v1)。可通过 `hook_options` 按变种、任务等级、地图筛选，多个模组按优先级监听，V2 接管仍独占。`monsters[].ai` 接受行为规则、受校验的决策程序和受限 EMC 片段；事件 39 可按实例选择已注册的 `alternatives`。AI 不与动作图同时声明。
- [`monster_overrides`](RUNTIME-MODS-MONSTERS.md#接管已有物种与图鉴)：仅订阅事件可用普通批次提交 `[{id,slots,hooks}]`；V2 回调批次可提交 `[{id,slots,hooks?,takeover?,watch_joints?,zones?,attack_rows?}]`，只接管指定物种的原生动作，不另注册物种或替换资源。普通批次的 `id:0,slots:[]` 只可订阅 32、33 作为全局 AI 中间件。它和 `monsters[].controller` 均可单独启用。
- `rewards`：`{species,rank,groups:[{condition,entries:[{item,quantity,weight}]}]}`。物种和自定义道具必须已注册或在同批定义。`rank=0..4`，同一物种/等级不能重复。条件可用 `capture`、`part_break_1` 至 `part_break_5`。每项数量 1..99，权重 1..100，每组合计 100，整行须能装入 GU 的 468 字节奖励表。
- `icons`：`{slot:128..65535,path}` 私有图标（U29 起 u16；0..127 原生图集保留；`styles[].weapon_type.icon` 与 native `icon_slot` 同为 u16）。顶层 `resources`：每批至多 512 个不重复的 `{kind,path}`，`kind` 限 `arc/mod/tex/lmt`，任务初始化时异步请求。这里的 `path` 是无扩展名的游戏资源名，1..63 字节，反斜杠分段，只用字母、数字、下划线和连字符。**成功注册不代表资源存在**，模型、场景、任务文件、动画、音频与贴图等由作者提供。

**工房质变和战灰（`weapons[].equipments[].smithy`）**

在武器行上加 `smithy`，Lua 对应 `mhgu.weapon` 的同名字段（须 `native=true`）。例如三端示例的 Workshop Branch（31002）：

```json
{"smithy":{"infusions":"heavy","ashes":[{"id":1,"name":"Anchor Cut","style_id":60001,"move_id":4}]}}
```

- 只支持高编号猎人近战武器，不含弓、弩和操虫棍。各级 `slots` 不能递减。`infusions` 和非空 `ashes` 至少提供一个。工房「装备强化」按武器列出强化、战灰、质变，后两项可单独解除，不收费。按实例保存，同型号之间互不影响。
- `infusions` 选 `heavy` 或 `light`，决定属性/异常值的倍率，不限制质变种类。编号 0..13 依次为标准、厚重、锋利、优质、魔力、火、水、雷、冰、龙、毒、麻痹、睡眠、爆破。以当前等级为基准更新攻击、会心、斩味等级、孔数和属性，不叠加上次质变。魔力只让命中和适用的炼金狩技积累 ×1.2。若缩孔后装不下，确认时退回全部已装饰品；道具箱空间不足则不能确认。
- `ashes[]` 的 `id=1..65535`，`name` 为 1..63 字节 UTF-8；同一武器内 ID、名称分别唯一。单独使用最多 30 条，兼有质变时最多 15 条（分组和解除项也占 32 行上限）。`style_id` 必须是同批同武器类别的风格，`move_id` 引用其战灰专用入口，不能兼作狩技、起手或被 `next` / `branches` 直接指向。该风格须留出 `zr` 起手键。装备对应武器、绑定战灰并选中匹配风格后，离线拔刀站定按 **ZR** 发动，不占狩技槽。
- 角色扩展档中 `parameters.custom` 的前两字节是战灰 ID（小端），第 3 字节是质变编号，末尾零省略。非零参数使用 V3；两项都解除且无其他 V3 数据时保存为 V2。已发布的战灰 ID 不要改作他用。**切换版本前备份整个存档目录**，旧客户端可能拒读，非零参数不提供联机同步。

**自定义招式和新狩技（`styles[]`，默认离线）**

三个入口都把以下数组放在**风格内**。省略时不接管招式。Lua 的 `mhgu.style` 额外要求 `custom=true`，结束帧写作 `["end"]=40`；Native/WASM 直接传 JSON，不需要 Lua。编号、帧数和百分比均为整数。

| 数组 | 每行字段 | 含义和约束 |
| --- | --- | --- |
| `moves` | `id, motion, end, start?, blend?, rate?, stamina?, steer?, upright?, button?, replace?, hits?, branches?, next?, art_cancel?, air?` | 每风格最多 256 招，`id=0..255`，映射到 GU 动作组 16 的私有槽 `0x8000..0x80ff`。`0 ≤ start < end ≤ 3600`，默认从 0 帧开始；`blend=0..60` 默认 0，`rate=10..400` 默认 100%。 |
| `moves[].hits` | `frame, duration, template, power, secondary?, hitstop?, stun?, sweep?, projectile?` | `template` 是当前武器的 HDP 行号（0..65535），使用该武器的判定形状与修正。`power=1..32767` 是动作值，不是最终伤害。`secondary=true` 走副手。可选 `hitstop=0..255`、`stun=0..127`。按帧升序排列，持续至少 1 帧，非弹道要求 `start ≤ frame < frame + duration ≤ end`，同手窗口不能重叠。 |
| `moves[].branches` | `from, to, button, move_id` | 在 `start ≤ from ≤ to < end` 的窗口内按键派生，含起止帧；同一按键的窗口不得重叠。`next` 为结束时自动接续的动作 ID；空中招式仅在落地时接续。 |
| `hunter_arts` | `id, name, details?, cost, move_id, sp?` | 每风格最多 64 个，必须有可用槽。`id=191..65535`，名称 1..63 字节、说明最多 384 字节（UTF-8），`cost=1..65535`。每个狩技独占一个入口动作；后续动作可继续派生。 |
| `motion_banks` | 资源路径字符串 | 最多 8 个不重复、实际使用的 LMT 资源名，例如 JSON `["player\\mot\\extra"]`。不写扩展名，限 `player\mot\` 下的字母、数字、下划线、连字符和反斜杠，总长 ≤63 字节。作者须自行提供可加载的资源。 |

- **触发**：`button` 在拔刀地面待机时按下触发；可选 `x`、`a`、`x+a`、`b`、`r`、`zr`，读取 GU 过滤及控制器换键后的按键边沿。`x+a` 要求两键同时处于按下状态且至少一键刚按下。`replace=0..799` 替换武器组内指定的普通地面动作请求，不替换拔刀入口和受保护的原版狩技。同一空地状态内起手键不能重复，替换槽和动作 ID 各自唯一。由派生、自动接续、狩技或战灰触发的动作可以省略两种起手字段。
- **耗耐和朝向**：`stamina=0..255` 默认 0。非零时按 GU 耐力规则检查，动作播放成功后扣一次，动作期间暂停自然回耐。`steer=true` 时起手读取实时摇杆方向，自定义动作间接续最多转 ±67.5°，摇杆回中保持当前朝向。`upright=true` 让猎人在坡地保持直立，保留根运动。两项默认关闭。
- **动画**：`motion = 库号 × 1000 + 槽号`，如 `5102` 是第 5 库第 102 槽。原版库 0..7 可用 0..255 槽。虚拟库 8..15 按顺序对应 `motion_banks`，用 0..127 槽；绑定空闲运行库，女性模型优先取存在的 `槽号 + 128` 变体。片段帧数必须大于 `end`。以 GU 动画时钟驱动，跨过命中帧会补发，停帧不重复提交。缺少片段、空闲库、判定形状或 HDP 行时不启动该招，替换请求保留原版。
- **校验**：所有 `move_id` / `next` 必须指向同风格动作。拒绝不可达动作、纯 `next` 循环、重复的狩技 ID、给狩技入口设置 `button` / `replace` 或用 `branches` / `next` 免费跳入。允许需要再次按键的循环。
- **选装**：道具箱 →「更改风格·狩技」→ 选择风格 → 在空槽按左右直接装备或循环切换，X 卸下自定义狩技，空槽按 A 仍选原版。原版与自定义共用 `art_slots` 容量，原版已占的槽优先，不能重复装备。装有自定义狩技时禁用 Y 交换；已装且支持 SP 的自定义槽按 A 切换 SP。私有 ID 不写入原版 1..190 的狩技表。
- **发动**：每个自定义槽分别接收 GU 狩技蓄力事件经 Relink 装备特性修正后的增量，独立封顶并在状态 HUD 显示进度。蓄满后在地面拔刀待机时使用对应槽的原版狩技指令；`art_cancel` 允许从指定动作帧起提前转入狩技。只有成功切换并播放入口动作才清空该槽。未指定 `sync` 时，联机关闭该风格的私有动作、蓄力和进度条。
- **存档**：角色扩展文件的 `weapon_styles[武器].custom_arts[风格]` 保存三个槽（0 为空），`custom_sp[风格]` 用低三位记录对应槽的 SP 选择。缺少定义时隐藏，保留其他槽的选择；不保存战斗进度。新版本能读取不含该字段的旧档，旧版本可能拒绝含新字段的扩展档。升级或回退前备份整个存档目录。

**空中、弹道和 SP**：以下为可提交的批次示例，HTS 路径须替换为作者自己的单行判定资源。A 起跳，空中按 X 可下击，落地后收招；地面 X 发射弹道。示例不启用联机。

```json
{"styles":[{"id":60005,"weapon":0,"controller":"stock","name":"Flight","details":"","art_slots":1,
  "moves":[
    {"id":4,"button":"a","motion":5102,"end":12,"air":{"forward":0,"vertical":3,"gravity":1},"next":6,
     "branches":[{"button":"x","move_id":5,"from":1,"to":4}]},
    {"id":5,"button":"x","motion":5103,"end":12,"air":{"from_air":true,"forward":0,"vertical":-2,"gravity":1},"next":6},
    {"id":6,"motion":5102,"end":8},
    {"id":7,"button":"x","motion":5103,"end":4,"hits":[{"frame":1,"duration":6,"template":5,"power":66,
     "projectile":{"hts":"player\\hit\\test_edge","origin":[0,60,5],"velocity":[0,0,25],"gravity":2,"radius":8}}]},
    {"id":8,"motion":5102,"end":10}],
  "hunter_arts":[{"id":191,"name":"Lift","cost":10,"move_id":8,"sp":{"template":1,"cost":30}}]}]}
```

- `moves[].air`：前速、垂速绝对值 ≤60，起跳垂速须为正，`gravity=0.01..10`。`from_air=true` 用于空中派生或原版下落时起手，不能用 `replace`。空中不能 `art_cancel`，动画先结束则返回原版下落，不强行接地面动作。狩技和战灰的入口须能在地面发动。
- `hits[].projectile`：主手单次命中，不能与 `sweep`、`secondary=true` 并用。`hts` 限 `player\hit\` 下首组单行资源；`origin`、`velocity` 为相对猎人朝向的三维向量，分量绝对值分别 ≤512、≤256，速度不能全零。`gravity=0..10`（默认 0），`0 < radius ≤ 100`。`frame` 须在动作内，`duration=1..600` 可延续到收招后。最多 16 个在途判定；按帧扫掠并在碰撞、到期、切区或更换风格时清理。不生成投射物模型。
- `hunter_arts[].sp`：`template=1..190` 是发动原版 SP 效果的模板，`cost` 至少为普通消耗。SP 配额按原版风格上限扣除已占的原版槽；模板或管理器不可用时不消耗。成功发动后走 GU 同区效果和原版 SP 通知，不发送私有狩技号。
- **可选联机回放**：在含 `moves` 的风格上加 `"sync":1`，版本范围 1..3。请在隔离房间使用相同风格包；变更招式编号或语义时协调版本。动作包保留低 20 位，另用 2 位版本、2 位序号和 8 位动作号，原版动作字段回落到待机。只有已通告风格、版本、区域、动作和动画均匹配时才在远端播放。连续重复包去重，远端不再次扣费、发射弹道或结算伤害。**这不是全状态同步**：不传资源、工房参数或存档；序号会回绕，不保证乱序或丢包恢复。已做本地包回放，未做多人实机验证。

**可选挥击补判（`moves[].hits[].sweep`）**：快速挥击时，在同一次接触内补上两帧之间的刃线，不额外发起攻击。以下为一条命中行，坐标仅作示意：

```json
{
  "frame":1, "duration":10, "template":5, "power":30,
  "sweep":{
    "hts":"player\\hit\\test_edge", "joint":8, "radius":10, "spine":[1,1],
    "rails":[[[-4,0,0],[-4,0,100]],[[0,0,0],[0,0,100]],[[4,0,0],[4,0,100]]],
    "near":{"direct":[0,0,10]}
  }
}
```

- `hts` 是作者自备的判定资源，首组须恰有 9 个非空行。路径以 `player\hit\` 开头，其余规则同 `motion_banks`。未提供 `sweep`、资源加载失败或首组不符，使用武器原判定。示例不附 HTS。
- `joint=0..254` 为骨骼号，`rails` 为其局部空间内 3 条线段，各含起止两个 `[x,y,z]`。`spine` 两个下标（0..2）分别选择插值主轴的起点和终点来自哪条线段。半径 `0 < radius ≤ 100`，坐标分量绝对值 ≤1024。
- 可选 `near` 以猎人模型局部偏移为近端锚点，三选一：`direct` 直连、`wide` 宽站姿、`offset` 偏侧落刃。同手同次接触且帧差在 `(0,3]` 才跨帧插值；停帧、切区、位移超过 100 或大幅翻转不跨帧连线。

示例 **Cross Grip**：大剑拔刀待机按 X+A 起手，第 15..28 帧按逻辑 X（此风格交换 X/A，实际按 A）接第二招；**Twin Arc**（1001）消耗 100，在第 12、32 帧分别提交 55、120 动作值。也可在起手第 20 帧起用满槽狩技取消。见[三端安装和操作](../sdk/runtime-mod/examples/README.md)。

验证：`make test-gu-content` 使用实际内嵌镜像和 Relink 解释器/JIT，不需要游戏或插件；旧 `test-gu-replay` 与 port 回放夹具已随内置 port 一并移除。

##### RM 通用控制器 V1

`update`、`hud`、`monster_hook` 可任选一项或组合，每个模组只能在初始化期间登记一次。无内容批次时，初始化成功即激活；有批次时，全部通过才激活。它不替代 `styles[].controller`、RMS1 的武器输入路由或怪物 V2 的控制输出。普通 JSON 不能指定函数地址或别的模组作为接收方。

```lua
local elapsed = 0
assert(rm.register_controller_v1(
  function(dt) elapsed = elapsed + dt end,
  function(w, h, menu_open)
    if not menu_open then
      rm.hud_text(16, h - 36, 18, 0xffffffff, string.format("%.1f s", elapsed))
    end
  end, nil))
```

- `update(dt)` 在宿主每帧的 `host.frame` 之前运行，`dt` 单位为秒，不依赖 HUD 是否显示。`hud(width,height,menu_open)` 在无输入的前景绘制期运行，不是 GU 的动作帧。回调不得阻塞或重入。Lua/WASM 出错计入现有模组错误预算，Native 仍是受信任的本机代码。
- Lua HUD 仅在此绘制回调内可用：`rm.hud_rect(x,y,x2,y2,color,rounding?)`、`hud_circle(x,y,r,color)`、`hud_triangle(x,y,x2,y2,x3,y3,color)`、`hud_image(tex,x,y,x2,y2,u,v,u2,v2,color)`、`hud_text(x,y,px,color,text)` 和 `hud_measure(px,text)`（返回宽、高），均以 `rm.` 为前缀。使用像素坐标、0..1 UV、`0xRRGGBBAA` 颜色，文本 1..400 字节。与 RMS1 的颜色顺序不同。
- Native 用 `rm_native_lookup` 查找独立导出，按 [`RmControllerV1`](../runtime/mod_native_content.h) 填 `size=sizeof spec, version=1, user, update, hud, monster`，未用函数填 `NULL`。回调前两个参数为自己的 `api,user`；绘制使用借用的 [`RmHudFrame`](../runtime/mod_native.h)。`RmHostApi` v13/v17 表布局不变。
- WASM 通过 [`rmod_wasm.h`](../sdk/runtime-mod/wasm/rmod_wasm.h) 注册，按位或选择导出：`1` → `void rmod_update_v1(float)`，`2` → `void rmod_hud_v1(float,float,int)`，`4` → `int rmod_monster_hook_v1(RmMonsterHookV1 *)`。仅开位 4 时需要一个常驻、4 字节对齐的 64 字节交换区，否则传 0。使用 `rm_hud_*` 绘制。Native/WASM 登记成功返回 0，失败 -1；Lua 成功返回 `true`，失败 `nil, err`。旧宿主请探测 Lua/Native 入口；导入新函数的 WASM 需要新宿主。
- 仅本模组的 `monster_hook` 内可调用[怪物操作 V1](RUNTIME-MODS-MONSTERS.md#回调内怪物操作-v1)。操作结构为独立的 128 字节，不要与事件交换区混用。每次回调最多 64 次操作；写入仅限当前实例的 `DRIVE`，不是 `update`、HUD 或 V2 回调。
- [三端事件字段及返回值](RUNTIME-MODS-MONSTERS.md#rm-事件与决策)；[Native/WASM 同源示例](../tests/controller_mod.c)。

##### 外部武器风格模块 RMS1

| 在模组初始化时调用一次 | 入口 | 入队成功 / 失败 |
| --- | --- | --- |
| Lua | `rm.register_style_module_v1(json, image)`，两个字符串，后者为二进制 | `true` / `nil, err` |
| Native | 按 [`RmNativeRegisterStyleModuleV1`](../runtime/mod_native_content.h) 解析 `rm_native_register_style_module_v1(api, json, len, image, bytes)` | `0` / `-1` |
| WASM | `rm` 导入 [`rm_register_style_module_v1(ptr, len, addr, bytes)`](../sdk/runtime-mod/wasm/rmod_wasm.h)，地址和长度均为 i32 | `0` / `-1` |

- 与普通内容和怪物回调共用每模组启动队列，RMS1 限一批，宿主复制两段字节。普通 `register_content` 不加载代码。失败的初始化不交付；最终注册结果仍查 `[rm] register_content <id>`。不支持热卸载。
- UTF-8 清单不含 NUL，作为单个启动批次不超过 1 MiB（GU 适配器 scratch 上限）。五个必填字段：`id`（全局唯一 10..65535）、`weapon`（GU 类别 0..14，排除 5）、`name`（1..128 字节）、`details`（最多 4096 字节）、`art_slots`（0..3）。ID 和类别必须与模块一致。可同类别多风格，不得复用已有风格 ID。
- [模块 ABI 和构建示例](../sdk/runtime-mod/README.md#外部武器风格模块-rms1)：可信 ARMv7-A 小端 softfp 代码，不是宿主 DLL 或 WASM。每个镜像连同 BSS 最大 1 MiB，最多 64 个已注册模块，已映射镜像合计最多 8 MiB（含映射后被拒的模块）。启动时检查内部重定位、ARM 函数范围、清单和重复，再调用 `init(api, game_base)`。`attach` 只允许在 init 中申请，失败时不发布该模块的通道；`init` 应先核对游戏版本，不要自行修改游戏状态。
- `update(actor,input)` 是装备生效后的猎人输入，`RM_STYLE_PASS` 放行，0 消费；`request` 返回私有动作号（`slots` 掩码的位 0..31，对应组 16 的 0x8000..0x801f）、`RM_STYLE_NATIVE` 接受原生槽或 `RM_STYLE_PASS` 不接管。`exit` 清理状态；`RM_STYLE_RETIRED` 时禁止解引用角色。`guard`、`remote` 可选，后者是远端动作表现，不同步完整战斗状态。
- 每个模块还可独立设置 `frame(dt)` 和 `draw(width,height)`，按注册顺序执行。前者每次游戏更新执行，单位秒，不依赖 HUD 开关；后者在前景绘制时执行。两者不按装备过滤，由模组使用 `selected` 或自己的状态控制。`rect` 和 `label` 仅绘制期有效，像素坐标，颜色为 `0xAABBGGRR`，文本为 1..120 字节 UTF-8。所有回调在游戏线程同步执行，不能阻塞；模块错误可能导致客户端崩溃。
- **状态**：RMS1 已由三端无头测试与 `test-gu-content` 覆盖（离线/回放）；[Windows 隔离任务](evidence/style-routing.md)验证了同武器双模块分发、私有动作库绑定与原生拔刀输入。菜单、自定义动画播放、Android 和联机待验。不支持热卸载（见 `RUNTIME-MODS-STATUS.md` 的“外部武器风格模块（RMS1）”与 `P2-HELP-WANTED.md` §2）。

###### RMS1 私有动作库

清单可选字段 `motion_banks` 声明 1..8 条不重复的 LMT 资源名。每条以 `player\mot\` 开头，全长最多 63 个 ASCII 字节，不带扩展名，路径各段只含字母、数字、`_`、`-`。JSON 中的反斜杠要转义。各模组应使用独立路径，例如 `"motion_banks":["player\\mot\\probe_a_0"]`。省略该字段保留旧行为，空数组、`null` 和无效路径会使注册失败。

仅声明该字段的模块可以读取 `RmStyleApiV1` 原五个函数之后的 `motion(actor, id, bank, slot)`。旧宿主会拒绝未知清单字段，未声明的模块**不能探读**旧宿主的表尾。`RmStyleModuleV1` 仍为 44 字节。

在游戏线程、当前风格生效且模型就绪后调用，传实际猎人、风格 ID、从零开始的清单索引和 0..127 的片段号。宿主复用已绑定的资源或占用空闲物理库 8..15，校验绑定结果，女性模型存在对应变体时优先选用。成功返回此角色的 GU 动作编号，失败返回 `UINT32_MAX`。资源缺失、库满或角色不匹配时应放行原动作。不要跨角色缓存编号。这个接口只绑定并解析片段，不能替代动作请求、播放或联机同步。

##### 按猎人风格共享函数 Hook

| 后端 | 查询当前自定义风格 | 为已登记的函数 Hook 设置筛选 |
| --- | --- | --- |
| Native 可选独立导出 | `rm_native_style_query_v1(api, actor)` | `rm_native_style_filter_v1(api, handle, id, arg)` |
| WASM 导入模块 `rm` | `rm_style_query_v1(actor)` | `rm_style_filter_v1(handle, id, arg)` |
| Lua | `rm.style_query(actor)` | `rm.style_filter(handle, id, arg)` |

- `actor` 是当前受控任务猎人的 guest 地址。查询沿用 GU 控制器的选择逻辑，返回生效的自定义风格 ID。原版、无效地址、未就绪、非游戏线程或查询重入时返回 0。Lua 参数类型或范围错误返回 `nil, err`。
- 在初始化期为本模组的 `BEFORE`、`AROUND` 或 `AFTER` 句柄绑定一次。`id` 为 10..65535，`arg` 为入口寄存器编号 0..3，必须直接持有猎人地址。`REPLACE`、指令 Hook、事件和其他模组的句柄不适用。筛选不注册或保留 ID。内容批次尚未全部成功的模组不会收到筛选回调。
- Native 和 WASM 成功返回 0，失败返回 -1。Lua 成功返回 `true`，失败返回 `nil, err`。失败会保留原句柄状态，必须检查返回值并中止初始化或移除该 Hook。旧宿主缺少接口时不要静默退回全局写入。
- 同一次调用按入参确定分发，每个指定的寄存器最多查询一次。`BEFORE` 修改参数后，`AROUND` 和 `AFTER` 仍沿用入口选择。匹配的回调照常按优先级运行，未筛选回调和原函数调用链保留。查询期间新建的 Hook 从下一次调用生效。
- 需要模组主动接入。对只有装备指针的函数不能把它当成猎人地址。直接写虚表、同路径替换资源、同 ID 或同风格内的重复写入仍由模组协调。参见 [SDK 示例](../sdk/runtime-mod/README.md#外部武器风格模块-rms1)。

#### 5.4 生命周期/其它

- `mhgu.define(kind, id, def)`：通用入口；`recipe/item/equipment/effect/trait/monster/quest/map/locale/asset/command`
  默认作为**校验过的元数据注册项**保存（`mhgu.get/entries`）；原生行见 §5.3.8。`command` 的 `buttons/handler`
  供以后接入统一命令层；目前风格动画/动作请用 `style.commands` 或自己的 `rm.hook`。
- `mhgu.finalize()`：校验 → 应用 → `on_ready` → 冻结；返回 `mhgu`；之后 `mhgu.define/weapon/style` 报错。
- `mhgu.equip(id[, opts])` / `mhgu.unequip([id])` / `mhgu.equipped()`；`mhgu.get/entries/weapon_entry/style_entry`；
  **同模组武器切换**：`mhgu.equip` 先释放本模组其他已注册武器仍持有的 piece id/level/look 托管补丁，再应用新武器（修复 A→B 切换
  `patch conflict ... first writer kept`）；无头 `test_mhgu_weapon_switch`（0x7f56→0x7f57→0x7f56）、实机 run159 页面按钮切换验证。
- **自定义风格列表/获取目录页面**（`examples/p2-panel`）：`rm.ui_page` 全页列出 `rm.content_list("style_id"/"weapon_piece"/"recipe")` 与
  `rm.instance_list("weapon_piece")`，按钮 `mhgu.equip`/`mhgu.give`；run159 实机（F12 截图含 overlay + `mouseat` 点击）：
  0x7f63 → 0x7f62（style 恢复）→ 0x7f63（style 激活）→ 实例 #3。**这是 RM 自定义覆盖层页面，不是原生游戏风格/商店/菜单**。
  `mhgu.description(id)`、`mhgu.manual(id)`、`mhgu.set_locale("en"|"zh"|...)`、`mhgu.text(v)`。
- 直接低层 `content.register_weapon` 仍可用；`mhgu` 是声明式简化层。

### 6. 最小完整示例（`sdk/runtime-mod/examples/regdemo`）

```lua
local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()
mhgu.style("regdemo:valor_ls", {
    name = "勇气测试风格", base = "valor", kinds = { "ls" }, art_slots = 3,
    gauge = { x = 900, y = 96, w = 150, h = 10, segments = 3, color = 0xFFD070FF, bg = 0x223344FF,
              get = function() return gauge, 30, 3 end },
    commands = { { id = "x", buttons = { "Pad X" }, handler = function(ctx) rm.log("info", "Pad X") end } },
    on_frame = function() gauge = (gauge + 1) % 31 end,
})
mhgu.weapon("regdemo:rune_ls", {
    name = { zh = "注册测试太刀", en = "Registry Test Long Sword" },
    class = "ls", base_id = 0x67, data_id = 0x7f31,
    stats = { attack = 777, defense = 88, affinity = 25, slots = 2, kire_type = 135, kire_level = 10 },
    icon = "icon", style = "regdemo:valor_ls",
    obtain = { box = true, shop = { price = 58000 }, forge = { materials = { { item = 100, qty = 3 } } } },
})
mhgu.setting("regdemo:show_gauge", { type = "bool", page = "mods", label = "Show registry gauge", default = true })
mhgu.finalize()
```

完整可运行示例见 `sdk/runtime-mod/examples/regdemo/`（含 `lib/`、`romfs/nativeNX/GUI/regdemo/icon.tex`、README）。

### 7. 实机与无头验证（2026-12-24）

- **无头**：`tests/test_runtime_mod.c::test_mhgu_registry` 写入 `registry-test`（合法声明 + 自动/显式 ID + 风格解析 +
  setting + audio manifest + 非法命名空间 pcall 检查）与 `registry-bad`（未知风格引用 → 失败）；断言 loaded=1/failed=1、失败原因含
  `style 'bad:nope' is not registered`、通知 `ok w=1 s=1 style=5 id=0x7f21 audio=1`、0 运行时错误；`test_mhgu_content_ids`
  （跨模组 ID 占用/释放/自动分配）；`test_mhgu_audio_pack`（重复 target 拒绝）。`make ci` **749 checks** 双后端、leak **669/0**。
- **原生风格字节**：run99 只读/写入 `record+0x4d9`：初始 `style=0`（Guild）写 3 → 读回 3
  （`docs/evidence/registry/run99-style-readback.txt`）。
- **完整注册表示例**（run105，精确使用 `examples/regdemo`；save 副本 + `MHGU_QUICKHUNT=101`）：
  - 装备前：`kind=14 id=0x67 style=0`；`equip ok=true`；
  - `mhgu: style regdemo:valor_ls activated ... (record=0x199b210c base style 0 -> 5)`；`on_frame` 读回 `style=5`；
  - `content: custom stats level rows at 876 count 3 for kind 14` + `cloned base weapon kind=14 -> mod id 0x7f31`；
  - 装备详情弹窗 + 右侧装备详情列表显示自定义 checker 图标、`注册测试太刀`、LV3、攻击 777、会心 25%、防御 +88、2 孔；
  - 约 50s 后 `mhgu.unequip`：`deactivated (base style 5 restored)`，3 帧后读回 `style=0 id=0x67`。
  - 证据：`docs/evidence/registry/run105-regdemo-exact.png`、`run105-log.txt`。
- **HUD gauge**：`mhgu: gauge HUD panel for regdemo:valor_ls handle=1` 已创建（`rm.ui_panel(..., {hud=true})`）；
  游戏 `shot` 只截游戏画面、不含 ImGui overlay，所以截图里看不到 gauge；HUD 面板本体由既有 `hud-panel` 示例验证。
  若需 overlay 截图，可用桌面级抓屏（X11 `import`/Wayland）另测。
- 原生风格字节**行为**（例如 Valor 的招式差异）尚未逐招实机验证；当前只验证了写入/读回/恢复和 UI/无崩溃。对需要
  独立招式的风格使用 §5.3.8 的 `custom=true`，不要混用 `apply`。

### 8. 已知限制与路线图

1. **自定义风格**：§5.3.8 的三种控制器均可定义地面/空中动作、弹道与独立狩技。`sync` 只提供匹配风格的动作回放，不生成动画资源。
2. **狩技 `arts`/`art_slots`** 已实际应用：`art_slots` 经 GU `art_capacity`（0x4778AC）覆写；`art_slots=0` 经 `art_ready`（0x4A26C8）禁用；非空数字 `arts` 列表经 `art_compatible`（0x477848）过滤允许的狩技 ID（无头 `test_mhgu_arts_list`）；原生风格列表及狩技过滤见 §5.3.8。
3. **武器 `description`** 仅元数据（原生说明 vtable+0xc0 覆盖未实现/未验证）；名称/数值/图标/已有模型已实机。
4. **交易/获取**：`obtain.box` 已接最小闭环——`mhgu` 写 `data/obtain.json` → `scripts/real/save_custom_weapon.py --manifest`
   改存档副本 → 读档即加载自定义武器/风格（run107/108，`docs/evidence/registry/run108-*`）；`obtain.shop/forge/upgrade/derive`
   与 `recipe` 默认仍为元数据，原生交易需显式启用 §5.3.8。
5. **图标**：详情/大预览/右侧列表/队伍/通用 `0x76ea38` 列表行已覆盖（run90/95/96/97/98/105）；**公会卡装备行**由 `0x7A41A0` AFTER hook 覆盖（run139/140，run141 回归）；装备箱/商店/工房/管理行的 Relink 私有槽已做 ARM 回放，仍需逐屏实测。
6. **多模组全局注册**：命名空间/类型注册项（`registry.lua`）仍是模组内；**数字 ID** 已由宿主 `RmClaim` 表
   （`rm.content_claim`/`rm.content_alloc`）跨模组占号/分配（weapon_piece 0x100..0xffff、icon_slot 128..65535（U29 起）、
   style_id 10..65535、model_id；以及 §5.3.1 的 weapon_type 16..65535；**U28a 后 catalog-only 8 类可到 `0xffffffff`**，`custom` 1..0xffffffff，guest 绑定类仍 u16/u8）。**全局装备/内容实例**已落地：`rm.instance_*`/`mhgu.give` + native `rm_native_instance_v1`，
   `obtain.box` 自动创建默认实例并写入 `obtain.json`。这与 Relink 角色扩展记录是两条路径。
7. **游戏语言表**：`locale` 表用于自有 UI/日志/手册；全局游戏文本表替换仍未提供（§5.3.8 仅地图 `names` 支持 9 语言）。
8. **内容表**：§5.3.8 之外默认只保留元数据；注册 `effect_presets/trait_presets` 还需要对应的模板实现。

### 9. 相关文档

- `docs/RUNTIME-MODS-API.md`（模组制作规范清单）
- `docs/RUNTIME-MODS-API.md`（M4 数值/名称/模型/存档）
- `docs/RUNTIME-MODS-API.md`（图标机制与覆盖）
- `docs/RUNTIME-MODS-NATIVE-ABI-POLICY.md`（native ABI 政策）
- `sdk/runtime-mod/examples/regdemo/`、`examples/p2-panel/`（可运行示例）

---

## 3. MHGUXX-Relink 模组制作规范（Runtime Mods）

面向 Runtime Mods（Lua / WASM / native）作者的统一规范；声明式注册见 [./RUNTIME-MODS-API.md](./RUNTIME-MODS-API.md)。
目标是让一个“自定义武器 + 风格”模组从几百行样板缩减为几十行声明，同时保证 ID、存档、资源、兼容和测试都可核对。

### 1. 目录与清单

```
<mod-id>/
  mod.ini                 # [mod] id, name, version, kind=lua|wasm|native, api=1, game=1.4.0, lua=main.lua
  main.lua                # 入口：声明注册项 → mhgu.finalize()
  lib/                    # 从 sdk/runtime-mod/lib/ 复制：content.lua, registry.lua, mhgu.lua（+ 需要的 model.lua）
  assets/                 # 自有 UI 贴图（PNG 等，rm.asset_read / rm.ui_texture）
  romfs/nativeNX/...      # romfs overlay：图标 TEX、模型/ARC 等（GUI/<namespace>/icon.tex）
```

- `mod.ini` 的 `id` 必须等于目录名，也是命名空间；`version` 用 semver；依赖/建议/冲突写 `[dependencies]` / `[optional_dependencies]` / `[recommends]` / `[suggests]` / `[conflicts]` / `[soft_conflicts]`，别名写 `[mod] provides = ...`（2026-12-30 分级语义见 §1 入门/证据；`rmod_check.py`/`rmod_list.py` 已同步支持新段/provides/别名/环/分级 advisory：`test_rmod_check` 34、`test_rmod_list` 18；`rmod_check` 对硬错误报 error、对 recommends/suggests/soft_conflicts 及缺 sibling 的 required 报 warning；`rmod_list --check` 仅在硬 problem 时退出 1，advisory 计入 `warnings`）。
- 不要内置/打包 Eden Browser、Anime Toon 等外部模组；需要时由作者单独安装（外部 Runtime Mod / Forge），宿主只保留兼容能力。
- 不修改真实存档；实机验证一律用副本（`.work/p5-real/save` 等）并设置 `MHGU_SAVE_DIR`。

### 2. 命名与 ID

| 项 | 规范 |
| --- | --- |
| 注册项 ID | `<mod-id>:<path>`，小写，`path` 仅 `[a-z0-9_./-]`，≤96 字节；发布后不改 |
| 自定义武器行 `data_id` | `0x100..0xffff`，≠ `base_id`；显式值经宿主 `content_claim("weapon_piece", id)` 全局占号；省略时 `content_alloc("weapon_piece", 0x7f00, 0xfffe)` 跨模组分配（`0xffff` 仅显式）；卸载自动释放；`0..255` 为 GU 原生行 |
| 自定义风格 | 命名空间字符串；原生 `base` 仅 0–5（guild/striker/alchemy/aerial/adept/valor）；自定义风格数字 ID 10–65535 可占号并写元数据，原生风格引擎见 §5.3.8 |
| 图标 | 64×64 GU TEX；`GUI\<namespace>\<name>`；放 `romfs/nativeNX/GUI/<namespace>/<name>.tex`；路径独立；`icon` 自动占 `icon_slot` 128–255（U29 宿主 128–65535，或显式 `icon_slot`），跨模组冲突/耗尽 fail-fast |
| 模型/ARC | 已有模型用 `model_id`（0–65535）；新模型/ARC 走 `romfs/nativeNX` overlay，命名带自己 namespace |
| 狩技/动作/怪物/任务/道具/装备实例等 | 保留给 native/Forge 注册表；Lua 层只声明元数据，不伪造已生效编号 |

### 3. 注册流程（作者视角）

1. 顶部加载：`local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()`（内部加载 `content.lua`、`registry.lua`）。
2. **只声明**：`mhgu.style(...)`、`mhgu.weapon(...)`、`mhgu.setting(...)`、`mhgu.hud(...)`（可任意顺序；跨引用在 finalize 校验）。
3. `mhgu.finalize()`：一次性校验/分配/应用/装钩子/冻结；任何错误都会作为模组加载失败报出（见 §5）。
4. 之后才可 `mhgu.equip/unequip/equipped/get/entries`，或在 `game.update`/UI/命令回调中操作。
5. 卸载/换装：托管 patch 自动还原；`style` 原生字节在卸下/换武器/切记录时恢复；HUD/钩子随模组移除。

### 3.1 资源包/音频包（无运行时代码的 overlay）

- 语音/音频/贴图/模型 ARC 覆盖类模组通常**不需要 `mod.ini`/Lua**：把 `romfs/nativeNX/...` 放 `mods/<Name>/` 下即可（例如语音包
  `mods/<Name>/romfs/nativeNX/arc/player/com/f/vo/15.arc`）；与 Runtime Mods 代码模组分开管理，不往包里塞外部工具或游戏原始文件。
- 需要声明/校验槽位与目标时用 `mhgu.audio(id, def)`：`target_arc`、`mod_folder`、`slots`（`id/file/target/gain_factor/
  reverb_tail_ms`）、`preserve/preserve_patterns`、`audio_spec`；校验规则见 `docs/RUNTIME-MODS-API.md` §5.3.2。
- 离线工具：`mhgu.audio` 已写 `data/audio.json`；`python3 tools/audio_pack.py --manifest <data/audio.json> [--wav-dir wav/]
  (--arc 15.arc | --source-arc src15.arc --mca-dir mca/ | --source-arc src15.arc --wav-dir wav/ --encode-wav) [--out-dir out/]`
  校验槽位 WAV（48k/mono/16-bit/峰值≤-1 dBFS）、校验/构建 overlay ARC（`--source-arc` 替换目标条目、preserve 不变；`--encode-wav`
  用内置 DSP ADPCM `tools/mhgu_adpcm.py` 把 WAV 编成 MCA，`--mca-dir` 用外部编码器预编码的 `<slot>.mca`），打成确定性
  `<mod_folder>-AudioPack.zip` + `_build_info/build_report.json`（`make test-audio-pack` 57 checks，含 MCA/DSP 混音与 Opus 编解码；
  听感/游戏内播放待实机，见 §5.3.2）。
- 构建参考 `MHGU_Voice_Tools`：槽位表 → manifest（源 ARC SHA256/audio_spec/峰值上限/gain_factor/soft_tanh/混响尾）→ 构建前断言
  （preserve 非空且与 slots 互斥、target 唯一且存在、条目数一致、WAV 格式/峰值/时长）→ 编码/回包 → 回解校验 → 确定性 zip +
  `build_report`。换槽位同步槽位声明/preserve/entry_count，并先 `--validate-only`。
- 合规：不携带游戏原始 ARC/作者录音；第三方工具/编码器保留许可与 `SOURCES_AND_LICENSES`；工具链只作参考，不打包进启动器/发行包。

### 4. 常用注册项清单（“直接封装好”）

- **风格 `style`**：`name/description/manual`、`base` 原生基础风格、`apply`、`kinds/weapons`、`art_slots/arts`、`gauge`（HUD 分段条）、
  `commands`（按键组合→回调）、`on_frame/on_hit/on_equip/on_unequip`、`rules/notes`。
- **武器 `weapon`**：`name/description/locale`、`kind/class`、`base_id`、`data_id`、`stats/levels`、`icon`、`model_id/patches`、
  `style`、`obtain`（box/shop/forge/upgrade/derive 元数据）、`hooks`、`rarity/price/sort_id/element/...`。
- **设置 `setting`**：`bool/int/float/text/choice/action`，自动注册 F1 行并持久化到 `runtime_mods/<id>/config.ini`。
- **HUD `hud`**：`draw(ctx)` + `x,y,w,h`；与 `style.gauge` 二选一或并存。
- **交易/获取目录**：`weapon.obtain={box,shop={price,rank,stock},forge={materials,price},upgrade,derive}` 与 `mhgu.recipe{kind,target,item,price,materials,content_id}` 均已结构校验并写入 `weapon_piece`/`recipe` 元数据（见 REGISTRY §5.3.5）；显式原生交易见 §5.3.8。
- **装备/内容实例**：`mhgu.give(weapon_id,{level,meta})` / `rm.instance_*` 创建/查询/更新/删除全局实例（属主校验、跨模组可读、卸载释放；实例不直接写存档）。
- **内容目录 ID**：`item/equipment/effect/trait/monster/quest/map/recipe` 可显式 `content_id=0x100..0xffffffff`（U28a；>0xffff 必须显式）或自动分配（旧 `0x7000..0xffff`，按 kind），并写 `content_meta`（见 REGISTRY §5.3.4）；这些 `content_id` 是 catalog-only，不等于 guest 表 ID。
- **跨模组内容元数据**：`rm.content_meta(kind,id,json)`/`rm.content_meta_get`/`rm.content_list`；`mhgu` 自动为武器写 `weapon_piece`
  元数据，供其他模组/原生/交易 UI 解析（见 REGISTRY §5.3.3）。
- **元数据保留项**：`recipe/item/equipment/effect/trait/monster/quest/map/locale/asset/command`；当前 `mhgu.get/entries`
  可查、可校验引用，原生登记需显式启用（§5.3.8）。
- **依赖分级/别名/启动诊断（2026-12-30）**：`[dependencies]`/`[optional_dependencies]`/`[conflicts]` 保持；新增 `[recommends]`/`[suggests]`/`[soft_conflicts]` 与 `[mod] provides` 别名、环诊断与启动/F1 汇总；未实施方向见 `evidence/2026-12-30-loader-deps-diagnostics.md` §4。**V18 B1.1 更新**：生命周期阶段/就绪已落地（§11）；环境/入口（U30）、联机握手（U31）、离线生成/热重载仍未实施（§11.7）。
- **低层 API**：`content.register_weapon`、`model.lua`、`rm.hook`、`rm.patch_add`、`rm.ui_*`、`rm.setting_*`、`rm.guest_*` 仍可用；
  需要超出注册层的能力时可混用，但请保持托管 patch/钩子与清理。

### 5. 错误处理与校验

- 声明期（`define`）：非法命名空间、重复 ID、缺必填字段、未知字段 → 立即抛错并指出 ID/字段。
- `finalize`：聚合所有错误（如多个非法 stats/未知风格引用），一次性报告；不会应用一半再继续。
- 运行时回调（`on_frame/on_hit/commands/gauge.get`）用 `pcall` 隔离并 `rm.log("error", "mhgu: ...")`；不因单个回调错误杀进程。
- 模组加载失败：宿主回滚该模组的钩子/面板/patch；日志/管理页显示最近错误。
- 不要用 `error()` 做正常分支；不要吞掉异常；不要依赖未声明的全局变量（LuaJIT/Lua54 双后端）。

### 6. 资源、图标与模型

- 图标：64×64 TEX（BC1 可用；`NullWhite` 模板/自生成）；`icon = "icon"` 自动映射 `GUI\<namespace>\icon` 并安装详情弹窗/大预览/
  右侧列表/队伍/通用列表图标钩子（`content.lua` 的 `icon_install`）。不占用 128–255（U29 起 128–65535）私有槽数字。
- 模型：已有模型用 `model_id`；新 ARC/模型用 overlay，至少核对 `swo<id>/ken<id>/saya<id>` 命名与 `model` 字段（M4 记录）。
- 自定义 UI 贴图：`assets/*.png` 用 `rm.ui_texture`；不放到 `romfs/nativeNX`（避免与游戏资源混淆）。
- 资源缺失/非法：声明期检查字段/形状；实际 TEX/归档加载失败在运行时记录错误并保持原版图标/模型（不崩溃）。

#### 6.1 自定义 UI 字体（2026-12-27，run187）

宿主 UI 字体已内置（程序旁/Android assets/OHOS rawfile）：`JetBrainsMapleMono-Regular.ttf`（主字体：拉丁、中文/日文、西里尔、Nerd 图标、符号）、`mhguxx-relink-cjk.otf`（韩文/翻译/符号回退）、`NotoEmoji-Regular.ttf`（单色 emoji；ImGui/stb_truetype 不支持彩色 emoji）。模组可把自己的字体用于 **Runtime Mods 自绘 UI**（`rm.ui_panel` / `rm.ui_page` / HUD 里的 `rm.ui_*`；宿主 F1 设置行仍用宿主字体）：

- **Lua**：
  - `rm.ui_font(source[, size_px]) -> handle | nil, err`：`source` 为内置字体 `@jetbrains` / `@cjk` / `@emoji`，或模组目录下字体路径（通常放 `assets/`，如 `"assets/fonts/my.ttf"`；相对模组目录、TTF/OTF、≤64 MiB）；`size_px` 6..128，省略/0 = 宿主 UI 字号（Forge `font_size`，默认 12）。返回本模组拥有的句柄 1..16。
  - `rm.ui_font_raw(bytes[, size_px]) -> handle | nil, err`：从内存字节加载字体（如内嵌/`rm.asset_read` 读出的字体）。
  - `rm.ui_font_use(handle)`：本模组后续 `rm.ui_*` / HUD 绘制使用该字体；`0` 恢复宿主默认；未知/他人的句柄报错。字体应在 `rmod_init`/顶层或 `host.frame` 回调加载，**不要在面板/HUD 的 draw 回调里加载**（ImGui 正在建帧；会报 `load fonts in rmod_init or host.frame...`）。
  - 回退：自定义字体自身字形优先 → 内置 CJK 字体 → 内置单色 emoji → ImGui 默认拉丁字体；因此自定义字体缺中文/韩文/emoji 时通常不会变问号（四者都缺才缺）。句柄/字体进程内常驻、最多 16 个；模组关闭或重启后重新加载；`runtime_mods_shutdown` 清空归属。
- **native**：可选导出 `rm_native_ui_font_v1`（`RmNativeUiFontV1`，`dlsym`/`GetProcAddress` 或 `rm_native_lookup(api, "rm_native_ui_font_v1")` 解析）：
  - `load_asset(api, path, size_px, &handle)`（模组目录相对路径，通常 `assets/...`）、`load_builtin(api, "jetbrains"|"cjk"|"emoji", size_px, &handle)`、`load_memory(api, data, len, size_px, &handle)`；成功返回 0 并写 1..16；
  - `use(api, handle)`：0 恢复宿主默认；成功 0/失败 -1（`api->last_error(api)` 取原因）。
- **WASM**：`rm_ui_font(path, len, size)`、`rm_ui_font_builtin(name, len, size)`、`rm_ui_font_memory(ptr, len, size)` 返回句柄（0 = 失败）；`rm_ui_font_use(handle)` 返回 0/-1；声明见 `sdk/runtime-mod/wasm/rmod_wasm.h`。
- 示例：`sdk/runtime-mod/examples/ui-font/`（加载 `@jetbrains` 22px / 14px + `@emoji` 26px，面板内切换并绘制中文/日文/韩文/俄文/emoji）。无头：`test_ui_font_api`（fake ops 验证 `ui_font`/`ui_font_raw`/`ui_font_use`、归属与面板字体绑定、native 导出）+ `wasm_p4_mod` 字体 import 探针。实机：run187 截图见 `evidence/p2/run187-mod-ui-font.png`。
- 边界：ImGui 保持 16 位 `ImWchar`（Forge 插件 ABI 的 `ImFont`/`ImFontConfig` 布局依赖它）；`ImTextCharFromUtf8` 将 U+1F000..U+1FAFF 映射到 BMP PUA U+E000..U+EAFF，内置 `NotoEmoji-Regular.ttf` 提供对应 PUA 字形（`tools/remap_emoji_font.py`），因此 emoji 在宿主/RM/Forge 文本里都能显示且不破坏 Forge ABI；颜色 emoji（CBDT/CBLC）不支持；字体只支持 stb_truetype 能读的 TTF/CFF；Forge 插件继续用其 ImGui 字体 API（`AddFontFromFileTTF`/`AddFontFromMemoryTTF`）且 16 位 `ImWchar` ABI 不变（静态 GlyphRanges 数组保持兼容）；单个补充平面 emoji 可显示，ZWJ 组合序列按独立字形呈现（ImGui 不做字形整形）。

#### 6.2 WASM 透明前景 HUD

需要按屏幕像素绘制图标、冷却进度或文字时，使用 `rm_hud_add(RM_STR("draw"))`。回调与 native 的 `rm_native_hud_add` 共用前景绘制层。HUD 没有窗口背景，不接收输入，也不能获取焦点。需要按钮或编辑控件时仍可另建普通面板。

```c
#include "rmod_wasm.h"

RM_EXPORT("draw") void draw(float width, float height, int menu_open) {
    if (menu_open) return;
    float w, h;
    if (rm_hud_measure(20, RM_STR("就绪"), &w, &h)) return;
    float x = (width - w) * 0.5f, y = height - h - 36;
    rm_hud_rect(x - 8, y - 4, x + w + 8, y + h + 4, 0x202020b0, 4);
    rm_hud_text(x, y, 20, 0xffffffff, RM_STR("就绪"));
}

RM_EXPORT("rmod_init") int rmod_init(void) {
    return rm_hud_add(RM_STR("draw")) > 0 ? 0 : 1;
}
```

- 回调签名为 `(f32, f32, i32) -> void`，参数依次为显示宽度、高度与宿主菜单状态。注册成功返回正整数句柄，可用 `rm_ui_panel_remove(handle)` 移除。找不到导出函数、签名不符或面板已满时返回 `-1`。
- `rm_hud_image`、`rm_hud_rect` 取两个对角点。图像使用本模组的 `rm_ui_texture_file` 或 `rm_ui_texture_raw` 句柄，UV 在 0 到 1 之间，可裁切图集。`rm_hud_circle`、`rm_hud_triangle` 和矩形均为填充图形。屏幕原点在左上，颜色为 `0xRRGGBBAA`。
- `rm_hud_measure` 和 `rm_hud_text` 使用同一字体，字号大于 0 且不超过 512 像素。文字长度为 1 到 400 个 UTF-8 字节，不含 NUL。两项测量结果写入模组内存中的两个 `float`。
- 以上六个绘制与测量函数仅在 HUD 回调内可用。提交返回 0，参数无效或当前绘制操作不可用时返回 `-1`。宿主绘制指针始终留在宿主侧。使用这些新导入的模组需要支持它们的启动器版本。完整签名见 [WASM 头文件](../sdk/runtime-mod/wasm/rmod_wasm.h)。

### 7. 兼容、安全与边界

- 不修改 `RmHostApi` v17 / `RmHookFn` / `RmUiOps`；新能力走独立导出或 Lua 内部（见 native ABI 政策）。
- 不覆盖原生受保护表/行；不全局替换共享结算函数；使用托管钩子/补丁并尊重冲突诊断（`record_conflict`）。
- 联机：§5.3.8 的自定义动作与独立狩技默认离线；`sync` 可选远端动作回放；风格列表和装备实例也不保证跨客户端同步。
- 外部模组不打包；原版行为在无注册/无匹配时必须保持（含空清单、缺模组、卸载后回退）。
- 存档安全：优先运行时 overlay/托管 patch；需要写存档时只用副本、先备份、验证读档与重启。

### 8. 测试与证据

- 静态：`python3 sdk/runtime-mod/rmod_check.py <mod-dir>`（清单/字段/资产/入口；`make test-rmod-sdk` 覆盖 examples）。
- 无头：`tests/test_runtime_mod.c` 的 `registry-test`（合法注册/自动 ID/风格解析/setting/非法 ID）与 `registry-bad`（未知风格引用
  必须失败）；`make ci` 双后端（当前 2191 checks；见 STATUS 顶部快照）。
- 实机：`MHGU_SAVE_DIR=<副本> MHGU_RUNTIME_MODS_DIR=<mods> MHGU_CONTROL=<ctl> MHGU_WINDOW=1280x720 MHGU_QUICKHUNT=101
  MHGU_FPS=1 MHGU_NO_PREWARM=1 ./mhguxx-relink`；装备详情菜单 `PLUS 6 → RIGHT 6 → DOWN 6 → A 6`；`shot <name>` 保存在 `build/shots/`。
  验证点：日志 `mhgu: finalized...`、`style ... activated/deactivated`、`cloned base weapon`、`custom stats level rows`、读回 `style=5/0`、
  截图自定义图标/名称/数值/列表；`docs/evidence/registry/` 有 run99/105 证据。
- 提交前：`make ci`（LuaJIT + Lua54）、`make leak-runtime-mod`、`rmod_check`、`server go test ./...`（如改服务端）；更新文档与状态。

### 9. 风格/武器注册的当前边界（务必如实）

> 状态用词见文首“状态口径”；当前状态与计数以 [`RUNTIME-MODS-STATUS.md`](RUNTIME-MODS-STATUS.md) 顶部快照为准。本节只汇总边界，不替代 STATUS。

- **已实机**：武器名称/数值（含 kind7 多级）/已有模型/存档获取（run107/108）/可见图标（详情+大预览+右侧列表+队伍+通用 `0x76ea38` 行+公会卡；run90–98/105/107/108/139/140/141/182）；原生风格字节写入/读回/恢复（run99/105）；`on_damage`/`on_settle` 真实怪物结算与猎人挥砍改伤（run122/130/137/153）；`commands`（run148）；`obtain.box` 读档闭环（run107/108）；模组字体（run187）、shader（run190/194/195；可见改色见 run195）、虚拟按键/原始触摸流（run201）、代理模型/道具重放/LDN 单人冒烟（run191–193）见各节证据（各节同时列明未验证子项，如玩家 body 代理未单独辨认、双实例 LDN 未测）。
- **仅离线验证（仅无头/回放/嵌入式 GU 或工具链证据；多数即“待实机”）**：§5.3.8 的三端注册、旧 SDK 内容混用、独立武器类别、护石/预设、自定义动作/独立狩技/工房质变与战灰/交易/原生风格狩技菜单/装备图标槽/内容表、空中动作、远程弹道、SP、联机包回放；`art_capacity`/`art_ready`/`art_compatible` 钩子（无头）；`rm.instance_*`/`rm_native_instance_v1` 全局实例表（无头；`obtain.box` 实例联动另有 run107/108 读档闭环）；目录字段校验/导出；§5.3.2 音频 MCA/DSP 混音与 Opus 编解码（`test-audio-pack` 57 checks）。
- **待实机（已实现但缺逐项/逐屏或实际操作验收）**：原生菜单逐屏与操作（狩技/换装、工房/强化、商店、装备箱/管理行、图标恢复）、战灰操作、贴身挥击、狩技条与自定义动作/狩技的实际怪物扣血、交易与图标逐屏显示/恢复、存档 V2/V3 往返、真实任务/场景、15.arc 语音与新编码 Opus 游戏内播放（run171/172 仅验证已有游戏格式 BGM 覆盖）、`base` 招式行为、gauge 截图、多人实测与不同版本旧插件组合、资源加载；Windows/Android/OHOS 由项目方或贡献者验收。
- **未实现 / 明确边界**：自定义武器模型网格与对 VB/IB 内容的实质修改/上传（dirty/GPU 同步；`rm.nvn_draw` 仅读取+安全同字节写回，run62/63）；面向新几何的通用自定义 GLSL pipeline（现有 `rm_native_scene_submit_v1` 固定 scene shader 或 NVN route hook 为替代）；武器原生说明覆盖（vtable+0xc0）；Prowler/猫装备、风格与成长；全局游戏语言表替换；Forge 共享状态写入适配器；默认（非 `native=true`）注册路径的原生菜单注入；旧 `call_point`/`guest_call` 仍仅 ≤8 个 u32（raw 全帧用 `rm.guest_call_raw`/`rm.call_point_raw`/`rm_native_guest_call_raw_v1`，§M5-12）；Opus 仅游戏自有容器格式（raw Ogg 不接受）。

---

## 4. 武器基础/等级数据表与自定义数值（M4-1）— 参考模组数据 + 本机实机验证

参考：`super-wzk/mhgu-mods`（`plugins/mhgu-sdk-runtime/src/equipment/tables.rs`、`crates/mhgu-sdk/src/weapon/native.rs`、
`docs/design/weapon-equipment-ids.md`），以及 Akumi-xu / Wilds Gunlance 等外部模组源码。本文记录在本机真实游戏
（MHGU 1.4.0，真实 save 副本）实测确认的布局与 `content.weapon_stats` / `register_weapon{stats=...}` 实现。

### 表位置与索引

- 装备管理器 = `content.manager()`（GOT → manager；本机实机 `0x19ad2350`，主代码 `main+0x1856B18` 也指它）。
- 管理器 `+4*slot` 是表对象；表对象 `+100` = 行数，`+108` = 行数组指针（行前 8 字节有 header：stride、count）。
- 武器类按 **class**（记录 `+0x4d4`；0..14，跳过未使用的 class 5）取紧凑槽 `s = class > 4 ? class-1 : class`：
  - base 表槽 `20 + s`，level 表槽 `34 + s`，消息表槽 `48 + s`。
  - 猎人的 piece kind（`piece+4` 低 5 位）= class + 7；本机 Long Sword 为 class 7 / kind 14 → s=6 → 槽 26（base）与 40（level）。
- 本机实测：slot 26 表对象 `0x19add350`，count 127，rows `0x197bb3a8`；slot 40 表对象 `0x19916580`，
  count 876，rows `0x195f9098`，stride 20。
- **base 行** 40 字节；`entry = rows + id*40`（实测 `0x197bb3a8 + 0x67*40 = 0x197bc3c0` = `lookup(14,0x67)`）。
- **level 行**是对象（`+0` vtable，真实游戏 LS 为 `0x01939d54`），melee/GL/HH/IG/LS 行 20 字节，DB/SA/CB 24 B，
  Bow 36 B，Bowgun 104 B（见 mhgu-mods `tables.rs`）。

### base 行字段（LS class 7 / kind 14，entry 0x67 实测）

| 偏移 | 含义 | 0x67 值 |
|---|---|---|
| +0x00 | vtable | 0x01939a4c |
| +0x04 | 行号/id | 0x67 |
| +0x08 u16 | 模型 id（`weapon\w07\swo<id>\ken<id>`） | 171 |
| +0x0a u16 | `srqr_no` 音效/资源请求号 | 171 |
| +0x0c u8 | `snd_material` | 1 |
| +0x0d u8 | 最大等级索引（`+1` = 等级数） | 2（→ LV3） |
| +0x0e u8 | `max_lv_for_limit` | 1 |
| +0x0f u8 | 稀有度 | 9 |
| +0x10 u32 | 价格 | 58000 |
| +0x14 u8 | `price_change_lv` | 0 |
| +0x15 u8 | 属性类型 `element`（0=无；0x68..0x6b = 4/3/2/5） | 0 |
| +0x16 u8 | `color_index` | 0 |
| +0x17 u8 | 未由 mhgu-mods writer 覆盖（0xee，待确认） | 238 |
| +0x18 u16 | `sort_id` | 153 |
| +0x1a u8 | `named` | 0 |
| +0x1b u8 | `special_skill` | 0 |
| +0x1c..+0x20 | `derive_lv[5]` | 0 |
| +0x21..+0x25 | `derive_id[5]` | 0 |
| +0x26 u16 | **level 表起始行号**（0x30b=779） | 779 |
| +0x27 u8 | 0x03（未定；LS 的 0x67..0x6b 均为 3） | 3 |

`content.weapon_stats` 也按 class 兼容 ExtraByte（DB/GL/SA/IG/CB：element/color/sort 偏移后移）与 Bowgun（无 element，sort 在 +0x16）布局。

### level 行字段（melee 20B；实测行 779..781）

| 偏移 | 含义 | 0x67 lv1/2/3 | 0x68 lv1.. |
|---|---|---|---|
| +0x00 | vtable（**不可为 0**；否则 UI 调虚方法会崩） | 0x01939d54 | 0x01939d54 |
| +0x04 u32 | 行号 | 779/780/781 | 782.. |
| +0x08 u8 | `mNo` = base 行号（LS id） | 103 (0x67) | 104 (0x68) |
| +0x09 u8 | level（1-based） | 1/2/3 | 1..6 |
| +0x0a u8 | `kire_type` 斩味类型 | 133/134/135 | 146.. |
| +0x0b u8 | `kire_level` 斩味等级 | 10 | 4..12 |
| +0x0c i16 | **攻击力** | 310/320/330 | 160/180/240/... |
| +0x0e u8 | **防御力** | 60 | 0 |
| +0x0f i8 | **会心率** | 0 | 0 |
| +0x10 i16 | 属性值（原始值，如 31..36；元素类型在 base+0x15） | 0 | 31..36 |
| +0x12 u8 | **孔位数**（标准 melee；GL/HH 在 +0x13，DB/SA/CB 在 +0x14） | 3 | 1/1/2/2/2/2 |
| +0x13 u8 | 尾字节（0x19/0 等，保留/待定） | 0x19/0/0x19 | — |

- 其它 class 的 level 布局（mhgu-mods `write_weapon_level`）：Bow：attack+0xa、def+0xc、aff+0xd、element+0xe、slots+0x10、
  arc+0x11、charge_levels+0x12、charge_shots+0x13..16、coatings+0x17..22；Bowgun：attack+0xa、def+0xc、aff+0xd、
  slots+0xe、deviation+0xf、reload+0x10、recoil+0x11、special_shots+0x12..16、unique_shell+0x17..1b、…、load_enable+0x47..67。
- 本机 UI 验证：装备详情显示 **真名·麦里特塞盖尔 / LV3 / 攻击力 330 / 会心 0% / 3 孔 / 防御 +60**；与 row781 完全一致。
  poke `piece+4` 高 bits 到 0/1/2/3 → UI LV1/2/3/4、攻击 310/320/330/310；等级超出该武器行范围时 UI 回落到首行/旧缓存值。

### vtable 尾部（实测，entry 0x67；`vt` = entry+0x00 指向 0x01939a4c）

- `+0xd4 = 0x3112e4` → 返回 `this+4`（id）。
- `+0xd8 = 0x327070` → **按 (this, r1=level 索引) 返回 level 行对象**；UI 随后调用该行对象 vtable 的方法
  （这也是为什么自定义 level 行 +0 必须保留真实 vtable）。
- `+0xe0 = 0x3112ec` → setter `this+0x26` u16；`+0xe4 = 0x3112f4` → getter `this+0x26`（level 起始行号）。
- `+0xdc = 0x2da3b8` 默认返回 0；`+0xe8..` 为 0x2da3cc.. 默认方法。

### 已实现 API（content.lua）

- `content.weapon_stats(kind, id, level)`：kind = piece kind（7..21）；level = 0-based（UI=level+1，超界 clamp 到该武器等级数）；
  返回 `attack/defense/affinity/slots/kire_type/kire_level/element_value/...` + base 字段（model_id/srqr_no/snd_material/rarity/
  price/sort_id/named/special_skill/derive_*/level_start/max_level/...）。实机 run44：`kind=14,id=0x67,level=2` →
  `attack=330 defense=60 affinity=0 slots=3 kire=135/10 model=171 srqr=171 rarity=9 price=58000 sort=153 maxLevel=3 start=779`；
  `level=0/1` → 310/320。无头 `content-stats-test`（fake 表，545 checks）。
- `content.local_weapon_stats()`：直接用本地猎人 `kind/id/level` 调上函数。
- `content.register_weapon{ ..., stats={attack=777, defense=88, affinity=25, slots=2, kire_type=135, kire_level=10},
  levels={{...}, ...} }`：
  - 克隆 base 行后，把该类 level 表扩展：复制原 rows 到 guest 新缓冲区（保留原缓冲区不释放），追加自定义 level 行
    （`+0` vtable 复制自 base level 行、+4 行号、+8 mNo=base_id、+9 level、各 stats 字段），更新表对象 `+100/+108`；
    克隆 base 行 `+0x26 = 新起始行号`、`+0x0d = 等级数-1`；
  - 只支持已经由 `class` 判定的原生武器类（melee/bow/bowgun 布局）；`unregister()` 恢复表对象 rows/count 并释放扩展缓冲区。
  - **实机 run47**（`scripts/real/mods/stats-test`，`id=0x7f01, base_id=0x67, name='Relink Stats 测试',
    stats={attack=777,defense=88,affinity=25,slots=2,kire_type=135,kire_level=10}`）：
    装备详情显示 **Relink Stats 测试 / 攻击力 777 / 会心 25% / 防御 +88 / 2 孔**（`.work/p5-real/run47/stats.png`，历史工作区截图，未入库）；
    walk 武器模型仍是 `swo171`；首次尝试因自定义 level 行 `+0` 写 0 导致 UI 调虚方法崩溃，复制真实 vtable 后通过。
  - 注意：UI 的 LV 标签来自记录 `piece+4` 高 bits，与 level 行序号独立；想让 LV 与自定义等级一致可用
    `content.weapon_equip(reg,{level=...})`。base 的价格/稀有度等仍可用 `patches` 覆盖。
- 参考：`sdk/runtime-mod/lib/content.lua`、`tests/test_runtime_mod.c`（`test_content_weapon_stats`/`content-stats-test`）、
  探针 `scripts/real/mods/weapon-tables`、`stats-test`；日志 `.work/p5-real/run43/44/46/47`（历史工作区日志，未入库）。

### 多等级职业的单行 `stats` 扩展（2026-12-24 修复，run82/87/88）

- 现象：`register_weapon{id=0x7f01, base_id=1, kind=7, stats={...}}` 在 GS（kind7）装备详情显示自定义名但数值
  **攻击 0 / 防御空**；LS（kind14）单行 stats 正常。
- 根因：UI 通过 `entry vtable+0xd8` 按 `piece` 当前 level 索引 level 行（`start + level`），**不会按自定义行数夹取**；
  单行 stats 只追加 1 行，piece level>0（本机 level=2）时读到 `start+2` 的越界/清零行 → 全 0。LS 当时的测试恰好 level 行
  读取在有效范围（或等级 0），未暴露。
- 修复（`content.lua`）：`stats=`（单表）按 base 行的等级数 `base_max_index+1`（`r8(obj+0x0d)+1`，GS id1 为 9、LS 0x67 为 3）
  重复生成同样行；显式 `levels={...}` 保持给定行数（需自行保证 ≥ piece level+1，或 `weapon_equip{level=0}`）。
- 实机 run88：GS 自定义（kind7, base 1, id 0x7f01, name 图标测试大剑, stats 777/88/25/2）在 piece level=2 显示
  **LV3 / 攻击 777 / 会心 25% / 防御 +88 / 2 孔**；日志 `custom stats level rows at 959 count 9 for kind 7`。
  run87 同样 3 行 level0 也显示 777。LS 仍为 3 行（310/320/330 系列逻辑不变）。

---

## 5. M4-3 可见武器图标替换（参考 super-wzk/mhgu-mods，2026-12-24 实机通过）

参考：`super-wzk/mhgu-mods` → `plugins/mhgu-sdk-runtime/src/weapon/icon.rs`（+ `weapon/icon/overhead.rs`、`weapon/inventory.rs`、
`equipment/grid.rs`、`weapon/menu.rs`、`docs`）。作者的自制武器以**武器类型**（`Weapon { id, ranged, icon }`）绑定图标，独立装备继承
`Weapon.icon`；图标槽 0–127 为 GU 原生图集（`icon_rect` 图集：x=class*28、y=324..352 等），**128–255 为私有图标槽（U29 起 128–65535 u16：`icons[].slot`/`weapon_type.icon`/native `icon_slot`/`mhgu_register_icon_v2`）**：通过
`register_icon(slot, nativeNX_path)` 绑定一张独立 64×64 GU TEX（无扩展名、反斜杠路径，如 `GUI\<mod>\icon`）。
玩家侧不需要替换 ARC，直接由运行时加载 TEX 并绑定。

### 机制（与 super-wzk 一致）

1. **资源加载**：`resource::load(0x21255d0, path)` → `manager = read(base+0x2126a64)`，`load = read(read(manager)+48)`，
   `ptr = load(manager, base+0x21255d0, path, 1)`；`ptr` 是加载后的 `rTexture`（`+80` flags，`+220/+224` 尺寸；
   直接用 `ptr+40` 作为 descriptor 的 texture 字段）。资源请求异步，需要等 `(flags & 0x51)==1`。
2. **私有 descriptor**（16×u32）：`{0xffffffff, 4, 0, height<<16|width, 0,0,0,0,0,0, texture, 0,0,0,0,0}`；`size = 64`。
3. **绑定 sprite**：`sprite(panel,group,part)` 由 `layout=read(panel+36)`、`stock=read(layout+664)`、`groups=read(layout+248|660)`、
   `group=read(groups+g*4)`、`nodes=read(group+216)`、`sprite=read(nodes+part*4)` 解析；写 `sprite+260 = descriptor`，
   再调用 `f_c4fb58(sprite, crop=[0,0,64,64])`（abs `0xc4fb58`；super-wzk 的 `gu!(0xa4fb58)`）。
4. **装备详情图标**：原版 `status_weapon_details`（text `0x57f468` → abs `0x77f468`）的 `r0` 是详情 panel；其图标元素为
   **group=17, part=2**（super-wzk `icon::equipment(panel,17,2,entry)` 即 `icon_set(panel,17,2,0,icon)`）。在
   `status_weapon_details` BEFORE 给 `sprite(panel,17,2)` 绑定私有 descriptor 即可替换**装备详情左上角图标**（run91/92/95/96）。
5. **队伍/成员列表图标**：`icon_set(panel, group=6, part=2, atlas=4, icon=class)`（abs `0x76e6a8`；super-wzk 的 `icon::draw`
   在 atlas 4 分支处理 room 图标）是**队伍列表**上显示的图标；在此调用上绑定私有 descriptor 并跳过原函数即可改变队伍列表图标
   （run90 实测生效；用户确认改的是队伍列表图标）。`icon_set` 参数顺序：`(panel, group, part, atlas, icon)`。
6. **恢复原版**：`f_746f84`（text `0x546f84` → abs `0x746f84`，即 super-wzk `stock_crop`）在切回原生图标时按
   `sprite+260` 是否私有 descriptor 恢复 stock sheet（`resources=sprite+120; read(resources, sprite+256)` 或缓存旧 descriptor）；
   当前实现只在非自定义武器时恢复。
7. **图标绑定类型**：super-wzk 把图标槽放在 `Weapon.icon`，同类型所有装备继承（稀有度只改颜色 `icon_set_color`/`f_760ef0`）；
   我们的 Runtime Mod 自定义武器通过 `register_weapon{icon=...}` 给该注册武器（类型）绑定独立图标。若多把自定义武器各自不同图标，
   可分别为每个注册项给不同 `icon` 或扩展注册武器类（custom WeaponId）。

### 本仓库实现（`content.lua`）

```lua
local reg = content.register_weapon{
    id = 0x7f01, base_id = 1, kind = 7, name = '图标测试大剑',
    stats = { attack = 777, defense = 88, affinity = 25, slots = 2, kire_type = 135, kire_level = 10 },
    icon = 'GUI\\relink_mod\\icon',   -- nativeNX 无扩展名路径；64×64 TEX；放在 runtime_mods/<id>/romfs/nativeNX/...
}
```

- `content.lua` 增加 M4-3 图标助手：
  - 资源预加载（`game.update` AROUND 重试，直到 `(flags&0x51)==1`）、构造 16-word descriptor、`sprite`/`crop`/`bind`；
  - 钩子 `status_weapon_details`(0x77f468) BEFORE：本地猎人 `id == reg.id` 时绑定 `sprite(panel,17,2)`，否则恢复；
  - 钩子 `game.equip.icon_set` AROUND：`atlas==4 && group==6 && part==2` 且本地 `id==reg.id` → 绑定并 `call_skip`（队伍列表）；
  - 钩子 `f_746f84` BEFORE：非自定义武器时恢复 stock descriptor；
  - 独立 64×64 TEX 通过 **runtime mod romfs 覆盖层** 提供（如 `scripts/real/mods/icon-test/romfs/nativeNX/GUI/relink_mod/icon.tex`；
    用 BC1 生成，见 run92–96）。
- **实机证据**（save 副本 + `MHGU_QUICKHUNT=101`，`PLUS 6→RIGHT 6→DOWN 6→A 6` 打开装备详情）：
  - run90：绑定 `icon_set panel=0xc3d5e10 group=6 part=2 atlas=4 icon=0` 的 sprite → 用户确认**队伍列表图标**变化；
  - run91/92：绑定 `status_weapon_details` panel 的 `sprite(panel,17,2)` → 装备详情图标变为 NullWhite（白方块）/自定义 checker（run92）；
  - run95/96（最终 `content.register_weapon{icon=...}` API）：装备详情显示 **自定义 checker 图标 + 图标测试大剑 / LV3 / 777 / 25% / +88 / 2 孔**
    （`docs/evidence/m4-3/custom-icon-checker-detail-run96.png`）；队伍列表钩子同一 TEX（`custom-icon-party-list-run90.png` 为 run90 证据）。
- 限制/现状（2026-12-30 校对）：
  - 详情/大预览/右侧列表/队伍/通用 `0x76ea38` 行与**公会卡 0x7A41A0** 已实机覆盖（run90–98/105/139/140/141；run182 实机确认装备箱行的 `0x76ea38` 命中自定义）；装备箱/商店/工房/强化派生/管理行中不走这些路径的独立绘制尚未逐屏实测；
  - §5.3.8 的原生行改用 Relink 装备记录的私有图标槽（`icons`/`icon_slot`），已做 ARM 回放，**仍需逐屏实测**（`P2-HELP-WANTED.md` §1）；
  - 切回原版武器的 `f_746f84` 恢复逻辑已写但未做完整截图回归（当前自定义 GS→原版 LS 切换需实机验证）；
  - 仅验证 64×64 BC1 TEX；其它尺寸/格式需按 GU TEX 支持；TEX 覆盖走 mod romfs（需启用该 mod）。

### 补充（run97/98）：大预览 / 武器列表图标

用户反馈：run95 只替换了“点开的详情面板”，**装备详情大预览**（右侧显示武器+已装备防具/护石的列表）和武器列表图标还没换；super-wzk 也覆盖了
这些列表（`equipment/grid.rs` 的 `0x56ea38` icon hook、`weapon/menu.rs` 的 `0x630268` equipment_overview / `0x589d50` load_status_list、
`weapon/trade/*` 的商店/工房行、`weapon/guild.rs` 的 0x5a41a0、`equipment/grid/management.rs` 的 0x72c7e0/0x72cec4 等）。

已在 `content.lua` 的 `icon_install` 补充：

- **大预览/右侧装备列表**：
  - `cUIOStatusList` load_status_list（text 0x589d50 → abs `0x789d50`）AFTER：`group = read(text+0x163053c)`（abs `0x183053c`），
    绑定 `sprite(ui, group, 1)`；
  - `cUIOStatusEquipWindow` equipment_overview（text 0x630268 → abs `0x830268`）AFTER：绑定 `sprite(ui, 5, 1)`。
  - 对应 super-wzk `weapon/menu.rs` 的 `load_status_list` / `equipment_overview` 中 `icon::equipment(ui, group, 1, ...)` / `icon::equipment(ui, 5, 1, ...)`。
  - 实机 run97/98：右侧“装备详情”列表第一行（图标测试大剑）图标变为自定义 checker（`docs/evidence/m4-3/custom-icon-detail-and-overview-run98.png`）。
- **通用图标元素 / 武器列表行**：`0x76ea38`（text `0x56ea38`；super-wzk `equipment/grid.rs::icon` hook）函数签名
  `icon(panel, group, part, record, style, flag)`；`record+4` 是 u16 kind/level，`record+6` 是 u16 equipment id。
  `content.lua` 在 AROUND 中先 `call_next`，若 `((u32(record+4)>>16)&0xffff) == reg.id` 则把私有 descriptor 绑到
  `sprite(panel,group,part)`（覆盖原版 stock 图标）。装备箱网格、武器列表、管理/工房/商店等使用该 icon 元素的列表行都会命中；
  与 super-wzk 相同位置。
- 说明：run97/98 验证了详情面板 + 大预览/右侧列表；公会卡已由 0x7A41A0 hook 覆盖（run139/140）；run182 实机确认装备箱行的 `0x76ea38` 命中自定义。
  装备箱网格/商店/工房/强化派生/管理行仍未逐屏验收：§5.3.8 原生行改用 Relink 装备记录私有图标槽（ARM 回放，待逐屏实测），不走 `0x76ea38`/
  `0x7A41A0` 的独立绘制路径与 `0x760c5c`/`0x0162E7DC` 类别图集线索仍待实机确认（见 `P2-HELP-WANTED.md` §1）；切回原版武器时 `f_746f84` 恢复逻辑仍需完整回归。

### 补充：super-wzk 新版本（92d9118）的高编号原生武器图标规则

- 高编号原生武器（原生类别 `w00..w14`，装备 ID `256..65535` 走全局注册表）**沿用 GU 同类武器图标**：按装备类别
  `7 + kind` 查 GU 1.4 图标表 `0x0162E7DC`（与原版 `0x560C5C` 一致）；装备箱、商店、工房、强化/派生列表共用查到的
  **图集 0** 槽位。
- **独立武器类型**（自定义 `WeaponId`）沿用各自 `register_icon(slot, path)` 登记的
  64×64 TEX（私有槽 128–255；U29 起 128–65535）或原生槽；图标随 `Weapon.icon`（有效 u16 槽为 `Entry.icon`）绑定到类型，同类型装备共享，稀有度只改颜色。
- 对我们的启示：`0x760c5c`（abs）很可能是可见图标按类别取图集槽位的通用查询入口；装备箱网格/商店/工房/管理行中不走 `0x76ea38`
  的独立行，仍可对照 `0x0162E7DC`/`0x560C5C` 与 super-wzk `trade/menu/native.rs`、`equipment/grid/management.rs` 的行级 hook 做逐屏核对；
  公会卡已由 `0x7A41A0` 覆盖（run139/140）。§5.3.8 原生行已改走 Relink 装备记录私有槽（离线回放；逐屏实机待验收）。
  当前 Lua `content.register_weapon{icon=...}` 的私有 descriptor 绑定已实机覆盖详情/大预览/右侧列表/队伍/通用 `0x76ea38` 行/公会卡。


### 公会卡（run136 → run139/140 已覆盖）

- Bherna 村庄路径：`PLUS → RIGHT(页2) → DOWN×3 → A → A` 打开公会卡片，`R` 切 8 页；第 2 页「装备」行显示自定义武器名称
  `注册测试太刀`，图标原来是**原版 LS 粉太刀**（run136：`docs/evidence/p2/run136-guild-card-crop.png`）→ 原版绘制不走 `icon_set` 的
  通用路径。
- **修复（run139/140）**：`content.lua` 的 `icon_install` 增加 `rm.hook(0x7A41A0, rm.AFTER)`（super-wzk `weapon/guild.rs` 偏移
  `0x5a41a0` + 基址 0x200000）；原函数绘制后取 `group = *(text+0x16310cc)`、`icon_sprite(view, group, 1)`，绑定私有 TEX descriptor
  （非自定义武器时 `icon_restore`）。实机公会卡第 2 页装备行显示 **checker 自定义图标**（`docs/evidence/p2/run140-guild-card-custom-icon.png`
  / `-crop.png`）；同环境 run141 复查 装备详情/右侧列表 仍显示 checker + 名称/数值，无回归（`run141-equipment-detail-regression.png`）。
- 仍需逐屏验收的原生界面：装备箱/商店/工房/强化派生/管理行等（`0x76ea38` 覆盖走该通用行元素的界面，run182 已确认装备箱行；§5.3.8
  原生行改用 Relink 装备记录私有槽，已做 ARM 回放；未实测的独立行绘制路径需逐界面确认，见 `P2-HELP-WANTED.md` §1）。村庄暂停菜单页 2 还含 能力值/装备详情/公会卡片/确认特殊许可券/动作/选项/结束游戏（`run131-village-menu2.png`）。

---

## 6. M4-5 可获取：用存档把自定义武器放进装备箱/当前装备（2026-12-24 实机验证）

参考：`MHGU-MOD源码-最新版.zip` 的 `MHGU/MHGU-Switch-Save-Editor/source/{save_core,equipment}.cpp`
（Switch 存档格式，GPL-3.0；上游 Cotto-MHGU-Editor / MHXXSwitchSaveEditor / Scrimas save map）。`源码整合.zip` 里的
`外观工具12.3_源码`、`MHGU-Free-Transmog`、`MHGU-Rise-Style-*` 等为外观/模型/武器参考（后续 M4-3/M5 用）。

### 存档装备布局（Switch `system`，5,159,100 B）

- 头 36 B；`header+0x10+i*4` 为角色偏移：`0x18CC78`, `0x2AC53C`, `0x3CBE00`（`header+4+i` 为使用标记）。
  角色 base = `36 + offset`；本机真实存档副本有两个猎人（slot 0/1）。
- **装备箱**：`base + 0x62EE`，2000 格 × 36 B：
  - `+0` u16 = `type | ((level-1)<<5)`，`type = p[0]&31`（武器即 piece kind：7=GS…14=LS…21）；`level` 1..32；
  - `+2` u16 = 装备 id（LS 0x67 = 真名·麦里特塞盖尔）；
  - 其余字节：护石技能/孔位等（武器/防具此处为 0）。
- **已装备区**：`base + 0x110`，7 槽 × 44 B（0 武器、1..5 防具、6 护石）；本机存档槽 0 为 LS 0x67/level3。
- 本机原始 `system` 中 `4e 00 67 00`（LS/level3/0x67）出现 4 次：两猎人各自 **worn +0x110** 与 **box slot 11（+0x647A）**。

### 实机结论（run69–72）

- 只改 worn +0x110：本地 `piece` 仍为 0x67（run69/70：`local piece=0x199b2124 kind=14 id=0x67`）。
- 把 **box 中当前装备条目（slot 11）** 一起改为自定义 id 0x7f01 后：真实游戏读档后
  `local piece kind=14 id=0x7f01`（run71/72，**无任何内存 patch**）；打开装备详情显示 **箱中太刀 7F01 / LV3 / 攻击力 777 /
  会心 25% / 防御 +88 / 2 孔**（`.work/p5-real/run72/box.png`，历史工作区截图，未入库；`scripts/real/mods/box-test` 只注册 `id=0x7f01, base_id=0x67,
  name='箱中太刀 7F01', stats={attack=777,defense=88,affinity=25,slots=2,...}`，未改 piece）。
- 说明：游戏当前装备的武器数据来自 **装备箱条目**（worn 区不是本机读档的来源，或至少需两者一致）；因此“可获取”可通过
  **存档写入自定义武器条目** 实现：放到箱子里即可在游戏装备箱出现/可装备（本机已验证被游戏当作当前装备读取并显示完整名称/数值）。

### 可重复脚本/探针

- `scripts/real/save_custom_weapon.py <src save dir> <dst save dir> [--from-id 0x67] [--to-id 0x7f01] [--level 3]`：
  复制 `system`/`system_backup` 并把 LS 0x67 的 worn+box 条目（以及第一个空箱格）改成自定义 id；**绝不改真实存档**。
  注意：脚本把当前 LS 0x67 条目替换为自定义 id（为了在实机直接验证“读档即当前装备”）；如只想新增箱子条目而不替换，
  需另行定位“当前装备引用”或手动把箱中自定义条目设为佩戴（当前本机读档使用 box slot 的 id）。
- 探针 `scripts/real/mods/box-test/`（注册自定义武器 + 记录本地 piece，不改内存）；存档副本 `.work/p5-real/save-box/`，
  运行方式：`MHGU_SAVE_DIR=<save-box> MHGU_RUNTIME_MODS_DIR=... MHGU_QUICKHUNT=101 ...`，菜单 `PLUS 6→RIGHT 6→DOWN 6→A 6`。
- 参考：`MHGU-Switch-Save-Editor/source/equipment.cpp`（Box 0x62EE/EntrySize 36/type/level/id 解析）、
  `source/save_core.cpp`（HunterOffsets、SaveSize）；`MHGU-MOD源码-最新版.zip` 原件在 `.work/ref-zips`/附件。

### 注册表驱动的存档获取闭环（2026-12-25，run107/108）

`mhgu` 现在把 `obtain.box` 发布为可被离线工具消费的 manifest，不再是纯说明字段：

1. `mhgu.weapon{..., obtain={box={level=3}}}`：`finalize()` 后写
   `<runtime_mods>/<mod-id>/data/obtain.json`（日志 `mhgu: wrote obtain manifest for N weapon(s) to data/obtain.json`）；
   每行 `{id,name,piece_id,kind,base_id,level,icon_slot}`（`piece_id` 已由宿主 `content_alloc` 占号；`icon_slot` 为 128–255，U29 起 128–65535）。
2. `scripts/real/save_custom_weapon.py <src save> <dst save> --manifest <obtain.json> [--index 0]`：
   - 通用化参数：`--from-kind/--from-id/--from-level`（默认 LS 14/0x67/3）→ `--to-kind/--to-id/--to-level`；
   - 按 manifest 取目标 `kind/piece_id/level`；替换当前装备模式（worn+box）并在第一个空箱格追加条目；
   - 仍只写副本 `save_0/system`+`system_backup`，绝不碰真实存档。
3. 实机 run107/108（save 副本 + `scripts/real/mods/regdemo-save`，**无任何运行时 `mhgu.equip`/piece patch**）：
   - run107（原存档）：manifest `[{"id":"regdemo:rune_ls","name":"注册测试太刀","piece_id":32561,"kind":14,"base_id":103,"level":3,"icon_slot":128}]`；
   - 脚本：`from kind=14 id=0x67 lv=3 -> kind=14 id=0x7f31 lv=3; replaced=4, appended_box=3`；
   - run108（`save-grant`）：读档后 `cloned base weapon kind=14 -> mod id 0x7f31`；`local piece from save (no runtime equip):
     kind=14 id=0x7f31 style=0` → `style regdemo:valor_ls activated ... base style 0 -> 5`；装备详情显示自定义 checker 图标 +
     `注册测试太刀` + LV3/777/+88/25%/2 孔（`docs/evidence/registry/run108-save-obtain.png`、`run108-log.txt`、
     `run108-manifest-and-patch.txt`）。
   - 说明：这验证了“箱中自定义武器可被游戏直接读档加载并显示/激活风格”，即 M4-5 可获取 + 注册表 `obtain.box` 的最小闭环；
     商店购买/工房生产/强化派生菜单：默认/克隆路径下 `obtain.shop/forge/upgrade/derive` 仍仅元数据；显式 `native=true`/§5.3.8 的原生交易
     （`shop`/`forge_recipe`/`upgrade_recipe`/`derivations`/`rewards`）已实现并做离线回放，逐屏实机与购买/生产/素材/金额确认流程待验收（`P2-HELP-WANTED.md` §1）；多人联机未测。

---

## 7. 模型/骨骼/顶点缓冲钩子（M5）— 调研与实现状态

> **2026-12-24 已实现（真实游戏验证）**：`game.model.draw` (0xa94ff0) / `game.model.before_draw` / `game.model.after_draw` /
> `game.model.stage_draw` (0x71bed0) 命名点；`sdk/runtime-mod/lib/model.lua`（context / joint shift+restore / on_draw）；
> 猎人根 19 joints、子模型 arm9/wst8/leg7/helm6/hair3/face1、武器 `weapon\w07\swo171\ken171`(3)+`saya171`(1)；
> joint stride 0xa0、world +0x10；draw 前改 joint 世界矩阵并在 after 恢复已在任务 101 截图验证（run34/run35）。详见
> [`archive/RUNTIME-MODS-REPLAY-SOURCE-NOTES.md`](./archive/RUNTIME-MODS-REPLAY-SOURCE-NOTES.md) 与教程 [`RUNTIME-MODS-GUIDE.md`](./RUNTIME-MODS-GUIDE.md) §7.9ac。**M5-4 资源字段**：`model.lua context` 已暴露 resource 的
> `nv/ni/mesh_count/mesh_ptr/vb`（Wilds 源码 + run49/50 实机数据）。**NVN 层 VB/IB 只读追踪**：`MHGU_NVN_DRAW_VB=1`
> 记录不同 `(LR, index_buffer, VB0, VB1)` 的地址/大小（run57：模型 draw `elements-basevertex` ib=0x6fea0060 count=118
> vb0=0x6fe10120:524096 等）。**后续更新**：VB/IB 读取 + 安全同字节写回已由 `rm.nvn_draw`/`rm.nvn_draws` 落地（run62/63，见 §M5-4）；
> 修改 VB/IB 内容写入/上传（dirty、GPU 同步）与自定义武器网格仍未实现；模型/骨骼/绘制钩子已落地（run34/35、run190，见 §M5-5）。

> 2026-12-24：已可在本机真实游戏做 M5 实机定位；首批数据与分轮计划见
> [`./RUNTIME-MODS-ROADMAP.md`](./RUNTIME-MODS-ROADMAP.md)（NVN draw 追踪、`f_dbe9c8` 统一 draw 函数、
> 猎人模型/骨架指针等）。下面保留原调研背景。

反馈 v1（`Relink_接口反馈_v1`）模型侧优先级：**成对的绘制前后回调、模型实例标识、骨矩阵数量与临时修改的恢复时机**；顶点缓冲读写与独立武器数据留到后续。本文件记录现有资产、缺口与实现计划。**注：下面“现有资产/计划”是 2026-12-23 的调研背景；当时“RM 还没有模型/骨骼/绘制钩子”，随后已落地 `game.model.draw`/`before_draw`/`after_draw`/`stage_draw`（run34/35）、VB/IB 读取（M5-4，run62/63）、M5-5 渲染/骨架/actor 接口（run190）；当前状态见本节开头与 §M5-4/§M5-5（模型/骨骼/绘制钩子已可用，自定义网格/上传仍未实现）。**

### 现有资产（调研结论）

- 渲染是移植层自带的 NVN 实现：`runtime/nvn/objects.c`、`cmdbuf.c`、`maxwell/translate.c`、`vulkan/*`（桌面/Android/OHOS），不是黑盒；Forge 只挂 device/queue/window/present（`forge_nvn_device`/`forge_nvn_window_textures`/`forge_nvn_present`，`forge_onNvnRender` 可往 present 画）。
- 绘制入口（HLE，host 侧，不是可被 RM hook 的 guest 函数）：`runtime/nvn/cmdbuf.c` 的
  `nvnCommandBufferDrawElements(cmd, mode, type, count, index buffer)`、`...BaseVertex`、`...Instanced`、`...Indirect`；顶点属性/缓冲在 `nvnCommandBufferSetVertexAttrib*` 等同文件；实际提交在执行器/`maxwell/translate.c`/`vulkan/exec.c`。
- 游戏侧对象：猎人 `+0x2384[0..8]` 是装备/武器部件（0 胸甲，7/8 武器），部件模型在 `part+0x1384`；**胸甲模型即猎人骨架（hunter+0x494）**（`runtime/hle/partmodel.c` 注释与 STATUS #573）；Palico 同构；模型查找 `0x488d10`（`hunter, part number, part`），请求 `0x4899fc`。怪物/武器/防具模型各自来自 archive。
- 因此“模型实例标识”可由游戏侧 part/model 指针 + 帧内序号生成；“骨矩阵”在骨架/model 对象内（偏移需逆向确认）；“顶点缓冲”可从 NVN command buffer 记录中拿到 host/guest 地址、count、stride/format。

### 计划（分阶段；每阶段需真实画面验证，外部/项目方）— 2026-12-23 调研时的计划

1. **M5a 定位（调研）**
   - 在 `generated/main` 找到模型/骨架更新与绘制提交的游戏函数（沿 `nvnCommandBufferDrawElements` 的 HLE 调用者/`partmodel` 的模型指针），确认：模型对象结构（矩阵数组偏移/数量）、每帧 draw 调用点、是否按材质拆分、多实例/批处理。
   - 产出：`docs` 记录偏移/地址 + 探针 `examples/model-probe`（只读日志；无 UI）。
2. **M5b 只读绘制前后回调 + 骨架矩阵**
   - 命名点/事件（建议）：`game.model.before_draw` / `game.model.after_draw`（成对，包裹一次模型 draw）；`rm.model_context(call)` → 表：`model`（模型/实例指针）、`instance_id`（本次出现序号）、`part`/`owner`（可选）、`bone_count`、`bone_matrix_addr`（guest 地址；只读快照/可 `rm.guest_read_bytes`）、`vertex_count`/`index_count`、`material`、`world_matrix`（如可得）。
   - 恢复时机：BEFORE 可临时改矩阵/顶点（后续阶段）；宿主在 AFTER 后恢复原始副本，或文档约定“临时修改只允许在 BEFORE→AFTER 间、由 AFTER 恢复”；首版只读，不写。
   - 安全：只读 `kernel_mapped` 校验；矩阵/顶点尺寸上限；回调轻量（渲染线程）；不阻塞/不做 IO。
3. **M5c 顶点/索引缓冲**
   - 只读：暴露 VB/IB guest/host 地址、大小、stride/format、count、index type；在 `after_draw` 后释放/失效。**安全同字节写回已验证**（`rm.guest_write_bytes` 写回同一 16B 再读一致，run62/63）；修改数据内容/dirty 上传/GPU buffer 同步仍未实现，需 Vulkan 后端配合。
4. **M5d 独立武器模型**
   - 先“映射/克隆现有模型”（content 的 `patches`/lookup 数据替换模型指针）；自定义网格/骨骼资源需模型格式与 archive/资源加载器支持，工作量大，放最后；与 M4 名称/图标/数值一起走真实 save 验证。

### 风险/外部依赖

- 渲染线程与队列提交时序（RM 回调在哪个线程、是否可重入）；`nvnCommandBuffer` 记录的是命令而非最终 GPU 状态；Android Vulkan/OHOS 路径需一致抽象；模型骨架偏移与 draw 调用点必须真实游戏逆向+画面验证；性能（逐 draw 回调）需基准。
- （历史）在完成 M5a 定位前不提供占位 API；M5a/M5b 已落地，当前接口以 §M5-4/§M5-5 为准。

### M5-4 NVN VB/IB 读取 API：`rm.nvn_draw` / `rm.nvn_draws`（2026-12-24 实机验证）

- 宿主 `runtime/nvn/cmdbuf.c` 在每次 NVN draw 录制时调用 `rm_nvn_draw_note`：记录 `what`（`arrays`/`elements`/
  `elements-basevertex`/...）、`lr`、`count`、`index_buffer`（elements 类的 NVNbufferAddress；arrays 为 0）以及绑定的
  `vb[1..vb_count] = {address,size}`（`BindVertexBuffers`/`BindVertexBuffer` 影子；最多 8 个）。最近一次和最近 16 次在
  RAM 环形缓冲（不持久化）。
- Lua API：
  - `rm.nvn_draw()` → 最近一次 draw 的表：`{generation, what, lr, count, index_buffer, vb_count, vb={ {address,size}, ... }}`，
    没有 draw 时 `nil`。
  - `rm.nvn_draws(n)`（1..16）→ 新的在前，最多 n 条（用于在 `game.update` 时找回本帧较早的模型 draw；收尾 UI draw 往往
    覆盖 `rm.nvn_draw()`）。
  - 地址是 guest NVNbufferAddress，可直接配 `rm.guest_read_bytes(addr,len)` / `rm.guest_write_bytes(addr,bytes)`（1..4096 B）。
- **实机 run62/63**（`scripts/real/mods/nvn-read`，`game.update` AROUND 每 20 帧查 `rm.nvn_draws(16)`）：
  - `gen=10341 elements-basevertex lr=dc03a0 count=118 ib=6fd20060 vb=8`：
    `ib@6fd20060=00000100020003000300040004000500`（u16 索引 0,1,2,3,3,4,4,5）、
    `vb@6fc90120=000080c2000080c200000000ffffffff`（-64.0f 等顶点数据）；
  - `gen=112596 count=376 ib=6fd20884`：`ib=14001500160017001700180018001900`、`vb@6fc97da0=5655753f...`（浮点顶点）；
  - **安全写验证**：对 `ib` 读 16B → `rm.guest_write_bytes` 写回相同 16B → 再读一致：`ib write_same=true readback_same=true`
    （run63）；未做改变数据的写入（避免破坏画面），但读写通道均已实机走通。
  - 说明：`rm.nvn_draws` 只有 16 条；模型 draw 在录制早期，若一帧 draw 很多可在更早/更频繁的 `game.update` 轮询或按需扩大环。
- 无头 `test_nvn_draw_api`：宿主 `rm_nvn_draw_note` 两次后 `rm.nvn_draw`/`rm.nvn_draws(16)` 字段与环形顺序断言 →
  **749 checks**（LuaJIT/5.4）、valgrind **669/0**。探针 `scripts/real/mods/nvn-read/`。

### M5-5 原生 Shader/Render 接口 + 模型/骨架/actor 辅助（run190）

> 参考：Anime Toon 10.x（外部 native 渲染模组，用 22 个 NVN 路由接管做卡通/描边/材质）与
> `MHGURecomp-Multiplayer-Visual-Sync`（外部 Forge 插件，hook draw_model/pose/actor draw/item effect + 骨架/actor 数据）。
> 本仓库不打包/不内置这些外部模组。

**`rm_native_render_v1`（可选 native 导出，导出 47 项）** — 头文件 [`runtime/mod_native_render.h`](../runtime/mod_native_render.h)，
函数签名 `RM_NATIVE_EXPORT const RmNativeRenderV1 *rm_native_render_v1(void);`（**是 getter，要调用**：`const RmNativeRenderV1 *(*get)(void)=rm_native_lookup(api,"rm_native_render_v1"); rr=get?get():NULL;`，
校验 `rr->abi==1 && rr->size>=sizeof`）。仅 native（host 回调）；`RmHostApi` v17/V2 exchange/80B action 命令不变。

1. **GLSL shader transform**（改游戏 shader，不需 patch 游戏代码）：
   - `shader_transform_add(api, user, fn)` 返回 handle（1..16，按注册顺序链式；`shader_transform_remove(api, handle)`）。
   - 回调 `uint32_t fn(void *user, uint32_t stage, uint32_t code_addr, uint64_t code_hash, char *source, uint32_t len, uint32_t cap)`：
     `stage` 0=VS/1=FS/5=CS；`source` 为宿主翻译后的 Vulkan GLSL（1 MiB 缓冲，`source[len]=0`）；返回 0=不变，或改写后的新长度（<cap，保留 NUL）；
     返回 ≥cap 或失败 → 保留上一版并记日志。`code_addr` 是 guest shader 代码地址，`code_hash` 是宿主对最多 64 KiB 代码的 FNV-1a 64。
   - 宿主在 `compile_program`/`build_compute` 编译前调用（`runtime/nvn/vulkan/exec.c`），沿用原 `ShaderInfo` 反射/管线/程序缓存；
     **须在 shader 首次编译前注册（`rmod_init`）**；已编译 program 不回溯；回调在编译线程运行，须快、线程安全、不可回调宿主。
   - 约束：**保持原 shader 的 uniform/纹理/attribute/varying 接口**（可改逻辑/追加 helper；新增/删除绑定不支持）；调试用 `MHGU_GLSL_OVERRIDE` 仍在其后覆盖。
2. **NVN route hook**（包装游戏 NVN HLE 路由，完整自定义 pass/draw）：
   - `route_hook(api, "nvn…", wrapper, &original)`：`wrapper`/`original` 为 `void (*)(void *cpu)`（`cpu` 不透明寄存器上下文）；转发 `original(cpu)`；只用 `nvn*` 现存路由；每个 mod 每路由 1 个、最多 64 条；`route_unhook(api, name)` 仅最外层（LIFO）；rollback/shutdown 自动恢复。
   - NVN 路由由游戏 `nvnDeviceGetProcAddress`/`nvnBootstrapLoader` 延迟解析：在 `rmod_init` 里提前 `route_hook` 也可以——宿主预建 HLE slot，游戏解析时拿到 wrapper；`original` 为宿主原实现（已解析路由时为当前外层）。
   - 参数助手：`nvn_args(cpu, sig, uint64_t x[16], float f[8])`（`sig` 同 `runtime/nvn/nvn.h`：`i` 32 位/指针、`l` 64 位、`f` float；如 `nvnCommandBufferDrawElements="iiiil"`、`...BaseVertex="iiiili"`）；
     `arg_u32(cpu,i)`/`arg_f32(cpu,i)` 读原始 r[i]/s[i]；`ret_u32/ret_u64/ret_f32` 写返回值。包装函数在调用该 NVN 路由的线程执行。
   - 示例：`rmod_init` 里 `route_hook(api,"nvnCommandBufferDrawElementsBaseVertex",wrap,&orig)`；`wrap(cpu)` 用 `nvn_args` 取 count，`orig(cpu)` 转发。
3. **命名点（视觉同步参考）**：`game.model.draw_model`（0xb3b124）、`game.model.pose_a`（0xb55c84）、`game.model.pose_b`（0xb56aa0）、
   `game.actor.draw`（0x739da4）、`game.item.effect`（0x4fafc4）、`game.model.start_clip`（0xb54640）——与 `game.model.draw` 一样用 `rm.hook`/`rm.event`。
4. **`lib/model.lua` 增补**（纯 SDK，用 `rm.guest_*`）：`kind_index/kind_words/set_kind_words/set_joint_words/root_words/set_root_words/skeleton/apply_skeleton`
   （model+0x498 kind→record map、+0x490 count、+0x494 160B records、+0x10 posed 4x4、+0xb0 root；`skeleton` 返回 `{root, joints={{kind,index,words}}}`；`apply_skeleton` 写回并返回写入数）；
   `actor_for_slot/local_slot/actor_for_local/actor_parts`（`sPlayer=[0x1a85b58]`、`+0x1c+4*slot`、`sGameContext=[0x1a8ca48]`、`+0x30` 本地槽；`actor+0x2384[0..8]` 部件模型，id 0=actor 自身；仅 town/quest 中有效，存档选择/预览为 0/空）。
5. **实机 run190**（证据 `evidence/p2/run190-render-shader.*`）：`render-hook` native + `model-probe` Lua；
   `[shader] mod GLSL transform` VS/FS 生效并编译；`nvnCommandBufferDrawElementsBaseVertex` wrapper 转发 50 万+次画面正常；
   frame1500 `draws=52288/actor.draw=51633/pose=6911/start_clip=55`；`probe TOWN ... parts=9 kinds=19 root_words=16 apply=19`；
   `game.item.effect` 已挂钩（未使用道具，计数 0）。外部视觉同步 Forge 插件单独实测加载/5 hooks/vsock 打开（`run190-visual-sync-forge-load.*`；双端同步未测）。
6. **未补/边界**：LDN 双实例/真实联机交付仍未实测；面向新几何的通用自定义 GLSL pipeline 仍未实现（当前只改写既有 shader；自定义三角形走固定 scene shader 或 route hook 接管 NVN；LDN/代理/道具重放/脚本 shader 已由 M5-6–M5-9 补充，见对应小节）；详见 `P2-HELP-WANTED.md`。
7. **文件式 shader stage（PR #45 / run195）**：除本节的运行期回调/脚本 patch 外，还支持模组 `shaders/<shader-id>.<vert|frag|comp>.<after|replace>.glsl` 文件（内容寻址 ID、保留 stock 声明、binding/编译失败自动回退；Lua/WASM/native 通用）。执行顺序：本节 native 回调 + 脚本 patch 先改 stock → 文件 stage 再包装（`relink_stock_main()`=改后 stock）→ HDR/FSR/编译；详见 `RUNTIME-MOD-SHADERS.md`。

### M5-6 LDN/vsock 虚拟局域网广播网络：`rm.net_ldn_*` / `rm_native_net_ldn_v1`（run191）

> 用于跨玩家/跨实例的模组同步（参考 `MHGURecomp-Multiplayer-Visual-Sync` 的 MSYNC：UDP 47350、255.255.255.255、mod_id/slot 自过滤）。
> 与 `rm.net_*`（宿主 OS socket）不同，这一族走**游戏自己的 vsock/LDN 虚拟局域网**（`nn::socket` 同一链路），因此能与 LDN 大厅里的其它玩家互通。

#### 查询本机 LDN 状态

在游戏线程查询即可，无需分配 socket、占用 UDP 端口或发包。断开、重新入房或修改设置后重新读取。

- Lua 调用 `local s, err = rm.net_ldn_status()`。成功时 `s` 是下表所列的 table，接口不可用时返回 `nil, err`。兼容旧版可先判断 `if rm.net_ldn_status then ... end`。
- WASM 导入 `rm_net_ldn_status_v1(&s)`。包含 `rmod_wasm.h` 和 `runtime/mod_ldn_status.h`，使用 4 字节对齐的可写缓冲区。引用新导入的模块需要支持该导入的宿主。
- Native 按需解析独立导出 `rm_native_net_ldn_status_v1(api, &s)`，声明见 `runtime/mod_native_net.h`。原有 `RmNativeNetLdnV1` 表和 `RmHostApi` 布局不变。
- 两个 C 入口均先初始化 `RmNetLdnStatusV1 s = {.size = sizeof s};`，结构体共 28 字节。读取成功返回 0，离线也能读取。宿主未绑定 LDN 或参数无效时返回 -1，输出保持原值。检查返回值后再使用结果。

| 字段 | Lua / C | 含义 |
|---|---|---|
| `connected` | boolean / uint32_t | 已创建 LDN 网络或加入网络。独自建房也为真，无法据此判断其他猎人是否在场。 |
| `lag_compensation` | boolean / uint32_t | 本机当前的 `[Multiplayer] LagCompensation` 开关。不能推断对端设置、协商状态或伤害是否结算。 |
| `local_ip` | string / char[16] | 本机在游戏虚拟网络的 IPv4 点分地址，离线或暂不可用时为空串。可辅助过滤本机广播回送。地址可能复用，不能用于身份认证或推断猎人槽位。 |

#### 查询当前联机任务的猎人

在游戏线程回调中按需查询。无需创建 socket，查询不会发包、修改角色或注册钩子。接口只读 GU 1.4.0 当前联机任务的本机视图。

- Lua 先判断 `if rm.quest_party then ... end`。调用 `local p, err = rm.quest_party()`，有结果时返回下表字段。任务暂不可用时返回 `nil`，调用上下文错误时返回 `nil, err`。
- WASM 包含 `rmod_wasm.h` 和 `runtime/mod_quest_party.h`，调用 `rm_quest_party_v1(&p)`。使用 4 字节对齐的可写缓冲区。导入该函数的模块需要新版宿主。
- Native 包含 `runtime/mod_native_net.h`，按需解析独立导出 `rm_native_quest_party_v1(api, &p)`。旧宿主可以跳过此功能。`RmHostApi` 和 `RmNativeNetLdnV1` 布局不变。

C 端初始化 `RmQuestPartyV1 p = {.size = sizeof p};`，所有字段为 32 位无符号整数，结构共 100 字节。返回 0 才可使用结果。返回 1 表示未联网、非任务状态、换区中或席位与角色数据尚未稳定，返回 -1 表示参数、缓冲区或调用上下文错误。失败不改输出。断线、任务结束和成员变化时丢弃旧结果。

| 字段 | 说明 |
|---|---|
| `quest_id` | 任务编号，可重复，不能单独标识某次出发。 |
| `local_seat` | 0 到 3，与房主、存档位置、虚拟地址无对应关系。 |
| `connected_mask` | 位 i 标记游戏已登记网络成员的席位。 |
| `ready_mask` | 位 i 标记可读取角色字段的席位。包含本机。途中加入和加载中的成员可能只有连接位。 |
| `members` | 固定 4 项。席位 i 对应 C 的 `members[i]` 和 Lua 的 `members[i+1]`。 |

无连接的席位全零。有连接时 `member_id` 是该次连接的游戏成员键，只用于与本地队伍记录交叉核对，不能鉴别发包者。仅对就绪席位读取 `actor`（本次回调内的客体地址，勿缓存或发往网络）、`weapon`（武器类别）、`area`（角色所在区）和 `alive`（HP 大于零，Lua 布尔值）。需要同区显示的模组还要比较自己和对方的区域并处理死亡、中断和消息过期。

#### LDN 数据报

- Lua（`sdk/runtime-mod`，`rmod_check` 已收录）：
  ```lua
  local h, port = rm.net_ldn_open(47350)                 -- 绑定 UDP 端口（0=临时）；handle 1..16；失败 nil,err
  local n = rm.net_ldn_send(h, 'payload')                -- 广播到绑定端口（255.255.255.255 / ldn_broadcast_ip）
  local m = rm.net_ldn_sendto(h, '169.254.1.2', 47350, data) -- 指定 IPv4
  local data, from_ip, from_port = rm.net_ldn_recv(h, 8000) -- 非阻塞；无包返回 nil（错误 nil,err）
  rm.net_ldn_close(h)
  ```
- WASM 继续支持 `rm_net_ldn_open(port)`、`rm_net_ldn_send(h,data,len)`、`rm_net_ldn_sendto(h,ip,iplen,port,data,len)`、`rm_net_ldn_recv(h,buf,max)` 和 `rm_net_ldn_close(h)`。
  - `rm_net_ldn_open_bound(port, &bound)` 返回正句柄，成功时写入实际绑定的虚拟端口（`int`）。传 0 自动分配。失败返回 -1，保留原输出值。
  - `rm_net_ldn_recvfrom(h, buf, max, ip, ipsz, &port)` 与 `rm_net_ldn_recv` 一样返回收到的字节数，0 表示空数据报，-1 表示队列为空，-2 表示错误。仅在返回值 ≥ 0 时写入来源虚拟 IPv4 字符串（含末尾 NUL）和端口（`int`）。可用 `rm_net_ldn_sendto` 定向回复，传入的 IP 长度不含 NUL。
  - 提供互不重叠的可写输出区，`max` 为 1 到 65535，`ipsz` 至少 16。无效输出区不会打开套接字或取走数据报。地址和端口不保证玩家身份。要兼容缺少这两个新导入的旧宿主，请继续用原有接口。
- Native：可选导出 `rm_native_net_ldn_v1`（getter；`RmNativeNetLdnV1` 48B，`abi==1`；`runtime/mod_native_net.h`）：`open(api,port,&bound)`→handle/-1、
  `send(api,h,data,len)`（广播）、`sendto(api,h,ip,port,data,len)`、`recv(api,h,buf,max,from_ip,ipsz,&from_port)`（>=0 字节/0 空包/-1 无包/-2 错误）、`close(api,h)`。
- 语义/边界：实际交付需要双方处于同一 LDN 网络/大厅（离线时 `send` 仍返回长度但 `ldn_send` 丢弃、`recv` 无包；`open`/本地绑定始终可用）；
  广播会回送本机 socket（需自过滤）；无认证/加密（同 LDN 信任域）；payload ≤65504；每 mod ≤16 句柄；`recv` 非阻塞，在 `host.frame`/hook 中轮询；
  多个 Runtime Mod 套接字绑定相同的实际端口时，模组诊断页列出端口、模组 ID 和各自的句柄。广播可送达多个匹配的套接字，单播最多送达其中一个。需要各自接收单播时请分配不同的端口。此提示允许有意共享广播端口，关闭或卸载后按当前绑定刷新，仅覆盖上述虚拟网络接口。
  同一页的「LDN 数据报」按当前套接字显示虚拟端口、模组 ID 和句柄。TX 是本机提交的包数，RX 是模组实际取走的包数，均含空包。详情中的字节数只计提交和复制的载荷。待收和队列峰值按包计。队列满丢弃只统计本地接收队列满时丢弃的包，截断读取只统计接收缓冲区小于数据报的次数。两者均不能用来推断端到端丢包率。查看不取包，关闭后该行消失，重新打开从零计数。启用 `MHGU_LOG_NET=1` 时，关闭套接字会在日志中留下一条同口径的摘要。
  模组卸载/回滚/关停自动关闭 socket。`rm.net_ldn_*` 与宿主 OS socket 的 `rm.net_*` 并存。
- 验证：run191 无头 **1400 checks**（+7；假 ops 验证广播/单播/接收/关闭/错误与 Lua fixture）；真实游戏 open(47350)=1/send=4/sendto=6/recv=nil/close=true、城镇正常；
  **双实例/真实联机交付未实测**。证据 `evidence/p2/run191-ldn-net.*`。

### M5-7 代理模型/资源 API：`rm.proxy_*` / `rm_native_proxy_v1`（run192，已验证帕利科副本可见）

> 参考 `MHGURecomp-Multiplayer-Visual-Sync` 的额外模型绘制序列（`get_resource` + 0xfd0 模型存储 + `0x9396a8/0x939da4/0x93b124/0x93992c/0x887660`）。
> **状态**：资源加载、模型初始化、骨架写入、绘制、销毁已实机跑通；**帕利科代理副本已在画面可见**（run192：真实 Palico 的 draw_model ctx 中、+1.5 x 平移；截图两个帕利科）。早先“不可见”是测试端 helper 误用：`float_from_u32` 是读地址接口，矩阵词应使用 `float_from_bits`/`shift_words`；帕利科等非 kind-map 模型应使用 `plain_skeleton/apply_plain_skeleton`。玩家 body 代理绘制调用成功（900 次），但截图中未单独辨认。
- Lua：
  ```lua
  local h = assert(rm.proxy_create(path))            -- opts: {type=0x23251c8, deps={{type=0x2324df0, name=path2}}}
  -- 在 game.actor.draw / game.model.draw_model 的 AROUND 回调里（游戏线程；ctx = call_arg(call,1)）：
  if rm.proxy_ready(h) then                          -- true 就绪 / false 资源加载中 / nil,err
    local obj = rm.proxy_model(h)                    -- guest model 地址，可用于 lib/model.lua
    model.apply_skeleton(obj, sk)                    -- kind/root/joint 世界矩阵
    model.set_masks(obj, m0, m1, m2)                 -- obj+0x110.. (可选)
    rm.proxy_draw(h, ctx[, {m0,m1,m2}])              -- 0x93b124(obj, ctx)
  end
  rm.proxy_destroy(h)                                -- 0x93992c + 0x887660 释放 + guest 存储
  ```
- WASM：`rm_proxy_create(name,len,type,deps_blob,deps_len)`（blob 每条 `<u32 LE type><u8 len><name>`，≤4 条）、`rm_proxy_ready`、`rm_proxy_model`、`rm_proxy_draw(h,ctx,masks*)`、`rm_proxy_destroy`。
- Native：可选导出 `rm_native_proxy_v1`（getter；`RmNativeProxyV1` 48B、abi=1；`runtime/mod_native_proxy.h`；导出 48→**49**）：`create/ready/model/draw/destroy`；资源类型常量 `RM_PROXY_RES_MODEL_DEFAULT=0x23251c8`、`..._ALT=0x2325210`、`RM_PROXY_RES_DEP=0x2324df0`。
- 语义/边界：每 mod ≤8 句柄、≤4 依赖；`type=0` 默认 `0x23251c8`；资源 `+0x50 & 1` 就绪前 `ready` 返回 false（在 hook/host.frame 轮询）；`ready/draw/destroy` 需游戏线程（hook/host.frame；无当前 CPU 会报错），`create` 可在 `rmod_init`；模型存储 0xfd0；`remove_mod_bits` 自动 best-effort 清理；`lib/model.lua` 增 `masks(model)/set_masks(model,m0,m1,m2)`、`float_from_bits/bits_from_float/shift_words(words,dx,dy,dz)`、`plain_skeleton(model)/apply_plain_skeleton(model,sk)`（非 hunter kind-map 模型：otomo/NPC/extra，普通 joint 数组 +0x494，root 多为单位阵、世界位置在 joint 平移行 +0x30；`float_from_u32` 是读地址旧接口，勿把矩阵词值当地址传入）。
- 验证：无头 **1405 checks**（+5；proxy fixture 3 + model helper 断言 2）；native/WASM fixture；真实游戏 run192：帕利科 `otomo\mod\ot147\o_body147`（14 joints、与真实模型同资源指针、基类 vtable、普通 joint 骨架、+1.5 x）在真实 Palico draw_model ctx 中**可见**（`P drawn=900`，截图两个帕利科）；玩家 body 代理（19 joints、kind 骨架、-1.5 x）`B drawn=900` 但截图中未单独辨认；`unmapped=0`、无错误。证据 `evidence/p2/run192-proxy.*`。
- 未验证/待办：真实多玩家同步/双实例；玩家 body 等 actor 类模型的独立可见确认；WASM 资源名/依赖构造的实机测试；Windows/Android。

### M5-8 道具效果调用/重放：`rm.call_point` / `rm_native_call_v1`（run193）

> 参考视觉同步的 ITEMFX 同步：hook `game.item.effect` 捕获 `(actor,b,c,d)`，本地槽位转发调用，远端槽位先扣住原生调用、收到事件后用**原始函数**重放一次（不能重新进入自己的 AROUND hook）。
- Lua：`rm.call_point(name, args[, opts])`：
  - `name`：已注册命名点（如 `"game.item.effect"`、`"game.model.draw"`）；`args`：0..8 个 u32 的 table；返回 **r0**（整数），失败 `nil, err`。
  - `opts.original` 默认 **true**：绕过该入口的全部 hook（RM AROUND/BEFORE/AFTER、Forge detour、端口 hook），直接运行游戏函数本体（重放语义）；
    `original=false`：走正常 hook 链（会进入自己的 AROUND 等）。
  - 只能在游戏线程的 hook/`host.frame` 等回调中调用（无当前 CPU 报错）；不经过 `call_next`，可在事件里独立调用。
  - 典型用法：
    ```lua
    rm.hook('game.item.effect', rm.AROUND, 50, function(call)
        local a,b,c,d = rm.call_arg(call,0), rm.call_arg(call,1), rm.call_arg(call,2), rm.call_arg(call,3)
        rm.call_next(call); local res = rm.call_result(call)   -- 本地：正常执行
        pending = {a,b,c,d}                                    -- 远端：保存参数、不调 call_next（扣住）
    end)
    rm.event('host.frame', function()
        if pending then local a,b,c,d = table.unpack(pending); pending = nil
            local r, e = rm.call_point('game.item.effect', {a,b,c,d})   -- 原始函数重放；不触发上面的 hook
        end
    end)
    ```
- WASM：`rm_call_point(name, name_len, args*, argc, original, out*) -> int`（0 成功/-1 错误；`out` 可空，写 r0）。
- Native：可选导出 `rm_native_call_v1`（getter；`RmNativeCallV1` 24B、abi=1；`runtime/mod_native_call.h`；导出 49→**50**）：
  `call_point(api,name,args,nargs,original,out)`、`call_addr(api,addr,args,nargs,original,out)`（0/-1；`out` 可空）。
- 边界：本节的 `rm.guest_call`/`rm.call_point`/`rm_native_call_v1` 是遗留的 ≤8 个 u32 / 只回 r0 接口（浮点另用 `guest_call_fp`），保持兼容不变；不能调用非 recompiled 函数入口；重放 `original=true` 会绕过所有 hook，请自行保证参数/状态有效。**无参数个数/类型/返回限制的 raw 全帧调用见 §M5-12（`rm.guest_call_raw`/`rm.call_point_raw`/`rm_native_guest_call_raw_v1`）；hook 内任意栈参数、VFP 与 r1-r3/多返回见 §M5-12 的调用帧扩展（`rm.call_arg` 4..4099、`rm.call_*_vfp`、`rm_native_call_frame_v1`）。**
- 验证：无头 **1409 checks**（+4；`call-point-test` 在 `host.frame` 中：`original=true`→0xABCD 且 `g_original_calls==1`、`original=false`→走 `rt_dispatch`、未知点名/9 参数报错；native/WASM fixture；ABI 24B）；真实游戏 run193（quest 101：`wheel` 选道具 + `act ItemUse`）：`game.item.effect` 捕获/`call_next`、inline 与 `host.frame` replay（original=true）均 `events_after=1`、`original=false` 调用后 `events_after=3` 且 `itemfx #3 in_replay=true`；无错误、用药正常。证据 `evidence/p2/run193-itemfx-replay.*`。
- 未验证：真实双玩家 ITEMFX 同步；WASM/native `call_point` 实机；浮点/多参数游戏函数；Windows/Android。

### M5-9 Shader 脚本接口（Lua/WASM）：`rm.shader_override` / `rm.shader_patch` / `rm.shader_clear`（run194）

> native 仍用 `rm_native_render_v1`（GLSL 回调 + NVN route hook，run190）；Lua/WASM 不能注册 C 回调，提供**静态** GLSL 改写：
> 另有 PR #45 文件式 stage 编辑（`shaders/<hash>.<stage>.<after|replace>.glsl`，保留 stock 声明/自动回退，Lua/WASM/native 通用；run195）；与本接口顺序：本接口/native 回调先改 stock，文件 stage 再包装；见 `RUNTIME-MOD-SHADERS.md`。
- `rm.shader_override(stage, code_addr, glsl) -> handle`：用给定 Vulkan GLSL 整体替换该 shader（`stage` 0=VS/1=FS/5=CS；`code_addr` 为 guest shader code 地址，**0 = 该 stage 的所有 shader**；`glsl` 1..1048575 字节）。
- `rm.shader_patch(stage, code_addr, old, new[, {all=true}]) -> handle`：把翻译后 GLSL 中的 `old`（1..65536 字节）替换为 `new`（0..65536；空串=删除）；默认只替换第一处，`all=true` 全部；`code_addr=0` 对该 stage 全部 shader 生效。
- `rm.shader_clear(handle) -> true`：移除本 mod 的 action（**已编译 program 不受影响**；之后新编译的 shader 不再应用）；模组卸载/回滚自动清理。
- WASM：`rm_shader_override(stage, code, source, source_len)`、`rm_shader_patch(stage, code, old, old_len, new, new_len, all)`、`rm_shader_clear(handle)`（返回 handle≥1 / -1、0 / -1）。
- 发现 shader code 地址：启动加 `MHGU_SAVE_GLSL=1` → 翻译后 GLSL 写到 `<cwd>/build/glsl/<code>_<vs|fs|cs>.glsl`（从 `build/` 启动则在 `build/build/glsl/`；文件名前缀即 `code_addr`）。
- 执行顺序：`rm_render_transform_glsl` 中先按注册顺序应用脚本 action（override/patch，可多个 patch 叠加），再链式调用 native `shader_transform_add` 回调；之后仍走 HDR wrap / FSR / `MHGU_GLSL_OVERRIDE` / 编译。可在 `rmod_init` 注册（必须在 shader 首次编译前）；`clear` 不回改已编译 shader。
- 约束：必须保持原 shader 的 uniform/纹理/attribute/varying 接口（不可增删绑定）；整体 override 需自备完整 GLSL；stage 可用 0/1/5；compute 未实机；route hook 仍仅 native。
- 验证：无头 **1420 checks**（+11；`shader-script-test`：patch + wildcard patch + override + 不匹配 + clear 后失效；错误路径；WASM fixture）；真实游戏 run194（town）：`shader-probe` 注册 `patch(1,0x7af34100,...)` + `override(1,0x7af72800, dump原文+注释)` → 日志 `[shader] mod script override: stage 1 code 7af72800 -> 5145 bytes`、`[shader] mod script patch: stage 1 code 7af34100 (1 occurrence, 4564 bytes)`、`clear=true/true`；无 shader/render error、画面正常；`7af34100` 在该镜头无可见变化，`rm.shader_*` 的可见改色/描边仍未单独验证。可见 shader 修改已由文件式 stage（PR #45：`.after` 整屏红、`.replace` 整屏绿，run195）验证；两者可同场（run195 日志三条均 applied）。证据 `evidence/p2/run194-shader-script.*`、`evidence/p2/run195-pr45-merge.txt`。

### M5-10 虚拟按键（通用指针轨迹）：`rm.touch_button_*` / `rm_touch_button_*` / `rm_native_touch_button_v2`（run201；0.28 的初版已撤回）

> **通用原则**：按钮不是“开关/固定功能键”，而是一个**被捕获的命中区域**（触屏手指或桌面左键）。捕获后指针可移到任意位置；模组轮询轨迹与边沿，自己在 `host.frame` 里实现开关、滑块、摇杆、轮盘扇区等任意语义。0.28.0-preview 的旧版仅 `down/pressed` 且 `visible=false` 同时禁用命中，已随该预览版撤回；本版为 v2。
- Lua：
  - `rm.touch_button_add(spec) -> handle`；`rm.touch_button_set(handle, spec)`（部分更新）；`rm.touch_button_remove(handle)`；`rm.touch_button_state(handle)`。
  - `spec`：`x,y` 窗口比例中心；`size` 直径/窗口高（0.02..0.90）；`opacity` 0..1；`label`（UTF-8 1..63B，默认 `id`/"Button"）；
    **`visible`**（默认 true，宿主是否画默认圆钮）、**`hit`**（默认 true，是否可命中/捕获；`visible=false,hit=true`=隐身触控区，模组用 HUD 自绘轮盘；`visible=true,hit=false`=仅展示）；
    `buttons`（可选游戏键 `A/X/Y/ZL/...` 以 `+`/`,` 连接；空=纯手势）；`id` 可选。
  - `state` → 表：`down`（当前有捕获指针）、`pressed`（按下沿）、`released`（最后指针松开沿）、`canceled`（取消沿）、`visible`、`hit`、`inside`（主指针是否仍在按钮圆内）、`pointers`（捕获指针数）、`x,y`（主指针当前位置，窗口比例）、`start_x,start_y`（按下点）、`dx,dy`（`(x-start_x)*aspect`, `y-start_y`，高度单位；便于 `atan2`/半径算扇区）。**三个沿在 `state` 读取后清零**；主指针=最早仍按住的指针，移出/松开后由下一指针接替。
- WASM：`rm_touch_button_add(label,label_len,buttons,buttons_len,x,y,size,opacity,visible,hit)`；`rm_touch_button_set(handle,label,label_len,buttons,buttons_len,x,y,size,opacity,visible,hit)`（全量）；
  `rm_touch_button_remove(handle)`；`rm_touch_button_state(handle)` → -1 或 flags（bit0 down,1 pressed,2 released,3 canceled,4 visible,5 hit,6 inside；读后清沿）；
  `rm_touch_button_state2(handle, double *geo, unsigned *pointers)` → flags（同上；`geo[0..5]=x,y,start_x,start_y,dx,dy`；`pointers` 可空；读后清沿）。
- Native：`rm_native_touch_button_v2`（getter；`RmNativeTouchButtonV2` 40B、abi=2；`RmTouchButtonSpecV2` 56B（flags bit0 visible / bit1 hit；version=2）；`RmTouchButtonStateV2` 40B（size, flags=bit0 down,1 pressed,2 released,3 canceled,4 visible,5 hit,6 inside, pointers, reserved, x,y,start_x,start_y,dx,dy）；`runtime/mod_native_touch.h`；导出 50→**51**）。0.28 的 v1 已随撤回移除。
- 宿主：`runtime/touch_buttons.c/.h`（注册/命中/每按钮最多 16 个捕获指针/主指针轨迹/3 个沿/owner 清理）；`host_input.c` Android/OHOS 手指 + 桌面左键捕获，移动被按钮消费（不转给游戏/镜头），松开任意处释放；菜单/输入/聊天/布局编辑/FocusLost → 释放并给 `canceled` 沿；`b/script_b` 与 `host_input_scripted_held` 仍把按住按钮的 `buttons` 作为 scripted 手柄输入；`touch_hud.cpp` 只画 `visible` 的按钮；`overlay.cpp` 独立于 `[Touch] Enable`；卸载/回滚自动清理。
- 验证：`tests/test_touch_buttons.c`（`make test-touch-buttons`）；无头 1474（Lua `touch-button-test` 轨迹/沿/隐身/仅展示/按键位/取消/移除 + native/WASM fixture + ABI 40/56/40）；真实游戏 run201 轮盘探针（`visible=false,hit=true`，按→移动→F12→松开）：`wheel OPEN ... raw_points=1 raw_events=1`、`TRACK ... dx=0.12 ... sector=right`、`TRACK ... dy=-0.13 ... sector=up`、`CLOSE sector=up`；`evidence/p2/run201-*`。
- 未验证：Android/OHOS 真机多指/真实触屏；WASM/native 实机；与内置触控/菜单手势重叠；坐标按窗口比例（不随 4:3 黑边自动对齐）。

### M5-11 原始触摸/指针流：`rm.touch_points` / `rm.touch_events` / `rm_touch_points` / `rm_touch_events` / `rm_native_touch_stream_v1`（run201）

> 与虚拟按键互补的**通用手势底座**：不依赖任何按钮，模组可在屏幕任意位置做轮盘/滑块/摇杆/滑动。Android/OHOS 真实手指（source=0）与桌面左键鼠标（source=1）都进入同一流；仅非菜单/非输入/非聊天/非布局编辑时投递（状态切换/reset 清空）。
- Lua：`rm.touch_points() -> {{id, source="touch"|"mouse", x, y, start_x, start_y, dx, dy}, ...}`（当前按住指针，≤10）；`rm.touch_events([max]) -> {{id, source, phase="down"|"move"|"up"|"cancel", x, y, start_x, start_y, dx, dy}, ...}`（自上次读取起的队列，64 环形；`max` 1..64 默认 32；未读保留）。坐标窗口比例；`dx=(x-start_x)*aspect`、`dy=y-start_y`。
- WASM：`rm_touch_points(double *out,int max)` 每行 8 doubles（id,source,x,y,start_x,start_y,dx,dy）；`rm_touch_events(double *out,int max)` 每行 9 doubles（+phase）；返回条数/-1。
- Native：`rm_native_touch_stream_v1`（24B、abi=1；`RmNativeTouchStreamV1{size,abi,points,events}`；`RmTouchPointV1` 32B、`RmTouchEventV1` 36B；`runtime/mod_native_touch_stream.h`；导出 51→**52**）。
- 与虚拟按键关系：手指/鼠标按下虚拟按钮时，原始流照常收到同一指针（可只用按钮轨迹，或只用原始流，或叠加）；`rm.input_touch` 仍是旧的“鼠标模拟触控”查询，与本流独立。
- 验证：`test_touch_buttons.c` points/events/取消/64 环/reset；无头 `touch-stream-test`（`rm.touch_points`/`rm.touch_events` 读鼠标 down/move/up）+ native/WASM fixture；真实游戏 run201 轮盘探针 `raw_points=1 raw_events=1`；`make ci` 1474 / leak 1474·1283 / gu / settings-panel；导出 **52**。
- 边界：Android/OHOS 真机触屏未测；溢出丢最旧 64 条；最多 10 个原始指针；仅活动游戏输入状态（菜单/聊天/输入/布局编辑/FocusLost 清空并暂停投递）。

### 目标轮 19：`game.model.stage_draw` 独立实机验证（run64）

- 探针 `scripts/real/mods/stage-probe` 同时挂 `game.model.stage_draw`（0x71bed0）BEFORE/AFTER：
  - 进镇/加载阶段统计 `stage_before=stage_after=286`（每帧/阶段回调成对，随后任务切换仍触发）；
  - 真实 stage 模型实例：`stage\v06\v06a00\v06a00-a01..c20`（resource=0x1b8feb20 等）、`stage\m01d\m01a03d\m01a03d-k01` 等；
    均 `parent=0`、`joint_count=0`（stage 模型无骨骼，与猎人/武器模型不同）、resource 有效（+0x08 路径）；`stage_draw` 与
    `game.model.draw`（0xa94ff0）是独立命名点，BEFORE/AFTER 均真实触发。
  - 证据日志 `.work/p5-real/run64/log.txt`（历史工作区日志，未入库）。
- M4 icon 追加（run65）：hook `f_c4fb58(element, rect)` 的 BEFORE，把等于 LS rect（196,324..224,352）的 rect 改成 GS
  rect（0,324..28,352），日志命中 `element=0xc3b84b0` 一次；但装备详情截图 `.work/p5-real/run65/icon.png`（历史工作区截图，未入库）可见图标仍为 LS →
  可见图标不是通过这条 `f_c4fb58`/rect 路径绘制（或另有缓存/元素）；图标替换仍未实机证明，下一步需定位装备详情图标绘制函数
  （文本/纹理/自定义 draw），探针 `scripts/real/mods/icon-test/`。**（以上为 run65 历史调查；后续 M4-3 已实现图标替换，当前状态见本文
  “可见图标替换”与“公会卡”章节。）**

<a id="guest-call-raw"></a>
### M5-12 Raw 全帧调用与 hook 调用帧扩展：`rm.guest_call_raw` / `rm.call_point_raw` / `rm_native_guest_call_raw_v1` / `rm_native_call_frame_v1`（2026-12-30）

> 目标：去掉 guest 调用包装层的参数个数/类型/返回限制，提供与 Forge native detour 同等的自由度。旧接口（`guest_call`/`guest_call_fp`/`RmGuestCall`/`rm_native_call_v1`/`call_arg` 0..7/`rm_native_call_f32/f64`）全部保持不变；新增能力均为可选导出 / 新 Lua 函数 / 新 WASM 导入，不改 v17/992B 表。

#### M5-12.1 Raw 全帧直接调用（P0）

- **Native 可选导出**：`RM_NATIVE_EXPORT int rm_native_guest_call_raw_v1(const RmHostApi *api, const RmGuestCallRawV1 *in, RmGuestResultRawV1 *out);`（getter 不需；`runtime/mod_native_guest_raw.h`，由 `runtime/mod_native.h` 自动包含；按名 `dlsym`/`GetProcAddress` 解析为 `RmGuestCallRawFnV1`；名称宏 `RM_NATIVE_GUEST_RAW_V1_NAME`；`abi` 由 `version=1` 表达）。导出 63→**65**（本导出 + `rm_native_call_frame_v1`）；v17/992B、v13/944B 与既有可选导出布局不变。
- 结构（64 位宿主；`tests/test_native_abi.c` 锁定大小/偏移）：
  - `RmGuestCallRawV1` **304B**：`size`(0)、`version`(4)、`flags`(8)、`addr`(12)、`r[4]`(16；r0-r3)、`stack_words`(32)、`reserved`(36)、`stack`(40；`const uint32_t *`，宿主指针，仅 `stack_words>0` 时非空)、`v[64]`(48；256B，完整 VFP/SIMD 文件原始 32 位词)。
  - `RmGuestResultRawV1` **288B**：`size`(0)、`version`(4)、`r[4]`(8；r0-r3)、`r12`(24)、`fpscr`(28)、`v[64]`(32；256B)。
  - 常量：`RM_GUEST_RAW_VERSION=1`；flags bit0 `RM_GUEST_RAW_ORIGINAL=1`（其它位保留必须 0）；`reserved` 必须 0；`RM_GUEST_RAW_MAX_STACK_WORDS=1048576`（4 MiB）；`RM_GUEST_RAW_STACK_INLINE_WORDS=4096`；`RM_GUEST_RAW_STACK_HEADROOM=0x8000`；`RM_GUEST_RAW_VFP_WORDS=64`。
- **语义**：
  - 调用任意 recompiled 函数入口（`dispatch_lookup` 校验）；`r0-r3` 来自 `in->r`；`stack_words` 个词写入 `SP+0..`（第 i 词在 `SP+4*i`，AAPCS/可变参数/64 位对/聚合均可由调用方排布）；`v[64]` 整体替换 256B VFP/SIMD 文件（s0-s63；d0-d31 为相邻两词；q0-q15 为四词；小端原始位模式）。返回 `r0-r3`、`r12`、`fpscr` 与完整 VFP/SIMD 文件。
  - 任意签名：64 位整数对、同构浮点聚合（HFA）、向量、结构体（含隐藏 sret 指针放 r0）、栈传参、变参均可表达；结构体/缓冲区放 guest 内存（`guest_alloc`+`guest_write_*`），guest 指针仍为 32 位 guest 地址。
  - `flags & RM_GUEST_RAW_ORIGINAL`：绕过该入口所有函数 hook（Runtime Mods BEFORE/AROUND/AFTER/REPLACE、Forge detour、端口 hook），走 `fnhook_call_original` 直接执行原函数（与 `rm.call_point(...,{original=true})`/Forge orig/replay 语义一致）；未置位走正常入口 hook 链。
  - 上下文：r4-r11/r12 从当前挂起 guest CPU 出发（callee-saved/scratch）；fpscr 输入为当前 CPU 值；其余 CPU 状态（flags/GE/TPIDR 等）继承当前 CPU；仅 `r0-r3`、`SP`、`LR`（置 0 返回哨兵）、`pc` 与 VFP/SIMD 文件被本次调用替换。
  - **栈**：`stack_words` 0..1,048,576（4 MiB），无 ABI 参数个数上限。≤4096 词且当前 guest SP 周围 64 KiB 已映射时，使用当前 SP 下方 32 KiB 区域：新 SP 16 字节对齐、SP 上方放栈词、SP 下方留 32 KiB 给被调函数；否则（大栈或调用方栈区不可用）从 guest arena 分配 `32 KiB + 4*stack_words` 临时块（SP 下方 32 KiB headroom），调用后释放。调用方栈区被覆盖的栈词在调用后恢复；SP 始终 16 字节对齐。上限仅受 guest 内存/64 MiB 共享 HLE 堆约束，分配失败返回 -1 并写 `last_error`。
  - **错误/校验**：`in/out` 为空、`in->size<304`、`in->version!=1`、`out->size<288`、`out->version!=1`、未知 flags、`reserved!=0`、`addr` 非 recompiled 入口、`stack_words` 超界、`stack_words>0 && stack==NULL`、非游戏线程（`guest_current` 为空）、arena 分配失败 → 返回 -1，原因在 `api->last_error`；`out` 不被修改、目标不执行。仅游戏线程的 hook/事件/动作回调可调用。
- **Lua**：`rm.guest_call_raw(addr, frame[, opts])` 与 `rm.call_point_raw(name, frame[, opts])`：
  - `addr`：recompiled 函数入口；`name`：已注册命名点（未知点名报错）。`frame`（表；省略/nil 视为全零）：
    - `r`：数组 `{r0, r1, r2, r3}`（1..4；缺省 0）；
    - `stack`：数组 `{word0, word1, ...}`（1 起始；键 1..1048576，稀疏表按最大键分配、缺省 0；每词 u32）；
    - `v`：数组 `{raw_word0, ...}`（键 1..64 对应 s0..s63，原始 32 位整数位模式；稀疏表可用）；
    - `f`：可选浮点便利字段，数组 `{s0_float, s1_float, ...}`（键 1..64；IEEE-754 binary32 写入对应 VFP 词）；
    - `d`：可选双精度便利字段，数组 `{d0_double, d1_double, ...}`（键 1..32；IEEE-754 binary64 两词写入对应 d 槽）；
    - 应用顺序 `v` → `f` → `d`（后者覆盖前者）；`original`（布尔，可选）可放 `frame` 或 `opts`，`opts.original` 优先。
  - 默认：`guest_call_raw` 的 `original=false`（走 hook 链）；`call_point_raw` 的 `original=true`（重放/原始语义，绕过 hook）。`opts` 必须是表（否则 `nil, err`）。
  - 返回表：`{ r = {r0, r1, r2, r3}, r12 = ..., fpscr = ..., v = {v0..v63} }`（`v` 为 64 个原始 32 位词，`v[1]`=s0）。失败返回 `nil, err`（错误文本来自宿主 `last_error`；frame/opts 类型/键/范围问题为 Lua 侧错误文本）。
  - 示例：`local res = rm.guest_call_raw(0x4FAFC4, {r={1,2,ptr,4}, stack={...}, f={1.5,2.5,3.0}, d={[3]=8.25}})`；`local orig = rm.call_point_raw('game.item.effect', frame)`（默认绕过 hook）。
- **WASM**：`rm_guest_call_raw(addr, r, stack, stack_words, v, flags, out)` 与 `rm_call_point_raw(name, name_len, r, stack, stack_words, v, flags, out)`（均返回 0 成功/-1 错误）：
  - `r`：指向 4 个 u32（可 0=全零）；`stack`：`stack_words` 个 u32（`stack_words==0` 时可 0；最大 1,048,576）；`v`：64 个 u32（可 0=全零）；`out`：**70 个 u32** = r0-r3（0..3）、r12（4）、fpscr（5）、v0..v63（6..69）。全部指针为 WASM 线性内存地址，按 `[ptr, ptr+size)` 严格校验（`wasm_buffer`，越界返回 -1 且不留下 WAMR 异常）；`flags` 显式（`RM_GUEST_RAW_ORIGINAL=1`；`call_point_raw` 重放请传 1，`rm_guest_call_raw` 走 hook 传 0）。`RM_GUEST_RAW_MAX_STACK_WORDS`/`RM_GUEST_RAW_ORIGINAL` 在 `rmod_wasm.h` 提供；Lua 的 `f`/`d` 便利字段在 WASM 无对应（模块自行把 float/double 位写入 `v` 数组）。`rmod_wasm.h` 新增声明；`test_rmod_check.py::test_bindings_match_sdk` 校验头文件与宿主导入表一致。
- **错误示例**：`rm.guest_call_raw(0xDEADBEEF, frame)` → `nil, "... is not a recompiled function entry"`；`rm.call_point_raw('no.such.point', frame)` → `nil, "unknown named point ..."`；`frame.r` 超过 4 项或键非法 → `frame.r keys must be integers 1..4`；非表 frame/opts → `frame must be a table`/`opts must be a table`。

#### M5-12.2 Hook 调用帧扩展（P1）

- **栈参数索引扩展**：`rm.call_arg`/`rm.call_set_arg`（Lua）、`rm_call_arg`/`rm_call_set_arg`（WASM）、`api->call_arg`/`api->call_set_arg`（native）与 `rm_native_call_frame_v1.arg/set_arg` 接受索引 **0..4099**：0..3 = r0-r3；4..4099 = `entry_sp + 4*(idx-4)` 的入口栈词（最多 4096 词，`RM_CALL_STACK_ARG_MAX=4096`）。每次栈访问用 `kernel_mapped(addr,4)` 校验；越界报 `... out of range (0..4099)`，未映射报 `... not mapped`。旧 0..7 语义/冲突文本不变。
- **多寄存器返回**：新增 `result` r1-r3 捕获（`call.result_r[3]`）并随 hook 链结束应用到 live CPU `r1-r3`（r0 仍走 `result`）；`rm.call_result(call[, idx])`/`rm.call_set_result(call, value[, idx])`（`idx` 0..3，缺省 0，kwargs 保持旧调用形态）、WASM `rm_call_result_r(call, idx)`/`rm_call_set_result_r(call, idx, value)`、native `rm_native_call_frame_v1.result/set_result(api, call, idx, ...)`。AROUND 重复 `call_next` 恢复缓存的 r0-r3（首次 next 结果）。
- **VFP/SIMD 原始词**：`rm.call_arg_vfp(call, idx)`/`rm.call_set_arg_vfp(call, idx, word)`、`rm.call_result_vfp(call, idx)`/`rm.call_set_result_vfp(call, idx, word)`（Lua）；WASM `rm_call_arg_vfp`/`rm_call_set_arg_vfp`/`rm_call_result_vfp`/`rm_call_set_result_vfp`；native frame `arg_vfp`/`set_arg_vfp`/`result_vfp`/`set_result_vfp`。`idx` 0..63 对应 s0-s63 / d0-d31 / q0-q15 的原始 32 位词；直接读写 live CPU 的 VFP 文件：
  - **参数访问**：BEFORE、AROUND 调 `call_next` 之前、REPLACE 可读写（REPLACE 写入不参与返回值）；AFTER 或 AROUND 调 next 之后拒绝（`VFP argument is not live ...`）。
  - **结果访问**：AFTER、AROUND 调 next 之后可读写；AROUND 调 next 之前与 REPLACE 只允许写（短路/不调 next/REPLACE 提供结果）；其余阶段读取拒绝（与旧 `rm_native_call_f32/f64` 阶段规则一致）。指令 hook 无调用帧，VFP 与结果索引接口一律拒绝。
  - 写入直接生效于 live CPU VFP 文件（单次 next/REPLACE/AFTER 流程下完整 VFP 输出生效）；重复 `call_next` 沿用既有缓存（r0-r3 + d0），其余 VFP 词保留 handler 写入，不额外快照每层 256B。
- **Native 可选导出**：`RM_NATIVE_EXPORT const RmNativeCallFrameV1 *rm_native_call_frame_v1(void);`（getter；`runtime/mod_native_call.h`；**72B** = `size,abi` + 8 个函数指针；`abi=1`，`RM_CALL_FRAME_API_VERSION=1`，名称宏 `RM_NATIVE_CALL_FRAME_V1_NAME`；`tests/test_native_abi.c` 锁定偏移）。字段顺序：`arg, set_arg, result, set_result, arg_vfp, set_arg_vfp, result_vfp, set_result_vfp`，每个 `(api, call, index, ...)` 返回 0/-1；旧 `api->call_arg`/`call_result`/`rm_native_call_f32/f64` 保持原签名与 0..7/r0/d0 语义（`api->call_arg`/`call_set_arg` 同步接受 0..4099）。
- **阶段/冲突/边界**：调用帧只在当前 native/Lua/WASM hook 回调内有效（伪造/过期句柄、错误阶段、越界索引返回 -1 并写错误）；VFP 参数/结果写入与 require 的栈参数不写 `RM_CONFLICT_HOOK_WRITE` 行（`rm_native_call_f32/f64` 旧行为）；r0-r3、前 64 个栈词（索引 4..71）与 result r0-r3 使用读写合并/冲突跟踪：`[r0..r3]`、`[entry_sp+0..]`、`[result]`、`[result.r1..r3]`；更深的栈词（72..4099）与 VFP 为 last-write-wins（读-改-写自然组合，不记录冲突）。`RmCall` 内部新增 `result_r[3]`/`track[12]`/`xtrack[64]`，非 mod ABI；`frames[]` 增 `cached_r[3]`。旧冲突文本/计数用例保持通过。
- **验证（Linux 无头，2026-12-30）**：
  - `tests/test_native_abi.c`：`RmGuestCallRawV1` 304B、`RmGuestResultRawV1` 288B、`RmNativeCallFrameV1` 72B 及全部字段偏移/常量断言；v17/992B 不变（`make test-native-abi` 通过）。
  - `test-runtime-mod`（LuaJIT + Lua54 双后端，WASM 开启）：**2538 checks / 0 failures**（较合入前 2467 +71：`test_guest_call_raw` 直调/Lua fixture、`test_hook_frame_ext`、native-p4、wasm-raw、ABI 数量断言）。覆盖：12 词栈（r0-r3/64 位对/guest 结构体/浮点+双精度+VFP 深词/多返回/r12/fpscr）、5000 词 arena 栈、家栈恢复、全部校验错误且输出不变；Lua `guest_call_raw` 走 BEFORE hook vs `call_point_raw` 默认 original 绕过 vs `original=false`、`guest_call_raw(...,{original=true})`；native BEFORE/AROUND/AFTER 混合旧 `call_arg`+frame+VFP+r1-r3 结果与 original 绕过；WASM 同名导入、NULL r/v、边界/越界指针（不污染实例）与错误；hook 栈索引 10/14/15、未映射 1028、越界 5000、VFP 阶段拒绝、repeated next 缓存、AFTER 修改 r0/VFP。
  - `tests/native_p4_mod.c` 的 raw/call-frame 断言、`tests/wasm_raw_mod.c` 编译进 `wasm-raw` 夹具（`make test-runtime-mod` 构建）；`rmod_check` KNOWN_API 新增 `guest_call_raw`/`call_point_raw`/`call_arg_vfp`/`call_set_arg_vfp`/`call_result_vfp`/`call_set_result_vfp`（`test_rmod_check` 通过）。
  - `tools/check_host_symbols.py` 导出清单 **63→65**（本批）；PR #79 再加 `rm_native_town_query_v1`/`rm_native_town_request_v1` → 当前 **67**；`make test-docs-links` 见 §M5-12.3/STATUS。
- **限制/未验证**：真实游戏实机（raw 调用游戏函数、结构体返回、VFP 参数/结果、hook 多返回）尚未跑；WASM/native 实机未测；Windows/Android 未测；`rm.call_result` r1-r3 只在 hook 链内有效；重复 `call_next` 仅恢复 r0-r3 与 d0（见上）；跨平台的 AAPCS 变体（如软浮点/非 AAPCS-VFP 函数）需调用方按实际 ABI 排布 r/stack/v；栈上限 4 MiB 且共享 64 MiB HLE 堆；VFP/SIMD 字序按宿主小端（当前所有支持平台 x86_64/arm64）。旧 `guest_call`/`call_point` 的 ≤8 参数/只回 r0 限制保留，raw 是完整自由路径。

---

## 8. Forge ↔ Runtime Mods 共享状态（opt-in，RM 侧/文件快照）

当前默认：**两个加载器独立**（§5.3.8 完全由 Relink 登记，不经过 Forge）。本文件描述按模组开发者反馈（`Relink_接口反馈_v1`）预留的
**自愿启用、宿主中介**的共享方式：**Forge 侧写快照、RM 侧只读**（不要两边各自推进蓄力/结算回槽）。

### 当前已实现（RM 侧）

- `rm.shared_set(key, value)` / `rm.shared_get(key)` / `rm.shared_delete(key)` / `rm.shared_exists(key)` / `rm.shared_keys()`（Lua；`key` 1..64 字符 `[A-Za-z0-9_.-]`，值 ≤64KiB；原子写临时文件+替换；文件位于 `runtime_mods/shared/<key>`）。
- 测试：`shared-test`（set/get/exists/keys/delete、非法 key、缺失值）→ `test-runtime-mod` **472 checks** 双后端。
- 语义：`shared_get` 缺失/非法时返回 `nil, err`；`shared_keys` 按名字排序；进程重启后保留；不跨网络同步。
- 辅助库：[`sdk/runtime-mod/lib/forge_snapshot.lua`](../sdk/runtime-mod/lib/forge_snapshot.lua)（RM 只读消费端）：`parse(raw)`、`read(rm, key)`、`is_current(snap, ctx)`；校验 `schema_version=1`、`quest_instance_id/seq/tick`、`end_reason`、旧 seq/旧 tick/换任务失效。`snapshot-test` 覆盖（488 checks）。
- 三后端：Lua `rm.shared_set/get/delete/exists/keys`；native ABI **v16** `api->shared_set/get/delete/exists`（`shared_get` 的缓冲用 `asset_free`）；WASM `rm_shared_set/get/delete/exists`（`rm_shared_get(key,kl,out,max)` 返回长度或 -1）。探针：`native_p4_mod`/`wasm_p4_mod` init 内校验（`native-p4`/`wasm-p4` 测试通过即覆盖）。
- 枚举：Lua `rm.shared_keys()`；WASM `rm_shared_list_count()`；Native `rm_native_shared_key_v1(api,-1,NULL,0)`。后两者先刷新当前线程的有序快照（至多 256 项），再用 `rm_shared_list_at(i,out,cap)` 或 `rm_native_shared_key_v1(api,i,out,cap)` 读取；下标从 0 开始，缓冲区需容纳尾零，成功返回键长，失败返回 -1。
- 限制：**Forge 侧尚无写入适配器**；当前是通用 KV + k=v 约定，版本/失效规则由生产/消费双方按下面约定执行。

### 建议 schema（Forge 写 → RM 只读，ux 快照）

反馈期望字段：

```
schema_version      int      快照格式版本（不匹配则忽略）
quest_instance_id   u64      本任务实例（换任务/回标题即失效）
seq                 u64      生产端单调递增；RM 丢弃 <= 已见 seq
tick                u64      生产端逻辑时钟（同一任务内单调）
actor_id            u32      猎人/角色实例 ID（稳定，不同对象槽可区分）
move_instance_id    u64      一次出招实例（同招多段共享；重放为新 ID）
slot                u8       动作槽/段
local_frame         u16      招式中局部帧
charge_tier         u8       蓄力档位
amp_active          u8       增幅/强化状态
gauge               s32      回槽/能量（仅生产端推进；RM 只读）
end_reason          u8       0 进行中 / 1 完成 / 2 取消 / 3 被打断
```
- 写入：生产端（Forge 适配器）将 `key=value` 行（推荐，纯文本、Lua/WASM/Forge 都易解析）写入 `runtime_mods/shared/<key>`（原子替换；key 固定如 `forge.snapshot.v1`，必须含 `schema_version=1`）：
  ```
  schema_version=1
  quest_instance_id=77
  seq=5
  tick=100
  actor_id=3
  move_instance_id=9
  slot=2
  local_frame=12
  charge_tier=3
  amp_active=1
  gauge=42
  end_reason=0
  ```
  （也允许 JSON/二进制，但 `forge_snapshot.lua` 只解析 k=v。）
- 读取（RM 只读）：`local snap = assert(load(rm.asset_read('lib/forge_snapshot.lua')))(); local s, err = snap.read(rm); if s and snap.is_current(s, {quest_instance_id=myq, seq=last_seq, tick=now_tick}) then ... end`；**旧状态失效**：`end_reason != 0`、换任务、`seq` 不递增、`tick` 超过 `max_age_ticks`（默认 60）均返回 false；RM 不反写 gauge/结算。生产端停用/换区/任务结束应写 `end_reason != 0` 或停止更新。
- 生命周期：`seq` 单调（每快照 +1）；超过 1s（或 N 个逻辑 tick）未更新视为失效；`end_reason != 0` 后旧状态不可再用。
- 安全/独立：只共享显式数据（不共享指针/内部对象）；不启用时不产生任何共享；Forge 侧适配器可由 Forge 插件按上述 schema 写同一文件（若 Forge 写宿主文件受限，可改为 Forge 写 guest 共享块，RM 侧再读；需要双方约定并单独验证）。
- 状态：RM 侧 KV + 测试已完成（M3 部分）；Forge 适配器/实际联调由项目方/外部验证。

### 后续可做

- `schema_version` 校验辅助函数；guest 共享块（固定布局 + magic/version + 地址发布）供无法写宿主文件的 Forge 插件使用；真实 Forge 插件联调。
- native/WASM `shared_*` 与枚举已实现（见上：native ABI v16、WASM `rm_shared_*`/`rm_shared_list_*`、`rm_native_shared_key_v1`）；仍缺的是 **Forge 侧写入适配器** 与真实联调。

---

## 9. Optional Runtime Mods host exports: native resource interfaces, panel focus & scoped Forge companions

These optional exports are independent of the frozen Native API v17 table (see `RUNTIME-MODS-NATIVE-ABI-POLICY.md`).
**V18 B1.1 (2026-12-31)**: the host still supports the v17/v13 views unchanged and now also the 1016-byte v18 table
(§11). V18 adds two independent optional exports, `rm_mod_ready_v1` and `rm_mod_state_v1` (export count 67 → **69**);
they are available on v18 hosts and resolved by name like the exports below. `rm_native_lookup` works for v17 mods too.
For v17 mods include [mod_native_lookup.h](../runtime/mod_native_lookup.h) and call `rm_native_lookup(api, name)`
during initialization. On Android, SDL may load the host locally. The helper finds the module supplying
`api->asset_read`, reopens only an already loaded handle, and checks the symbol belongs to that module.
On glibc define `_GNU_SOURCE` before system headers for the same owner check. The helper is compiled into
your mod and works with existing v17 hosts. Rebuild old mods that relied on process-wide lookup.
Store any needed pointers for this mod's lifetime. Skip an unavailable optional capability. When a capability
is required, return a specific `rmod_last_error()` string and declare the native ABI range to avoid a v13 retry.
Nothing in `RmHostApi` v13/v17 changes. For `rm_native_register_content_v1` see §5.3.8 (one non-empty JSON batch per call, any number during init, each batch ≤ the fixed 1 MiB GU scratch; registering a controller is not required for multiple batches; not `rm_native_forge_v1`).

The Runtime Mods management page keeps each load failure with its own mod. Focus the mod's toggle for details,
including the selected native filename. A successful content submission queues a batch. Its separate
`register_content` row moves from pending to registered, rejected (return code and available adapter reason),
or adapter unavailable. A rejected batch does not unload the plugin or change its dependency status.
The startup loaded/failed counts still describe plugin initialization.

### Native provider discovery & guest arena statistics (PR #22; `runtime/mod_native_resources.h`)

Added in PR #22 (authored by Daozaa; merged after local review; Linux tests/valgrind re-run on merged master). Headers:
[`runtime/mod_native_resources.h`](../runtime/mod_native_resources.h). Both exports are optional: resolve by name and check for
`NULL` before calling.

**`rm_native_query_interface(const RmInterfaceQuery *query)`** — the reserved provider `@host` accepts
`render.camera` ABI 1 during initialization and runtime. See the [camera guide](SCENE-CAMERA.md).
For a manifest ID, native Mods can export
`rmod_query_interface(const char *name, uint32_t abi)` to publish their own APIs. For example Hunter Wardrobe publishes
`wardrobe.selection`, Anime Toon publishes `anime-toon.register`, Better Camera publishes its settings/extension tables.
- `RmInterfaceQuery { size, version=1, mod_id, name, abi, min_size }`; the consumer fills `size`, `version=1`, provider manifest
  `mod_id`, interface `name`, requested `abi` and minimum table size.
- The provider returns the header of a **static, immutable** table (`RmInterfaceHeader { size, abi }`), or `NULL`; the query
  callback should only select a table. Nested lookups from the provider query return `NULL`.
- The host consults a native provider only after successful initialization while it is active and callbacks are enabled
  (`mod_skip`/`failed` rejected), validates returned `abi == query->abi` and `table->size >= query->min_size`, and returns the
  borrowed table. Missing provider, unsupported request, invalid query fields, or shutdown returns `NULL`.
- Use the returned table synchronously on the game thread and look it up again before using it in another callback; the provider
  owns the table and specifies its functions. A direct call through the table does not create a host hook context. Declare a
  manifest dependency if the provider must exist during `rmod_init`.

**`rm_native_guest_arena_stats(RmGuestArenaStats *out)`** — snapshot of live/reusable Runtime Mod memory.
- `RmGuestArenaStats { size, version=1, live_bytes, live_blocks, reusable_bytes, free_blocks, largest_free }`; initialize `size`
  and `version=1`; returns `0` on success, `-1` for unsupported version/short buffer (without writing `out`).
- Counts cover the Runtime Mods arena across Mods and include the allocator's 64-byte rounding; `reusable_bytes` excludes
  unallocated space in the shared HLE heap, other HLE users' allocations and GPU memory. `rm_host_guest_alloc/free` now keep
  spans in address order, pick the smallest fitting free span (best-fit), split at capacity safely (reserve metadata before
  touching guest memory), coalesce adjacent free spans on free and remove their old entries; separate HLE allocations can still
  leave gaps.
- Validation: `tests/test_runtime_mod.c::test_guest_arena_stats` (split-at-capacity, coalescing, snapshot, HLE gap) and
  `test_native_query_interface` via `tests/native_p4_mod.c` provider (`rmod_query_interface`); Windows CI `check_host_symbols.py`
  exports updated to **32** (`rm_native_guest_arena_stats`, `rm_native_query_interface`).

### `rm_native_scene_submit_v1` (PR #23; optional depth-tested scene geometry)

`typedef int (*RmSceneSubmitFnV1)(const RmHostApi *api, const RmSceneBatchV1 *batch);` — resolved dynamically; not a v17
slot. Types/limits in `runtime/mod_native.h` (`RmSceneVertexV1` clip[4]+uv[2]+straight-alpha 0xRRGGBBAA, `RmSceneBatchV1`,
`RM_SCENE_VERSION_V1/ADDITIVE_V1/RADIAL_V1`, 16 batches/6144 vertices per mod, 64/24576 shared). Mods project their own
particles/trails/markers to homogeneous clip space (+Y up, 0<=Z<=W); the host copies data, depth-tests on the game's
existing scene color/depth attachments (no depth/stencil/destination-alpha writes), draws in submission order, consumes
at most once per frame, and drops unused data at present. The scene pass detector is deliberately conservative (full-RGB
writes + depth-tested blended draw on the same attachments before FXAA); unmatched scenes skip the effect; `0` only
means queued. No callbacks/shaders/GPU handles cross into the renderer. Details/sample:
`RUNTIME-MODS-NATIVE-ABI-POLICY.md` → "Optional depth-tested scene geometry (v1)"; tests `test_native_scene` /
`tests/native_scene_mod.c`; local Linux real run `docs/evidence/p2/run177-pr23-scene-fx-linux.png` (quest 404, 1280x720 1x,
`[vk] Runtime Mod scene: 3 vertices in 1 batches`, white additive triangle visible, no crash).

Additive batches may request `RM_SCENE_DEPTH_FADE_V1`. Textured fades can additionally request
`RM_SCENE_SOFT_EDGE_V1` to soften abrupt occlusion at opaque silhouettes. Both use `RmSceneDepthFadeV1`.
A textured batch can choose `RM_SCENE_CENTER_DEPTH_V1` to share the sampled pass without the neighboring
silhouette taps. It retains its original blend mode and any depth fade. Do not combine it with `RM_SCENE_SOFT_EDGE_V1`.
Older hosts can reject these flags. See the native ABI policy for the retry sequence and rendering limits.

Native callers can also submit a uint16 triangle list via `RM_SCENE_INDEXED_V1` and
`RmSceneIndexedV1`. Per mod, the 6144 limit counts input vertices. The expanded list shares a limit of
18432 vertices with ordinary draws and still counts against the frame-wide 24576. See the native ABI
policy for the layout and fallback. Lua uses the original non-indexed format.

WASM clients can use `rm_scene_submit_indexed_v1(flags, vertices, count, indices, index_count, depth_span)`
with the same limits. Pass 4-byte aligned vertices and 2-byte aligned zero-based uint16 indices.
The host adds the indexed flag and copies the expanded triangles on success (0). An invalid batch
returns -1 without publishing a draw. Modules targeting hosts without this import should keep using
`rm_scene_submit_v1`. The optional native rim parameters are not part of this import.

Native callers can submit an opaque surface's clip positions and signed octahedral view normals
via `RmSceneRimV1` with `RM_SCENE_RIM_V1 | RM_SCENE_INDEXED_V1 | RM_SCENE_ADDITIVE_V1`.
The renderer interpolates normals and evaluates view-dependent edge lighting per fragment.
The existing vertex and index budgets apply. Resolve the same submission function and handle
rejection, including on earlier ABI 17 builds. See the native ABI policy for an example.
Run197 (Linux real game, native probe): a mixed queue rendered a visible additive rim glow through
the regular depth test; a pure-RIM floating quad was discarded by the sampled-depth guard
(`abs(z-depth)>tol`), confirming that guard. Windows 1x/4x MSAA were tested by the author; Linux
sampled-depth rim on a matching surface, Android and multiplayer remain untested
(`evidence/p2/run197-pr46-merge.txt`).

### `rm_native_scene_atlas_v1` (optional texture for scene batches)

`typedef int (*RmSceneAtlasFnV1)(const RmHostApi *api, const RmSceneAtlasV1 *atlas);`

Dynamically resolve both scene exports. On an active game frame register one immutable atlas per mod before
submitting `RM_SCENE_TEXTURED_V1` triangles. Supply tightly packed, straight-alpha RGBA8 UNORM pixels and
normalized UVs. `0` means the host copied the pixels. A negative result leaves existing data unchanged.
The renderer multiplies the interpolated vertex color by the filtered texture sample, optionally with additive
blending. Radial coverage and texture sampling are mutually exclusive. No new slot is required in the v17 table.
See `RUNTIME-MODS-NATIVE-ABI-POLICY.md` for limits, lifetime, fallback and a minimal example.

### `rm_native_panel_focus_v1` (settigs/editor foreground)

`typedef int (*RmNativePanelFocusV1)(const RmHostApi *, int handle, int focus);`

- Add an interactive panel from a settings action, then call `focus(api, handle, 1)` to request foreground. The host checks
  ownership (handle belongs to the calling mod), that the panel is active and interactive (HUD panels are not focusable) and
  returns `1` on success, `0` otherwise. The most recent request wins.
- `focus(api, handle, 0)` queries liveness; it returns `1` while the panel is still open, including while temporarily hidden.
  Clear stale handles before opening a new panel.
- F1 alternates between the editor and the Settings page while preserving the current Settings submenu (the editor's state
  stays in memory). Escape or the panel window's close control dismisses the editor and returns to Settings.
- Hidden panels are not drawn; keep persistence and cleanup in `host.frame` / shutdown callbacks rather than in panel draw.
- The host-side hook for the overlay is `int runtime_mods_ui_panel_focus(uint64_t *seq)` (returns the visible index of the
  most recently focused live panel, or `-1` when none; `*seq` is its focus sequence). Panel accessors in `runtime_mod.h`
  (`runtime_mods_ui_panel_pos/size/input/page` and `runtime_mods_ui_draw_hud`) take visible indices; `45fc1de` fixes them to
  stay by visible index after another panel (for example a HUD) closes. Handles passed to the focused export are
  mod-facing handles (1-based), not visible indices.

### `rm_native_effects_v1` (optional Windows x64 effects)

启用 `EFFEKSEER=1` 的 Windows 宿主提供可选的 [Native 播放表](../runtime/mod_native_effects.h)。在插件里包含 [rmod_effects.h](../sdk/runtime-mod/rmod_effects.h)，调用 `rmod_effects_v1(api)`。缺失、版本不符或表过短时返回空指针，插件应跳过视觉效果。拿到表后还需检查资源状态。共享资源库和相机由提供者维护，普通客户端按 owner 使用，不能替别的插件释放资源。**owner 归属（U32）**：在 native 模组的 `rmod_init`/`rmod_shutdown`/hook/事件回调里调用 `clients().open()` 得到的 owner 会带上该模组的宿主标签；该模组初始化失败回滚或卸载时，宿主只撤回它名下的 owner（停止播放、取消在途 staged 路由、释放 client 槽），其它模组的 owner 与播放不受影响；owner 状态计入 `native_registration_count()`（失败尝试留有 owner 则禁止换 ABI 重试）；报告 `resources.effects_owners` 按模组 id 列出活动 owner 数（未在回调中打开的为 `null`）。普通 `open` 之外的、无标签的 owner 不会被模组回滚撤回。保留 Native v17 布局、导出与 WPN 表不变。见 [接入与回收说明](EFFEKSEER.md) 和 [无素材示例](../sdk/runtime-mod/examples/effects-probe/main.c)。

### `rm_native_ui_font_v1` (custom UI fonts, 2026-12-27)

`typedef const RmNativeUiFontV1 *(*RmNativeUiFontV1Fn)(void);`

Resolve with `rm_native_lookup(api, "rm_native_ui_font_v1")` or `dlsym`/`GetProcAddress`; verify `abi == 1` and `size >= sizeof(RmNativeUiFontV1)`.
Loads a font for this mod's Runtime Mods custom UI (`rm.ui_*` panels/pages/HUD); handles 1..16 are owned by the calling mod, `use(api, 0)` resets to
the host font. `load_asset` reads a path relative to the mod directory (usually `assets/...`, like `ui_texture_file`), `load_builtin` accepts `"jetbrains"`, `"cjk"` or `"emoji"`,
`load_memory` takes host-readable font bytes. Missing glyphs fall back to the bundled CJK font, monochrome emoji and ImGui's Latin default.
Load in `rmod_init` or a `host.frame` callback, not inside a panel/HUD draw. Full table/limits: §3.6.1. The host check covered **63** exports after PR #77 (52 after run201 + `rm_native_hit_detail_v1`, `rm_native_monster_world_v1` from #47/#48 + `rm_native_monster_combat_v1` from PR #49 + `rm_native_monster_pose_v1` from PR #54 + `rm_native_register_style_module_v1` from PR #57 + `rm_native_register_controller_v1` from PR #61 + `rm_native_monster_op_v1` from PR #62 + `rm_native_net_ldn_status_v1` from PR #75 + `rm_native_quest_party_v1` from PR #76 + `rm_native_style_query_v1` and `rm_native_style_filter_v1` from PR #77; the two `rm_native_magnet_spike_*` exports from #48 were removed in run205; STATUS 顶部快照时点为 59，PR #75 后为 60，PR #76/#77 后为 63); see [the export checker](../tools/check_host_symbols.py) for the current list. Tested headlessly (`test_ui_font_api`) and in the real game (run187).
### `rm_native_touch_button_v2` (virtual on-screen buttons with pointer trajectory, run201)

`RM_NATIVE_EXPORT const RmNativeTouchButtonV2 *rm_native_touch_button_v2(void);` (getter; 40-byte struct, `abi==2`; `runtime/mod_native_touch.h`).
`add(api,spec,&handle)` / `set(api,handle,spec)` (full) / `remove(api,handle)` / `state(api,handle,&state)`.
`RmTouchButtonSpecV2` 56 bytes (`version==2`; `flags` bit0 visible=host draws, bit1 hit=takes touches; `size_frac` diameter/height; `label`/`buttons` copied; `id` optional).
`RmTouchButtonStateV2` 40 bytes (`size`, `flags`: bit0 down, bit1 pressed, bit2 released, bit3 canceled, bit4 visible, bit5 hit, bit6 inside;
`pointers`; `x,y,start_x,start_y,dx,dy`). Edges are cleared by `state`. Buttons are owned by the calling mod; drawn/hit-tested/routed by the host
(Android/OHOS fingers + desktop left mouse); removed/released on unload/rollback. 0.28's v1 was withdrawn before public use. Verified headless
(`test_touch_buttons.c`, `test-runtime-mod` 1474 checks) and in run201's wheel probe on Linux (invisible hit area `visible=0,hit=1`, mouse drag →
`dx=0.12 sector=right`, `dy=-0.13 sector=up`, release commits). Android/OHOS device multi-touch, in-game WASM/native, and overlap with built-in
touch controls remain untested.

### `rm_native_touch_stream_v1` (raw touch/pointer stream, run201)

`RM_NATIVE_EXPORT const RmNativeTouchStreamV1 *rm_native_touch_stream_v1(void);` (getter; 24-byte struct, `abi==1`; `runtime/mod_native_touch_stream.h`).
`points(api,out,max)` (active pointers ≤10; `RmTouchPointV1` 32B: id, source, x, y, start_x, start_y, dx, dy) and `events(api,out,max)` (drains up to
`max` of the 64-event ring; `RmTouchEventV1` 36B: + phase 0 down/1 move/2 up/3 cancel); return count or -1 (`max` out of range). Android/OHOS real
fingers (source 0) and desktop left mouse (source 1); fed only while no menu/typing/chat/touch-edit is active; reset on transitions/focus loss.
Lua `rm.touch_points`/`rm.touch_events`, WASM `rm_touch_points`/`rm_touch_events` share `runtime/touch_track.c`. Verified headless
(`test_touch_buttons.c`, `touch-stream-test`) and in the real game run201 (`raw_points=1 raw_events=1` on mouse down). Android/OHOS real touch
streams are not device-tested.

### `rm_native_call_v1` (call/replay a game function or named point, run193)

`RM_NATIVE_EXPORT const RmNativeCallV1 *rm_native_call_v1(void);` (getter; 24-byte struct, `abi==1`; `runtime/mod_native_call.h`).
`call_point(api,name,args,nargs,original,out)` resolves a registered named point; `call_addr(api,addr,args,nargs,original,out)` takes
a recompiled function entry; both return 0 and write r0 to `*out` (optional) or -1. `original != 0` bypasses every hook at that
entry (RM AROUND/BEFORE/AFTER, Forge, port) for replay; `original == 0` goes through the hook chain. Game-thread hooks or
`host.frame` only; up to 8 u32 args; floats/doubles unsupported (the legacy path). Lua `rm.call_point` / WASM `rm_call_point` share the host helpers
(`rm_host_guest_call_original`, `rm_host_call_point`). Verified headless (1409 checks) and in the real game run193 (quest 101 item
use: `game.item.effect` replay with original=true does not re-enter the hook — events_after=1; original=false enters it —
events_after=3 with in_replay=true). Two-peer ITEMFX sync / Windows / Android untested.

### `rm_native_guest_call_raw_v1` (raw full-frame guest call) and `rm_native_call_frame_v1` (extended hook call frame)

`RM_NATIVE_EXPORT int rm_native_guest_call_raw_v1(const RmHostApi *api, const RmGuestCallRawV1 *in, RmGuestResultRawV1 *out);`
(`runtime/mod_native_guest_raw.h`; 304-byte input / 288-byte output; exported, optional; export check 63→65). Calls any
recompiled entry with r0-r3, `stack_words` (0..1,048,576) stack words at SP+0.. and the full 64-word VFP/SIMD file, returning
r0-r3/r12/fpscr/v. Small stacks use a mapped 32 KiB region below the guest SP (32 KiB callee headroom); larger stacks use a
freed guest-arena scratch block; the SP is 16-byte aligned and caller stack words are restored. `RM_GUEST_RAW_ORIGINAL` (flags
bit 0) bypasses all entry hooks (Forge orig/replay semantics); other flag bits and `reserved` must be 0. Game-thread
hook/event/action callbacks only; every validation error returns -1 with `api->last_error` and leaves `out` untouched.
`rm_native_call_frame_v1()` (getter, 72 bytes, `abi==1`, `runtime/mod_native_call.h`) adds `arg/set_arg` (0..4099;
extended stack args are `kernel_mapped`-checked), `result/set_result` (r0-r3), and raw-word `arg_vfp/set_arg_vfp` /
`result_vfp/set_result_vfp` (0..63; phase-gated around the terminal). Lua `rm.guest_call_raw`/`rm.call_point_raw` and
`rm.call_arg`/`rm.call_result`/`rm.call_*_vfp` extensions plus WASM `rm_guest_call_raw`/`rm_call_point_raw` and
`rm_call_*_r`/`rm_call_*_vfp` imports share the same host implementation. Verified headless: `test-runtime-mod` 2538 checks
(both Lua backends), native/WASM fixtures, `test_native_abi` size/offset asserts; real-game, Windows and Android runs are
not yet done. See §M5-12 for structures, flags, Lua frame fields and limits.

### `rm_native_proxy_v1` (proxy model/resource API, run192; Palico clone visibly verified)

`RM_NATIVE_EXPORT const RmNativeProxyV1 *rm_native_proxy_v1(void);` (getter; 48-byte struct, `abi==1`; `runtime/mod_native_proxy.h`).
`create(api,name,type,deps,ndeps)` → handle 1..8 or -1 (allocates guest 0xfd0 model storage); `ready(api,h)` → 1 ready /
0 waiting / -1 failed (game-thread only: polls `get_resource` + `+0x50&1`, then `0x9396a8`/`0x939da4`, checks `+0xf0`/`+0x490`);
`model(api,h)` → guest model address (use `model.lua` root/kind/joint/masks helpers); `draw(api,h,ctx,masks)` → 0.93b124(obj,ctx)
(game-thread; ctx from actor.draw / draw_model arg1); `destroy(api,h)` → 0/-1 (0x93992c + 0x887660 releases; best-effort teardown).
Resource types: 0x23251c8 default, 0x2325210 alt, 0x2324df0 dependency. Same resource load/init/draw-call/destroy path verified in
run192: an extra Palico body (`otomo\mod\ot147\o_body147`, 14 joints, base vtable, plain joint skeleton copied via `plain_skeleton`,
shifted +1.5 x, drawn in the real Palico's draw_model ctx) is **visibly rendered next to the original** (`run192-proxy.png`: two
Palicos; 900 draws, no errors); player-body proxy draw calls also succeed (900) but were not separately identified in the screenshot.
Earlier invisibility was a test-helper misuse (`float_from_u32` reads an address; use `float_from_bits`/`shift_words`; non-kind-map
models use `plain_skeleton`/`apply_plain_skeleton`). Headless: 1405 checks (+5: proxy fixture + model helpers), native/WASM fixtures,
48B ABI asserts. Remaining: multi-player sync, body-like actor class visibility, Windows/Android.

### `rm_native_net_ldn_v1` (LDN/virtual-network UDP, run191)

`RM_NATIVE_EXPORT const RmNativeNetLdnV1 *rm_native_net_ldn_v1(void);` (getter; 48-byte struct, `abi==1`; `runtime/mod_native_net.h`).
UDP sockets on the game's virtual local-play network (same vsock/LDN transport as `nn::socket` and external Forge sync mods),
not the host OS stack of `api->net_*`. `open(api,port,&bound)` → handle 1..16; `send` broadcasts to the bound port;
`sendto` takes dotted IPv4; `recv` is non-blocking (`>=0` bytes, 0 empty datagram, -1 none queued, -2 error) and returns sender
IP/port; `close`. Sockets are per mod and closed on rollback/shutdown. Delivery requires both peers on the same LDN network
(offline send returns the length but is dropped by `ldn_send`; broadcasts loop back to the sender's own socket and must be
self-filtered); payload ≤65504; no auth/encryption. Lua `rm.net_ldn_*` / WASM `rm_net_ldn_*` share the implementation.
Runtime Mods diagnostics lists each live handle sharing an effective LDN UDP port with another Runtime Mod handle,
including handles owned by the same mod. Broadcast may reach multiple matching sockets. Unicast reaches at most one.
Use distinct ports for independent unicast receivers. This advisory does not change binding or delivery.
Verified headless (fake ops + Lua fixture; 1400 checks total) and a single-player real-game open/send/sendto/recv/close smoke;
two-peer LDN delivery not yet tested.

### `rm_native_render_v1` (shader/render interface, run190)

`RM_NATIVE_EXPORT const RmNativeRenderV1 *rm_native_render_v1(void);` (a getter: call it; verify `abi == 1` and `size >= sizeof`).
Structure/contract in `runtime/mod_native_render.h`; `RmHostApi` v17 unchanged; native-only. Fields: `shader_transform_add/remove`,
`route_hook/unhook`, `nvn_args`, `arg_u32/arg_f32`, `ret_u32/ret_u64/ret_f32` (88 bytes on 64-bit; locked by `test_native_abi`).
- Shader transforms rewrite the host's translated Vulkan GLSL for VS/FS/CS before compile; callbacks run in registration order on the
  renderer's compile thread; register in `rmod_init` before first compile; preserve the shader's bindings/varyings; see §M5-5.
- Route hooks wrap existing `nvn*` HLE routes by name, return the original handler (`void (*)(void*)`), can be installed in
  `rmod_init` before the game resolves `nvnDeviceGetProcAddress`, and restore on `route_unhook` (LIFO) / mod rollback / shutdown.
- `nvn_args(cpu, sig, x, f)` decodes NVN arguments (`i`/`l`/`f`, e.g. `"iiiil"` for `nvnCommandBufferDrawElements`, `"iiiili"` for
  `...BaseVertex`); `arg_*`/`ret_*` read/write raw CPU registers. Verified in run190 (VS/FS transform compiled; BaseVertex wrapper
  forwarded 500k+ draws; normal town render). Limits/boundaries: native only; no new bindings in transforms; compute path untested
  in real game; route hooks available only after/around NVN route resolution, wrappers must be fast and thread-safe.

### `rm_native_forge_v1` (scoped Forge companions)

`typedef const RmScopedForgeV1 *(*RmNativeForgeV1)(void);`

Call it and verify a non-null table with `abi == 1` and `size >= sizeof(RmScopedForgeV1)`. **Only use this service with trusted
guest plugins.** It is a compatibility feature for Forge-ecosystem companions (for example appearance-linked weapon effect
NROs); it is not a sandbox and it cannot roll back arbitrary game writes.

Lifecycle (all calls on the game thread; owner-bound handles):

1. **`stage(api, basename, bytes, size)`** during `rmod_init`: the host copies the NRO image, reserves Forge plugin space and
   returns a positive owner-bound handle (or negative `RM_SCOPE_*` error). No guest entry point runs yet. A globally loaded
   name has priority; separate staged packages may reuse the same basename without publishing symbols to each other.
   Stage only during `rmod_init`.
2. **`asset(api, handle, guest, utf8_path)`** in `host.frame` before the first `tick`: bind an exact `app:/nativeNX/...`
   (or `rom:/...`) guest path to a trusted UTF-8 host filename; the owner resolves the filename. Matching reads through the
   supported Forge file APIs use this package's copy; close guest file handles promptly.
3. **`views(api, handle, items, count)`** optionally in `host.frame`: replace up to 12 short reads (1–64 bytes each, disjoint
   ranges) of heap data for this plugin only; `count = 0` clears all aliases. Only interpreter loads fully contained in a
   range see the alias; writes, host functions and other plugins see real memory.
4. **`tick(api, handle, seconds)`** once per `host.frame` with elapsed seconds while equipped. The first call follows Forge
   initialization conventions; later calls reuse state. `0` means success; stop on a negative result.
5. **`stop(api, handle)`** when unequipped or during shutdown. Updates and GUI callbacks cease and managed Forge hooks forward
   to their predecessors. **Code, hook entries and guest globals remain resident until process exit**; there is no hot
   unload or automatic reversal of plugin effects. Provide a resource-only fallback when this export or a required feature is
   absent.

Supported subset: frame updates, managed Forge hooks, basic input and logging, read-only asset access, and supported ImGui
entry points. Unsupported imports, static initialization arrays, TLS and NVN callbacks are rejected. Standard Forge presets
with a plain `DT_INIT = init()` function are accepted (an aligned DT_INIT inside the module's own text runs once before
`onLoad` on the first tick); `DT_INIT_ARRAY`/TLS/NVN entries stay rejected. `asset` accepts exact `app:/nativeNX/...` or
`rom:/nativeNX/...` guest paths and refuses a duplicate binding; `views` ranges must be disjoint (≤12 × 1–64 B in heap).
`MHGU_DISABLE_FORGE=1` (safe start) skips global Forge `.nro` plugins and refuses companion staging (`UNSUPPORTED`), while
the Forge menu, RM mods and built-in GU content keep working. See `RM_SCOPE_*` in `runtime/mod_native_scoped.h`
(`INVALID`, `DUPLICATE`, `FULL`, `UNSUPPORTED`, `VERSION`, `HOOK`). Full support matrix, limits, safe-start rules and
Forge→RM migration table: [FORGE-COEXISTENCE.md](FORGE-COEXISTENCE.md). Run185 evidence:
[evidence/p2/run185-forge-narrow-bridge.txt](evidence/p2/run185-forge-narrow-bridge.txt) (Linux real game: stage / DT_INIT +
onLoad/onInit/onUpdate / `forge_hook_create` main+0x67254 / stop; duplicate `-2`; `MHGU_DISABLE_FORGE=1` refusal `-4`).
**状态/边界**：上述为 Linux 实机 + 本地测试 NRO 验证；Windows/Android/OHOS companion 未实测；仍是窄桥，无全量 Forge 兼容、无热卸载/回滚
（代码/钩子常驻到进程退出，见上 step 5）。

### Review / validation notes (PR #14, 2026-12-24；历史记录)

> 以下导出数/测试计数（24→26、之后 30 项导出、749 checks）是 PR #14 合并时点的历史记录；当前导出 **73** 项（V18 B1.1 新增 `rm_mod_ready_v1`/`rm_mod_state_v1`，PR #108 新增 4 个 stage 独立导出；§11）、测试计数见 STATUS 顶部快照与 [tools/check_host_symbols.py](../tools/check_host_symbols.py)。
- Ported to master from PR #14 (`45fc1de` + `effe62a`); the PR branch also carried older superseded ABI commits
  (`rm_native_guest_arena_stats`, `rm_native_query_interface`, old `rm_native_guest_call_ex` signature). Those are **not**
  part of this change: master already has the typed `rm_native_guest_call_ex`/`rm_native_guest_call_fp_ex` (PR #8/#9) and
  guest callbacks (PR #13), so dropping the stale commits avoids a name/signature collision and keeps the 24 existing
  exports. The export list is now 26: adds `rm_native_panel_focus_v1`, `rm_native_forge_v1`.
- Linux verification (maintainer, 2026-12-25): ported to master (`204f862`), `make -j8` build OK, `make ci` **749 checks** double
  backend, valgrind **669/0**, `tools/check_host_symbols.py` 30 exports. Panel focus tests are aligned with `c9e4193`:
  `tests/native_p4_mod.c::on_page` resolves `rm_native_panel_focus_v1` via `dlsym`/`GetProcAddress` and checks liveness +
  HUD rejection + page focus (printing `native page` only on success); `test_native_p4` checks the host focus index after
  drawing the page (no guest-memory pointer bridge). `rm_native_forge_v1` runtime execution is exercised by the Windows tests from the PR author (Hunter Wardrobe /
  Anime Toon / 10 weapon NROs / outfit fixture); Forge companion execution requires trusted guest NROs and is not exercised
  on Linux **headless** tests (it is exercised in Linux real-game run185 — `evidence/p2/run185-forge-narrow-bridge.txt`,
  local ForgeBench/hookbench fixtures); Android/multiplayer remain untested. F1 focus UI/Windows GUI behavior inherits the author's
  Windows validation, not re-captured on Linux. Stale branch commits (arena stats/query interface/old guest_call_ex) were
  dropped in the merge to keep master's typed guest_call_ex and 24 existing exports intact.

### PR #14 state at merge (`c9e4193`, 2026-12-24；历史)

Author's latest PR commit `c9e4193` ("Limit the pull request to panel focus and Forge companions") trims the branch to
exactly these two features and drops the older `rm_native_guest_arena_stats`/`rm_native_query_interface`/old
`rm_native_guest_call_ex` commits; our merge (`204f862` + alignment) already matches that scope. Tests are aligned with
its cleaner approach: `tests/native_p4_mod.c::on_page` resolves `rm_native_panel_focus_v1` via `dlsym`/`GetProcAddress` and
checks liveness + HUD rejection + page focus, printing `native page` only on success; `test_native_p4` checks the host
focus index after drawing the page (no guest-memory pointer exposure). Linux: `make ci` 749 checks, valgrind 669/0.

---

## 10. Runtime Mod 审核清单与 `rmod_audit.py`（P3）

> 信任模型：**运行 mod = 信任 mod**（类似 MC Java 版）；没有沙箱/权限门槛。本清单用于**发布前审核/仓库上架**，不是安全边界。
> 配套工具：`rmod_check.py`（静态正确性）、`rmod_audit.py`（风险/审核报告）、`rmod_pack.py`（sha256 + ed25519 签名 + index/install）。

### 1. 风险分级（审计自动扫描）

| 级别 | 能力 | 为什么需要人工看一眼 |
|---|---|---|
| **high** | `guest_*`（读写/调用/扫描客机内存）、`patch_add/remove`（托管字节补丁）、`hook_insn`/`insn_*`（指令级钩子）、`kind=native`（宿主 `.so/.dll` 进程内运行） | 可改客机代码/数据/任意内存；native 崩溃=进程退出码 25；需要作者说明用途/范围/回退方式 |
| **medium** | 入口钩子 `hook`/`hook_add`、事件 `event`/`event_add`、自定义 UI 面板、`game.*` 命名点 | 影响游戏逻辑/输入/性能；检查是否每帧重活、是否短路/覆盖他人写入；UI 回调是否异常 |
| **low** | F1 设置/配置/locale、日志/通知 | 一般安全；检查默认值/持久化/文本长度 |

`rmod_audit.py` 会扫描 Lua/C/Rust/WASM 源（以及 `.so`/`.wasm` 字符串）里的这些 API，输出 `risk`、命中位置（`file:line`）、`rmod_check` 结果和文件列表；只做提示，不阻止运行。

### 2. 发布前审核步骤

1. **静态检查**：`rmod_check.py MOD_DIR`（manifest/api/game/版本/依赖/locale/未知 API/事件/WASM/AOT magic）。
2. **风险审计**：`rmod_audit.py MOD_DIR [--json]`；high 项逐条确认：
   - `guest_*`：地址是否来自 `point_addr/game_base` 或受控扫描？是否有边界检查/回退？
   - 补丁：是否落在数据区？代码补丁是否同一函数内、是否自测？与别的 mod 重叠：相对原始字节改的是不同字节可三方合并（原值字节视为未改）、相同值合并、改到第三值才冲突（first-writer 保留）；避免用补丁把别人改过的字节改回原值（应视为冲突/不生效）。
   - 指令钩子：是否必须？优先入口/命名点；钩子函数整函数解释，性能是否可接受？
   - native：崩溃归因；是否有 `rmod_last_error`；是否只在必要时用 native（低延迟回调/宿主能力）？
3. **打包/签名**：`rmod_pack.py keygen --out keys` → `pack MOD -o repo/id-ver.rmod --ed25519-key keys/ed25519.key` → `verify --ed25519-pub` → `index repo/ --ed25519-pub`。
   - 发布者公钥指纹随仓库/文档分发；私钥离线保存；HMAC `--key` 仅作离线/内部过渡。
4. **仓库索引/安装验证**：`rmod_pack.py install repo/index.json id --dest runtime_mods --ed25519-pub keys/ed25519.pub`（校验 index sha256、签名、逐文件 hash、`rmod_check`、安全路径；`--force` 才覆盖）。
5. **实机 smoke**：F1→模组→运行时模组 看 `Failed`/`kind=`/冲突页/最近错误；`log.txt` 查 `[rm:id]` 与 `conflict:`；多 mod 同场验证（见 `benchmarks/`、`docs/RUNTIME-MODS-GUIDE.md`）。
6. **版本/兼容**：`api=1`、`game=1.4.0`；依赖范围；`docs/EXIT-CODES.md`（native 崩溃 25）。
7. **变更日志/说明**：README 写明用途、风险 API、默认值、与 Forge 共存方式、卸载/关闭方法。

### 3. 冲突/合并语义审核要点

- **同点同参数/返回值的两个 mod**：
  - **读-改-写（RMW）自动合并**：A `set_arg(0, arg(0)+10)`，B `set_arg(0, arg(0)+100)` → `+110`（按顺序复合）。
  - **相同绝对写自动合并**：都写 7 → 7，无冲突。
  - **不同绝对写（覆盖）不会算术合并**：后写生效（last-wins），记录 `RM_CONFLICT_HOOK_WRITE`（`rm.manage.conflict.N`，详情含点/槽/双方值）——审核时要求作者改为 RMW 或约定优先级。
    - 为什么不自动做“按位合并”：同一个 32 位参数既可能是标志位，也可能是枚举/计数/指针（例如 1 与 2 可能表示互斥选项，OR 成 3 非法）；宿主无法从数值判断语义，自动按位合并会制造隐蔽错误。可合并的写请用 `call_arg`/`call_result` 读取后再写（RMW），让 `+`/`|`/`&` 的语义由作者明确表达；相同值自动合并。
  - BEFORE/AROUND：priority 大者先、同 priority 先注册先；AFTER：priority 小者先、同 priority 后注册先（LIFO）；所以“最后写”由该顺序决定。
- **补丁（三方/diff3 合并）**：每个补丁层按“相对原始字节的改动”生效，而不是整段覆盖：
  - 不重叠的字节都生效；重叠且写入相同字节（或与当前生效值相同）合并。
  - 后一个补丁若在某个重叠字节上写的是**原始字节**，视为“这一字节不归我改”，保留前一个补丁的改动（整段结构体补丁各自只改自己字段即可共存）。
  - 因此两个模组只要相对原始字节改的是**不同字节**（例如 A 改 byte0、B 改 byte1，两者都传入完整 2 字节），会自动合并；`[rm] patch merge: ... leaves N byte(s) to it` 记入日志。
  - 只有“后一个补丁把某字节改成既非原始值、也非当前生效值的第三个值”才是真冲突：**整个后补丁原子拒绝**（前一个补丁保留，不部分应用），记录 `RM_CONFLICT_PATCH_BYTES`（`F1 → 模组 → 冲突`/日志，详情含 `original xx, <owner> has xx, <mod> wants xx`）。
  - 移除一层后按原始字节 + 剩余层的改动字节重算：A 改的字节若 B 没改，A 移除后回到原始值；B 自己改的字节保留。
  - 注意：后补丁在某字节写原始值会被当作“未改动”，因此不能用补丁把前一个模组改过的字节强行改回原值（首写者优先；用加载顺序/开关模组决定）；代码区补丁遵循同一合并/冲突规则。
- **REPLACE**：第二个 REPLACE 冲突拒绝（`RM_CONFLICT_REPLACE_MULTIPLE`）；覆盖 Forge/端口既有 detour 默认拒绝（`RM_CONFLICT_REPLACE_DETOUR`），`rm.OVERRIDE` 才允许并记录。REPLACE 是整函数接管，两个 REPLACE 无法自动合并（未定义谁调用谁）；需要多模组共同修改同一入口时用 BEFORE/AROUND/AFTER——它们都会收到同一调用帧，按优先级执行，参数/返回值写入遵循上面的 RMW/冲突规则（例：两个 AROUND 各自 `set_arg(call,0,arg(call,0)+Δ)` 自动累加；绝对覆盖仍记录冲突）。`call_skip` 短路由 AROUND 负责，多个 AROUND 是否调用 `call_next` 属作者语义，不自动合并。
- **AROUND 短路**：未 `call_next` → `RM_CONFLICT_SHORT_CIRCUIT`（仍生效，审核需确认意图）。
- **事件**：所有订阅者都执行（各自独立，无共享写）；缓存/顺序审查即可。
- **指令钩子**：同 PC 多处理器按 priority 全部执行；参数写入遵循同一 RMW/覆盖规则与 `RM_CONFLICT_HOOK_WRITE`。

#### 如何读同一入口的多条写入记录

一次运行中，`RM_CONFLICT_HOOK_WRITE` 按 **入口地址、槽位、前一个写入方、后一个写入方** 分组。首次记录保留两边的值，后续值即使变化也只累计次数。
F1 管理页的 `xN` 包含首次。正常关闭时，重复组会输出一条 `[rm] conflict total:` 汇总。`runtime_mods_conflicts_count` 统计保留的行数。
例如 A→B 改写 `r1`、A→B 改写 `entry_sp+12` 和 B→A 改写 `r1` 分为三行。计数单位是触发写入告警的次数，单次调用就可能涉及多行。

- 参数 0–3 对应 `r0`–`r3`，4–7 对应入口栈 `entry_sp+0/+4/+8/+12`，整数返回值单列为 `result`。此检查只跟踪经过调用接口的这些槽位。VFP 参数和直接内存写入不在统计内。
- 先按签名核实哪些槽位有意义。例如硬浮点调用用 `r0` 传角色、`s0` 传消耗量时，`r1` 告警本身无法证明消耗量发生了变化。
  AROUND 只转发时直接调用 `call_next`。需要修改时只读写目标槽位，避免将回调的临时寄存器整组写回。
- 排查时先分别单装，再对照两种加载顺序。核对实际执行优先级、原函数调用次数和最终结果。切换武器或退出任务后，确认旧处理器已停止修改新状态。
  无游戏资源的回归示例见 [test_hook_write_merge 和 test_hook_write_groups](../tests/test_runtime_mod.c)。

### 4. 自动化/CI 建议

```sh
make ci                         # 当前 CI 入口：native-abi(v18/1016B + v17/992B + v13/944B 断言) + layering + license-bundle + docs-links + audio-pack + rmod-sdk + 双后端 test-runtime-mod + mod-shaders + touch-buttons + settings-locale（计数见 STATUS 顶部快照；scripts/ci.sh 只是 SDK/双后端/mod-shaders/touch-buttons 子集）
make test-runtime-mods          # + settings-panel/locale 回归（当前双后端计数见 STATUS 快照）
make test-rmod-sdk              # rmod_check/rmod_pack/rmod_new/rmod_audit/rmod_list + hit-settle-csv + 示例（当前 SDK 24 tests，见 STATUS）
make leak-runtime-mod           # 正常 2183/0；valgrind（RM_TEST_SKIP_WASM=1）1769 checks、0 errors、0 bytes at exit（STATUS 快照）
make bench-hooks-game           # 真实游戏 RM vs Forge 钩子基准
python3 sdk/runtime-mod/rmod_audit.py repo/mods/* --json > audit.json
```
- GitHub Actions：`.github/workflows/ci.yml`（ubuntu-24.04：`test-gu-content` → `test-native-abi`/`test-docs-links`/`test-audio-pack`/`test-rmod-sdk` → `test-mod-shaders` → `test-touch-buttons` → `test-settings-locale` → 双后端 `test-runtime-mod` → `leak-runtime-mod`）。
- 每个发布 PR 跑：`rmod_check` + `rmod_audit` + `rmod_pack verify` + 实机 smoke；高风险 mod 要求双人 review + 作者说明。
- 长跑：`docs/archive/RUNTIME-MODS-VS-FORGE.md`/`RUNTIME-MODS-STATUS.md` 记录 32s 8 mod + ForgeBench 同场（0 失败、无错误/冲突；当前 valgrind 0 errors/0 leaks，更长时长/RSS 增长归因仍待）。


### 文档与证据同步（2026-12-25 起）

审查/合并 PR 或新增功能时，除代码/测试外还需检查：
- `docs/README.md` 索引与权威顺序；当前状态/计数以 `RUNTIME-MODS-STATUS.md` 顶部快照为准（测试数字/导出数/ABI 版本）。
- `python3 tools/check_docs_links.py`（已接入 `make test-docs-links` 与 CI）必须 0 断链。
- 平台/功能状态声明以代码/构建脚本/验证记录为准（例如 HarmonyOS PC：`PLATFORM=ohos-x86_64` + `ohos/ohos-x86_64.mk`；README/FAQ 多语言同步）。
- 历史阶段报告/一次性交接单放 `docs/archive/`；新实机证据放 `docs/evidence/` 并登记到 `docs/evidence/README.md`。

---

## 11. V18 能力、生命周期、就绪与环境（B1.1）

> **状态（2026-12-31）**：Native ABI **v18** 与 B1.1（v18 表/能力查询/生命周期阶段/就绪/环境/manifest 能力协商/三端查询）
> 已合入 master（PR #88，`e419fd0a`）；**Linux 无头/CI 验证**。**B1.2 报告部分**（`compatibility.json` schema 2：`host`/
> `modules` 扩展/`hook_order`/`identity` unkeyed/`resources` 静态子集/`formats` 静态）已合入
> （见 §11.9 与 [B1.2 报告证据](evidence/2026-12-31-abi-v18-b12-report.md)）；**B1.2b 身份映射**（逻辑键/`mapping.json`/
> 预留/逻辑键冲突/`identity` 完整视图）已实现（见 §5.3.3、§11.9 与 [B1.2b 证据](evidence/2026-12-31-abi-v18-b12-identity.md)）；
> **B4-min 接线 Slice 1** 已把 HELLO（UDP 47360/开关/身份/格式/lag 快照）接到运行时，并使 `handshake` 在宿主初始化后输出对象、
> 未初始化/关闭后仍 `null`（见 §11.7/§11.9 与 [B4-min 接线证据](evidence/2026-12-31-abi-v18-b4min-wiring.md)）；effects owner
> 计数/回滚、逐项门禁 UX/F1、`RMHS_MODE_JOIN` 接线、T14 双实例、B2 格式 v2 等仍未实现（QUERY/ANSWER 门禁、出发/中途加入拦截与 `handshake.last_gate` 已按 Slice 2b/2c 接线，仅离线、`FN_START` 改后未再实机）。真实游戏、Windows、Android、特效 owner 回滚等实机项未验证，见 §11.8。
> 权威契约：[`RUNTIME-MODS-ABI-V18-RFC.md`](RUNTIME-MODS-ABI-V18-RFC.md)（决策/范围/验证矩阵/开放问题）、
> [`RUNTIME-MODS-NATIVE-ABI-POLICY.md`](RUNTIME-MODS-NATIVE-ABI-POLICY.md)「V18 表」节（逐字段/协商矩阵/失败用例）、
> [`evidence/2026-12-31-abi-v18-b1.md`](evidence/2026-12-31-abi-v18-b1.md)（测试命令/结果/限制；
> [身份规则](RUNTIME-MODS-ABI-V18-IDENTITY.md)、[握手门禁](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) 为 B1 设计文档，实现未在 B1.1）。
> 头文件：[`runtime/mod_native.h`](../runtime/mod_native.h)、[`runtime/mod_capabilities.h`](../runtime/mod_capabilities.h)、
> [`sdk/runtime-mod/mod_api.h`](../sdk/runtime-mod/mod_api.h)、[`sdk/runtime-mod/wasm/rmod_wasm.h`](../sdk/runtime-mod/wasm/rmod_wasm.h)。

### 11.1 版本与视图

| 项 | 值 | 说明 |
| --- | --- | --- |
| `RM_NATIVE_API_VERSION` / `RM_NATIVE_ABI_MAX` | `18` | B1.1 宿主最新表版本 |
| `RM_NATIVE_ABI_MIN` | `13` | 仍支持的最旧视图 |
| `RM_NATIVE_ABI_V13_SIZE` / `RM_NATIVE_ABI_V17_SIZE` | `944` / `992` | 固定旧视图长度 |
| `sizeof(RmHostApi)` | `1016` | `_Static_assert` 锁定；v18 完整表 |
| v17 最后字段 `last_error` | 偏移 `984` | v17 前缀到 992 B 结束 |
| `capability_query` / `lifecycle_register` / `environment_get` | 偏移 `992` / `1000` / `1008` | v18 追加 3 指针（不预留 `reserved[N]`） |

- v17 视图 = v18 前 992 B（`version=17, size=992`）；v13 视图 = 944 B 字段映射（`version=13, size=944`）；v18 视图 = 1016 B。
  永远不要用 `sizeof *api` 构造/校验旧视图。
- **不要对旧视图做 `RmHostApi copy = *api;` 或访问 v18 追加字段**：v17/v13 缓冲只有 992/944 B；用新头编译但只接受旧 ABI 时
  整表拷贝会按 1016 B 读越界（旧二进制按旧头编译无此问题）。按字段访问/检查 `api->size`；需整表拷贝或 v18 字段请声明含 18
  的 ABI 范围（`native_abi_min = 18` / 导出 `rmod_abi_min/max`）。
- 未声明 `native_abi_min/max`（且无导出）的模组候选固定 `{17,13}`，永远不会拿到 v18；协商矩阵/失败用例见 §11.7 与
  [Native ABI 政策](RUNTIME-MODS-NATIVE-ABI-POLICY.md)「V18 表」。

### 11.2 能力查询（capability）

能力回答“宿主是否提供该接口、版本、是否实验性”，**不回答**“子系统资源此刻是否可用”（如 Effekseer 资源库加载中/
回收中、内容批次未 drain）；资源/就绪由 §11.4 与子系统接口报告。

| ID | 宏 | v18 宿主返回 `supported/version/flags` | 说明 |
| --- | --- | --- | --- |
| `0x0001` | `RM_CAP_LIFECYCLE_V1` | `1 / 1 / 0` | 生命周期回调（`RmLifecycleOpsV1`）+ 阶段/就绪查询 |
| `0x0002` | `RM_CAP_ENVIRONMENT_V1` | `1 / 1 / 0` | 环境查询（`RmEnvironmentV1`；当前 client） |
| `0x0003` | `RM_CAP_CONTENT32_V1` | `0 / 0 / 0` | U28b 占位（>0xffff 内容 ID）；未实现 |
| `0x0004` | `RM_CAP_ICON16_V1` | `1 / 1 / 0` | U29 已实现（u16 图标槽 128..65535；WPN9 `register_icon(u8)` 保留；独立端点 `mhgu_register_icon_v2`） |
| `0x0005` | `RM_CAP_RENDER_EFFECTS_V1` | 动态：导出了 `rm_native_effects_v1` 时 `1 / 1 / 0x1`（experimental）；否则 `0 / 0 / 0` | 区分普通版 vs 启用 Effekseer 的 build；不表示资源可用 |
| `0x0006` | `RM_CAP_CONTENT32_CATALOG_V1` | `1 / 1 / 0`（U28a 起宣告） | U28a：8 个 catalog-only kind（item/equipment/trait/monster/quest/map/recipe/custom）的 host 侧 u32 ID；guest 绑定类仍 u16/u8 并拒绝 >0xffff。与 `0x0003 content32`（U28b 占位 0/0）区分；具体规则见 §5.3.1 与 [证据](evidence/2026-12-31-u28a-content32.md) |
| 其它/未知/0 | — | `0 / 0 / 0`（已应答） | 未知能力按不可用处理；不报错、不拒绝宿主 |

**Native**：`int (*capability_query)(const RmHostApi *api, RmCapabilityQueryV1 *query)`；结构 24 B：

| 偏移 | 字段 | 方向 | 说明 |
| ---: | --- | --- | --- |
| 0 | `size` | in | `24` |
| 4 | `version` | in | `RM_NATIVE_CAPABILITY_V1 == 1` |
| 8 | `capability_id` | in | `RM_CAP_*`（高 16 位子系统 | 低 16 位特性；稳定不复用） |
| 12 | `supported` | out | 1 可用 / 0 未知或不可用 |
| 16 | `capability_version` | out | 从 1 起；不支持时 0 |
| 20 | `flags` | in/out | in: 0；out: bit0 `RM_CAP_FLAG_EXPERIMENTAL` |

- 返回 `0` = 已应答（含 `supported=0`）；`-1` = 参数非法（`api` 不属于当前执行模组、`query==NULL`、`size<24`、`version!=1`、
  入参 `flags!=0`），错误写 `last_error`，如 `capability_query: invalid query (size=0, version=0, flags=0)`。
- 示例：
  ```c
  RmCapabilityQueryV1 q = { sizeof q, RM_NATIVE_CAPABILITY_V1, RM_CAP_RENDER_EFFECTS_V1, 0, 0, 0 };
  if (api->capability_query(api, &q) == 0 && q.supported) {
      /* 接口存在；experimental = (q.flags & RM_CAP_FLAG_EXPERIMENTAL) != 0 */
  }
  ```
**Lua**：`rm.capability(id)` → 能力版本整数（不支持/未知/非法 id 返回 `0`，不抛错）；`rm.capability_flags(id)` → flags 整数
（不支持/未知/非法返回 `0`；bit0=experimental）。能力 ID 直接写数值（如 `0x0005`），无新增 Lua 常量。

**WASM 导入**（module `rm`；`rmod_wasm.h` 只用 `(ptr,len)` 传字符串；不定义 `RM_STAGE_*`/`RM_CAP_*` 宏）：
`rm_capability_version(capability_id) -> i32`（版本或 0）、`rm_capability_flags(capability_id) -> i32`（flags 或 0）。

### 11.3 生命周期阶段与钩子

阶段枚举（Native `RM_STAGE_*` / WASM 返回整数 / Lua 字符串）：

| 值 | 名称 | 含义 |
| ---: | --- | --- |
| 0 | `pre_register` | 初始/尚未开始加载（shutdown 清理完成后也重置到此） |
| 1 | `register` | `runtime_mods_init` 开始后、加载器实例化 mods 期间（`load_plans` 之前进入） |
| 2 | `setup` | 全部已启用 mod 已实例化；内容批次/注册结果可能仍在处理 |
| 3 | `ready` | 无待处理内容批次（`runtime_mods_content_pending()` 为假），可进入玩法 |
| 4 | `shutdown` | 关闭前触发；随后清理注册并关闭 mods |

- 阶段序列：`PRE_REGISTER`（初始）→ `REGISTER` → 全部实例化后 `SETUP` → 无 pending 批次立即 `READY`，否则内容批次
  drain/处理结束后进入 `READY` → 关闭时 `SHUTDOWN` → 清理结束重置 `PRE_REGISTER`。阶段变化写日志
  `[rm] lifecycle stage: <name>`。`SETUP` hooks 进入 SETUP 时触发；`READY` hooks 进入 READY 时触发；`SHUTDOWN` hooks
  在关闭前触发。
- 阶段是**全局**的；单个模组是否可用看 §11.4 的 ready/state。

**Native `lifecycle_register`**（表项 `int (*lifecycle_register)(const RmHostApi*, const RmLifecycleOpsV1*)`；结构 32 B）：

| 偏移 | 字段 | 方向 | 说明 |
| ---: | --- | --- | --- |
| 0 | `size` | in | `32` |
| 4 | `version` | in | `RM_NATIVE_LIFECYCLE_V1 == 1` |
| 8 | `stage` | in | `RM_STAGE_SETUP`(2) / `READY`(3) / `SHUTDOWN`(4) |
| 12 | `flags` | in | 0（保留） |
| 16 | `fn` | in | `void (*)(const RmHostApi *api, void *user, int stage)` |
| 24 | `user` | in | 不透明指针，原样回传 |

- **仅 `rmod_init` 期间**为当前初始化的 native 模组注册（其它时机/非本模组 api → `-1`，错误
  `lifecycle_register: only the initializing mod may register (during rmod_init)`）；每次调用注册一个回调；每模组最多
  **16** 个活动 hooks（`lifecycle register: too many stage hooks for this mod (max 16)`），全局最多 **256** 个
  （`lifecycle register: too many stage hooks (max 256)`）。`PRE_REGISTER`/`REGISTER` 不可注册。
- 参数非法（`ops` 空、`size<32`、`version!=1`、`flags!=0`、`fn` 空、stage 非 SETUP/READY/SHUTDOWN）→ `-1`：
  `lifecycle_register: invalid ops (need size=32 version=1 flags=0, stage=setup|ready|shutdown, fn)`。`v1` 无显式 remove。
- 触发：进入目标阶段时按**注册顺序**调用（native/Lua 混排按各自注册顺序）；每个 hook **只触发一次**；失败/回滚模组的
  hooks 由 owner 在 `rollback`/`remove_mod_bits` 中移除（不调用）；shutdown 时先触发 SHUTDOWN hooks 再清理。

**Lua**：

| API | 说明 |
| --- | --- |
| `rm.on_stage("setup"\|"ready"\|"shutdown", fn)` | 注册 stage hook，返回整数 handle；仅 mod 初始化/加载期间可注册（运行时/回调里 → `nil, err`）；回调 `fn(stage)` 收到阶段名字符串（`"setup"|"ready"|"shutdown"`；无参函数忽略参数亦可用）、每阶段触发一次；同 16/256 上限；回调抛错由宿主 `pcall` 捕获并记日志 `[rm:<id>] stage hook '<stage>' error: ...`，不中止宿主；错误示例：`on_stage: stage must be 'setup', 'ready' or 'shutdown'`、`on_stage: callback function required`、`on_stage: only during mod init` |
| `rm.stage_hook_remove(handle)` | 移除尚未触发的 hook 并释放 Lua 引用；成功 `true`，未知/已触发/非法 handle `false` |
| `rm.stage()` | 当前全局阶段名：`"pre_register"`/`"register"`/`"setup"`/`"ready"`/`"shutdown"` |

**WASM**：B1 只有查询（`rm_stage()` → `RM_STAGE_*` 整数）；**不提供 stage hook 注册**，按阶段/就绪查询降级。

### 11.4 就绪与状态查询

独立可选导出（不占 `RmHostApi` 第 4 个指针；旧宿主缺导出时按名解析跳过）：

```c
RM_NATIVE_EXPORT int rm_mod_ready_v1(const RmHostApi *api, const char *id);                    // 1 就绪 / 0 否
RM_NATIVE_EXPORT int rm_mod_state_v1(const RmHostApi *api, const char *id, RmModStateV1 *out); // 0 ok / -1 invalid
```

`RmModStateV1` **144 B**：`size`(0)、`version`(4)、`state`(8)、`stage`(12)、`reason[128]`(16；UTF-8、NUL 结尾、失败时按
UTF-8 边界截断到 ≤127 B)。

| 状态 | 值 | 含义 |
| --- | ---: | --- |
| `RM_MOD_STATE_ABSENT` | 0 | 未知/未安装/未出现在本次加载计划 |
| `RM_MOD_STATE_REGISTERING` | 1 | 注册阶段或尚未 active |
| `RM_MOD_STATE_SETUP` | 2 | 已加载但尚未 ready（含 stage READY 但 controller 未就绪、内容批次 pending） |
| `RM_MOD_STATE_READY` | 3 | 活跃且满足全部就绪条件 |
| `RM_MOD_STATE_FAILED` | 4 | 加载/初始化失败、回滚完成、或内容批次被拒/适配器不可用 |
| `RM_MOD_STATE_DISABLED` | 5 | 已知但未启用 |

- **`rm_mod_ready_v1(api, id)`**：`api` 仅上下文（实现忽略，可 `NULL`/任意）；`id` 空/未知 → 0。返回 1 当且仅当
  `active && !failed && !rollback_done && 全局 stage==READY && style_hooks_ready && (!controller.version || controller_ready)`。
  即 **内容已登记、控制器已绑定、可以使用**。`style_hooks_ready` 由 `activate_content_callbacks` 置位：无内容批次的
  模组在初始化末尾置位；有批次的模组在 `content_drain` 中**全部批次成功**后置位（同时置 `monster_ready`、有 controller
  时置 `controller_ready`）；存在 pending 批次时不置位；批次被拒/适配器不可用时不调用。失败/回滚/未就绪均返回 0。
- **`rm_mod_state_v1(api, id, out)`**：`api` 忽略；`id` 空、`out==NULL`、`out->size<144`、`out->version!=1` → `-1`
  （不写 `out`）；否则返回 0 并写入（未知但格式合法的 id → `ABSENT`、`stage`=当前、`reason` 空）。调用方必须先初始化
  `RmModStateV1 out = { .size = sizeof out, .version = RM_MOD_STATE_V1 };`（与 `RmEnvironmentV1` 相同，未填 `size`/`version` 会返回 `-1`）。`state` 映射：
  - 在加载列表：`failed/rollback_done` 或内容批次 `rejected/unavailable` → `FAILED`；ready 条件成立 → `READY`；
    `stage==REGISTER` 或 `!active` → `REGISTERING`；其余 → `SETUP`。
  - 不在列表但已知：`failed`/内容批次失败 → `FAILED`；未启用（`!enabled && !boot_enabled`）→ `DISABLED`；
    `REGISTER` 阶段 → `REGISTERING`；否则 `SETUP`。
  - 其它 → `ABSENT`。`stage` = 当前全局阶段；`reason` 仅 `FAILED` 时填（已有 `diagnostic` 优先，否则以 `<id>:` 开头的
    最近初始化错误；无则空）。
- **Lua**：`rm.mod_ready(id)` → bool（`id` 为字符串；非字符串按 `luaL_checkstring` 报参数错误，与 `rm.mod_loaded` 一致；
  未知 id → false）；`rm.mod_state(id)` → `"absent"|"registering"|"setup"|"ready"|"failed"|"disabled"`（未知 →
  `"absent"`；**不返回 reason**）。
- **WASM**：`rm_mod_ready(id_ptr, id_len) -> i32`（1/0）、`rm_mod_state(id_ptr, id_len) -> i32`（`RM_MOD_STATE_*`；
  非法/未知 → 0）；不返回 reason（需要原因用 native `rm_mod_state_v1` 或日志/诊断）。
- **内容批次与阶段关系**：`SETUP` 时批次可能仍 pending（`runtime_mods_content_pending()` 为真）；`content_drain` 处理完
  （接受/拒绝/适配器不可用）后进入 `READY`。批次被拒的模组在 `READY` 阶段仍为 `FAILED`/not ready，模组可据此阻止
  依赖它的菜单项/任务出发（Akumi 的“柜台确认”场景）。`reason` 不是完整诊断报告；B1.2 报告部分已把 ABI/能力/注册结果/
  hook 顺序/claim 归属/资源计数/安全 `reason` 码统一进 `compatibility.json` schema 2（§11.9 与
  [兼容性报告](RUNTIME-MODS-COMPAT.md)；逻辑键/映射层已由 B1.2b 实现，见 [身份规则](RUNTIME-MODS-ABI-V18-IDENTITY.md)）。

**典型场景**（全局阶段 / 单模组结果）：

| 场景 | 全局 stage | `rm_mod_ready_v1` | `rm_mod_state_v1.state` |
| --- | --- | ---: | --- |
| 初始/未加载 | `pre_register` | 0 | `absent`（未知） |
| 加载中 | `register` | 0 | `registering` |
| 已加载、无批次，尚在 SETUP | `setup` | 0 | `setup` |
| 无批次，进入 READY | `ready` | 1 | `ready` |
| 有 pending 批次（SETUP 中） | `setup` | 0 | `setup` |
| 批次全部成功，进入 READY | `ready` | 1 | `ready` |
| 批次被拒/适配器不可用 | `ready`（或 `setup`） | 0 | `failed`（reason 取诊断） |
| 控制器存在但未绑定就绪 | `ready` | 0 | `setup` |
| 初始化失败/回滚 | 任意 | 0 | `failed`（reason 为失败原因；≤127 B） |
| 已知但未启用 | 任意 | 0 | `disabled` |
| 未知 id | 任意 | 0 | `absent`（`rm_mod_state_v1` 返回 0；非法参数才 -1） |
| 关闭阶段（活跃模组） | `shutdown` | 0 | `setup`（未失败、非 READY；`reason` 空） |

### 11.5 环境查询（environment）

`int (*environment_get)(const RmHostApi *api, RmEnvironmentV1 *out)`；结构 **16 B**：`size`(0)、`version`(4)、`mode`(8)、
`flags`(12)。`RM_ENV_CLIENT=1`；`RM_ENV_SERVER=2` 预留（U30）。成功 0，写 `mode=RM_ENV_CLIENT`、`flags=0`；参数非法
（`api` 不属于当前模组、`out==NULL`、`size<16`、`version!=1`）→ `-1`，错误 `environment_get: invalid out (need size=16 version=1)`，
不写 `out`。**B1 只报 client**；`0x0002 environment` 能力=1/1 只表示查询接口就绪，不宣称 server/headless 已实现。
`environment_get` 是 v18 表内 native 接口；Lua/WASM 通过能力查询确认接口就绪，server 模式与入口分离留给 U30/B3。

### 11.6 Manifest 能力协商（`[mod]`）

```ini
[mod]
requires_capabilities = 0x0001, 0x0005@1
optional_capabilities = 0x0005
```

- 语法：逗号/空格/制表符分隔；token = `ID` 或 `ID@MIN_VERSION`；ID 可十六进制（`0x0001`）或十进制（`1`），
  `1..0xffffffff`（C 侧 `strtoul(base 0)`，前导 `0` 按八进制；`rmod_check` 同规则）；`@N` 十进制 `1..0xffffffff`，缺省 1；
  每列表最多 16 项；同一列表重复 ID / 空列表 / 格式错误 / 超长 → 清单解析失败、该模组加载失败。
- 满足 = `supported==1 && capability_version >= min_version`。
  - **必需缺失**：实例化前失败，错误 `missing required capabilities: 0x0001, 0x0005@1`（按 token 顺序、逗号+空格分隔；
    `supported=0` 或版本不足都算缺）；不运行 `rmod_init`/Lua/WASM 初始化，`rm_mod_state_v1.state=failed`。
  - **可选缺失**：日志 `[rm] <id>: optional capabilities unavailable: 0x0005@1`，允许加载并降级；模组应二次查询确认。
  - 同一 ID 同时出现在 required 与 optional：运行时允许（按 required 判定）；`rmod_check` 仅 warning。
- 旧模组不写这两个键不受影响；旧宿主忽略未知 `[mod]` 键。**需要 v18 能力且必须硬失败的模组仍应声明
  `native_abi_min = 18`**（旧宿主不识别能力键，会按旧协商加载；旧宿主也无法运行用到 v18 表字段/新导入的代码）。
- `rmod_check.py`：结构性错误（空/非法 token/非法版本/重复/超 16）报 **error**；未知能力 ID、保留/预留占位
  `0x0003`（content32；`0x0004` icon16 自 U29 起为 v1）、`@min_version` 高于本宿主能力版本、同 ID 同现 required/optional 报 **warning only**。
  已知能力表与 §11.2 一致（U28a 后 `0x0006 content32.catalog` = v1，`@1`/无版本不再告警）；warning 如
  `needs reserved capability 0x0003 (content32) @1, this host provides v0 (...)` 或
  `needs capability 0x0006 (content32.catalog) @2, this host provides v1 (...)`。

### 11.7 协商矩阵、v17/v13 兼容与 U28–U33 状态

协商矩阵与失败用例的完整表见 [Native ABI 政策](RUNTIME-MODS-NATIVE-ABI-POLICY.md)「V18 表」与
[RFC](RUNTIME-MODS-ABI-V18-RFC.md) §4.7；要点：导出 `rmod_abi_min/max` > manifest `native_abi_min/max` > 缺省；候选按
18 → 17 → 13 与声明范围求交；未声明固定 `17 → 13`（永不含 18）；`17..18`/`13..18` 先试最高共同版本（二进制干净拒绝可继续下降；已注册状态后失败不降）；`18..18` 在旧宿主
无交集；v18→v17 与 v17→v13 都只在**未留下宿主状态**时允许回退（否则 `init failed after registering host state;
not retrying older ABI`）；无交集错误动态列 `v13`/`v17`/`v18`；非法范围 `bad native ABI range`。

**U28–U33 状态（2026-12-31，V18 B1.1 + U28a 后；以 STATUS/RFC 为准）**：

| 编号 | 主题 | 状态 |
| --- | --- | --- |
| U28a | 32-bit 内容 ID：8 个 catalog-only kind（item/equipment/trait/monster/quest/map/recipe/custom）host 侧 u32、不动公共 ABI/guest 格式 | **已实现（独立 PR，2026-12-31；仅离线验证）**：`RmClaim.id`/`RmInstance.content_id` → u32；catalog-only `hi=0xffffffff`（custom 1..0xffffffff）；Lua 5 处 `0xffff` 上界与 `mhgu.lua` metadata 上限对齐；`0x0006 content32.catalog` = `1/1/0`；guest 绑定类仍拒绝 >0xffff；不升 ABI、不改 `RmCatalogV1`/v17 视图；`0x0003 content32` 仍为 U28b 占位 0/0。证据 [2026-12-31-u28a-content32.md](evidence/2026-12-31-u28a-content32.md) |
| U28b | >0xffff 的 guest 绑定类 ID（weapon_piece/style_id/model_id/weapon_type；icon_slot 已 U29 为 u16）与格式 v2（WID3/`mAttr`/存档 v4（提案）/WPN10 或独立导出） | **未实现/延后**；等具体 >0xffff 案例再立项；按 [注册表上限评估](evidence/2026-12-30-registry-limits.md)、[IDENTITY](RUNTIME-MODS-ABI-V18-IDENTITY.md) 与 [RFC](RUNTIME-MODS-ABI-V18-RFC.md)；禁止截断/回绕/静默重映射；迁移前备份、旧版不能安全回写时拒绝 |
| U29 | >255 私有图标槽（u16 图标槽 128..65535） | **已实现（2026-12-31，仅离线验证）**：`0x0004 icon16` = 1/1/0；host `content_kind` 128..65535 + Lua `mhgu.lua` 能力门控 + GU `ICONS`/`draw`/`weapon_type`/native `icon_slot`/展示全链 u16 + 独立单函数端点 `mhgu_register_icon_v2`（不新增 WPN10）；WPN9 `register_icon(u8)`/`Weapon.icon: u8` 保留；不改 ABI/导出/存档/网络；实机/旧外部模块回归未做；`map` 72 槽另开 issue、不并入 V18 首发 |
| U30 | 环境/入口分离（manifest client/server/both、独立入口、服务端禁用 render/HUD/touch） | **未实现**；B1 仅交付 `environment_get` 查询（当前只报 client）与 `0x0002` 能力=1/1（接口就绪，不宣称 server）；完整环境/入口需先有 headless/服务端运行时（B3） |
| U31 | 联机握手（协议版本 + mod 清单摘要 + api/native_abi + 关键内容 ID；拒绝/降级；双实例验证） | **B4-min 核心已离线实现（2026-12-31，纯 C 协议库 `runtime/mod_handshake.{h,c}` + `tests/test_handshake.c` 1380 checks）**；**接线 Slice 1 已落地（2026-12-31）**：纯宿主层 `runtime/mod_handshake_host.{h,c}` + 适配层 `runtime/net/handshake.c`（LDN 虚拟 UDP 47360 广播 `vsock_host_*`、`vsock_deliver` 端口拦截、`MHGU_RM_HANDSHAKE=0` 开关、游戏线程 tick、B1.2b 身份/格式/lag 快照）、`compatibility.json.handshake` 对象（未初始化/关闭后 `null`、禁用 `enabled:false`+空 peers）；`tests/test_handshake_host.c`（`make test-handshake-host`，472 checks）+ `test-runtime-mod` `test_compat_report_handshake`（+77 checks 至 3247）；见 [HANDSHAKE](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) §5.4/§7.1/§8.1 与 [证据](evidence/2026-12-31-abi-v18-b4min-wiring.md)。**接线 Slice 2b/2c 已落地（2026-12-31，仅离线）**：QUERY/ANSWER 门禁状态机（重试 750 ms/超时 1500 ms/`NEED_RESOLVED` 回填/聚合）、`FN_START (0x5bf934)` 出发拦截 + `0x5b7b94` 恢复 + `0x8c02a4` 兜底、XTH 中途加入 `phase=8` 门禁、`compatibility.json.handshake.last_gate` 与单行提示；`tests/test_handshake_host.c` 551 checks、`test-runtime-mod` 3280 checks（+33）、`tests/test_handshake_gate.c` 326 checks（`make test-handshake-gate`，`handshake_gate.c` 无头模型测试）；见 §5.5/§7.2 与 [证据](evidence/2026-12-31-abi-v18-b4min-gate.md)。**2027-01-01 W2 明细日志已补（仅离线）**：`MHGU_RM_HANDSHAKE_LOG=1` 输出 `detail: ` 前缀逐事件日志（默认关闭零输出），`test-handshake` 1388 checks、`test-handshake-host` 613 checks，见 §5.6 与 [evidence/2027-01-01-abi-v18-handshake-detail-log.md](evidence/2027-01-01-abi-v18-handshake-detail-log.md)。**未做**：逐项门禁 UX/F1、`RMHS_MODE_JOIN` 接线、F_AUX、T14 双实例/真实联机、真实游戏回滚演练（`FN_START` 改后未再实机）、B2 格式 v2；**B4-min 门禁未达成**。完整 B4 未实现；离线单人跳过；旧端无握手保留旧组合、不发其无法解码的 v2 数据 |
| U32 | 生命周期阶段/钩子、就绪与失败原因、按 owner 回滚 | **部分落地（B1.1 + B1.2 报告 + B1.2b 身份映射）**：阶段（PRE/REGISTER/SETUP/READY/SHUTDOWN）+ native/Lua hooks + `rm_mod_ready_v1`/`rm_mod_state_v1`（Lua/WASM 查询）+ 阶段 hooks 的 owner 清理；**B1.2 报告部分**：`compatibility.json` schema 2（`host`/模块 ABI/能力/注册结果/`hook_order`/`identity`/`resources` 静态子集/`reason` 安全码，§11.9）；**B1.2b**：逻辑键/归属映射/`mapping.json`/`mapping_version`/`digest`/预留/逻辑键冲突/报告 identity 完整视图（§5.3.3、§11.9）；**剩余**：特效 owner 计数/失败回滚（B1.2b/U32 follow-up）、按内容批次/依赖的更细粒度就绪（B1.2b/B2）、映射迁移/清理/跨端合并工具（B2/后续）、热重载前置（未实现） |
| U33 | 离线数据生成与发布约定 / 配置导入导出与可选热重载 / 内建 API 全量审计 | **未包含 B1**；既有 RM-Tools/`rmod_check`/`rmod_list`/`rmod_pack`/F1 设置已落地；仍缺统一离线清单/图标槽位/派生树生成入口、配置导入导出、热重载（依赖 U32 稳定）、特效/音效/怪物/UI provider 全量审计 |

### 11.8 验证与限制

- **已验证（Linux 无头/CI）**：`tests/test_native_abi.c` 的 v18/v17/v13 布局/结构断言；`tests/native_abi_mod.c` 协商 modes；
  `tests/test_runtime_mod.c` 能力/生命周期/就绪/状态/manifest 能力/阶段过渡/回滚/环境用例；`tests/test_rmod_check.py`
  能力键校验；`make test-native-abi`、`make test-runtime-mod`、`make ci`、`make leak-runtime-mod`；N-1 旧视图/旧模组夹具。
  U28a 另由 `tests/test_runtime_mod.c::test_u28a_catalog_content32`（Lua 全 8 类 >0xffff / guest 类拒绝 / 冲突 / 实例）、
  `tests/native_content_mod.c`（native claim/meta/instance >0xffff 与 guest 拒绝）、`tests/wasm_monster_mod.c`（WASM
  `rm_catalog_v1` 32-bit）、`tests/native_abi_mod.c`/`native_v18_mod.c`/`wasm_v18_mod.c`（`0x0006` = 1/1/0）覆盖。
  精确命令、计数与输出见 [`evidence/2026-12-31-abi-v18-b1.md`](evidence/2026-12-31-abi-v18-b1.md)、
  [`evidence/2026-12-31-u28a-content32.md`](evidence/2026-12-31-u28a-content32.md) 与 [STATUS](RUNTIME-MODS-STATUS.md)。
  **B4-min 核心**另由 `tests/test_handshake.c`（`make test-handshake`，1380 checks，接入 `make ci`）离线覆盖；它是独立纯 C
  协议库（`runtime/mod_handshake.{h,c}`），**不暴露为运行时 API/ABI**。**接线 Slice 1** 由 `tests/test_handshake_host.c`
  （`make test-handshake-host`，472 checks，接入 `make ci`；假 ops/时钟/发送/日志/身份，无 OS/网络）与
  `tests/test_runtime_mod.c::test_compat_report_handshake`（真实报告导出路径绑定假宿主，校验 `handshake` 对象/`null`/禁用/
  重复导出；+77 checks）离线覆盖；`runtime_mods_identity_snapshot()` 仅内部声明（`runtime_mod.h`，非导出/非 ABI），
  HELLO 携带映射版本/digest 快照、`compatibility.json.handshake` 在运行时宿主初始化后输出对象（未初始化/关闭后仍 `null`）；
  **逐项门禁 UX/F1、`RMHS_MODE_JOIN` 接线、T14 双实例与 B2 格式 v2 仍未实现，B4-min 门禁未达成**（QUERY/ANSWER 门禁、出发/中途加入拦截与 `handshake.last_gate` 已按 Slice 2b/2c 接线，仅离线、`FN_START` 改后未再实机）。
- **未验证/限制**：真实游戏、Windows、Android、Android ARM64、联机双实例、存档迁移/回滚、特效 owner 失败回滚与资源库
  排空（`EFFEKSEER=1` Windows 构建；B1.1 不实现）、旧外部插件（Anime Toon 等）实机回归、`rmod_check` 与宿主在未知/
  边界清单上的全部组合。未实机项不得宣传为稳定（RFC §9 验证矩阵）。
- **后续阶段未包含**：U28b/U30/U31/U33 实现、effects owner 计数/回滚、QUERY/ANSWER 门禁/UX 与完整握手、格式 v2、映射迁移/孤儿清理/跨端合并工具（U29 已另行交付，见 §11.7 U29 行）。
  这些按 [RFC](RUNTIME-MODS-ABI-V18-RFC.md) 分阶段推进。**进展（2026-12-31）**：**U28a 已独立交付**（catalog-only 8 类 host 侧 u32 + `0x0006`，§5.3.1/§11.7）；**B1.2 报告部分已合入**（诊断报告 schema 2，§11.9）；**B1.2b 身份映射已实现**（逻辑键/`mapping.json`/`mapping_version`/`digest`/预留/逻辑键冲突/报告 identity 完整视图，§5.3.3、§11.9）；**B4-min 核心已离线落地**（纯 C 协议库 `runtime/mod_handshake.{h,c}`：冻结 wire format/离线判定/状态机；`tests/test_handshake.c` 1380 checks；**不是**运行时 API/ABI）；**B4-min 接线 Slice 1 已落地**（HELLO UDP 47360 传输/开关/游戏线程 tick/`compatibility.json.handshake` 对象；`tests/test_handshake_host.c` 472 checks 与 `test_compat_report_handshake`；无 ABI/导出/API 变化）；**B4-min 接线 Slice 2b/2c 已落地**（QUERY/ANSWER 门禁、`FN_START`/`0x8c02a4`/XTH 中途加入拦截、`handshake.last_gate`；`tests/test_handshake_host.c` 551 checks、`test-runtime-mod` 3280 checks、`tests/test_handshake_gate.c` 326 checks（`handshake_gate.c` 无头模型测试）；仅离线、`FN_START` 改后未再实机；无 ABI/导出/API 变化；**B4-min 门禁未达成**）；effects owner 计数/回滚、`formats` 的 save/icon/迁移摘要、**逐项门禁 UX/F1、`RMHS_MODE_JOIN` 接线、T14 双实例**、`handshake` 的本地 `mapping` 摘要/逐项 `missing[]/conflicts[]`、F_AUX 与 B2 格式 v2 仍**未实现**（effects/UX/T14/B2/B4）。

### 11.9 兼容性报告 schema 2（B1.2 报告部分 + B1.2b 身份映射 + B4-min 接线 Slice 1 `handshake`，2026-12-31）

> 状态：B1.2 报告部分已合入（PR #89）；**B1.2b 身份映射/identity 完整视图已实现（Linux 无头/CI）**；**B4-min 接线 Slice 1 已在 `feat/abi-v18-b4min-wiring` 把 `handshake` 从恒 `null` 扩展为“运行时宿主初始化后输出对象、未初始化/关闭后 `null`、禁用 `enabled:false`+空 peers”**（Linux 无头/CI）。按契约仍**仅诊断输出**，不改变 ABI/派发/加载/claim 语义（B1.2b 的 claim 预留/绑定属于 §5.3.3 的已实现 host 行为，不在报告内；handshake 只发送/接收 HELLO，不改变游戏行为）。完整字段/消费者约定/限制见
> [RUNTIME-MODS-COMPAT.md](RUNTIME-MODS-COMPAT.md)；测试/输出见 [B1.2 报告证据](evidence/2026-12-31-abi-v18-b12-report.md)、[B1.2b 身份映射证据](evidence/2026-12-31-abi-v18-b12-identity.md) 与 [B4-min 接线 Slice 1 证据](evidence/2026-12-31-abi-v18-b4min-wiring.md)。

- **文件/动作不变**：仅 F1 显式 `rm.manage:export-compat` 写 `<runtime_mods>/compatibility.json`（tmp + 原子替换）；启动不写；schema `1 → 2`，
  `format` 仍为 `mhguxx-rm-compat`。schema 1 的所有键（`launcher`/`platform`/`game`/`api`/`native_abi`/`hook_stats`/`modules`/
  `registrations`/`claims`/`conflicts`）保留**原名、原顺序、原语义**；新增字段均为加法。schema 只在破坏性变更时递增；旧消费者按
  `format` + `schema >= 1`（或 2）判断并忽略未知键。
- **`host`**：`api`(=1)、`native_abi`(=18)、`abi_min`(13)、`abi_max`(18)、`platform`、`game`、`effects`（是否导出 `rm_native_effects_v1`）、
  `capabilities`（ID `0x0001..0x0006` 各 `{id,supported,version,flags}`，与能力查询同源；**`0x0006` 不硬编码**，U28a 合入后为
  `1/1/0`；U29 后 `0x0004` icon16 亦 `1/1/0`，`0x0003` 仍 `0/0/0`；`effects` 与 `0x0005` 一致）。
- **`modules[]` 扩展**（追加在 schema 1 字段之后）：`kind`/`version` 原已有；新增 `declared_abi`（manifest `native_abi_min/max` 归一化为
  `{min,max}`，未声明或 manifest 未解析为 `null`；库导出 `rmod_abi_min/max` 的覆盖不单列，以 `actual_abi` 为准）、`actual_abi`（已加载
  native 实际视图；Lua/WASM/失败/禁用为 `null`）、`capabilities{required,optional,missing}`（`{id,min}` 对象；`missing` 为 required 后 optional
  中未满足项，按 `(id,min)` 去重；可选缺失不导致失败）、`registration{batch,accepted,rejected,rc}`（`batch` 同 v1；`accepted` 已接受批次数；
  `rejected` 最终态为 rejected 时 1；`rc` 末次返回码）、`reason`（仅在失败/内容结果出现，固定安全码：`missing_capabilities`/
  `load_failed`/`content_rejected`/`content_unavailable`；不导出自由文本/路径/日志；内容被拒时 `state` 仍按 v1 为 `loaded`）、
  `identity{claims}`（当前持有活动 claim 数）。
- **`hook_order`**：以 `seq` 排序的活动 `hook`/`insn`/`patch` 紧凑列表：`{seq,owner,target,kind,priority,phase,size}`；`target` 为
  `{region,offset}`（仅 `main`/`sdk` 文本相对偏移）或 `null`（无便携位置，如堆/匿名 patch）；不含阶段 hook/事件/裸写；不改变 `registrations`。
- **`identity`（B1.2b 已实现）**：`mapping_version`、`digest`（entries 数组规范字节的 SHA-256 前 16 字节；空映射为 `sha256:4f53cda18c2baa0c0354bb5f9a3ecbe5`；unavailable 为 `""`）、`implemented`（映射文件加载/校验成功即 `true`，**文件不存在也算 `true`**；加载/校验失败为 `false` 并降级：version 0、digest `""`、entries 仅活动 unkeyed claims、conflicts 仅 numeric）；`entries` = 映射 entries（`{owner,kind,id,key,status,aliases,legacy_ids,content_hash}`，含无活动 claim 的 entry；`status` 为有效状态：存 `active` 按 owner 已加载/已知禁用/其它 → `active`/`disabled`/`orphan`，存 `disabled`/`orphan` 原样）+ 未被映射 `id`/`legacy_ids` 覆盖的活动 unkeyed claims（`{owner,kind,id,key:null,status:"unkeyed"}`），按规范 `kind` 名 → `id` → `owner` 排序；`conflicts` = numeric（`{class:"numeric",kind,id,owners}`；预留冲突 owners 为 `[mapping-owner, requester]`）+ identity（`{class:"identity",kind,id,key,owners}`；`key`/`id` 为本次请求值，`owners` 去重）；`unresolved: []`。顶层 `conflicts` 保留旧行并追加 identity 行 `{"kind":"identity","earlier","owner","type","id","class":"identity","key","owners"}` 与预留 `content_claim` 行的 `"reserved":true,"key"`。映射/预留/绑定/冲突规则见 §5.3.3 与 [IDENTITY](RUNTIME-MODS-ABI-V18-IDENTITY.md) §2/§4。**不伪造逻辑键/摘要**；`identity.mapped`（模块级映射摘要）、`unresolved` 引用解析、effects owner、握手与 B2 `formats` 仍未实现。
- **`resources`（静态子集）**：`effects_owners`（U32：活动 F21 client owner 按所属模组 id 分组 `[{"owner":"<id>"|"null","count":N}]`，按 owner 排序、无归属最后；无 effects 模块或无 owner 时 `[]`；`host.effects` 不等于资源可用）、
  `guest_blocks`（guest arena span 数，含可复用空闲 span，与 `native_registration_count` 的 guest 项一致）、`ldn_sockets: []`（net 层未暴露
  owner 归属）、`claims`（活动 claim 数；B1.2b 起不再保证等于 `identity.entries` 长度，映射 entry 可多于活动 claim）、`instances`、`stage_hooks`（仅仍 active 的一次性阶段 hook）、`content_batches`（尚未 drain 的 pending 批次数）。
  仅计数/标识，不含路径/句柄/负载。
- **`formats` / `handshake`**：`formats` 仍为静态当前格式 `{"content":1,"wid":2}`（content 注册/目录格式代 1、WID2；**不是**格式 v2 能力信号；
  `save`/`icon`/迁移摘要待 B2 才加入）。`handshake`（B4-min 接线 Slice 1）：
  - **`null`**：未绑定/未初始化宿主（headless/单元报告、`handshake_shutdown()` 后）；现有 headless 测试仍断言该值。
  - **对象**：`{"enabled":bool,"protocol":1,"instance":"0x<16 hex>","peers":[{"ip":"a.b.c.d","instance":"0x<16 hex>","mapping_version":N,"mapping_digest":"<32 hex>","abi_actual":18,"abi_min":13,"abi_max":18,"formats":{"content":1,"wid":2,"save":3,"icon":8},"lag_comp":"on|off|unknown","age_ms":N}],"stats":{"hello_tx":N,"hello_rx":N,"drops":N,"malformed":N}}`。
  - **`enabled:false`**（`MHGU_RM_HANDSHAKE=0` 启动）：`peers:[]`、`hello_tx:0`、`hello_rx:0`；入站 47360 丢弃计入 `drops`（不解析、不计 `malformed`）；`instance` 仍为进程实例。
  - **口径**：`peers` 仅含 TTL 内（age `< 5000 ms`）peer，按数值 IP 升序（并列按 instance 升序）；`mapping_digest` 为对端 HELLO 的 16 B 摘要小写 hex（对端映射不可用→version 0 + 全零）；`lag_comp` 缺 TLV 为 `"unknown"`；`age_ms` 为导出时 `now_ms - seen_ms`（时钟回退按 0）；`hello_tx` 为发送回调接受的 HELLO 帧数；`hello_rx` 为被接受的有效 HELLO 数（含重复/变更）；`drops` 为所有被拒入站数据报（disabled/self/限速/畸形/伪造/stale/离线；含 `malformed`）；`malformed` 为畸形/未知类型/超长帧子集；合法 QUERY 被核心计数并按 Slice 1 忽略（不计 `drops`，无 ANSWER）。发送失败/离线丢弃的宿主内部计数不导出。
  - **不含**：本地 `mapping{version,digest}` 与逐项 `missing[]`/`conflicts[]` 数组（只有做过门禁后追加的 `last_gate{quest,mode,verdict,peers,timed_out,summary}` 聚合摘要；不伪造）；不写路径/句柄/原始字节；`peers[].ip` 为明文虚拟 IPv4、`instance` 为随机会话值（公开分享前复核；脱敏策略未定）。schema 仍为 **2**（加法取值）。
  - 验证：`test_compat_report_handshake`（未绑定 `null` → 绑定假宿主+1 peer 精确对象/JSON 合法/重复导出逐字节一致 → 解绑 `null` → 禁用 `enabled:false`+空 peers；`runtime_mods_identity_snapshot` 空映射/不可用/关闭后）；`tests/test_handshake_host.c` 覆盖报告格式化/排序/age/截断/绑定锁；`make test-runtime-mod` 3247 checks 双后端、`make ci`、`make leak-runtime-mod`；详见证据。
- **`content_meta` 顶层可选 `"online"` 声明（B4-min Slice 2a 纯解析库，尚未接线到宿主）**：`runtime/mod_handshake_deps.{h,c}` 定义并解析 `content_meta` JSON 顶层可选 `"online"` 对象（`guest_id`/`version`/`hit_settlement`/`formats`/`requires[]`/`provides[]`，详见 [HANDSHAKE](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) §4.4 与 [Slice 2a 证据](evidence/2026-12-31-abi-v18-b4min-deps.md)）。**无运行时 API/ABI/导出变化**（`rm.content_meta` 仍透传 JSON 文本，缺省 `"online"` 按 unkeyed/opaque 处理）；宿主/网络/游戏门禁尚未接线，`mhgu.lua` 暂未自动生成 `"online"`。
- **验证（Linux 无头）**：`tests/test_runtime_mod.c` 的 `save_report` 内置严格 JSON 校验器；`test_compat_report` 校验 schema 2 与 v1 字段/前缀/
  `hook_order` 顺序/`identity`/`resources`；`test_compat_report_schema2` 覆盖 `host` 能力（含 `0x0006` 跟随查询）、加载/失败/manifest 能力 mod
  的 required/optional/missing、declared/actual ABI、`pending→registered/rejected/unavailable` 批次、数字 claim 冲突的 `identity.conflicts`、
  失败回滚不入账、`guest_blocks`/`instances`/`stage_hooks`/`content_batches` 计数与重复导出逐字节一致；`test_identity_mapping` 覆盖映射
  文件/版本/digest/content_hash、重启幂等、别名/摘要更新、unkeyed 不建映射、预留/自动分配跳过、逻辑键冲突、预置 disabled/orphan 有效状态、
  不可用降级（损坏/摘要不符/重复）、保存失败回滚与报告 mapped/unkeyed/numeric/identity 行；B4-min 接线 Slice 1 新增
  `test_compat_report_handshake`（`handshake` 对象/`null`/禁用、身份快照、重复导出逐字节一致）与 `tests/test_handshake_host.c`
  （472 checks，假 ops/时钟/发送/日志/身份；见 [B4-min 接线证据](evidence/2026-12-31-abi-v18-b4min-wiring.md)）。详见证据。
