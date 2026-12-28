# Forge 共存与窄桥（不变量：不做全量 Forge 桥）

> 状态：2026-12-27（master，0.27.0-preview 之后）；对应代码 `runtime/forge.c`、`runtime/forge_scoped.inc`、`runtime/loader.c`、`runtime/mod_native_scoped.h`；实机证据 [`evidence/p2/run185-forge-narrow-bridge.txt`](evidence/p2/run185-forge-narrow-bridge.txt)。
> 本文是 Forge 共存/桥接的唯一入口；`docs/archive/RUNTIME-MODS-VS-FORGE.md` 是 2026-12-24 的历史对比，不按旧数字判断现状。

## 0. 结论与边界

**不做全量 Forge 桥**：不把 Forge `.nro`/Forge API/Forge 插件导入 RM 的 F1、事件、设置、冲突页，不做通用 Forge API 兼容层，不接管旧 Forge 插件生态。原因：

- 全量桥成本/风险远大于收益：要重做 NRO 加载、Forge API 导入表、Forge ImGui/NVN/文件/纹理/键位/插件依赖，并让两套 hook 引擎（RM 托管 hook + Forge detour）在同一地址链上共存；任意客机代码不可回滚，和 RM 的冲突/审计/回退模型冲突。
- 二进制里 Forge 仍在：旧 `.nro` 插件继续走 Forge 共存即可；RM 新模组用三端 API 重写。
- 上游 Forge 仍在变化（PR #613 126→510 插件尚未合并，维护者在等 “impending mod changes”）；追兼容是移动靶。本 fork 已在 run204 把模块上限做到 **1024（1022 个 Forge 插件）**、kernel regions 4096（见 §1.1），高于上游提案；上游若合并再对账。
- 人力优先给注册机 §5.3.8、真实游戏逐屏验证和标杆模组重写。

**实际提供的是三座窄桥 + 共存体验**：

| 窄桥 | 作用 | 入口/位置 |
| --- | --- | --- |
| 1. Forge 原样共存 | 旧 Forge `.nro`/`subsdk` 继续由内置 Forge 加载器跑；RM 与 Forge 在同一进程独立加载 | `runtime/forge.c`；F1 的 Forge-Mod / Runtime-Mod 分列 |
| 2. scoped Forge companions | native RM 模组按需挂**受信** Forge `.nro`（外观联动武器特效等）；受限子集、显式生命周期、可失败回退 | `rm_native_forge_v1`（`mod_native_scoped.h` / `forge_scoped.inc`） |
| 3. 旧 SDK 内容共存 | 旧 `mhgu-sdk.nro`/`frontier_maps.nro` 内容插件与 Relink 内置 GU 注册共享同一套表/ID；旧档只读回退、新版扩展档 | API §5.3.8、`runtime/gu/README.md` |

另外有 `rm.shared_*` + `sdk/runtime-mod/lib/forge_snapshot.lua` 的**共享状态**（文件/客机块 KV）；它不是代码桥，Forge 侧写入适配器仍属外部/待补。

## 1. scoped Forge companions（`rm_native_forge_v1`）

**只给受信 guest 插件用**；不是沙箱，不能回滚任意游戏写入。仅 native RM 模组在 `rmod_init` 中通过 `dlsym`/`GetProcAddress` 解析 `rm_native_forge_v1`，校验 `abi == 1 && size >= sizeof(RmScopedForgeV1)` 后使用。支持的入口/导入见下（实现：`scoped_symbols`、`scope_*`）。

### 1.1 支持矩阵

