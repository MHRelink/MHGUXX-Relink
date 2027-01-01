# Relink Runtime Mods SDK（Lua / Native / WASM）

[三端场景主相机指南](../../docs/SCENE-CAMERA.md) 提供 Lua、[Native](rmod_camera.h) 和 [WASM](wasm/rmod_wasm_camera.h) 的可选读取方式、坐标约定和回退示例。

[Lua 可选特效播放](../../docs/LUA-EFFECTS.md) · [Lua 命中示例](examples/lua-hit-fx/main.lua) · [WASM 播放协议](../../docs/WASM-EFFECTS.md)

Windows x64 Native 可选特效接口见 [rmod_effects.h](rmod_effects.h)、[能力检测示例](examples/effects-probe/main.c) 和 [构建说明](../../docs/EFFEKSEER.md)。使用 `-Iruntime -Isdk/runtime-mod` 编译。普通版和旧宿主可以跳过视觉效果，保留其他功能。

**V18（Native ABI 18，2026-12-31，B1.1）**：v18 在冻结的 v17 前缀（992 B）后追加 `capability_query`/`lifecycle_register`/`environment_get`（共 1016 B），并新增能力查询、生命周期阶段/就绪、环境查询与 manifest 能力协商；**未声明 `native_abi_min/max` 的旧模组继续按 v17（必要时 v13）加载、零重编**。用法见 §2.4、§4 与 [V18 RFC](../../docs/RUNTIME-MODS-ABI-V18-RFC.md) / [API §11](../../docs/RUNTIME-MODS-API.md#11-v18-能力生命周期就绪与环境b11)。B1.1 仅 Linux 无头验证；真实游戏/Windows/Android 未实机。

原生内容由 Relink 内置后端登记，不依赖 Forge 或 `mhgu-sdk.nro`。旧 SDK 内容插件也可同时使用；混用时共用游戏表，注意避让 ID 并备份整个存档目录。Lua、Native 和 WASM 都能独立提交，见[功能总览](../../README.md#runtime-modsrm-apilua--wasm--原生模组)、[API §5.3.8](../../docs/RUNTIME-MODS-API.md#538-relink-内置原生内容注册lua--native--wasm) 和[三端示例](examples/README.md#原生内容示例三选一)。Runtime Mods 的清单、依赖、配置、F1 行、冲突与生命周期都由本宿主管理。

> 设计：[`docs/archive/RUNTIME-MOD-API.md`](../../docs/archive/RUNTIME-MOD-API.md)；Phase 1 记录：[`docs/archive/RUNTIME-MODS-PHASE1.md`](../../docs/archive/RUNTIME-MODS-PHASE1.md)；Phase 1.5 变更/差距：[`docs/archive/RUNTIME-MODS-PHASE1.5.md`](../../docs/archive/RUNTIME-MODS-PHASE1.5.md)。

[离线自定义村庄示例 / Offline town example](examples/town/README.md) · `towns` · `rm_native_town_query_v1` · `rm_native_town_request_v1`

Runtime Mods can extend and replace Vulkan shader stages by content ID. [Shader authoring guide](../../docs/RUNTIME-MOD-SHADERS.md)

## 0. 信任模型（用户决定，2026-12-23）

**运行/启用一个 mod = 你信任它**，和 Minecraft Java 模组社区一致：

- **没有沙盒**：Lua 模组使用完整 Lua/LuaJIT 标准库（`io`/`os`/`debug`/`package`/`require`/`load` 等），可读写文件、执行系统调用；`rm` 是普通表。
- **没有权限门槛**：旧的 `permissions = ...` 字段仍被接受但**忽略**；任何 `rm.*` API 无需声明即可调用。
- **没有默认内存/指令/时间限制**：`memory_max`/`instruction_limit`/`timeout_ms` 默认 `0` = 不限；仅在调试失控循环时可选设置（Lua 5.4 或 LuaJIT `jit=off` 下由 count hook 生效；`jit=on` 会绕过 count hook）。
- **B 层原生**是普通 `.so`/`.dll` 代码，无沙箱；崩溃会带走游戏进程（与 MC Java 模组一致）。
- 仍然保留 `pcall`/钩子错误隔离与 3 次错误禁用（防止一个 Lua 回调的普通错误反复刷屏/打断帧循环）；这不是安全边界。**所有平台**都把放入 `runtime_mods/` 视为授权并自动加载（drop-in）；`enabled.txt` 只用于停用/排序。只安装可信模组。

## 1. 快速开始

**所有平台（Android / Windows / Linux / OHOS）**：将解压后的文件夹放到 `runtime_mods/<id>/`（直接包含 `mod.ini`，文件夹名与 `id` 一致），下次启动**自动加载**，无需创建或手动编辑 `enabled.txt`。删除模组文件夹即可卸载；`enabled.txt` 中残留的旧行会被自动忽略，**不会报错、也不需要再去删那一行**。已列出的模组优先，其余按文件夹名排序；隐藏目录和 `shared/` 不参与自动发现。「模组 → 运行时模组」里手动停用会写入 `# off: <id>`，下次启动仍停用；再启用会恢复。旧版只删除名字、无法区分停用和新放入模组的问题已不存在。

**桌面端**：

```sh
# 在游戏目录（build/）旁创建 runtime_mods，并启用一个 mod
mkdir -p build/runtime_mods
cp -r sdk/runtime-mod/examples/hello-f1 build/runtime_mods/hello-f1
# 无需 enabled.txt：放入 build/runtime_mods/hello-f1/ 后重启即自动加载；# off: hello-f1 可停用

cd build && ./mhguxx-relink
```

- 启动日志 `[rm] loaded hello-f1 ...`；F1 第 6 页 **Mods** 末尾出现 `Hello F1` 标题行和两个设置行（中文环境读 `locales/zh.ini`）。
- F1 Save：写 `runtime_mods/hello-f1/config.ini` 并触发 `host.settings_save`。
- `runtime_mods/` 位于可执行文件/游戏目录旁（与 `mods/`、`engine_modules/` 同层）；`MHGU_RUNTIME_MODS_DIR=/path` 可覆盖；**所有平台**无 `enabled.txt` 时自动加载全部 drop-in 模组。
- `enabled.txt` 可选：纯文件夹名行只用于保留独立 mod 的默认加载顺序；`# off: <id>` 停用该模组（F1 面板开关写入它）；`#`/`;` 注释。未列出的模组默认启用；已删除模组的残留行被忽略（下次在面板开关时顺带清理）。依赖/`[load_order]` 覆盖默认顺序。

## 2. 目录与清单

```
runtime_mods/
  enabled.txt              # 可选：仅停用（# off: <id>）/排序；无此文件时全部自动加载
  <id>/
    mod.ini
    main.lua               # kind=lua
    libfoo.so / foo.dll    # kind=native
    mod.wasm               # kind=wasm
    config.ini             # 宿主在 F1 Save 时写
    locales/<lang>.ini     # en es zh ko ja fr de ru（可选）
```

`mod.ini`：

| 字段 | 说明 |
|---|---|
| `id` | 必填；必须等于文件夹名；`[A-Za-z0-9._-]{1,48}` |
| `name` / `version` | 显示名（可被 `locales/<lang>.ini` 的 `name=` 覆盖）和版本；**`version` 必填且必须是 semver**（`MAJOR.MINOR.PATCH[-pre]`，用于依赖范围） |
| `kind` | `lua`、`native` 或 `wasm`，按宿主平台选择一种入口 |
| `api` | `1` |
| `game` | 必填 `1.4.0` |
| `lua` | `kind=lua` 的入口脚本（mod 目录内纯文件名，默认 `main.lua`） |
| `native` | `kind=native` 的共享库文件名，例如 `libfoo.so`（Linux/Android）或 `foo.dll`（Windows） |
| `wasm` | `kind=wasm` 的模块文件名，例如 `mod.wasm`；宿主须启用 WASM |
| `engine` | `auto`（默认）\| `luajit` \| `lua54`；须与构建后端一致（Linux 桌面默认 LuaJIT；Android/OHOS/Windows 及 `RM_LUA=lua54` 为 Lua 5.4） |
| `jit` | LuaJIT 专用：`auto`/`on`（默认）\| `off`（解释器；可选限额生效） |
| `memory_max` / `instruction_limit` / `timeout_ms` | 可选开发者限额；默认 `0` = 不限；非 0 时见 §5 |
| `author` / `description` / `homepage` / `license` | 可选清单元数据（显示在统一 Runtime Mods 面板与 `rmod_list`/`rmod_pack`）；长度上限 63 / 255 / 127 / 47 字符，超长或含控制字符由 `rmod_check` 报错 |
| `permissions` | 旧字段，接受但忽略（信任模型） |
| `requires_capabilities` / `optional_capabilities` | **V18**：能力协商（`ID[@最小版本]`，逗号/空格分隔，每列表最多 16 项；见 §2.4） |

### 2.1 依赖、版本与加载顺序（MC 风格）

```ini
[dependencies]              # 必需；缺失/版本不符/依赖加载失败 => 本 mod 不加载
dep-lib = >=2.0.0, <3.0.0
other = ^1.2.0

[optional_dependencies]     # 可缺省；若存在则版本必须匹配，且先于本 mod 加载；缺失/失败不影响本 mod
nice-lib = >=1.0.0

[conflicts]                 # 若存在且版本匹配 => 本 mod 不加载
bad-mod = >=1.0.0

# startup_aspect = 4:3      # 可选：启动画面比例（1:1..10；Auto=跟随窗口；见 docs/RUNTIME-MODS-API.md §1；普通使用优先 F1 Display 预设）
[load_order]                # 仅影响启用 mod 的顺序；目标未启用则忽略
after = dep-lib
before = some-other-mod
```

- **版本范围**（semver）：精确 `1.2.3`；通配 `1.2.x`/`1.*`；比较 `>= > <= < = ==`；`^1.2.0`（`<2.0.0`，0.x 按 npm 规则）、`~1.2.0`（`<1.3.0`）；Maven 区间 `[1.0.0,2.0.0)`、`(1.0.0,2.0.0]`、`[1.0.0]`；逗号/空格 = AND；`||` = OR；`*` = 任意；支持 `-pre` 预发布（release > pre-release）。
- **必需依赖也要安装且启用**（所有平台 drop-in 自动发现；`# off:` 停用的依赖不会被强制开启）。缺失错误会说明“未启用/清单错误/加载失败”。
- 加载器先解析所有清单，再做依赖校验与拓扑排序：必需依赖先加载；可选依赖（存在时）先加载；`after`/`before` 约束；独立 mod 保持 `enabled.txt` 顺序（未列出按目录名）；循环依赖/顺序环会让涉及的 mod 失败并列出环上 ID。全平台自动发现，`# off:` 停用的依赖不会被强制开启。
- 依赖失败会级联：`A` 依赖 `B`，`B` 初始化失败 → `A` 也失败（不运行半初始化状态）。
- 运行时查询：`rm.mod_loaded(id)` / `rm.mod_version(id)`（原生：`api->mod_loaded` / `api->mod_version`）。依赖先于本 mod 加载，所以初始化时即可查询。
- Lua、Native 和 WASM 共用依赖和冲突规则，可互相依赖。

### 2.2 统一 Runtime Mods 面板与模组清单

- **F1 → 模组 → 运行时模组** 是统一的模组清单 + 配置面板（Forge 面板的 RM 等价物，且补上 Forge 缺的依赖管理与清单）：
  - 已安装模组清单（含未启用/失败）：名称、版本、kind、author/description/homepage/license，每个依赖的实时状态（`ok` / `missing` / `disabled` / `needs >=x, found y` / `not installed` / `CONFLICT ACTIVE` / `clear`），一键启用/停用（重启生效）；
  - 实际加载顺序（依赖/`[load_order]` 拓扑排序后）；
  - **所有 mod 设置按 mod 分组**（跨 F1 页汇总；同一 `rm.<mod>.<setting>` 行 ID，调整/保存/重置行为一致）；
  - 冲突列表与最近错误。
- **`rmod_list.py`**：离线列出已安装模组、依赖状态、加载顺序与问题；`--json` 输出机器可读清单（launcher/审核），`--check` 有问题时退出 1：
  `python3 sdk/runtime-mod/rmod_list.py runtime_mods --check` / `--json`。测试 `tests/test_rmod_list.py`。
- **`rmod_compat.py`**：只读校验并展示 F1 导出的 `compatibility.json`（schema 1/2，字段口径见 [COMPAT](../../docs/RUNTIME-MODS-COMPAT.md)）。默认打印人读摘要（含 registrations/claims 计数），`--json` 输出确定性摘要，`--strict` 把 warning 当作失败，`--quiet` 在合法时静默；退出码 `0` 合法、`1` 有校验错误（或 `--strict` 下存在 warning）、`2` 文件不可读/不是 UTF-8/不是 JSON。只读本地文件或 stdin（`-`），不连接宿主/游戏、不改报告、不改 ABI：
  `python3 sdk/runtime-mod/rmod_compat.py path/to/compatibility.json` 或 `... - < compatibility.json`。测试 `tests/test_rmod_compat.py`（35 个用例，含 `tests/fixtures/` 中由 `test-runtime-mod` 真实导出裁剪的宿主报告 fixture；`make test-rmod-compat`，已接入 `test-rmod-sdk` / `make ci`）。
- **`rmod_new.py --author "..." --description "..."`** 生成的 `mod.ini` 自带清单元数据；`mod.ini.example` 有完整注释。

### 2.4 V18 能力协商、生命周期与就绪（B1.1）

能力回答“宿主是否提供接口/版本/是否实验性”，不回答“资源此刻可用”（资源就绪看就绪查询/子系统接口）。能力 ID 共用于 Native/Lua/WASM（`runtime/mod_capabilities.h`）：

| ID | 含义 | v18 宿主 |
| --- | --- | --- |
| `0x0001` lifecycle | 生命周期回调 + 阶段/就绪查询 | 1/1 |
| `0x0002` environment | 环境查询（当前 client；server/headless 留给 U30） | 1/1（仅接口就绪） |
| `0x0003` content32 | U28b 占位（>0xffff 内容 ID） | 0/0 |
| `0x0004` icon16 | U29：u16 图标槽 128..65535（host claim 范围 + GU 图标链 u16；WPN9 `register_icon(u8)` 与原生槽 0..127 不变） | 1/1（U29 起） |
| `0x0005` render.effects | Effekseer 播放接口（仅导出 `rm_native_effects_v1` 的 build），experimental | 动态：`1/1`+flags bit0，或 `0/0` |
| `0x0006` content32.catalog | U28a：8 个 catalog-only kind（item/equipment/trait/monster/quest/map/recipe/custom）host 侧 u32 ID；guest 绑定类仍 u16 并拒绝 >0xffff（`icon_slot` 自 U29 起为 u16 128..65535） | 1/1（U28a 起） |

**manifest 能力协商**（`[mod]`）：`requires_capabilities = 0x0001, 0x0005@1`、`optional_capabilities = 0x0005`。
缺必需能力 → 实例化前失败 `missing required capabilities: ...`；可选缺失 → 日志 `[rm] <id>: optional capabilities unavailable: ...` 并允许降级；旧模组/旧宿主忽略新键。需要 v18 能力且必须硬失败的模组请同时声明 `native_abi_min = 18`（旧宿主不识别能力键）。`rmod_check` 校验语法/重复/超限（error）并对未知 ID、占位、版本过高、同 ID 同现 required/optional 给 warning。

**U29 `icon16`（`0x0004`，v1）**：宿主回答 `1/1` 时私有图标槽为 u16 `128..65535`（`content_kind("icon_slot")`、`icons[].slot`、`styles[].weapon_type.icon`、native `icon_slot` 全链 u16；不落存档/网络）。`mhgu.lua` 的校验/自动分配按 `rm.capability(0x0004) >= 1` 取上限（旧宿主仍 `128..255`）；原生图集槽 `0..127` 与 WPN9 `register_icon(u8)`/`Weapon.icon: u8` 不变。外部 guest 模块的 u16 注册走独立单函数端点 `mhgu_register_icon_v2`（magic `ICN2`，`register(slot: u16, path)`；不是 WPN10）。

**声明 ABI 范围**：`mod.ini` 的 `native_abi_min`/`native_abi_max`（或导出 `rmod_abi_min/max`，导出优先）；未声明仍是 `v17→v13`，**永远看不到 v18**；`17..18`/`13..18` 取最高共同版本；`18..18` 在旧宿主无交集并明确报错；已注册宿主状态后失败不换 ABI 重试。v17 模组不改代码/不重编。

**三端入口**：

- Lua：`rm.capability(0x0005)`（版本或 0）、`rm.capability_flags(0x0005)`；`rm.stage()`；`rm.mod_ready(id)`、`rm.mod_state(id)`（`"absent"|"registering"|"setup"|"ready"|"failed"|"disabled"`）；`rm.on_stage("setup"|"ready"|"shutdown", fn)` → handle（仅初始化/加载期间；回调 `fn(stage)` 收到阶段名字符串、每阶段一次；错误 pcall 记日志）与 `rm.stage_hook_remove(handle)`。
- Native：`api->capability_query`（`RmCapabilityQueryV1` 24 B）、`api->lifecycle_register`（`RmLifecycleOpsV1` 32 B；仅 `rmod_init` 期间）、`api->environment_get`（`RmEnvironmentV1` 16 B；当前 client）；按名解析 `rm_mod_ready_v1`/`rm_mod_state_v1`（`RmModStateV1` 144 B，含 `reason[128]`）。
- WASM：只读导入 `rm_capability_version`/`rm_capability_flags`/`rm_stage`/`rm_mod_ready`/`rm_mod_state`（字符串 `(ptr,len)`；本批无 stage hook；需要新导入的模块要求 v18+ 宿主）。

阶段：`pre_register(0) → register(1) → setup(2) → ready(3) → shutdown(4)`（shutdown 后重置 `pre_register`）。`setup` = 全部 mod 已实例化（内容批次可能 pending）；`ready` = 无待处理内容批次（或 drain 完成）。**模组级 ready** = `active && !failed && !rollback_done && stage==ready && style_hooks_ready && (!controller.version || controller_ready)`；内容批次 pending、控制器未绑定、批次被拒/失败均不 ready（`rm_mod_state_v1` 报 `setup`/`failed` 及原因）。完整契约/失败用例见 [API §11](../../docs/RUNTIME-MODS-API.md#11-v18-能力生命周期就绪与环境b11) 与 [ABI 政策](../../docs/RUNTIME-MODS-NATIVE-ABI-POLICY.md)。

### 2.3 分层：底层 Hook 框架 vs MHGU 玩法框架

- **L0 Host / Hook 框架（游戏无关，ABI 冻结）**：`rm.*` 宿主 API、native ABI v17 + 独立导出、loader/manifest/依赖/面板/清单、hooks/events/insn/patch/guest、F1/UI/overlay、ROMFS/save/data/shared/input/net/资源；`mod_api.h`/`mod_native.h`（host 部分）/`mod_native_resources.h`/`mod_native_scoped.h` + `rmod_*.py`。
- **L1 MHGU 玩法框架（`mhgu.*`，独立迭代）**：`lib/{mhgu,content,registry,model}.lua`；内容 ID/目录/实例、武器/风格/狩技/获取/配方、命中结算语义、图标/模型/表；只调用 L0 的公开 API/导出。
- 依赖单向：Mods → L1 → L0；L0 不引用 MHGU 地址/语义。**Phase 2 已落地**：MHGU 命名点/命中跟踪/`hit_context`/图标钩子/事件 kind 在 `runtime/runtime_mod_gameplay.c`（经 `rm_host_point_register`/`rm_host_enable_tracking` 接入 L0 通用点表）；`RmHitInfo` 在 `runtime/mod_native_gameplay.h`（`mod_native.h` 兼容 include）；`tools/check_layering.py` 接入 `make ci`（`test-layering`）。详见 [docs/RUNTIME-MODS-ARCHITECTURE.md](../../docs/RUNTIME-MODS-ARCHITECTURE.md)；示例分层见 [`examples/README.md`](examples/README.md)。
- 迁移期兼容：`lib/` 路径、`rm.*`/v17 表、manifest/依赖/面板行为不变。

## 3. Lua（C 层）

- 完整标准库（`io`/`os`/`package`/`debug`/`coroutine`/`string`/`table`/`math`/`utf8`；LuaJIT 另有 `jit`/`ffi`/`bit`）。
- `package.path` 自动包含 `<mod>/?.lua;<mod>/?/init.lua;`，可用 `require('helper')` 组织多文件 mod。
- `rm` 是普通表；API 见 [`mod_api.h`](mod_api.h) 与下表。
- 错误：`pcall` 隔离；钩子/事件错误 fail-open；同一 mod 连续 3 次错误禁用其钩子/事件至重启（非安全边界，仅防刷屏/拖慢）；初始化错误回滚该 mod 已注册的设置/钩子/事件。
- 限额默认不限。若显式设置 `memory_max`/`instruction_limit`/`timeout_ms`：Lua 5.4 与 LuaJIT `jit=off` 下由 count hook 生效；LuaJIT `jit=on` 的热循环会绕过（见 §5）。

| API | 说明 |
|---|---|
| `rm.api_version()` | `1` |
| `rm.log(level, msg)` / `rm.notify(title, text)` | 日志 / overlay 通知 |
| `rm.setting_bool/int/choice/text/float/action{...}` | 注册 F1 行；返回槽位或 `nil, err`。`text`：单行文本（≤127 字节，F1 键盘编辑，`config.ini` 持久化）；`float`：`default/min/max/step`（F1 步进）；`action`：`fn=function() ... end`（按钮，不写配置、不 dirty） |
| `rm.config_get_bool/int/choice/text/float(key)` | 读当前配置（`action` 无配置） |
| `rm.hook(point_or_addr, phase, priority, fn [, flags]) -> handle` / `rm.hook_remove` | 托管钩子；`point` 可为点名或**任意重编译函数入口地址**（整数，如 `rm.game_base()+offset`；加载时经 `dispatch_lookup` 校验） |
| `rm.call_arg(call, i)` / `rm.call_set_arg(call, i, v)` | `i=0..3` r0..r3，`4..7` 入口栈字 |
| `rm.call_result(call)` / `rm.call_set_result(call, v)` | r0 结果 |
| `rm.call_next(call)` / `rm.call_skip(call, v)` | AROUND 专用；`call_next` 首次执行后续，后续调用返回缓存 |
| `rm.event(name, [priority,] fn) -> handle` / `rm.event_remove` | `host.frame` / `host.settings_save` |
| `rm.guest_read_u32(addr)` / `rm.guest_write_u32(addr, v)` | 已映射客机内存 32 位读写 |
| `rm.guest_read_bytes(addr, len)` / `rm.guest_write_bytes(addr, string)` | 已映射客机内存 1..4096 字节读写（真实游戏读 `game.hit` 首 4 字节已验证） |
| `rm.hook_insn(addr, phase, priority, fn)` / `rm.insn_remove(handle)` | **Phase 2 指令级钩子**：在已解释执行的函数内某个 PC 上装 BEFORE（1）或 AFTER（3）处理器；函数自动切解释器（`dispatch_interpret`）；`fn(call)` 用 `rm.call_arg/set_arg` 读写 r0..r3（写回 CPU）；`rm.insn_skip(call, new_pc)`：BEFORE 跳过当前指令跳到 new_pc，AFTER 覆盖下一 PC；有任一指令钩子时整体禁用 JIT 路径（性能注意）。Lua/native/WASM 同语义 |
| `rm.ui_page(title, draw_fn)` / `rm.ui_remove(handle)` | **整页视图**：铺满 overlay、标题栏关闭、捕获输入；F1 动作行 `setting_action` 打开（示例 `f1-page`）。 |
`rm.ui_panel(title, draw_fn [, opts])` / `rm.ui_remove(handle)` | **自定义 UI**：`opts={hud=true,x=,y=,w=,h=}` 为只读 HUD（不抢输入/无标题栏/固定坐标）；注册一个标题面板；`draw_fn()` 每帧在 overlay 的 ImGui 帧内调用（游戏线程）；控件：`rm.ui_text(s)`、`rm.ui_button(label) -> bool`、`rm.ui_checkbox(label, value) -> bool`、`rm.ui_slider(label, value, min, max, step) -> number`、`rm.ui_input(label, value, maxlen) -> string`、`rm.ui_select(label, options, index) -> number`、`rm.ui_table(label, headers, rows) -> clicked_row`、`rm.ui_tree(label) -> bool` + `rm.ui_tree_end()`；面板存在时自动开启 overlay 输入捕获（不打开 Forge 窗口）；位置/大小由 ImGui ini 持久化；native/WASM 同名接口（`ui_table` 数据格式 `H1|H2\nC1|C2`） |
| `rm.touch_button_add/set/remove/state` | 屏幕虚拟按键（触屏/桌面鼠标）：`{label,x,y,size,buttons='ZL',...}` → handle；`state` → `{down,pressed,visible}`；按住时喂游戏手柄键；见 API M5-10 |
| `rm.guest_call(addr [, a0..a3])` | 从钩子/事件（游戏线程）调用重编译函数；返回 r0；仅 4 个寄存器参数；栈用当前 SP 下移 32KiB（若已映射）；无头桩验证；**真实游戏内未验证** |
| `rm.guest_scan(pattern [, start [, size]])` | 精确字节模式扫描已映射页（≤256MiB，最多 128 命中）；真实游戏扫描 `game.hit` 首字节命中已验证 |
| `rm.point_addr(name)` | 命名点地址（`game.hit` 等）；未知名返回 nil |
| `rm.patch_add(addr, bytes [, label]) -> handle` / `rm.patch_remove(handle)` | 托管补丁（1..64 字节；数据区叠加/冲突/恢复；**代码区**允许：须在同一重编译函数内，写入后调 `dispatch_interpret` 切解释器；移除恢复字节但函数保持解释执行；真实游戏代码补丁未 smoke，仅无头桩验证） |
| `rm.game_base()` | 主模块 text 基址（本版本 `0x200000`；用于 `rm.hook(base+offset,...)`） |
| `rm.mod_loaded(id)` / `rm.mod_version(id)` | 依赖/互操作查询 |
| `rm.capability(id)` / `rm.capability_flags(id)` | **V18**：能力版本 / flags（bit0=experimental；不支持/未知/非法 id → `0`） |
| `rm.stage()` | **V18**：当前全局阶段 `"pre_register"|"register"|"setup"|"ready"|"shutdown"` |
| `rm.mod_ready(id)` / `rm.mod_state(id)` | **V18**：模组是否就绪（bool）/ 状态字符串（`"absent"|"registering"|"setup"|"ready"|"failed"|"disabled"`；不返回 reason） |
| `rm.on_stage("setup"|"ready"|"shutdown", fn)` / `rm.stage_hook_remove(handle)` | **V18**：阶段回调（仅初始化/加载期间；`fn(stage)` 收到阶段名字符串、每阶段一次；错误 pcall 记日志）/ 移除未触发 hook（`true`/`false`） |

## 4. Native（`.so` / `.dll`）

ABI 在 [`runtime/mod_native.h`](../../runtime/mod_native.h)，示例 [`examples/native-hello`](examples/native-hello)。

**V18（B1.1）**：`RM_NATIVE_API_VERSION=18`、`sizeof(RmHostApi)=1016`（v17 前缀 992 B + `capability_query`/`lifecycle_register`/`environment_get`）；v17 视图固定 992 B、v13 固定 944 B。`rmod_init` 中可：

```c
#include "mod_native.h"
#include "mod_native_lookup.h"

static void on_stage(const RmHostApi *api, void *user, int stage) { /* stage: RM_STAGE_SETUP/READY/SHUTDOWN */ }

int rmod_init(const RmHostApi *api) {
    if (api->version >= 18 && api->size >= 1016) {              /* 仅在声明含 18 时才会拿到 v18 表 */
        RmCapabilityQueryV1 q = {sizeof q, RM_NATIVE_CAPABILITY_V1, RM_CAP_RENDER_EFFECTS_V1, 0, 0, 0};
        int ok = api->capability_query(api, &q) == 0 && q.supported;   /* q.flags & RM_CAP_FLAG_EXPERIMENTAL */
        (void)ok;
        RmEnvironmentV1 env = {sizeof env, RM_NATIVE_ENVIRONMENT_V1, 0, 0};
        (void)api->environment_get(api, &env);                 /* mode == RM_ENV_CLIENT */
        RmLifecycleOpsV1 setup = {sizeof setup, RM_NATIVE_LIFECYCLE_V1, RM_STAGE_SETUP, 0, on_stage, NULL};
        (void)api->lifecycle_register(api, &setup);            /* 仅 rmod_init 期间；每 mod ≤16、全局 ≤256 */
    }
    /* 可选就绪查询（按名解析；旧宿主/普通构建缺失时跳过）： */
    int (*mod_ready)(const RmHostApi *, const char *) = (int (*)(const RmHostApi *, const char *))rm_native_lookup(api, "rm_mod_ready_v1");
    int (*mod_state)(const RmHostApi *, const char *, RmModStateV1 *) =
        (int (*)(const RmHostApi *, const char *, RmModStateV1 *))rm_native_lookup(api, "rm_mod_state_v1");
    (void)mod_ready; (void)mod_state;
    return 0;
}
```

在 `mod.ini` 声明 `native_abi_min = 18`（或含 18 的范围）才会拿到 v18；旧模组/未声明模组保持 v17/v13。**v17/v13 视图缓冲只有 992/944 B**：用新头编译但只接受旧 ABI 的模组不要 `RmHostApi copy = *api;`（会按 1016 B 越界读）或访问 v18 追加字段，应按字段访问/检查 `api->size`；需整表拷贝或 v18 字段请声明含 18 的范围。`RmModStateV1` = 144 B（`state`/`stage`/`reason[128]`）；`rm_mod_ready_v1(api,id)` 返回 1/0，`rm_mod_state_v1(api,id,out)` 返回 0/-1（失败不改 `out`；`api` 仅上下文）。能力/阶段/就绪/失败用例与限制见 [V18 RFC](../../docs/RUNTIME-MODS-ABI-V18-RFC.md)、[ABI 政策](../../docs/RUNTIME-MODS-NATIVE-ABI-POLICY.md)、[API §11](../../docs/RUNTIME-MODS-API.md#11-v18-能力生命周期就绪与环境b11)。

使用 v17 的原生模组可以在初始化时用 [mod_native_lookup.h](../../runtime/mod_native_lookup.h) 探测宿主导出。Android 上 SDL 可能只在局部范围加载宿主。此头文件按传入的 API 定位宿主，旧模组需重新编译。原有 v17 启动器也能使用。glibc 平台如需校验模块归属，先于系统头文件定义 `_GNU_SOURCE`。

```c
#include "mod_native_lookup.h"
// 在 rmod_init(api) 中。依赖 v17 时，在 mod.ini 声明 native_abi_min = 17。
const char *required[] = {"rm_native_register_monsters_v2", "rm_native_pcm_v1"};
const char *missing = rm_native_missing_export(api, required, 2);
// missing 非空时可用 rmod_last_error 返回缺少的名称，初始化失败返回 -1。
// 可选功能单独查询，例如 rm_native_lookup(api, "rm_native_scene_submit_v1")。
```

管理页按每个模组显示加载错误、所选原生库和内容注册结果。用手柄选中开关可读完整说明。内容需要先排队，再由游戏接受或拒绝。插件加载数仍按初始化结果统计。见[完整示例](examples/forge-content-c/main.c)。

原生 Mod 接口发现（`rm_native_query_interface` / `rmod_query_interface`）和客机内存统计（`rm_native_guest_arena_stats`）见 [RUNTIME-MODS-API.md §9](../../docs/RUNTIME-MODS-API.md#9-optional-runtime-mods-host-exports-native-resource-interfaces-panel-focus--scoped-forge-companions)。

三端共用场景绘制与图集。Lua 使用 `rm.scene_atlas_v1(w,h,rgba)`、`rm.scene_submit_v1(flags,vertices,depth_span)`，WASM 使用 `rm_scene_atlas_v1`、`rm_scene_submit_v1`，参数见 [WASM 头文件](wasm/rmod_wasm.h)。以下容量和绘制限制适用于三端。

原生 MOD 可按需动态查找 [`rm_native_scene_submit_v1`](../../docs/RUNTIME-MODS-NATIVE-ABI-POLICY.md#optional-depth-tested-scene-geometry-v1)。在游戏线程把三维位置投影到齐次裁剪空间，按帧提交带逐顶点颜色和透明度的三角形，可用于粒子或动态轨迹。宿主在场景内做深度测试，保留原深度和目标透明度。未提供导出或返回负值时沿用旧效果或跳过增强。返回 0 只表示数据已复制，未命中场景时本帧数据自动丢弃。此接口不改变 v17 函数表。

原生 MOD 可选用 `RmSceneIndexedV1` 和 `RM_SCENE_INDEXED_V1` 复用顶点。用从零开始的 16 位索引按三角形提交，`batch.count` 填输入顶点数。每个 MOD 每帧最多输入 6,144 个顶点，展开后与普通批次合计最多 18,432 个，所有 MOD 共用 24,576 个展开顶点。旧版拒绝后可用简化的普通三角形列表重试。Lua 继续使用普通批次。

WASM 可用 `rm_scene_submit_indexed_v1(flags, vertices, count, indices, index_count, depth_span)`，共享上述额度。顶点按 4 字节对齐，索引按 2 字节对齐，每三个索引构成一个三角形。宿主自动加上 `RM_SCENE_INDEXED_V1`。两个数组都只需在调用期间有效。成功返回 0，失败返回 -1 且不提交该批次。此入口需要支持该导入的宿主。兼容旧宿主的模块请继续使用 `rm_scene_submit_v1`。

原生 MOD 还可用 `RmSceneRimV1` 给可见的不透明模型表面添加边缘光。每帧提交当前姿态的裁剪空间顶点，用 UV 传递有符号八面体编码的视图空间法线。同时设置 `RM_SCENE_ADDITIVE_V1`、`RM_SCENE_INDEXED_V1` 和 `RM_SCENE_RIM_V1`，不要加其他标志。宿主逐像素计算边缘亮度，保留深度和目标透明度，无需注册图集。旧宿主拒收后可逐顶点计算亮度并以普通三角形重试，也可跳过该层。[原生 ABI 说明](../../docs/RUNTIME-MODS-NATIVE-ABI-POLICY.md#optional-depth-tested-scene-geometry-v1)列出了参数范围、编码示例和深度限制。

原生 MOD 使用带贴图的批次时需要同时查找 `rm_native_scene_atlas_v1`。在首次绘制前，用 `RmSceneAtlasV1` 注册本 MOD 独享的一张 RGBA8 图集。每行连续排列，使用直通透明度，单边不超过 2048 像素。成功后宿主已复制像素，后续帧直接提交 `RM_SCENE_TEXTURED_V1` 和归一化 UV。采用线性过滤并乘以顶点颜色，可以叠加加法混合，不能同时启用径向衰减。运行期间图集不可替换，不能访问其他 MOD 的贴图。所有 MOD 合计最多 16 张、16,777,216 像素。

- 清单：`kind = native`、`native = libfoo.so`（Linux/Android）或 `native = foo.dll`（Windows）。Android 在应用内部目录暂存后加载与设备 ABI 匹配的库；OHOS 暂不支持 Native。
- 导出：`int rmod_init(const RmHostApi *api)`（必需，返回 0 成功）；可选 `void rmod_shutdown(void)`、`const char *rmod_last_error(void)`。
- `RmHostApi`（`size`/`version`/`ctx` + 函数指针）提供与 Lua 相同的：F1 `setting_bool/int/choice`、`config_get_*`、`hook_add/remove`、`call_arg/set_arg/result/set_result/next/skip`、`event_add/remove`、`guest_read/write_u32`、`log`/`notify`、`mod_loaded`/`mod_version`、`last_error`。
- 钩子回调 `void fn(RmCallHandle *call, const RmHostApi *api, void *user)`；事件回调 `void fn(const RmHostApi *api, void *user, const char *name, double dt)`。
- Native ABI v17 提供 `hook_add_addr`、`game_base`、`guest_read_bytes`、`guest_write_bytes`、`guest_call`、`guest_scan` 和 `patch_add` 等接口。
- 生命周期：宿主加载库 → 调 `rmod_init`（此时必需依赖已加载）→ 注册的设置/钩子/事件与 Lua 共用同一注册表/链/冲突检测/F1/配置 → 退出时先移除注册再调 `rmod_shutdown` 并卸载库。
- 与 Lua 混用：native + Lua 可互相依赖、同点共存（以优先级排序）、共享 F1 页与冲突规则。`game.hit` 上 native 与 Lua 同点链已在无头测试验证。
- 不支持热重载，替换库或改变启用状态后须重启。原生崩溃归属见[退出码 25](../../docs/EXIT-CODES.md)。

## 5. 限额（可选，默认关闭）

- 默认 `0` = 不限：没有分配器上限、没有 count hook、没有超时。
- 显式设置后（每回调预算）：`instruction_limit` 指令数、`timeout_ms` 墙钟、`memory_max` Lua 分配器上限。`timeout_ms` 仅在每次 count hook 触发时检查；`instruction_limit`/`timeout_ms` 需安装 count hook（每 500 条指令）。
- **LuaJIT `jit=on` 的 JIT trace 绕过 count hook**：显式限额对热循环不生效；需要严格限额时设 `jit=off` 或用 Lua 5.4 构建。`memory_max` 只计 Lua 对象，不计 JIT trace 内存。
- 测试里的 `loop`/`slow`/`oom` 用例显式开启限额（`jit=off`）；默认信任模式不限制。

## 6. 性能（Phase 1 实测，2026-12-23，i7-10750H）

同一负载/校验和 `6666686239140` = 20×2,000,000，真实游戏进程 `build/mhguxx-relink` 内与 ForgeBench 插件同场：

| 实现 | 时间 / 40M iter | ns/iter |
|---|---:|---:|
| Runtime Mod LuaJIT 2.1（嵌入，JIT on，默认） | 205 ms | **5.1** |
| Forge 2.0 插件 JIT on（`forge_onInit` 同负载） | 561 ms | 14.0 |
| Lua 5.4.8（Phase 0 嵌入 PoC） | 2.08–2.28 s | 52–57 |
| Forge 解释器（`MHGU_JIT=0`，Phase 0） | 3.14 s | 78.5 |

- 桌面 LuaJIT 默认 JIT on 纯计算约 **2.7× Forge JIT**；35 帧/秒以上均远低于帧预算。
- Lua 5.4 纯计算慢于 Forge JIT（52–57 vs 14），定位跨平台/移动/回退/轻量脚本；移动端重计算留给 WASM AOT/fast-jit（Phase 2，未实机验证）。
- 嵌入式 Lua 5.4 回退构建（`RM_LUA=lua54`）已做真实游戏 smoke（加载/F1 行/`game.update`/`host.frame`/Forge 共存）；纯计算基准未单独重跑。
- 钩子回调延迟（含 Lua/native/Forge 同点）尚未做正式基准。

## 7. `rmod_check.py`

```sh
python3 sdk/runtime-mod/rmod_check.py sdk/runtime-mod/examples/hello-f1
python3 sdk/runtime-mod/rmod_check.py build/runtime_mods/my-mod
```

检查：清单字段/版本 semver/依赖范围/冲突/顺序/循环、同层依赖版本匹配；**V18 能力键** `requires_capabilities`/`optional_capabilities`（语法/重复/超 16 为 error；未知 ID、保留占位、版本过高、同 ID 同现 required/optional 为 warning）；`kind=lua` 入口与 `rm.*` 已知 API/事件/页/设置/本地化（含 `capability`/`capability_flags`/`stage`/`mod_ready`/`mod_state`/`on_stage`/`stage_hook_remove`）；`kind=native` 库文件存在；`permissions` 旧字段警告；清单元数据长度。退出码：`0` 无错误（可有警告）、`1` 有错误。

## 8. 注册 GU 1.4.0 原生内容

三端在初始化时使用同一份 JSON 协议，Native 和 WASM 不需要加载 Lua。每批 JSON 不含 NUL，单批最多 1 MiB（GU 适配器固定 scratch）；可提交任意数量的启动批次，批次数和合计大小不设固定上限（仅受内存限制），不要求先注册控制器。每个模组的怪物 V1/V2 决策批次和 RMS1 风格批次各最多一批。按序处理，失败即停，先前成功的批次不回滚。

| 入口 | 调用方式 |
| --- | --- |
| Lua | `rm.register_content(json)`；也可使用 `mhgu.*` 声明或 `mhgu.native_rows`，最后调用一次 `mhgu.finalize()`。不要重复提交。 |
| Native | 在 `rmod_init` 中查找并调用 [`rm_native_register_content_v1`](../../runtime/mod_native_content.h)。 |
| WASM | 从 `rm` 导入 [`rm_register_content`](wasm/rmod_wasm.h)，传入 JSON 地址和字节数。 |

WASM 可在注册失败后调用 `rm_registration_error_v1(out, capacity)` 获取原因。每次进入 `rmod_init` 或回调时从空串开始，嵌套调用各自独立。下列任一注册失败会更新原因，成功会清空。其他导入和读取本身不改变它。

- `rm_hook_add`、`rm_hook_add_addr`、`rm_insn_add`、`rm_event_add`、`rm_hud_add`
- `rm_register_content`、`rm_register_style_module_v1`、`rm_register_controller_v1`、`rm_register_monsters_v2`

传 `(0, 0)` 查询字节数，不含末尾 NUL。传足够大的缓冲区时复制含 NUL 的完整消息，返回同一长度。缓冲区无效或不足返回 -1，不写入。文字只用于排障，逻辑仍以注册返回值为准。入队后的批次验证和冲突请查看启动日志。旧宿主不提供此导入。

```c
if (rm_register_content(json, bytes) < 0) {
    char why[400];
    int n = rm_registration_error_v1(why, sizeof why);
    if (n > 0) rm_log(2, why, n);
    return 1;
}
```

- 武器、风格、道具、防具、狩技、怪物、奖励、任务、地图、图标、装备交易、护石及效果预设见[注册协议](../../docs/RUNTIME-MODS-API.md#538-relink-内置原生内容注册lua--native--wasm)。同一示例的三种实现使用相同 ID，只启用其中一个。
- 通用控制器：Lua `rm.register_controller_v1(update,hud,monster_hook)`，WASM `rm_register_controller_v1(flags,exchange)`，Native 查找 `rm_native_register_controller_v1`。只需一种回调即可，不要求提交 GU 内容。[同源 C 测试](../../tests/controller_mod.c)分别编译为 Native 和 WASM；[Lua 示例和事件表](../../docs/RUNTIME-MODS-MONSTERS.md#rm-事件与决策)展示如何声明订阅和返回决策。事件 42..50 提供创建通知、主动选招、独占驱动和自定义动作包与快照；原 1..41 和 64 字节事件布局不变。
- [怪物回调内的 63 项操作](../../docs/RUNTIME-MODS-MONSTERS.md#回调内怪物操作-v1)：Lua `rm.monster_op_v1{op=rm.MOP_ACTION}`，WASM `rm_monster_op_v1(&op,json,len)`，Native 按名查找 `rm_native_monster_op_v1`。同一个 128 字节 `RmMonsterOpV1` 协议，写操作要求独占 `DRIVE`，初始化与外观还需区分 `CREATE` 和 `MODEL_READY`。注册回执 `BATCH_RESULT` 没有操作权限；不扩展 Native ABI v17 的函数表。使用新事件或导入需要支持它们的宿主。
- `kind="custom"` 为模组自定义内容留出共享目录号（U28a 起 `1..0xffffffff`；`0xffff`/旧号仍有效），可用三端已有的占号、元数据与实例 API。它不是 GU 物种号，也不修改存档。
- `resources` 每批最多预加载 512 个资源，`monsters[].behavior` 和 `bgm` 指定怪物行为与战斗音乐。资源须由作者提供。`monsters[].ailments` 可直接配置异常规则。
- Lua、WASM 与原生 V2 回调均可选用 [`controller.observations`](../../docs/RUNTIME-MODS-MONSTERS.md#可选的-v2-时间轴关节与听者) 读取时间轴、额外关节、本地听者和镜头，并按需计算触发时机和声音方位。原有回调和交换区大小保持不变。
- [逐帧决策、动态采集、站立平台与搬运](../../docs/RUNTIME-MODS-MONSTERS.md)：为对应的怪物设 `controller.callback=true`，用 `mhgu.native_rows(rows, think)` 或 `rm.register_monsters_v2`、`rm_register_monsters_v2`、`rm_native_register_monsters_v2` 替代普通入口。WASM 需导出 `rmod_monster_think_v2` 并保留一个静态交换区。`carry` 让单人猎人按 A 拾取或放下模组绘制的场景物件，不是平台搬运猎人。
- [猎人姿势轨道](../../docs/RUNTIME-MODS-MONSTERS.md#猎人姿势轨道)可在已确认的单人引导和对应落地期间用一条 `RM_ACTION_GRIP_TRACK` 指令采样多个关节。构建时可从 [rmod_grip.py](rmod_grip.py) 导入 `build_track`，传入轨道 ID、帧数和若干组互不重叠的 `{逻辑关节号: [XYZW, …]}`。根关节另传 `offsets`。例如 `build_track(42, 2, {0: [(0,0,0,1)]}, {7: [(0,0,0,1), (.6,0,0,.8)]}, offsets=[(0,50,0), (0,52,4)], loop_from=0)` 的返回值可直接追加到 `controller.grip_tracks`。
- [猎人原地反应轨道](../../docs/RUNTIME-MODS-MONSTERS.md#猎人原地反应轨道)使用同一构建函数。配置 `reaction_frames` 和 `reaction_tracks` 后，离线单人任务可以在猎人待机或收刀移动时按帧请求 `RM_ACTION_REACTION_TRACK`。姿势相对猎人朝向，控制器从下一拍读取是否获准、挣脱输入与温度保护。
- [飞行与落地](../../docs/RUNTIME-MODS-MONSTERS.md#飞行与落地)可只写 `moves[].flight`。逐帧调度用 `controller.actions=true` 或顶层 `monster_overrides`；Lua `rm.monster_world_v1()`、WASM `rm_monster_world_v1`、Native `rm_native_monster_world_v1` 共用世界快照和命中队列。现有动作命令可控制目标、仇恨、攻防、异常、肉质、跟随、关节判定、镜头和场景破坏；离线单人支持[增援、撤退与换区](../../docs/RUNTIME-MODS-MONSTERS.md#单人增援撤退与换区)。`sync` / `sync_effects` 只回放动作和表现。
- 命中钩子的动作、肉质与世界坐标由 Lua `rm.hit_context(call)`、WASM `rm_hit_detail_v1`、Native `rm_native_hit_detail_v1` 按有效标志提供。原有 31 字段结构不变。详见[指南](../../docs/RUNTIME-MODS-GUIDE.md)。
- 独立音效可直接调用 `rm.pcm_v1`、`rm_pcm_v1` 或 `rm_native_pcm_v1`，不要求注册怪物。初始化时复制采样页，激活后才可播放。
- [RM 内容目录和实例](../../docs/RUNTIME-MODS-API.md#538-relink-内置原生内容注册lua--native--wasm)使用 `rm.content_*` / `rm.instance_*`、`rm_catalog_v1` 或 `rm_native_catalog_v1`。这些 ID 不替你占用 GU 表里的行。
- `moves` 和 `hunter_arts` 支持空中派生、远程弹道与 SP 狩技。`styles[].sync` 只在版本匹配时回放动作，不同步完整战斗状态。
- 返回成功只表示入队。重启后在日志中确认 `[rm] register_content <id>: registered (rc=0)`。如出现 `rejected`，检查 `[gu]` 日志，先不要保存，修正后重启。
- 混用时仅在该角色的 `relink-content-<slot>.json` 不存在时读取 `mhgu-sdk-<slot>.json`。只写新版扩展档；切回旧版不会看到新版进度。详见[存档和共存说明](../../runtime/gu/README.md#coexistence-with-mhgu-sdk)。

### 外部武器风格模块 RMS1

普通招式优先用 `styles[].moves`。需要独立输入、动作路由或逐帧状态时，模组可以自带一个 ARM32 控制器，**无需添加核心 feature、内置名称、旧 SDK 或客户端构建输入**。三端是注册入口，不是把 Lua/WASM 函数地址当作 ARM 回调。旧客户端需升级一次。只安装可信模块，客机代码不受脚本错误隔离保护。

作者可用 Clang + LLD 单独编译[最小示例](style/example.c)，玩家使用打包好的 `controller.rms`，不需要工具链。从仓库根目录执行：

```sh
python sdk/runtime-mod/style/build.py controller.rms sdk/runtime-mod/style/example.c
```

沿用普通 Lua 模组的 `mod.ini`，把生成文件放到 `main.lua` 旁。示例使用空闲风格 ID `59271`，可在原生风格菜单选择，按辅助键短暂显示 Ready，不改原生招式。换 ID 时同时修改 C 描述符和清单。

```lua
assert(rm.register_style_module_v1, "RMS1 client required")
local image = assert(rm.asset_read("controller.rms"))
assert(rm.register_style_module_v1([[{"id":59271,"weapon":7,"name":"Probe","details":"HUD test","art_slots":1}]], image))
```

也可从文件读取清单；逐模块分发 `romfs/` 资源。查看[三端入口与生命周期](../../docs/RUNTIME-MODS-API.md#外部武器风格模块-rms1)、[公共头文件](style/rm_style.h)和 [Native/WASM 双目标测试](../../tests/style_module_mod.c)。

**按风格共享入口 / Style-filtered hooks**

两个模组可以挂同一个函数，各自只处理本风格。以下辅助函数在初始化时调用，要求已确认 `r0` 是猎人地址。未匹配时仍执行原调用链。

Register during init. Use a verified hunter argument, here `r0`. Check the result so a missing filter cannot leave a global callback active.

```lua
local function observe_style(entry, style_id, callback)
    assert(rm.style_filter, "style routing required")
    local h = assert(rm.hook(entry, rm.BEFORE, 0, callback))
    assert(rm.style_filter(h, style_id, 0))
    return h
end
```

**私有动作库 / Private motion banks**

```json
{"id":59271,"weapon":7,"name":"Probe","details":"Private LMT","art_slots":1,"motion_banks":["player\\mot\\probe_a_0"]}
```

仅在声明 `motion_banks` 的模块内使用下列代码。`api` 为初始化时保存的接口。在当前任务猎人的控制回调中解析资源，失败时放行。不要把返回值当作组 16 的私有动作请求号。

Only read the extended table when your manifest declares `motion_banks`. On the active hunter, resolve a clip before using it. The result is a GU motion ID, distinct from an RMS1 action request.

```c
uint32_t packed = api->motion(actor, 59271, 0, 3);
if (packed == UINT32_MAX) return RM_STYLE_PASS;
/* Use packed with the current model's motion playback code. */
```

详见[分发规则与三端接口](../../docs/RUNTIME-MODS-API.md#按猎人风格共享函数-hook)。Use distinct resource paths per mod. Existing direct patches need explicit migration.

### 8.1 内置内容 port 已移除（run205）

PR #41 引入的内置内容 port（`tonfa`、`magnet-spike`、`accel-axe`、`tarnished`、6 个极之型、6 个怪物包、`frontier-maps`/`mh4u-maps`、`frontier-equipment`、`mhgu-utilities`）与 PR #48 的磁斩锤专用 API/事件/导出已按通用模组 API 原则移除；`ports` 不再是 content 批次字段，`sdk/runtime-mod/converters/` 离线 port 转换器也一并删除。武器的自定义风格/招式走[§8 的通用内容注册](#8-注册-gu-140-原生内容)（`styles`/`controllers`/`moves`/`hunter_arts` 等）；怪物走通用控制器与[怪物文档](../../docs/RUNTIME-MODS-MONSTERS.md)；不再有内置具体武器/怪物 port 或按 `Cargo.toml` feature 重编的方式。`magnet-spike` 专用接口已从导出中移除（run205 当时保留 55 项）。

## 9. WASM

需要 Effekseer 时，可选用 [WASM 播放头文件](wasm/rmod_wasm_effects.h) 和 [接入示例](../../docs/WASM-EFFECTS.md)。
按模组管理资源和播放实例，支持 `host.frame` 批量提交与回执。没有新增必需导入，未提供服务时可继续使用原有画法。

完整教程：[`docs/RUNTIME-MODS-GUIDE.md`](../../docs/RUNTIME-MODS-GUIDE.md)；性能/限制对比：[`docs/archive/RUNTIME-MODS-VS-FORGE.md`](../../docs/archive/RUNTIME-MODS-VS-FORGE.md)；审核清单：[`docs/RUNTIME-MODS-API.md`](../../docs/RUNTIME-MODS-API.md)。

`kind = wasm` + `wasm = mod.wasm`；WAMR 2.3.0（Linux 默认 Fast-JIT，Windows/Android 使用解释器或 AOT）（`RM_WASM_INTERP=1` 退回解释器），import 模块 `rm`、导出 `rmod_init`/hook/event/action 回调；ABI 见 [`wasm/rmod_wasm.h`](wasm/rmod_wasm.h)，示例 [`examples/wasm-hello`](examples/wasm-hello)，状态与限制见 [`docs/archive/RUNTIME-MODS-PHASE2.md`](../../docs/archive/RUNTIME-MODS-PHASE2.md)。支持 bool/int/text/float/choice/action F1、locale 键、hooks/events（含 add_addr/remove；`game.update/hit/monster.*/rank/net/equip` 命名点事件）、依赖、config getter、guest bytes/call/scan、patches、game_base/mod_version/point_addr；管理行显示 `kind=lua|native|wasm`；Linux、Windows、Android 默认启用 WASM，OHOS 默认关闭。AOT：用 `sdk/runtime-mod/fetch_wamrc.sh` 取预编译 wamrc 2.3.0，`wamrc -o mod.aot mod.wasm`（Android 用 `--target=aarch64`），manifest 写 `wasm = mod.wasm` + `aot_x86_64`/`aot_aarch64`（或通用 `aot`）；未指定匹配的 AOT 入口时使用 `wasm`。

**V18 查询导入（B1.1）**：`rm_capability_version(int)`、`rm_capability_flags(int)`、`rm_stage()`、`rm_mod_ready(const char *id, int len)`、`rm_mod_state(const char *id, int len)`；数值表见 `rmod_wasm.h` 注释与 [API §11](../../docs/RUNTIME-MODS-API.md#11-v18-能力生命周期就绪与环境b11)。WASM 本批只查询/降级，不提供 stage hook 注册；含新导入的模块需要 v18+ 宿主（旧宿主拒绝加载），旧模块不导入不受影响。
