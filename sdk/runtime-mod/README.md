# Relink Runtime Mods SDK（Lua / Native / WASM）

原生内容由 Relink 内置后端登记，不依赖 Forge 或 `mhgu-sdk.nro`。旧 SDK 内容插件也可同时使用；混用时共用游戏表，注意避让 ID 并备份整个存档目录。Lua、Native 和 WASM 都能独立提交，见[功能总览](../../README.md#runtime-modsrm-apilua--wasm--原生模组)、[API §5.3.8](../../docs/RUNTIME-MODS-API.md#538-relink-内置原生内容注册lua--native--wasm) 和[三端示例](examples/README.md#原生内容示例三选一)。Runtime Mods 的清单、依赖、配置、F1 行、冲突与生命周期都由本宿主管理。

> 设计：[`docs/archive/RUNTIME-MOD-API.md`](../../docs/archive/RUNTIME-MOD-API.md)；Phase 1 记录：[`docs/archive/RUNTIME-MODS-PHASE1.md`](../../docs/archive/RUNTIME-MODS-PHASE1.md)；Phase 1.5 变更/差距：[`docs/archive/RUNTIME-MODS-PHASE1.5.md`](../../docs/archive/RUNTIME-MODS-PHASE1.5.md)。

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
- **`rmod_new.py --author "..." --description "..."`** 生成的 `mod.ini` 自带清单元数据；`mod.ini.example` 有完整注释。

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

## 4. Native（`.so` / `.dll`）

ABI 在 [`runtime/mod_native.h`](../../runtime/mod_native.h)，示例 [`examples/native-hello`](examples/native-hello)。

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

原生 MOD 可选用 `RmSceneIndexedV1` 和 `RM_SCENE_INDEXED_V1` 复用顶点。用从零开始的 16 位索引按三角形提交，`batch.count` 填输入顶点数。每个 MOD 每帧最多输入 6,144 个顶点，展开后与普通批次合计最多 18,432 个，所有 MOD 共用 24,576 个展开顶点。旧版拒绝后可用简化的普通三角形列表重试。Lua 和 WASM 继续使用普通批次。

原生 MOD 还可用 `RmSceneRimV1` 给可见的不透明模型表面添加边缘光。每帧提交当前姿态的裁剪空间顶点，用 UV 传递有符号八面体编码的视图空间法线。同时设置 `RM_SCENE_ADDITIVE_V1`、`RM_SCENE_INDEXED_V1` 和 `RM_SCENE_RIM_V1`，不要加其他标志。宿主逐像素计算边缘亮度，保留深度和目标透明度，无需注册图集。旧宿主拒收后可逐顶点计算亮度并以普通三角形重试，也可跳过该层。[原生 ABI 说明](../../docs/RUNTIME-MODS-NATIVE-ABI-POLICY.md#optional-depth-tested-scene-geometry-v1)列出了参数范围、编码示例和深度限制。

带贴图的批次需要同时查找 `rm_native_scene_atlas_v1`。在首次绘制前，用 `RmSceneAtlasV1` 注册本 MOD 独享的一张 RGBA8 图集。每行连续排列，使用直通透明度，单边不超过 2048 像素。成功后宿主已复制像素，后续帧直接提交 `RM_SCENE_TEXTURED_V1` 和归一化 UV。采用线性过滤并乘以顶点颜色，可以叠加加法混合，不能同时启用径向衰减。运行期间图集不可替换，不能访问其他 MOD 的贴图。所有 MOD 合计最多 16 张、16,777,216 像素。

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

检查：清单字段/版本 semver/依赖范围/冲突/顺序/循环、同层依赖版本匹配；`kind=lua` 入口与 `rm.*` 已知 API/事件/页/设置/本地化；`kind=native` 库文件存在；`permissions` 旧字段警告；清单元数据长度。退出码：`0` 无错误（可有警告）、`1` 有错误。

## 8. 注册 GU 1.4.0 原生内容

每个模组在初始化时提交一批 JSON。三种入口使用同一份协议，Native 和 WASM 不需要加载 Lua。

| 入口 | 调用方式 |
| --- | --- |
| Lua | `rm.register_content(json)`；也可使用 `mhgu.*` 声明或 `mhgu.native_rows`，最后调用一次 `mhgu.finalize()`。不要重复提交。 |
| Native | 在 `rmod_init` 中查找并调用 [`rm_native_register_content_v1`](../../runtime/mod_native_content.h)。 |
| WASM | 从 `rm` 导入 [`rm_register_content`](wasm/rmod_wasm.h)，传入 JSON 地址和字节数。 |

- 武器、风格、道具、防具、狩技、怪物、奖励、任务、地图、图标、装备交易、护石及效果预设见[注册协议](../../docs/RUNTIME-MODS-API.md#538-relink-内置原生内容注册lua--native--wasm)。同一示例的三种实现使用相同 ID，只启用其中一个。
- `resources` 预加载资源，`monsters[].behavior` 和 `bgm` 指定怪物行为与战斗音乐。资源须由作者提供。`monsters[].ailments` 可直接配置异常规则。
- [磁斩锤战斗接口和三端示例](../../docs/RUNTIME-MODS-API.md#磁斩锤战斗接口)：在同步事件 `game.magnet_spike` 中读取形态、磁力、标记和磁缚状态，离线单人可提交命令。WASM 事件编号 15，Native 按名解析独立导出。订阅者不重复注册武器。
- Lua、WASM 与原生 V2 回调均可选用 [`controller.observations`](../../docs/RUNTIME-MODS-MONSTERS.md#可选的-v2-时间轴关节与听者) 读取时间轴、额外关节、本地听者和镜头，并按需计算触发时机和声音方位。原有回调和交换区大小保持不变。
- [逐帧决策、动态采集、站立平台与搬运](../../docs/RUNTIME-MODS-MONSTERS.md)：为对应的怪物设 `controller.callback=true`，用 `mhgu.native_rows(rows, think)` 或 `rm.register_monsters_v2`、`rm_register_monsters_v2`、`rm_native_register_monsters_v2` 替代普通入口。WASM 需导出 `rmod_monster_think_v2` 并保留一个静态交换区。`carry` 让单人猎人按 A 拾取或放下模组绘制的场景物件，不是平台搬运猎人。
- [飞行与落地](../../docs/RUNTIME-MODS-MONSTERS.md#飞行与落地)可只写 `moves[].flight`。逐帧调度用 `controller.actions=true` 或顶层 `monster_overrides`；Lua `rm.monster_world_v1()`、WASM `rm_monster_world_v1`、Native `rm_native_monster_world_v1` 共用世界快照和命中队列。现有动作命令可控制目标、仇恨、攻防、异常、肉质、跟随、关节判定、镜头和场景破坏；离线单人支持[增援、撤退与换区](../../docs/RUNTIME-MODS-MONSTERS.md#单人增援撤退与换区)。`sync` / `sync_effects` 只回放动作和表现。
- 命中钩子的动作、肉质与世界坐标由 Lua `rm.hit_context(call)`、WASM `rm_hit_detail_v1`、Native `rm_native_hit_detail_v1` 按有效标志提供。原有 31 字段结构不变。详见[指南](../../docs/RUNTIME-MODS-GUIDE.md)。
- 独立音效可直接调用 `rm.pcm_v1`、`rm_pcm_v1` 或 `rm_native_pcm_v1`，不要求注册怪物。初始化时复制采样页，激活后才可播放。
- [RM 内容目录和实例](../../docs/RUNTIME-MODS-API.md#538-relink-内置原生内容注册lua--native--wasm)使用 `rm.content_*` / `rm.instance_*`、`rm_catalog_v1` 或 `rm_native_catalog_v1`。这些 ID 不替你占用 GU 表里的行。
- `moves` 和 `hunter_arts` 支持空中派生、远程弹道与 SP 狩技。`styles[].sync` 只在版本匹配时回放动作，不同步完整战斗状态。
- 返回成功只表示入队。重启后在日志中确认 `[rm] register_content <id>: registered (rc=0)`。如出现 `rejected`，检查 `[gu]` 日志，先不要保存，修正后重启。
- 混用时仅在该角色的 `relink-content-<slot>.json` 不存在时读取 `mhgu-sdk-<slot>.json`。只写新版扩展档；切回旧版不会看到新版进度。详见[存档和共存说明](../../runtime/gu/README.md#coexistence-with-mhgu-sdk)。

### 8.1 导入 mhgu-mods 注册数据

[import_ports.py](converters/import_ports.py) 用 Python 3.11+（读取边境图标和小地图时另需 Pillow），离线读取 [mhgu-mods 0f76432](https://github.com/a3905579045-alt/mhgu-mods/tree/0f76432b9c780df37a0de1ccea74eff04a1abcae) 的 46 份 JSON 和 9 份 TOML（含示例和参考参数）。[ports.json](converters/ports.json) 列出 23 个可选包、转换工具和需要的本地文件。它不是 Forge 后端，也不会执行上游 `package.py`。在仓库根目录运行，`--out` 必须指向**不存在**的目录：

```sh
python sdk/runtime-mod/converters/import_ports.py --list
python sdk/runtime-mod/converters/import_ports.py all --data-only --out gu-data
python sdk/runtime-mod/converters/import_ports.py all --data-only --mh4u-dat path/to/MH4GV2.cci --frontier-dat "path/to/Monster Hunter Fz/dat" --out gu-local
python sdk/runtime-mod/converters/import_ports.py --tables path/to/nativeNX/table --data-only --out old-tables
python sdk/runtime-mod/converters/import_ports.py em057_11-howling-zinogre --plugins path/to/mhgu-mods/plugins --out howling
python sdk/runtime-mod/converters/import_ports.py tonfa magnet-spike --plugins path/to/mhgu-mods/plugins --out pair
```

| 来源 | 导出或加载的内容 |
| --- | --- |
| `em007_11-varusaburosu`、`em057_01-stygian-zinogre`、`em057_11-howling-zinogre`、`em090-dalamadur`、`em110-supremacy-doragyurosu`、`em111-voljang` | 6 份 `port.toml`，含蛇王龙、蛇帝龙各自独立的头尾。9 份 `gathering*.json` → 45 份 PSB（默认、下位、上位、默认、G），保留各部位的剥取次数。5 份素材清单 87 件、5 份捕获/破坏奖励清单 17 行、6 份任务清单 18 项。每个包按实际数据导出，没声明的行不补空壳。 |
| `frontier-maps`、`mh4u-maps` | 古迹 70、千剑山 60。导出源区域、位移/偏移、地图缩放和小地图投影。运行时控制器登记九语言名称，千剑山同步可破坏地形；选极吼雷狼龙或蛇王龙时自动加入所需地图包并声明依赖。 |
| `tonfa`、`magnet-spike`、`accel-axe`、`tarnished`、`frontier-equipment` | 4 个独立类别共 13 把，另有 `w00/w01/w11` 共 16 把和对应的源行、主副手比例。保留原清单中的模型、商店、生产、强化、派生与预设字段。 |
| `*-extreme`、`mhgu-utilities` | 大剑、双剑、太刀、斩斧、片手剑、铳枪，以及另从交接包导入的大锤、狩猎笛、长枪的极之型控制器。`mhgu-utilities` 提供伤害数字。没有独立装备表时只输出 `ports`，不会创建假装备。 |
| [旧 SDK 的 14 个示例](converters/plugins/mhgu-sdk-runtime/examples) | 道具、防具、护石、武器、效果和词条预设、怪物奖励、任务。**不是正式包**，有占位路径、外部类型和重复任务 ID；请挑选、修改后再用 `--tables`。`all` 不安装这些例子，也不自动套用 `converters/tools` 下的参考 TOML。 |

**只转换数据**：`--data-only` 在 `converter/<包名>/` 写出 `content.json` 和 `profile.json`。前者是 §8 的三端共用批次（每批上限 65536 字节）；后者是源参数与资源索引，含物种图标代码和路径、出生点、镜像任务、难度、文本及多实体分组，不传给注册接口。`--tables` 改为把指定目录的表合并到 `converter/tables/content.json`，支持旧版 `item/`、`monster_reward/`、`quest/` 内的数组或对象、`equipment/` 及 Relink 的内容行；不接受 `ports` 或原始 `quest.json` 资产配置，按包名导入这些内容。ID、字段和依赖的最终检查由 GU 注册层完成。

#### 极之型大锤、狩猎笛和长枪

参数 `--frontier-handoff` 读取自备的 `边境极之型_大锤狩猎笛长枪_源码交接_20261227.zip`。只用这个参数时，`all` 仅选下列三项，也可写一个或多个具体包名。各项使用 Relink 内置注册，**不加载原 NRO，不需要 Forge 注册后端**。Lua、Native、WASM 提交相同的 `content.json`，同一风格只提交一次。

| 包名（同名 Cargo feature） | 武器 / 风格 ID | 玩法 | 任务动作包 |
| --- | --- | --- | --- |
| `hammer-extreme` | 大锤 2 / 51002 | 原地按住 R 挥转，推摇杆按住 R 蓄力，五档松开双连砸。 | `w02.arc` |
| `hunting-horn-extreme` | 狩猎笛 12 / 51212 | 拔刀后按 R 演奏，A、X、X+A 切换音色；演奏中短按 R+A 重奏，按住至出音转为樱音。音响攻击需要 20 次有效命中及匹配旋律。 | `w12.arc` |
| `lance-extreme` | 长枪 3 / 51003 | 拔刀后同向双推并保持奔跑，格挡蓄积三色槽，释放时按槽数结算。 | `w03.arc` |

```sh
# 只导入新三种；输出目录必须不存在
python sdk/runtime-mod/converters/import_ports.py all --frontier-handoff "path/to/边境极之型_大锤狩猎笛长枪_源码交接_20261227.zip" --out fz-three
# MSYS2 构建示例；需要支持 ARMv7-A 的 clang，也可用 GU_CLANG 指定可执行文件
RELINK_GU_ASSETS="$(cygpath -m "$PWD/fz-three/plugins")" GU_CARGO_FLAGS="--features hammer-extreme,hunting-horn-extreme,lance-extreme" make PLATFORM=windows
```

[读取器](converters/tools/frontier_handoff.py) 核对固定的 SHA-256 清单和选中成员。三项合计导出 12 份本地编译输入到 `plugins/<包名>/target/assets/`，动作事件表到 `converter/<包名>/events.csv`，动作包到 `runtime_mods/gu-<包名>/romfs/nativeNX/arc/player/quest/`。编译后只安装 `runtime_mods/` 下所选模组；不要同时启用覆盖同一 ARC 的其他包。`--data-only` 不生成模组，全部写到 `converter/`。不带交接 ZIP 的 `all --data-only` 只给新三项生成注册和配置，旧的 `all --plugins` 不会因此要求新 ZIP。

**与旧六种合用**：在下节生成 11 个模组的命令中追加 `hammer-extreme hunting-horn-extreme lance-extreme` 到包名列表，另加 `--frontier-handoff "path/to/交接包.zip"`，一次导入到新目录。使用同一输出目录的 `plugins/`，编译选项为 `--features extreme,hammer-extreme,hunting-horn-extreme,lance-extreme`。两份包合计 14 个模组通过注册及重复拒绝回放；动作、HUD 测试使用模拟猎人，不代表实机或联机战斗验证。

#### 边境整合包与 Rust 绑定

[整合包读取器](converters/tools/frontier_pack.py) 仅接受自备的 `mhgu边境-202612260750.7z`（SHA-256 `789adcd3212ccf84ce1c0ef2a7c6611d943c8929c7c5d7d4561415fedc3734ec`）。需支持 7z 的 Windows `tar.exe` 或 `bsdtar`。先核对摘要，再从临时目录按清单读取；不执行或安装 NRO，不复制旧 `table/`，注册仍使用 Relink 的 `content.json`。以下命令各自写入新目录：

```sh
python sdk/runtime-mod/converters/import_ports.py all --frontier-pack "path/to/mhgu边境-202612260750.7z" --data-only --out fz-data
python sdk/runtime-mod/converters/import_ports.py magnet-spike tonfa great-sword-extreme long-sword-extreme dual-blades-extreme sword-shield-extreme gunlance-extreme switch-axe-extreme frontier-maps frontier-equipment mhgu-utilities --frontier-pack "path/to/mhgu边境-202612260750.7z" --out fz-mods
```

- 第一行的 `all` 只选此包覆盖的 16 项，不安装模组。8 个武器包在 `converter/<包名>/target/assets/` 输出可复用表，`native-only/actions.json` 和 `motion-audit.json` 分别记录动作程序和校验统计。逐步检查猎人、女性覆盖、磁斩锤武器部件的起播帧，排除跳状态指令和共用动作。另有 4 个怪物的 ARC、图标、EMC、12 个任务及 84 份多语言文本；逐一核对 ARC 内命令表和 20 份剥取表。
- 第二行生成 11 个 `runtime_mods/` 子目录，6 个极之型用输出的 `plugins/` 和 `--features extreme` 重新编译。铳枪的炮击几何、参数和装填铰链表已包含在该版本中。用真实表在 GU 1.4.0 ARM 回放中验证了这 11 个包的注册和重复注册拒绝，不代表实机战斗通过。
- **有现成绑定**：`--frontier-pack` 配 `--plugins path/to/plugins` 可安装选中的怪物或褪色者。前者需要各自的 `<包名>/target/assets/bindings.rs`；后者需要 `tarnished/target/assets/` 下生成的 `starscourge.rs`、`ruins.rs`、`rivers.rs`，不是 `src/` 中的同名控制器。整合包中的三份 `*_routes.bin` 已按上游路由和 ARC 粒子层数交叉核对，外部同名表若存在必须一致。不用整合包时仍需自行提供全部六份文件。

**没有现成绑定**：[上游固定版本](https://github.com/a3905579045-alt/mhgu-mods/tree/0f76432b9c780df37a0de1ccea74eff04a1abcae) 提供生成器，不含 `target/assets` 成品。按下节准备 Cargo 离线缓存（含 `lewton`、`png`），构建时加 `--monster-bindings`：

```sh
python sdk/runtime-mod/converters/build_port_tools.py path/to/mhgu-mods --monster-bindings --out binding-tools
python sdk/runtime-mod/converters/import_ports.py all --frontier-pack "path/to/mhgu边境-202612260750.7z" --monster-bindings binding-tools --data-only --out fz-resources
python sdk/runtime-mod/converters/import_ports.py em111-voljang --monster-bindings binding-tools --frontier-dat path/to/dat --gu-native path/to/romfs/nativeNX --vita-elf path/to/eboot.bin.elf --out voljang
```

- **第二行不需要 Vita**。`frontier-resources` 调用上游 `monster_port::resources`，从四只怪物的 ARC 和 `port.toml` 生成 `converter/<包名>/native-only/resources.rs`（`SPECIES`、`RESOURCES` 和实际音库路径）。本地四份共 86 个资源槽、6 个音库引用，已用 Relink `gu-bindings` 通过 ARM32 编译检查。没有原生选招、攻击判定或逐帧音效，不能改名当成 `bindings.rs`。
- **第三行走完整生成器**，可选 `em007_11-varusaburosu`、`em057_11-howling-zinogre`、`em110-supremacy-doragyurosu`、`em111-voljang`。输入是可信的明文 Vita ELF、匹配的可读 PC 参数表、模型、音效及 GU 模板，部分行为需要当前 Python 环境中的 Unicorn 2。生成器同时产生怪物 ARC 和 Rust 源码；检查命令表、剥取表及物种后，才输出配对的模组和 `plugins/<包名>/target/assets/bindings.rs`。极吼雷狼龙另需古迹地图资源。不能与整合包或 `--plugins` 混用。缺少匹配 Vita 数据时只使用第二行；完整行为尚未用真实源数据验证。
- **狱狼龙**：同一工具目录另含 `stygian-zinogre-assets`。用它的 `--profile sdk/runtime-mod/converters/plugins/em057_01-stygian-zinogre/port.toml`、`--dat`（4U RomFS）、`--elf`（4U `main.elf`）、`--romfs`（GU RomFS）、`--output-native`（新目录）和 `--bindings local-plugins/em057_01-stygian-zinogre/target/assets/bindings.rs` 生成配套资源，再用 `--plugins local-plugins` 导入。不要用 4G 或 GU 的程序替代 4U 选招数据。

#### 直接导入磁斩锤

已有上游 `mhfz-weapon-port` 的完整输出时，只运行最后一行。否则，用本地工具和自备的可读资源准备同一目录：

```sh
mhfz-weapon-port magnet-spike-battle path/to/dat --material-template path/to/nativeNX/arc/enemy/em030_00.arc --gu-weapon path/to/nativeNX/arc/player/quest/w00.arc -o ms-assets
mhfz-weapon-port magnet-spike-icon path/to/dat -o ms-assets/icon.tex
python sdk/runtime-mod/converters/import_ports.py magnet-spike --magnet-spike-assets ms-assets --out ms-pack
```

- 输入：`magnet_spike.arc`、`icon.tex`、`magnet_spike.fmsa`（v8）、`frontier_ms_sound.flse` 和 `effects/` 下的 `routes.bin`、`motion_fx.bin`、`selectors.bin`。检查两把武器的模型与材质引用、猎人和武器动作库、判定、音库、HUD、粒子及配套表。仅有 `motions.arc`、缺少完整动作主表或只有下文的中间数据时不能使用此路径。
- 安装 `ms-pack/runtime_mods/gu-magnet-spike/`。其中只带对应 ARC、图标和五张运行时表，入口用 Relink 注册 `0x1001` 和 `0x1002`，不导入 NRO 和旧 SDK 表。**不要再加载同一武器的旧插件或注册表**。用 Native/WASM 替代生成的 Lua 注册入口时保留 `romfs/` 和 `content.json`。此参数仅用于单独的 `magnet-spike`，不与 `--plugins`、`--frontier-dat`、`--data-only` 混用。

#### 本地资源转换（不需要 Vita）

以下是可选步骤，原来的 `--tables`、`--plugins` 和纯数据导出不依赖这些工具。先准备可信的本地 `mhgu-mods` Git 仓库（包含上面固定的提交）、支持 Rust 2024 的 Cargo 和本机依赖缓存。用 [build_port_tools.py](converters/build_port_tools.py) 从该提交在临时目录**离线**编译四个工具（含 `frontier-monsters` 及配套 `frontier-monsters.json`），不切换、不改写上游工作区。需缓存 `serde_json 1`。构建时加 `--frontier-media` 会额外生成 `frontier-media` 和 `frontier-effects` 两个工具，另需缓存 `lewton 0.10` 和 `png 0.17`。4G 音频转换还要求 `PATH` 中有支持 `libopus` 的 `ffmpeg`。只传入可信工具目录，路径中不要含 `..`。

```sh
python sdk/runtime-mod/converters/build_port_tools.py path/to/mhgu-mods --frontier-media --out gu-tools
python sdk/runtime-mod/converters/import_ports.py em090-dalamadur --mh4u-dat path/to/MH4GV2.cci --gu-native path/to/romfs/nativeNX --mh4u-tools gu-tools --out speartip
python sdk/runtime-mod/converters/import_ports.py all --data-only --mh4u-dat path/to/MH4GV2.cci --gu-native path/to/romfs/nativeNX --frontier-dat "path/to/Monster Hunter Fz" --frontier-motions gu-tools --frontier-media gu-tools --frontier-effects gu-tools --frontier-monsters gu-tools --out gu-converted
```

- **千剑山和双蛇**：第二行用 `mh4u-stage-port`、`dalamadur-assets` 将 4G 的 `m08` 和两区内嵌小地图、怪物、开场、环境音与战斗音乐转成 GU 资源。`speartip/runtime_mods` 含 `gu-mh4u-maps` 和依赖它的 `gu-em090-dalamadur`，后者登记 4 个头尾实体、29 件素材和 3 个任务。只做地图时把包名换成 `mh4u-maps`。这里的完整素材适配针对 **4G 单目录 `data/` + `sound/`**，不是任意 4U 版本；GU 输入是已展开的 `romfs/nativeNX`，不是 XCI。`--mh4u-tools` 不与 `--data-only` 或 `--plugins` 混用。
- **编译与验证**：保留 `speartip/plugins`，按下方千剑山示例使用该目录的绝对路径和 `--features em090-dalamadur`，再将两个模组目录复制到相应客户端。不要只复制 `runtime_mods` 到默认构建。上游 SDK 仅作为离线资源工具的格式依赖，不提供注册后端。导出时交叉核对图标、ARC 中的 EMC 与散文件、20 份剥取表及物种绑定。GU 1.4.0 ARM 回放已验证两区查询、营地碰撞数据、环境音请求和破坏组 50/51/52 的切换。
- **边境猎人动作**：第三行按选包从 PC `parts` 下的男女猎人骨架与 `motion/*.mot` 导出 `converter/<包名>/motions.arc`，也可以只选一个包。`--frontier-motions` 必须配合 `--frontier-dat` 和 `--data-only`。本地 8 类（大剑、片手剑、双剑、太刀、铳枪、穿龙棍、斩斧、磁斩锤）共 25 份 LMT v67、929 个非空槽，含性别差异和铳枪装填。`native-only/equipment.json` 按组和槽记录片段长度、循环点和非空挂点区间，校验末帧复位。638 个槽共 706 段挂点记录，和武器换手、命中判定不是同一张表。太刀瞬斩按上游位移记录校准，并核对第 28、44、46 帧。`motions.arc` 不含穿龙棍副手模型、磁斩锤变形部件、攻击判定、粒子或音效表。
- **边境音效和 HUD**：`--frontier-media gu-tools` 也要求 `--frontier-dat` 和 `--data-only`，可与 `--frontier-motions` 分开使用。仅转换 8 类武器与炎角龙、极吼雷狼龙、霸种冥雷龙、红莲狮子的音库。读取 `dat/sound` 和 `dat/extend/*snd.abn` 内的实际模型音库，不把散目录中零字节的同名文件当作音源。输出在 `converter/<包名>/romfs/nativeNX/` 下。本地共 38 对 SBKR/SRQR、603 份 DSP ADPCM（含跨包重复和 2 份静音）、7 份震动和 6 张 HUD。太刀、斩斧和磁斩锤的 HUD 用 `mhf.bin`，双剑槽用上游绘制的素材；没有穿龙棍配色参数就不生成它的 HUD。
- **音效触发范围**：`profile.json` 的 `media.banks` 列出各库的请求号。大剑、片手剑、双剑、太刀、铳枪、磁斩锤另有 `native-only/cues.bin`，仅含上游 `*_native.txt` 的 349 条事件，保留变体权重和静音。大剑动作 1002 第 32 帧的 `iron` 请求 12 在本地音库中没有对应音区，列在 `media.native.unmapped`，不替换成其他声音。`media.motion_table=false` 表示没有从 `mhfdat.bin` 导出完整逐帧音效表。**不要把这些中间数据当作完整包安装或覆盖原有资源。**
- **音库验证范围**：GU 1.4.0 ARM 离线回放验证 38 对音库加载、1,201 条请求查找和入队（1,047 条播放、154 条停止）。603 份波形均通过 Relink 逐样本与分块解码比对；未验证实机发声、震动或 HUD 显示。
- **动作验证范围**：GU 1.4.0 ARM 回放中，25 份边境猎人动作和 26 份 4G 怪物、开场动作 LMT 均通过原生加载与槽位查询。回放不等于实机狩猎。

**边境怪物动作**：选择任一边境怪物包或 `all`，配合 `--data-only --frontier-dat`。只需要怪物动作时，不需要 GU、4G、武器特效或音库转换：

```sh
python sdk/runtime-mod/converters/import_ports.py em007_11-varusaburosu em057_11-howling-zinogre em110-supremacy-doragyurosu em111-voljang --data-only --frontier-dat "path/to/Monster Hunter Fz HY5" --frontier-monsters gu-tools --out gu-monsters
```

- **动作库**：`converter/frontier-monsters/index.json` 列出所有可用源包、跳过的 ECD 路径和三张主表的状态。逐个读取 `dat/emmodel`，同源明文优先；`dat/emmodel-hd` 去掉 `-hd` 后只补缺，保留变种后缀。按边境源 ID 而不是 GU 目标 ID 建目录。普通 PC 的 25 组（854 个片段）在 HY5 中转换结果完全相同。HY5 多 10 组，合计 35 份 `fz_pose.lmt`、1,709 个片段、306,983 帧。本地 GU 1.4.0 ARM 离线回放通过 35 份 LMT 的加载和 7,035 次槽位查询（含空槽和边界）；没有验证实机蒙皮、判定或 AI。
- **骨架与时序**：各源目录的 `timing.json` 记录 FSKL 节点、根和位移、片段帧数、实际通道 `active`、缺层借用的待机通道 `idle`。副根 `secondary` 只在标签唯一且轨数吻合时绑定。无法匹配的通道另存 `unbound.json`：`em165_b` 有 8 个片段的 16 条通道带键，`em169_b` 的 108 条额外通道没有键。两者都不硬绑到别的骨骼。
- **触发记录**：HY5 的 2,359 行 type-2 特效中，1,650 行能对应到片段内的帧，639 行缺片段、47 行超长、23 行是特殊动作号。只对 1000～1199 减去 1000 查槽；`in_range` 仅表示时序相符，不代表粒子路由可用。有明文 `mhfdat.bin` 才读取动作音效，保留通道、条件、音库和关节。待机层不触发自己的音效。音效表只用合成数据验证。
- **注册包控制器**：所选包另存 `native-only/controller.json`，来自固定版本控制器，不写入 `content.json`。炎角龙 `em130`、极吼雷狼龙 `em146_b`、霸种冥雷龙 `em095_c`、红莲狮子 `em158` 分别有 215、84、130、210 条标记，合计 99 组可确定的动作序列。保留同帧多事件、切段条件、姿势时钟和未解析的 EMD 字段。标记不是命中次数，序列不包含完整动态选招。两套客户端中这四个源包都是 ECD，`profile.json` 的 `motion.status` 为 `ecd`，不能用同号 GU 怪物或普通种替换。没有对应骨架动作、模型、行为表和判定时，不能把这些数据当成完整怪物安装。

**边境武器特效与动作触发时序**：`--frontier-effects gu-tools` 要求 `--data-only`、`--frontier-dat`、`--gu-native` 和至少一个边境武器包。读取 PC `dat/effect.bin` 和 GU `arc/player/quest/w00.arc`，在 `converter/<包名>/native-only/effects/` 写出 `geometry.arc`、`routes.bin`、`bindings.tsv`、`triggers.json`，按武器补充选择器、刀轨跨度或穿刺偏移。`profile.json` 的 `effects` 汇总每包数量、数据源和缺项。本地缺主表时，8 包合计 624 条路由、7,429 层、530 个模型、125 张纹理。路由号只在当前导出包内有效，不能与另一批成品表混用。

| `triggers.json` 分组 | 本地记录数 | 读法 |
| --- | ---: | --- |
| `controller` | 383 | 控制器触发条件，包括特效和声音。`motion` 取未混合且未扫描的 `[当前姿势, 下一播放帧)`；`crossed` 取 `[上一帧, 当前帧)`，斩斧循环时拆开首尾；`reached` 取 `(上一帧, 当前帧]`。`pose` 要等混合结束，`entry` 在切入时检查，起播帧不一定是 0。 |
| `gates` | 54 | 动作、输入、部件和落地条件，不是命中次数。太刀 1451 第 26 帧开始取样，两端最后取样帧为 30 和 42，第 46 帧才检查扫掠。磁缚终结回放从 164 帧、本地从 184 帧检查，仍需事件及目标控制权。 |
| `scene` | 34 | 从请求或状态计时器起算，不是动作帧。磁斩锤增强冲击请求 15 在请求后 6、10、14、20 个 GU 场景帧检查接触。`scene_tick_period` 则以两个 GU 帧为一刻。 |
| `handoffs` | 43 | 穿龙棍主副手独立切换 16 次。磁斩锤回放在 22 个片段中给出 24 次换手，切换前的分数帧保持上一采样；另有控制器的 3 个挂点切换条件。 |
| `observations` | 113 | 带 `source` 的上游回放断言或说明记录。按键帧、执行帧和观测帧分开，不能当作完整事件行，也不是本次实机测量。 |

上表按第三行同时提供 `--frontier-motions` 的结果统计。两套 PC 客户端的武器触发记录一致：

- **磁斩锤跨片段**：状态 61、71 从 1069、1079 的第 28 帧结束，分别接 1472、1460 的第 34 帧；两个第 30 帧的手腕事件在接续片段首个未混合姿势补发。状态 62、72 从 1414、1415 的第 10 帧结束，接同样两个目标的第 10 帧，再检查第 24、30、30 帧。共 10 条 `continuation`，不是延长原片段。`cursor` 是动作内共享的事件序号；`controller_index` 从 0 起，指向目标行，使用目标行的偏移和选择器。每条只消费一次，不能把源行和目标行重复派发。混合未结束时继续等待。
- **斩斧 1498**：实测 33 帧、无循环，只能跨过第 24 帧。第 54 帧的模板条件原样保存在 `unreachable`，不截到第 32 帧，也不移给下一招。1065、1490 各自保留第 24、54 帧。未提供猎人 LMT 时仍导出未校验的 384 条条件。
- **磁斩锤 1441**：`motion.rs::socket` 在混合结束且帧数 ≥ 22 时将关节 2 切到 8。两套 PC 及 HY5 的 `motion.rar` 中，`w13.mot` 第 4、5 组和 `w13w.mot` 第 4 组的槽 41 都是空槽，分别标为 `missing_clip` 和 `missing_weapon_clip`。整合包的 5 份 FMSA v8 一致：165 个状态，244 步中有 240 个私有播放步骤，引用 136 个不同片段，**没有引用 1441**。用 `--plugins fz-data/converter` 配合 PC 动作及特效工具复核时，仅在有动作表且猎人、女性覆盖和武器均无该片段时，保留缺槽标记并加 `unreferenced`，不计入待补的 `missing_clips`。这不证明其他版本也不使用该槽，不借用斩斧 1441 或磁斩锤 1440。新版 `frontier-motions` 将独立的武器曲线写到 `native-only/w13w.json`，共 163 个片段、27,361 个键；每个键依次为帧、值、入切线、出切线。未绑定武器模型，不把轨道序号当作关节 ID。后续有同武器、同版本的完整动作文件时重新导出，即可复核对应槽位。

- 若有匹配的**明文** `dat/mhfdat.bin`，另读 `0x614` 的动作步骤、分支和事件（`actions`，含接收、关闭、执行、过期条件），`0x618` 的原始粒子行（`source_fx`）和 `0x61c` 的声音通道、条件和权重（`sound`）。`motion_fx.bin` 是经过上游筛选的 18 字节行，和原始行不同。三目录读取目前只用合成表验证，不代表已恢复 `mhfsdt.bin` 的攻击判定或实机效果。
- 主表缺失或为 ECD 封装时 `effects.motion_table=false`，不写空 `motion_fx.bin`，也不虚构双剑最高档颜色、片手真空波或穿龙棍、磁斩锤依赖主表的动态路由。有可信成品时可在第三行附加 `--plugins path/to/mhgu-mods/plugins`，从每个所选武器的 `target/assets` 动作程序（如 `.ftfa`、`.fmsa`）读取 `actions`，不会反推原始粒子和声音行。`media.motion_table` 单独描述 `cues.bin`，不受这里的 `sound` 影响。

**4G / 4U 任务与图标**：不指定源文件时生成 15 份主奖励 REM，其余 3 项仅保留 `source_quest`。可按下列方式补齐：

- `--mh4u-dat` 指向 4G 明文 CCI 文件或解包后的 RomFS 根目录。读取 4G `data/{core_common,quest01}.arc`，或 4U `eng/data/core_common.arc`、`loc/data/quest01.arc`。按源图集的 36 像素单元转换狱狼龙及蛇王龙、蛇帝龙各自头尾的 5 张 128×128 物种 TEX。只选狱狼龙不读取任务表。
- 只需任务时传 `--mh4u-quests path/to/quest01.arc`，也可用它覆盖上面的任务源。按 v005 任务 10709、10721、11030 校验物种、目标和报酬，导出 3 组主副奖励、40 格补给、副任务条件和难度。4G 单语言文本按源表复用，不自动翻译；清单中的简繁中文保留。全选并带任务源时共 21 份 REM、3 份 SUP。
- 再加 `--gu-native path/to/nativeNX` 用自备的 GU 1.4.0 原始任务模板生成 `romfs/nativeNX/loc/arc/quest/` 下的任务 ARC。含蛇王龙时必须同时指定上面任一任务源。不指定 GU 模板时需另配已转换的任务资源。本地用 5 份 GU 原版模板核对了 18 份任务 ARC、EXT、QDL 和 126 份 GMD。没有副任务的任务不再沿用模板的副任务报酬金、点数和 HRP；有破坏目标的保留相应报酬。裸 PSB/REM 不能直接安装，剥取位置和模型几何仍需匹配的本地怪物转换器打包。

**边境 PC 数据**：`--frontier-dat` 可以指向客户端根目录（如 `D:/Monster Hunter Fz`）或其中的 `dat`。按选包读取 `mhf.bin` 第 54 项中的穿龙棍、磁斩锤图标，`map.txb` 第 58 项中的古迹营地、战斗区边界（`profile.json` 的 `source_bounds_px`，右下界不含），以及 `mhfdat.bin` 的物种映射和 `micon128.bin` 的图标。图标输出至各包的 `romfs/nativeNX/GUI/`，不在批次里嵌入二进制文件。

优先使用明文 `dat/mhfdat.bin` 的物种映射。主表缺失或为 ECD 封装时仅对 SHA-256 完全匹配的本地 PC 图标包使用上游记录的极吼雷狼龙（120）、红莲狮子（131）以及人工比对图集的炎角龙（115）、霸种冥雷龙（82）。`icon_texture.source` 分别标明 `mhfdat.bin`、`upstream` 或 `pc-atlas`。无法确定映射时，`--data-only` 保留注册行并在 `icon_texture.missing` 和控制台标明缺件；带 `--frontier-dat` 生成安装包时缺图则报错。不要用汉化文本片段替代表头。工具不处理加密资源，仅有 PC 客户端无法生成 Vita 行为绑定；计算小地图边界不等于生成完整地图。

**从原始资源重新生成时**：完整边境武器和怪物需要相应的可读 PC 数据（例如 `mhfdat.bin`、`mhfsdt.bin`、`mhfemd.bin` 及对应模型或场景）。上游边境怪物原生行为提取还用到 Vita `research/mhfz/eboot.bin.elf`，铳枪另需由它生成的 `shell_geometry.bin`、`reload_hinges.bin`。狱狼龙的原生选招另用匹配的 4U `main.elf`。如已有可信转换结果，可直接用 `--plugins` 读 `target/assets`，另配相应 `romfs/nativeNX`；不要拿 GU 文件代替缺失的源表。

**启用模组**：省略 `--data-only` 生成 `runtime_mods/gu-<包名>/`（含最小 Lua 入口、`content.json`，以及选定的 RomFS 输出）。Native/WASM 可改用 [C 入口](examples/forge-content-c/main.c) 提交相同 JSON，不要再同时开 Lua 入口。`--plugins` 指向**可信的本地转换结果**，按清单只读 `<包名>/target/assets/`；导入 `bindings.rs` 时按 `port.toml` 核对每个实体的 `SPECIES` 常量；缺件或物种不符会停止，不覆盖旧目录。穿龙棍和磁斩锤的 12 份运行时表随模组写入 `romfs/nativeNX/relink/`。未由上述步骤生成的模型、贴图、动作、声音和场景归档需自行配齐，仓库不分发游戏资产。

**需要重新编译的包**：6 个怪物、9 个极之型、爆速斧和褪色者。使用工具打印的 `RELINK_GU_ASSETS`（输出的 `plugins` 绝对路径）和 `GU_CARGO_FLAGS`（选中的 Cargo features）构建客户端，例如在 MSYS2 中：

```sh
# 千剑山、蛇王龙和蛇帝龙
RELINK_GU_ASSETS="$(cygpath -m "$PWD/speartip/plugins")" GU_CARGO_FLAGS="--features em090-dalamadur" make PLATFORM=windows

# 或者单独构建极吼雷狼龙
RELINK_GU_ASSETS="$(cygpath -m "$PWD/howling/plugins")" GU_CARGO_FLAGS="--features em057_11-howling-zinogre" make PLATFORM=windows
```

多包请一次导入并用打印的完整 feature 列表；`extreme` 仍只选旧六种，新三种各自显式启用。**`.rs`、`.h`、`.inc` 是编译输入，只能使用可信来源**。转换器不会载入 NRO，也不会自动安装到游戏目录。备份存档后再复制成品到客户端；同一包的旧 NRO、`nativeNX/table` 和新批次三者不要重复加载。`registered` 只证明表已登记，不证明场景、动画或联机可用。

## 9. WASM

完整教程：[`docs/RUNTIME-MODS-GUIDE.md`](../../docs/RUNTIME-MODS-GUIDE.md)；性能/限制对比：[`docs/archive/RUNTIME-MODS-VS-FORGE.md`](../../docs/archive/RUNTIME-MODS-VS-FORGE.md)；审核清单：[`docs/RUNTIME-MODS-API.md`](../../docs/RUNTIME-MODS-API.md)。

`kind = wasm` + `wasm = mod.wasm`；WAMR 2.3.0（Linux 默认 Fast-JIT，Windows/Android 使用解释器或 AOT）（`RM_WASM_INTERP=1` 退回解释器），import 模块 `rm`、导出 `rmod_init`/hook/event/action 回调；ABI 见 [`wasm/rmod_wasm.h`](wasm/rmod_wasm.h)，示例 [`examples/wasm-hello`](examples/wasm-hello)，状态与限制见 [`docs/archive/RUNTIME-MODS-PHASE2.md`](../../docs/archive/RUNTIME-MODS-PHASE2.md)。支持 bool/int/text/float/choice/action F1、locale 键、hooks/events（含 add_addr/remove；`game.update/hit/monster.*/rank/net/equip` 命名点事件）、依赖、config getter、guest bytes/call/scan、patches、game_base/mod_version/point_addr；管理行显示 `kind=lua|native|wasm`；Linux、Windows、Android 默认启用 WASM，OHOS 默认关闭。AOT：用 `sdk/runtime-mod/fetch_wamrc.sh` 取预编译 wamrc 2.3.0，`wamrc -o mod.aot mod.wasm`（Android 用 `--target=aarch64`），manifest 写 `wasm = mod.wasm` + `aot_x86_64`/`aot_aarch64`（或通用 `aot`）；未指定匹配的 AOT 入口时使用 `wasm`。