| 项 | 支持 | 说明/限制 |
| --- | --- | --- |
| 插件形态 | AArch32 Forge `.nro`（flat image，NRO0/MOD0） | `stage(api, basename, bytes, size)` 只在 `rmod_init`（`forge_finish_staging` 之前）成功；基名须 `*.nro`、无 `/ \ :`、≤255 字符；同一全局 Forge 插件名优先（返回 `RM_SCOPE_DUPLICATE`）；scoped 之间可重名但不互相发布符号 |
| 入口符号 | `forge_onLoad`、`forge_onInit`、`forge_onUpdate`、`forge_onImGuiInit`、`forge_onImGuiRender`、`forge_onImGuiFreeRender` | 至少一个 `onUpdate/onInit/onImGuiRender/onImGuiFreeRender`；函数须在 text 内且 4 字节对齐；`forge_onNvn*` **拒绝**；无热卸载 |
| DT_INIT / 构造 | 标准预设的 `DT_INIT = init()` **支持**（对齐且在自身 text 内；首次 tick 先于 `onLoad` 执行一次） | `DT_INIT_ARRAY`/`DT_FINI_ARRAY`、TLS、静态初始化数组 **拒绝**；`init_array` 不能绕过 |
| 导入符号（白名单） | `forge_hook_create`；`forge_mem_get*`；`forge_input_*`；`forge_log*`；`forge_fs_openFile`、`forge_fs_fileExists`、`forge_fs_readFile`、`forge_fs_closeFile`、`forge_fs_getFileSize`、`forge_fs_getRomFsMountPoint`；`forge_graphics_isMenuVisible`；`ig*`（ImGui 入口，`igImFileWrite` 除外） | 未列出的导入一律拒绝并记录 `[forge:scope] ... unsupported import`；`forge_onNvn*`/NVN 回调不支持；`forge_hook_createWithContext` 等不在白名单 |
| 托管 hooks | `forge_hook_create`（入口 hook） | 经 `scope_hook` 装入 scope gate（最多 256 个）；目标须在 game text 内；handler 4 字节对齐；插件不活跃时 gate 直接转发到 predecessor；返回 `RM_SCOPE_HOOK (-6)` 表示 hook 拒绝 |
| 文件/资产 | `forge_fs_openFile/readFile/fileExists/getFileSize/closeFile` 对 **精确绑定** 的 guest 路径生效 | `asset(api, handle, guest, utf8_path)` 在首次 tick 前绑定：`guest` 须为 `app:/nativeNX/...` 或 `rom:/nativeNX/...`；只读；同一 guest 路径只能绑定一次（重复 → `RM_SCOPE_INVALID`）；最多 128 个并发句柄；插件停止时关闭其句柄；写文件/未知路径不转发 |
| 读视图 | `views(api, handle, items, count)`：最多 12 段、每段 1–64 B、Heap 内、互不重叠 | 只影响该插件解释器执行的、完全落在范围内的读；写、宿主函数、其他插件看到真实内存；重叠/越界 → `RM_SCOPE_INVALID`；`count = 0` 清空 |
| 生命周期 | `stage`（init）→ `asset`/`views`（`host.frame`，首次 tick 前）→ `tick(api, handle, seconds)`（每 `host.frame` 一次，`dt` 有限且 ≥0）→ `stop(api, handle)`（卸下/关闭） | 首次 tick：`m->init`（如有）→ `onLoad`（版本检查，超 FORGE 2.0 返回 `RM_SCOPE_VERSION (-5)`）→ `onInit` → `onUpdate(dt)`；停止后 `active=false`，hook 转发 predecessor、文件句柄关闭；**代码、hook 入口、guest 全局常驻到进程退出**，无热卸载/自动回滚；重新装备会复用已初始化状态（不再跑 `onLoad/onInit/DT_INIT`）；owner 必须提供资源回退（export 或所需能力缺失时用纯资源版本） |
| ImGui | `forge_onImGuiInit/Render/FreeRender` 经 Forge 的 ImGui 入口调用（受支持的 `ig*` 子集）；`forge_graphics_isMenuVisible` | NVN 回调、TLS、未支持 import 的插件拒绝；`igImFileWrite` 拒绝；不支持的 ImGui 调用在 `forge_imgui.c` 层限制 |
| 安全启动 | `MHGU_DISABLE_FORGE=1`（或 `on/true/yes`；`0/off/false/no` 关闭） | 跳过全局 Forge `.nro` 插件加载，且 `scope_stage` 返回 `RM_SCOPE_UNSUPPORTED (-4)`（记录原因）；Forge 内置菜单、RM Lua/WASM/native 与内置 GU 注册仍工作 |
| 上限 | `MAX_MODULES` **1024**（main+sdk+subsdk+全局 Forge 插件+scoped 共用）；`MAX_PLUGINS` **1022**（`nscopes`/全局插件各自与共用 `g_nmodules` 检查）；kernel `MAX_REGIONS` **4096**（每 module image 3 个 region：text/rodata/data+bss）；插件 guest 内存 `PLUGIN_BASE..PLUGIN_END` 12 MiB + `PLUGIN2_BASE..PLUGIN2_END` 128 MiB（按 64 KiB 对齐）；hooks/tramp 表 **2048**、解释器函数 **1024**、kept **2048**、每 scope gates 256、句柄 128 | run204：`rt.h MAX_MODULES 128→1024`、`kernel.c MAX_REGIONS 1024→4096`（+ `_Static_assert`）；实机 1022 个 silent 插件全部加载、第 1023 个报 `at most 1022 plugins`；上游 PR #613（512/2048）仍 open，本 fork 直接 1024；hooks/interp/插件内存为独立上限，超大插件包仍可能先撞到（见 `evidence/p2/run204-forge-1024.txt`） |

错误码（`runtime/mod_native_scoped.h`）：`RM_SCOPE_INVALID=-1`、`DUPLICATE=-2`、`FULL=-3`、`UNSUPPORTED=-4`、`VERSION=-5`、`HOOK=-6`。所有 stage/拒绝/tick 失败/停止都会记录 `[forge:scope]` 日志；`forge_finish_staging` 输出 `N companion(s) staged`。

### 1.2 验证现状

- **Linux 真实游戏（run185，本机，2026-12-27）**：用 `poc/forge-bench/plugin.c`/`plugin_hook.c` 构建的 `forgebench.nro`/`hookbench.nro`（本地预设，不提交）作为 companion：
  - `stage` 两个成功 → `staged #1/#2`、`2 companion(s) staged`；
  - `forgebench` `forge_onInit` 真实运行（`[bench] forge start/end ... sum=6666686239140`）、`active #1`、`tick -> 0`；
  - `hookbench` 经 scope gate hook `main+0x67254`（`game.reaction.rank`），`hooked calls=2000000`；`active #2 hooks=1`、`tick -> 0`；
  - `stop` 两者成功（`stopped #1/#2`）。
  - 全局 `forgebench.nro` 放入 `mods/ForgeBench/romfs/nativeNX/plugins/` 时：全局插件先加载，companion 同名 `stage` 返回 `-2` 且不覆盖；另一个不同名 companion 仍工作。
  - `MHGU_DISABLE_FORGE=1`：无 Forge 插件加载/无 `[bench]`，companion `stage` 均 `-4`，RM native 模组仍加载，游戏正常到城镇（59–60 fps）。
  - **发现并修复**：原 `scoped_symbols` 拒绝任何 `m->init`，导致标准 Forge 预设（`_init = init`，如 `poc/forge-bench`）companion 全部 `-4` 无法 stage；现允许对齐且在自身 text 内的 DT_INIT（首次 tick 先调用），`init_array`/TLS/NVN 仍拒绝。
- **Windows（PR #14 作者，外部验证）**：Hunter Wardrobe / Anime Toon / 10 个武器 NRO / outfit fixture 走过 `rm_native_forge_v1`（当时未含 DT_INIT 放行；若这些 NRO 用标准预设，需要后续复测）。本项目 CI 的 Windows 无头测试**不**执行 companion。
- **Android / OHOS**：未测。
- 复测清单（Windows 或任意平台）：把上述 companion 测试模组（可自建，`dlsym`/`GetProcAddress` + `asset_read` 读 NRO 或内嵌字节）与受测 `.nro` 一起跑，检查 `staged → active → stopped`、`forge_finish_staging` 计数、安全模式 `-4`、同名全局 `-2`、异常导入/DT_INIT_ARRAY/TLS 的拒绝日志；再测实际外观联动（装备/卸下/切换外观）与长时间运行。
- 证据：[`evidence/p2/run185-forge-narrow-bridge.txt`](evidence/p2/run185-forge-narrow-bridge.txt)、日志 `run185-forge-*.log.txt`、截图 `run185-forge-companion.png`。

## 2. 旧 SDK 内容共存（`mhgu-sdk` / `frontier_maps`）

实现与完整规则见 [RUNTIME-MODS-API.md §5.3.8](RUNTIME-MODS-API.md) 与 [runtime/gu/README.md](../runtime/gu/README.md)。要点：

- **只有旧内容**：原 SDK 照常启动（Relink 不抢表）。
- **只有新版**：使用私有服务，不扫描旧表/旧 JSON。
- **混用**：检测 `mhgu-sdk.nro`、未打包 `mhgu_sdk_runtime.nro` 或导出 `relink_content_v1` 的兼容运行时；预检旧 MT 服务名、扫描 `nativeNX/table/{item,monster_reward,equipment,quest}` 与旧清单；至少一批新内容成功挂钩后，才发布旧 ABI 服务（含 `WCM1`/`WCM2`）并跳过重复的旧 SDK 运行时初始化；旧内容 NRO 仍执行自己的回调；日志出现 `legacy registrations now share Relink's GU tables`。旧服务名冲突、首批挂钩失败或无成功新批次则保留原 SDK。
- **存档**：新版扩展档 `save_0/relink-content-<slot>.json`（0..2，≤2 MiB，迁移备份 `.v1.bak`/`.v2.bak`）。**仅混用且新版文件不存在**时只读尝试 `save_0/mhgu-sdk-<slot>.json`；不合并两文件；之后只写新版扩展档；改回仅旧 SDK 看不到这些更新。切模式前备份**整个存档目录**（含 `system`、`system_backup`、`mhgu-sdk-*.json`、`frontier-rm-*.bin` 等旧数据）。
- **ID 冲突**：同一张表的 ID 不得重复；高编号武器挂起等类别时也会占号；冲突的新批次/条目被拒绝并记录。旧内容插件与新版内容不要同时声明同一 ID。
- **测试**：`make test-gu-content` 覆盖仅新版、混用、旧档回退、双向 ID 冲突、无效批次、槽位往返等（无需游戏文件/上游 checkout）；`make test-gu-replay` 与 `tests/gu_content_replay.py` 已随内置 port 清理在 run205 移除。`sdk/runtime-mod/examples/forge-content-c`（native/WASM 共用 C）与 `forge-bridge`（Lua，§5.3.8 内容）是同一批内容的三种写法，**只装一个**。
- **迁移**：旧 `mhgu-sdk`/`frontier_maps` 内容插件暂时不迁移就保留原样；要迁移到 Relink：按 §5.3.8 写 `content.json`/Lua/Native/WASM 批次，改用新 ID 或先移除旧声明；先离线副本验证 `register_content ... registered (rc=0)` 与旧档只读/新档重载。

## 3. F1 共存与安全启动

- **F1 → 模组**（PR #37 起）：`Forge-Mod` 与 `Runtime-Mod` 分列；Forge 列表显示 `mods/` 下的普通模组并逐项 On/Off、拖拽排序（PR #31），Save + 重启生效；Runtime 列表独立（管理/冲突/设置/拖拽）。`Forge menu scale` 在 Mods 页。
- **安全启动**：设置/启动器问题或怀疑 Forge 插件导致崩溃时，设 `MHGU_DISABLE_FORGE=1` 再启动：不加载 Forge `.nro` 插件、companion stage 被拒；Forge 内置菜单仍可用，RM 与内置 GU 注册/旧 SDK 内容桥仍工作（注意：安全启动下不加载 `mhgu-sdk.nro`，纯旧内容存档勿混用保存）。F1 里逐项关 Forge 模组是持久方案，`MHGU_DISABLE_FORGE` 是一次性排障。
- **Hook 顺序**（未桥接时）：端口外层 → RM BEFORE/AROUND → Forge detour → 原函数 → RM AFTER；同点同时 hook 的语义不在托管保证内，建议一个功能只由一方实现。RM 与 Forge 加载器独立，不互改表；共享状态走 `rm.shared_*` / `forge_snapshot.lua`（外部 Forge 适配器不在仓库）。
- **崩溃/回退**：native RM 模组崩溃会退出进程（见 `docs/EXIT-CODES.md`）；companion 不可回滚任意写入，先备份存档；Forge 插件问题优先用安全启动 + 逐项禁用定位。

## 4. Forge → RM 迁移对照

| Forge 能力 | RM 写法（新模组优先） | 示例/文档 |
| --- | --- | --- |
| `forge_hook_create(target, detour, &orig)` | `rm.hook(addr, phase, prio, fn)`（任意入口）或命名点 `game.update/hit/...`；指令级 `rm.hook_insn`；`rm.REPLACE/AROUND`、参数/结果读写、链/冲突 | `hit-logger`、`hit-settle-log`、`game-events`、API §3 |
| `forge_patch_create/enable/disable` | `rm.patch_add(addr, bytes, label)` / `rm.patch_remove`；代码补丁自动解释执行；托管叠加/回退 | API §3、tests |
| `forge_mem_*` / 游戏函数调用 | `rm.guest_read/write_*`、`rm.guest_call`、`rm.guest_alloc/free/exec`、`rm.guest_scan`、`rm.game_base/point_addr`；native `guest_call_ex/fp_ex` | API §3/§4 |
| `forge_log` | `rm.log(level, msg)` / native `api->log` | 各示例 |
| Forge ImGui 菜单/叠加 | `rm.ui_panel`、`rm.ui_page`、`rm.hud_*`、`rm.ui_text_at/image_at/button`、输入/键位/触屏 | `ui-panel`、`ui-image`、`hud-panel`、`f1-page`、`p2-panel` |
| `forge_input_*` / 键位 | `rm.keybind_*`、`rm.input_*`（键鼠/摇杆/触屏）；native `input_*`/`keybind_*` | API §3；`native_p4_mod.c` |
| `forge_fs_*` / 资源 | `rm.asset_read`、`rm.romfs_read`、`rm.save_read/write`、`rm.data_read/write`、romfs overlay（资源覆盖） | API §3/§5；音频/图标示例 |
| 自定义武器/防具/道具/风格/狩技/怪物/任务/地图/工房 | **§5.3.8 内置 GU 注册**（Lua/Native/WASM，`native=true`/`custom=true`/内容 JSON 批次）；旧克隆注册只做运行时身份/图标，不入原生菜单 | `regdemo`、`mod-weapon`、`forge-bridge`、`forge-content-c`、`RUNTIME-MODS-MONSTERS.md` |
| 设置/F1 行 | `rm.setting_bool/int/choice/float/text/action`；native `setting_*`；WASM 同名 | `hello-f1`、`f1-page` |
| 审计/回退/冲突 | `rm.hook` 链、RMW 合成、`REPLACE` 冲突记录、F1 管理页、`rm_ui_last_error` | API §3/§7 |
| 现有 `.nro` 外观联动 companion | 受信 `rm_native_forge_v1` scoped companion（本文 §1）；其余 Forge 插件保留 Forge 共存 | `run185` 证据 |

**迁移建议**：先在副本上跑原 Forge 插件/对照功能；能重写的按上表用 RM 重写（三端任一）；只有确实依赖 Forge 专属 API/NVN/ImGui/TLS 或现成 NRO 的才走 scoped companion 或保留 Forge。重写后移除旧插件/旧 ID，避免同功能双挂。

## 5. 待补全（欢迎 PR）

- `rm_native_forge_v1`：Windows/Android/OHOS 真实游戏复测；扩展常见只读/ImGui 白名单（按插件逐个评估，不追求全 API）；无热卸载/回滚的文档化。
- F1 一键“安全启动/停用全部 Forge 模组”按钮（当前 `MHGU_DISABLE_FORGE=1` + 逐项开关）；RM/Forge 同点 hook 冲突提示。
- 旧 SDK 内容迁移：旧 `mhgu-sdk`/`frontier_maps` 内容清单 → §5.3.8 的迁移脚本/校验（当前手工 + `forge-content-c`/`forge-bridge` 示例）。
- 标杆 parity：用 RM 重写 2–3 个热门 Forge 插件（如任务标记、外观联动、装备 UI 类），记录功能/帧耗/行数对照；不提交外部插件源码/资源。
- 共享状态 Forge 侧写入适配器（`rm.shared_*` / `forge_snapshot.lua` 已有 RM 侧，Forge 侧仍外部）。
- 上游 PR #613 若合并（126→510 插件、regions 2048）：本 fork 已是 1024 模块/1022 插件/4096 regions（run204），同步上游时保留更大值并对账；更新本文 §1.1 与 `docs/RUNTIME-MODS-VS-FORGE` 历史说明。

## 6. 参考

- API：`RUNTIME-MODS-API.md` §5.3.8（内置内容/旧 SDK 共存）、§9（`rm_native_forge_v1`）；`RUNTIME-MODS-MONSTERS.md`；`runtime/gu/README.md`
- 代码：`runtime/mod_native_scoped.h`、`runtime/forge_scoped.inc`、`runtime/loader.c`（`scoped_symbols`）、`runtime/forge.c`（`forge_init` 安全启动、`frame_update` 中 `scope_cpu` 包裹 `runtime_mods_frame`）
- 证据：`evidence/p2/run185-forge-narrow-bridge.txt` 及日志/截图
- 历史对比：`archive/RUNTIME-MODS-VS-FORGE.md`（2026-12-24，勿当现状）

## 外置 Forge 插件实测（run190，2026-12-27）

- 外部 `XDfield/MHGURecomp-Multiplayer-Visual-Sync` v0.1.0（MIT，AArch32 Forge 2.0 NRO，release sha256 `3b82b704…`）作为**全局 Forge 插件**放入 `mods/MHGURecomp-Multiplayer-Visual-Sync/romfs/nativeNX/plugins/` + `load_order.txt`：
  - 本 fork Linux master 构建加载成功：`[forge] plugin mhgu_multiplayer_visual_sync.nro`；`[mhgu-visual-sync] mirror init base=00200000 start_clip=00b54640 draw=1 eval=1/1 fx=1 actor=1`；
    `channel open port=47350 mod=8`；城镇启动正常。它依赖 `forge_hook_create`/`forge_mem_getMainTextAddr`/`forge_log` 与 `_ZN2nn6socket*`（vsock/LDN），全部在全局 Forge 路径可用。
  - 它不能用 `rm_native_forge_v1` scoped companion 承载（其导入超出 scoped 白名单：`_ZN2nn6socket*` 等；`hle_*`/NVN 导入同样被 scoped 拒绝）。
  - 其 hook/调用地址在当前 `generated/main` 均存在（`f_b3b124`、`f_739da4`、`f_b55c84`、`f_b56aa0`、`f_4fafc4` 等）；**双端真实同步/联机未测**（单实例）；README 自述主要按 2 人、0.21.4.x/1.4.0 测试。
  - 本仓库不打包/不内置该外部插件；证据 `docs/evidence/p2/run190-visual-sync-forge-load.*`。

- 后续（run191）：LDN/vsock 广播已 formal 化为 RM 三端接口 `rm.net_ldn_*` / `rm_native_net_ldn_v1`（同游戏 `_ZN2nn6socket*` 虚拟网络，非宿主 OS socket），
  RM 模组可不再依赖全局 Forge 插件做 MSYNC 式跨玩家广播；但**代理模型/资源 API 与真实双端同步仍未完成/未测**，当前视觉同步整包仍建议走全局 Forge 路径。

- run192/193：代理模型/资源 API（`rm.proxy_*` / `rm_native_proxy_v1`，帕利科副本实机可见）与道具效果调用/重放（`rm.call_point` / `rm_native_call_v1`，quest 101 实测 original=true 绕过 hook 重放/ original=false 重入）已补齐；视觉同步的完整 RM 替代仍需真实双人联机同步/双实例 LDN 交付验证（未测），暂仍以全局 Forge 插件为准。

- run194：Lua/WASM 脚本 shader 接口（`rm.shader_override` / `rm.shader_patch` / `rm.shader_clear`）落地并与 native `rm_native_render_v1` 共存；真实游戏 patch/override 命中并编译运行（所选 shader 无明显可见变化），route hook 仍仅 native。
