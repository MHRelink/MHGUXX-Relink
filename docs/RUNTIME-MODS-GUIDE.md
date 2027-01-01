# Runtime Mods 制作教程（Lua / WASM / native）

> 2026-12-25 合并整理：原 `RUNTIME-MOD-TUTORIAL.md` 已并入本文档；API/规范/参考见 [`./RUNTIME-MODS-API.md`](./RUNTIME-MODS-API.md)，
> 测试/实机证据见 [`./RUNTIME-MODS-STATUS.md`](./RUNTIME-MODS-STATUS.md)，路线图见 [`./RUNTIME-MODS-ROADMAP.md`](./RUNTIME-MODS-ROADMAP.md)。
> 历史版本在 `docs/archive/`。

> **定位**：本文是完整的 `rm.*` API 分步教程与示例集；**声明式注册/模组规范**优先看
> [`./RUNTIME-MODS-API.md`](./RUNTIME-MODS-API.md) 与 [`./RUNTIME-MODS-API.md`](./RUNTIME-MODS-API.md)，
> 当前测试/计数快照见 [`./RUNTIME-MODS-STATUS.md`](./RUNTIME-MODS-STATUS.md) 顶部。标注“历史/待做”的段落写于对应阶段，
> 部分已被后续 M4/M5 实机与注册层取代（例如武器名称/数值/图标/存档获取已实现）；总索引见 [`docs/./README.md`](./README.md)。


> 面向想从零写一个 mod 的作者。快速参考见 [`./RUNTIME-MODS-API.md`](./RUNTIME-MODS-API.md)，状态/限制见
> [`./RUNTIME-MODS-STATUS.md`](./RUNTIME-MODS-STATUS.md)，性能/Forge 对比见 [`RUNTIME-MODS-VS-FORGE.md`](./archive/RUNTIME-MODS-VS-FORGE.md)。
> **信任模型**：运行 mod = 信任 mod（类似 MC Java 版）。不设沙箱/权限门槛；Lua 有 `pcall` 错误隔离与 3 次错误禁用（非安全边界）；
> native 崩溃归因退出码 25；WASM 有线性内存/导入边界，但当前不依赖它做安全隔离。

### 0. 准备与第一次运行

**所有平台（Android/Windows/Linux/OHOS）**：将可信的模组文件夹放入 `runtime_mods/`（路径 `runtime_mods/<id>/mod.ini`），下次启动时自动加载，无需手动编辑 `enabled.txt`。删除模组文件夹即卸载；`enabled.txt` 中残留旧行自动忽略、不报错。在「模组 → 运行时模组」中手动停用后，`enabled.txt` 会记录 `# off: <id>`，下次启动仍保持停用。

**桌面端（以 Linux 为例）**：

1. 构建游戏：在仓库根目录 `make -j8`（桌面 Linux）；产物 `build/mhguxx-relink`，游戏目录 `build/`。
2. mod 放在 `build/runtime_mods/<id>/`（或仓库根 `runtime_mods/`，内容随游戏目录）；自动加载，**无需写 `enabled.txt`**（可选：`# off: <id>` 停用；纯 id 行仅控制顺序；`#` 注释）。
3. 启动 `cd build && ./mhguxx-relink`；日志在 `build/log.txt`。F1 打开设置：**模组**页有各 mod 的 F1 行与 **运行时模组** 统一面板入口（模组清单/清单元数据/依赖状态/加载顺序/全部 mod 设置/冲突/错误）。
4. 校验：`python3 sdk/runtime-mod/rmod_check.py build/runtime_mods/<id>`（manifest、依赖、locale、未知 API/事件、WASM/AOT magic）；列出清单/依赖/加载顺序：`python3 sdk/runtime-mod/rmod_list.py build/runtime_mods [--json] [--check]`。
5. 脚手架：`python3 sdk/runtime-mod/rmod_new.py my-mod --kind lua|native|wasm --dest build/runtime_mods [--author ...] [--description ...]`（自动生成 mod.ini、源码、README、native/wasm 的 build.sh）。

### 1. 最小 Lua mod

`build/runtime_mods/hello/mod.ini`：
```ini
[mod]
id = hello
name = Hello
version = 1.0.0
kind = lua
api = 1
game = 1.4.0
lua = main.lua
```
`main.lua`：
```lua
rm.setting_bool{ id='enabled', page='mods', label='Hello enabled', help='Example toggle', default=true }
local h, e = rm.hook('game.hit', rm.AROUND, 0, function(call)
    rm.call_next(call)
    rm.call_set_result(call, rm.call_result(call) + 1)
end)
if not h then error(e) end
rm.log('info', 'hello loaded')
```
所有平台均为 drop-in：放入 `runtime_mods/hello/` 后直接重启即可（不需要 `enabled.txt`）。重启游戏后，在 `log.txt` 中查找 `[rm] loaded hello ... kind=lua`（后端信息取决于构建配置）。F1 → 模组中应有 "Hello enabled" 行。
- 返回 `nil, err` 的 API 用 `if not x then error(e) end`；初始化抛错会让 mod 失败并在管理页显示失败原因（`Failed` + 最近错误）。
- 运行时错误：回调里 `error()` 被隔离，累计 3 次后禁用该 mod 的钩子/事件/面板（管理页可见）。

### 2. F1 设置行与持久化配置

六类行（`page` 默认 `mods`；可取 `display/graphics/controls/multiplayer/network/friends/misc/mods/cheats/menu`）：
```lua
rm.setting_bool  { id='flag',  page='mods', key='flag',  label='Toggle', default=true }
rm.setting_int   { id='count', key='count', label='Count', default=7 }
rm.setting_choice{ id='mode',  key='mode',  label='Mode', choices={'Low','High'}, default='High' }
rm.setting_text  { id='note',  key='note',  label='Note', default='Hunter' }          -- 单行 ≤127 字节
rm.setting_float { id='rate',  key='rate',  label='Rate', default=1.5, min=0, max=10, step=0.5 }
rm.setting_action{ id='ping',  label='Ping', help='Run callback', fn=function() rm.notify('Hello','ping') end }
```
- `key` 默认= `id`；写入 `build/runtime_mods/<id>/config.ini`（`flag=true` / `rate=1.5` / `note=Hunter` / `mode=High`），启动时自动加载。
- `config_get_bool/int/choice/text/float(key)` 读当前值（`action` 无配置）。
- 本地化：`label_key='label.flag'`、`help_key='help.flag'`，在 `locales/<lang>.ini`（`en,es,zh,ko,ja,fr,de,ru`）写 `label.flag = ...`；`name = ...` 可本地化 mod 标题。native/WASM 用 `setting_locale`/`rm_setting_locale(id, label_key, help_key)`。
- 编辑后 F1 显示 `*`/dirty；Y 保存、重置、返回丢弃；**F1 → 模组 → 运行时模组** 统一面板有运行时 mod 清单/元数据/依赖状态/加载顺序/开关（停用写 `# off: <id>`，提示 `* Restart required`）以及所有 mod 设置（按 mod 分组；`examples/hello-f1`、`hit-logger`、`dep-lib`/`dep-user` 可直接试）。

### 3. 钩子（函数入口 / 命名点）

```lua
local h, e = rm.hook('game.hit', rm.AROUND, 100, function(call) ... end [, flags])
```
- 第一个参数：命名点或**任意函数入口地址**（`rm.game_base() + offset`，需为 main/sdk 代码里的重编译函数入口）。
- 命名点：共 21 个（`game.update`、`game.hit`、`game.hit.damage`、`game.hit.settle`、`game.monster.apply`、`game.monster.aggro`、`game.reaction.rank`、`game.net.action`、`game.equip.lookup`、`game.equip.icon_rect`、`game.equip.icon_set`、`game.model.draw`/`stage_draw`、`game.actor.draw`、`game.item.effect`、`game.model.start_clip` 等；完整清单见 `RUNTIME-MODS-API.md` §1/§3 与 `rm.point_addr(name)`）。
- 阶段：`rm.BEFORE=1`（按 priority 降序/注册顺序；可改参数）、`rm.AROUND=2`（按 priority/注册顺序嵌套；必须 `rm.call_next(call)` 调后继/原函数）、`rm.AFTER=3`（反向；可改结果）、`rm.REPLACE=4`（独占替换；若已有 Forge/端口 detour 默认拒绝，需 `rm.OVERRIDE` 并记录告警）。
- `call` 是整数 call id；`rm.call_arg(call, 0..3)` 读 r0..r3（`4..7` 读调用者栈上参数），`rm.call_set_arg(call, i, v)` 写回；`rm.call_result(call)` / `rm.call_set_result(call, v)` 读写返回值；`rm.call_skip(call, value)` 跳过原函数（非 AROUND）。
- AROUND 短路：未调 `call_next` 就返回会记录 `SHORT_CIRCUIT` 冲突（仍生效；慎用）。
- 移除：`rm.hook_remove(handle)`。
- 执行顺序：**BEFORE/AROUND** 按 priority 大者先、同 priority 先注册先；**AFTER** 按 priority 小者先、同 priority 后注册先（LIFO）；REPLACE 独占（第二个 REPLACE 被拒绝并记冲突）。
- **两个 mod 改同一个东西时**：
  - **读-改-写自动合并**：A `set_arg(0, arg(0)+10)`，B `set_arg(0, arg(0)+100)` → 顺序复合为 `+110`（返回值同理：AFTER 里 `set_result(result+1)` / `+2` → `+3`）；无需手动协调，按上述顺序执行。
  - **相同绝对写合并**：都写 `7` → 结果为 7，不记冲突。
  - **不同绝对写（覆盖）不会算术合并**：后写者生效（last-wins），并记录 `RM_CONFLICT_HOOK_WRITE`（F1→模组→运行时模组→Mod conflicts 可见：点/槽/双方值与“last write wins; read-modify-write to merge”）；审核/协作时改成 RMW 或用 priority/load_order 约定。
  - **补丁**：不重叠都生效；重叠字节相同自动合并；不同字节冲突（先写者保留 + `RM_CONFLICT_PATCH_BYTES`）；移除按原始字节+剩余层重算。
  - **REPLACE**：多 mod REPLACE 同点冲突拒绝；绕过 Forge/端口 detour 需 `rm.OVERRIDE` 且记录；**AROUND 短路**记 `RM_CONFLICT_SHORT_CIRCUIT`。
  - **事件**：每个订阅者都收到，各自独立，无共享写合并问题；**指令钩子**同 PC 全部按 priority 执行，参数/结果写遵循同一 RMW/覆盖规则。
- 与 Forge 顺序：端口 outer → RM BEFORE → RM AROUND → Forge/端口 detour → 原函数 → RM AFTER；REPLACE 默认不绕过既有 detour；Forge 槽/表不被 RM 占用。
- 示例：[`sdk/runtime-mod/examples/hit-logger`](../sdk/runtime-mod/examples/hit-logger)；无头测试见 `tests/test_runtime_mod.c`。

### 4. 事件（宿主 + 命名点）

```lua
local ev, err = rm.event('host.frame', function(ev) rm.log('info', 'frame dt=' .. ev.dt) end)
local evh, e2 = rm.event('game.hit', function(ev) rm.log('info', ev.name) end)
```
- 名称：`host.frame`（每帧）、`host.settings_save`（保存设置），以及全部已注册的 `game.*` 命名点（共 21 个；清单与事件号见 `RUNTIME-MODS-API.md` §1/§3）。
- Lua 回调收到 `{name, dt}`（`game.*` 的 `dt=0`；在点执行后发出）；native `RmEventFn` 收到 `(api,user,name,dt)`；WASM 回调 `fn(kind)`：1 host.frame、2 host.settings_save、3..9 对应上表顺序。
- 只订阅事件（不写钩子）也会自动让该点走 RM 调度（原函数/Forge 照常执行），不额外占用 Forge 槽。
- 移除：`rm.event_remove(handle)`。示例：[`examples/game-events`](../sdk/runtime-mod/examples/game-events)。

### 5. 托管补丁与客机内存

```lua
local h, e = rm.patch_add(addr, "\0\0\0\0", 'my-patch')   -- 1..64 字节；数据区或代码区
rm.patch_remove(h)
```
- 数据区：分层叠加；重叠且字节相同合并；不同字节**冲突**（先注册者保留，记录冲突页/日志）；移除按剩余层+原始字节重算，不覆盖别人的补丁。
- 代码区：补丁必须落在同一函数内；写入后自动切解释执行（`dispatch_interpret`/`interp`）；移除恢复字节但函数保持解释。改变语义的补丁需自测；可配合 `rm.guest_call`/钩子验证。
- 客机访问：`rm.point_addr(name)`、`rm.game_base()`、`rm.guest_read_u32/write_u32`、`rm.guest_read_bytes/write_bytes`（1..4096B）、`rm.guest_scan(pattern [, start [, size]])`（精确字节，已映射页，≤256MiB，最多 128 命中）、`rm.guest_call(addr [, a0..a7])`（**仅游戏线程的钩子/事件/动作回调内**有效，返回 r0；最多 8 参：r0-r3 + 栈上 a4-a7，AAPCS）。
- **P4 客机内存/ARM 执行**：`rm.guest_alloc(size)`（1MiB..16MiB，HLE 共享堆 arena，64B 对齐清零，free 后复用）→ `rm.guest_write_bytes` 写代码/数据 → `rm.guest_exec(addr [, a0..a7])` 执行 ARM 代码（解释/JIT，`bx lr` 返回；`BL` 到重编译函数/HLE 走 `rt_dispatch`）→ `rm.guest_free(addr)`；`guest_call/exec` 会拷贝当前 Cpu、SP 下移 32KiB（若已映射）。示例字节：`mov r0,#42; bx lr` = `2A 00 A0 E3 1E FF 2F E1`；`ldr r0,[sp]; bx lr` = `00 00 9D E5 1E FF 2F E1`。**仅游戏线程钩子/事件/动作内调用**；guest_alloc/free 可在初始化/任意线程调用。限制：HLE 堆与端口/Forge 共享 64MiB（free 复用，耗尽报错不崩溃）；guest_exec 仅允许 `guest_alloc` 块内地址；无超时/看门狗（信任模型）；`guest_call` 仅重编译函数入口，`guest_exec` 只执行块内 ARM 代码（不能直接跳游戏代码地址，需 `guest_call` 或 `BL`）。

### 6. 指令级钩子（Phase 2，进阶）

```lua
local h, e = rm.hook_insn(addr, rm.BEFORE, 0, function(call)          -- addr 在函数内任意 PC
    local v = rm.call_arg(call, 3)
    rm.call_set_arg(call, 3, v + 1)
    -- rm.insn_skip(call, new_pc)  -- BEFORE: 跳过该指令；AFTER: 覆盖下一 PC
end)
rm.insn_remove(h)
```
- 含该 PC 的函数自动切解释执行（RM 自有 forced-interpret，**不占** Forge/端口共享 `interp_fns`/`hooks` 槽；`interp.c` ranges 动态）；只有含钩子的函数绕过 JIT，其他函数继续 JIT；钩子全移除后恢复。
- 同一 PC 多处理器按 priority（大优先）/注册顺序全部执行；BEFORE 在指令前、AFTER 在指令执行后；处理器通过 call id 读写 r0..r3（写回 CPU）；`rm.insn_skip(call, new_pc)` 跳过/改 PC（BEFORE 不执行当前指令；AFTER 覆盖分支/顺序下一 PC）。
- 限制：不支持块内按 PC 截断（整个函数走解释器，性能上按函数粒度）；与 Forge 函数内钩同 PC 语义组合不在托管保证内；优先用入口/命名点；全函数解释的性能参考 `MHGU_INTERP_STATS=1`。
- native：`api->insn_add(api, addr, phase, priority, fn, user, &h)`、`insn_remove`、`insn_skip(api, call, new_pc)`；WASM：`rm_insn_add(addr, phase, priority, fn_export)`、`rm_insn_remove`、`rm_insn_skip(call, new_pc)`。

### 7. 自定义 UI 面板

```lua
local enabled, rate, name, choice = true, 1.5, 'Hunter', 0
local p, e = rm.ui_panel('My Mod', function()
    rm.ui_text('Hello!')
    enabled = rm.ui_checkbox('Enable feature', enabled)
    rate = rm.ui_slider('Rate', rate, 0, 10, 0.5)
    name = rm.ui_input('Name', name, 32)
    choice = rm.ui_select('Mode', 'Low|High|Custom', choice)
    rm.ui_text('rate=' .. string.format('%.1f', rate) .. ' name=' .. name .. ' mode=' .. choice)
    if rm.ui_button('Notify') then rm.notify('My Mod', 'clicked') end
    local row = rm.ui_table('Stats', {'Name', 'Value'}, {{'Hits', '12'}, {'Kills', '3'}})
    if row >= 0 then rm.ui_text('selected row ' .. row) end
    if rm.ui_tree('Advanced') then
        rm.ui_text('inside a tree node')
        rm.ui_tree_end()   -- must be called when ui_tree returned true
    end
end)
if not p then error(e) end
```
- 面板在 overlay 的 ImGui 帧内、游戏线程回调；`rm.ui_remove(handle)` 或点窗口 X 关闭；面板存在时自动捕获 overlay 输入（不打开 Forge 窗口），全部关闭后恢复；位置/大小由 overlay 的 ImGui ini 持久化（`FirstUseEver`，可拖动/缩放）。
- 控件：`ui_text(s)`、`ui_button(label)->bool`、`ui_checkbox(label,value)->bool`、`ui_slider(label,value,min,max,step)->number`、`ui_input(label,value,maxlen)->string`、`ui_select(label,options,index)->number`（`options` 用 `|` 分隔）、**`ui_table(label, headers, rows)->clicked_row`**（`headers` 字符串数组，`rows` 二维字符串数组；可滚动/可调列宽，点击行返回 0-based 行号，未点击 -1；最多 8 列/32 行）、**`ui_tree(label)->bool` / `ui_tree_end()`**（ImGui 树节点；返回 true 时内部可用任意控件，结束时必须 `ui_tree_end()`）。
  - native：`ui_table(api,label,"H1|H2\nC1|C2")`、`ui_tree(api,label)`、`ui_tree_end(api)`；WASM：`rm_ui_table(label,l, data,d)`（数据格式同上 `H1|H2\nC1|C2`）、`rm_ui_tree(label,l)`、`rm_ui_tree_end()`；`ui_input` 直接改缓冲区/guest 缓冲。
- 限制：无表格/树/多窗口/自定义绘制；不新增 F1 顶层 tab（设计决策：用 overlay 面板承载，保持 F1 控制器/几何/8 语言稳定）；每面板位置/大小走 ImGui ini，不做业务状态持久化（业务状态请用 `setting_*`/`config_get_*` 或自己的文件）。
- 示例：[`examples/ui-panel`](../sdk/runtime-mod/examples/ui-panel)。

### 7.4.1 自定义 UI 字体（run187）

宿主已内置 `JetBrainsMapleMono-Regular.ttf`（主字体）+ `mhguxx-relink-cjk.otf`（韩文/回退）+ `NotoEmoji-Regular.ttf`（单色 emoji；不回退系统字体也能显示中文/日文/韩文/俄文与常见 emoji）。模组可让自绘 `rm.ui_*` 面板/整页/HUD 使用自己的字体：
```lua
local h = rm.ui_font('@jetbrains', 20)         -- 内置字体：@jetbrains / @cjk / @emoji
local my = rm.ui_font('assets/fonts/my.ttf', 18) -- 或模组目录相对路径（≤64 MiB）
local mem = rm.ui_font_raw(rm.asset_read('assets/fonts/my.ttf'), 16)
rm.ui_font_use(h)  -- 该模组后续 rm.ui_* / HUD 用此字体；rm.ui_font_use(0) 恢复宿主默认
```
- 在 `rmod_init`/顶层或 `host.frame` 回调加载；不要在面板/HUD 的 draw 回调里加载（ImGui 正在建帧）。句柄 1..16 归属本模组，进程内常驻。
- 回退链：自定义字体 → 内置 CJK 字体 → 内置单色 emoji → ImGui 默认拉丁字体；颜色 emoji 不支持，ZWJ 序列不整形。
- native 可选导出 `rm_native_ui_font_v1`（`RmNativeUiFontV1`）；WASM `rm_ui_font*`/`rm_ui_font_use`；完整 API/边界见 [`RUNTIME-MODS-API.md`](RUNTIME-MODS-API.md) §3.6.1 与示例 [`examples/ui-font`](../sdk/runtime-mod/examples/ui-font)。

### 7.4.3 代理模型/资源 API（`rm.proxy_*`，run192，帕利科副本已可见）

```lua
local h = assert(rm.proxy_create(resource_path))   -- 可带 {type=0x23251c8, deps={{type=0x2324df0, name=path}}}
-- 在 game.actor.draw / game.model.draw_model 的 AROUND 回调（ctx = rm.call_arg(call, 1)，游戏线程）：
if rm.proxy_ready(h) then                          -- true / false(加载中) / nil,err
  local obj = rm.proxy_model(h)
  model.apply_skeleton(obj, skel)                  -- root/kind/joint 世界矩阵（model.lua）
  model.set_masks(obj, m0, m1, m2)
  rm.proxy_draw(h, ctx, {m0, m1, m2})              -- 可省略 masks
end
rm.proxy_destroy(h)                                -- 模型销毁 + 资源释放 + guest 存储
```
WASM 用 `rm_proxy_*`（deps blob：`<u32 LE type><u8 len><name>`）；native 用可选导出 `rm_native_proxy_v1`（48B；`runtime/mod_native_proxy.h`）。
`ready/draw/destroy` 只能在游戏线程（hook/`host.frame`）；每 mod ≤8 句柄、≤4 依赖。**当前状态（run192）**：资源加载/模型初始化/骨架写入/绘制/销毁已在真实游戏跑通；帕利科代理（`otomo\mod\ot147\o_body147`，14 joints，基类 vtable，
普通 joint 骨架 +1.5 x，在真实 Palico 的 draw_model ctx 中）**已可见**（截图两个帕利科，900 次绘制无错误）。注意模型/矩阵 helper：
- `float_from_u32(addr)` 是按 guest 地址读 float（旧接口）；对 `root_words/joint_words/skeleton` 表里的矩阵词要用 `model.float_from_bits(bits)`；平移用 `model.shift_words(words,dx,dy,dz)`。
- 猎人部件/玩家 body 用 `model.skeleton/apply_skeleton`（kind map +0x498）；帕利科/NPC/extra 等没有 kind map，用 `model.plain_skeleton/apply_plain_skeleton`（普通 joint 数组 +0x494）。
- 代理世界位置来自 joint 平移行（+0x30，第 13..15 词）；root 常为单位阵；用真实模型/actor 的 draw_model ctx 绘制。
玩家 body 代理绘制调用成功（900 次）但截图中未单独确认；真实多玩家、Windows/Android 未验。详见 API M5-7 与 `evidence/p2/run192-proxy.txt`。

### 7.4.2 Shader/Render 接口、模型/骨架辅助（run190）

参考 Anime Toon 10.x（NVN 路由/着色器）与 MHGURecomp-Multiplayer-Visual-Sync（draw_model/pose/actor/骨架）补齐：
```c
// native mod: rm_native_render_v1 is a GETTER -> resolve and call it
const RmNativeRenderV1 *(*get)(void) = (void*)rm_native_lookup(api, "rm_native_render_v1");
const RmNativeRenderV1 *rr = get ? get() : NULL;
if (!rr || rr->abi != 1 || rr->size < sizeof *rr) return 1;
// 1) GLSL shader transform (register in rmod_init, before shaders compile)
rr->shader_transform_add(api, my_ctx, my_glsl_callback);   // edits source[0..len] in place; 0=unchanged / new len
// 2) NVN route wrapper (works even before nvnDeviceGetProcAddress resolves the route)
RmNvnWrapperFn orig;
rr->route_hook(api, "nvnCommandBufferDrawElementsBaseVertex", my_wrap, &orig);
//   my_wrap(void *cpu): decode with rr->nvn_args(cpu,"iiiili",x,f), then orig(cpu);
```
- 详见 `docs/RUNTIME-MODS-API.md` M5-5 / §9 与 `RUNTIME-MODS-NATIVE-ABI-POLICY.md`；仅 native；GLSL 须保持原 shader 绑定/varying 接口；route 仅 `nvn*`，LIFO 卸载/自动恢复。
- 视觉同步参考的命名点：`game.model.draw_model`、`game.model.pose_a`、`game.model.pose_b`、`game.actor.draw`、`game.item.effect`、`game.model.start_clip`（`rm.hook`/`rm.event`）。
- `lib/model.lua` 新辅助：`model.skeleton(m)` / `model.apply_skeleton(m, sk)`、`kind_words/set_kind_words/set_joint_words/root_words/set_root_words`（kind map +0x498、record +0x10、root +0xb0）、
  `model.local_slot()/actor_for_slot()/actor_for_local()/actor_parts(actor, with_context)`（town/quest 有效；存档选择/预览为 0）。
- 实机 run190：VS/FS 变换、BaseVertex wrapper 50 万+转发、`probe TOWN ... parts=9 kinds=19 root_words=16 apply=19`；证据 `evidence/p2/run190-render-shader.*`。
- 当前边界（2026-12-30 校对）：代理模型/资源创建（`rm.proxy_*`，run192）、LDN 收发/广播（含本机 LDN 状态/端口诊断，PR #71–#75）、道具效果重放（`rm.call_point`，run193）已落地并有离线/实机证据；仍未实现的是自定义 GLSL 新几何 pipeline（仅改写既有 shader / 固定 scene shader）与自定义网格、LDN 双实例多人实机、Windows/Android/OHOS 对应实机验收；逐项见 `P2-HELP-WANTED.md`。

### 7.4.4 道具效果调用/重放（`rm.call_point`，run193）

```lua
local pending
rm.hook('game.item.effect', rm.AROUND, 50, function(call)
    local a,b,c,d = rm.call_arg(call,0), rm.call_arg(call,1), rm.call_arg(call,2), rm.call_arg(call,3)
    rm.call_next(call); local res = rm.call_result(call)     -- 本地/正常路径
    pending = {a,b,c,d}                                      -- 远端路径可改为“保存并不调 call_next”
end)
rm.event('host.frame', function()
    if pending then
        local a,b,c,d = table.unpack(pending); pending = nil
        local r, e = rm.call_point('game.item.effect', {a,b,c,d})              -- 默认 original=true：绕过自身 hook 重放
        -- rm.call_point('game.item.effect', {a,b,c,d}, {original=false})      -- 走正常 hook 链（会重入上面的 AROUND）
    end
end)
```
- `rm.call_point(name, args[, {original}])` → r0 或 nil,err；参数 0..8 个 u32；只能在游戏线程 hook/`host.frame` 调用；默认绕过该入口全部 hook（RM/Forge/端口），
  适合重放捕获的参数而不重入自己；`original=false` 走正常 hook 链。WASM：`rm_call_point`；native：可选导出 `rm_native_call_v1`（24B、导出 50）：`call_point`/`call_addr`。
- 实机 run193（quest 101，`wheel` 选道具 + `act ItemUse`）：`game.item.effect` 捕获 actor/b/c/d；inline 与 `host.frame` 延迟 replay（original=true）均不重入（events_after=1）；
  `original=false` → events_after=3、`in_replay=true`。详见 API M5-8 与 `evidence/p2/run193-itemfx-replay.*`。
- 限制：浮点/双精度参数未支持（道具效果是 4×u32 已实测）；真实双玩家同步未测。

### 7.4.5 Lua/WASM 静态 shader 改写（`rm.shader_*`，run194）

```lua
-- 1) 先知道 shader code 地址：启动时设 MHGU_SAVE_GLSL=1，看 <cwd>/build/glsl/<code>_fs.glsl（文件名前缀即 code 地址）
-- 2) rmod_init 中（shader 首次编译前）注册：
local h1 = rm.shader_patch(1, 0x7af34100, 'c0[3] = as_f(r3);',
    'c0[3] = as_f(r3); c0.rgb = c0.rgb * vec3(1.0, 0.25, 0.25);')   -- FS 子串替换（默认第一处；{all=true} 全部）
local h2 = rm.shader_override(1, 0x7af72800, full_glsl_source)       -- 整个 shader 替换（保持原绑定/varying 接口）
-- rm.shader_clear(h1) -- 之后新编译的 shader 不再应用（已编译的不回改）
```
- stage：0=VS、1=FS、5=CS；`code=0` 表示该 stage 全部 shader（override 慎用）。
- 与 native `rm_native_render_v1` 回调并存：脚本 action 先应用，再调用 native GLSL 回调；之后照旧 HDR/FSR/`MHGU_GLSL_OVERRIDE`。
- WASM：`rm_shader_override` / `rm_shader_patch` / `rm_shader_clear`；native 仍用回调（可写任意 GLSL 逻辑）。
- 约束：不可增删 shader 绑定/varying；整体 override 需从 dump 的 GLSL 出发再改；`clear` 不回改已编译 program；route hook 仍仅 native。
- 实机 run194：patch+override 命中并成功编译运行（日志 `[shader] mod script override/patch ...`），clear 成功；所选 shader 在镜头中无明显可见变化，**可见着色差异未验证**。详见 API M5-9 / `evidence/p2/run194-shader-script.*`。

### 7.4.6 4:3 画面 / 启动画面比例（`startup_aspect`，run198）

```ini
[mod]
id = my-mod
name = My Picture Shape
version = 1.0.0
kind = lua
api = 1
game = 1.4.0
lua = main.lua
startup_aspect = 4:3
```
- **4:3 只是其中一种**；宿主支持 1:1..10 的任意窗口/屏幕比例。普通使用优先 `AspectRatio = Auto`（跟随窗口/屏幕比例）或 F1 → Display → Aspect ratio 预设（Auto / 4:3 / 16:10 / 16:9 / 21:9 / Custom）；5:4、3:2、32:9 等奇怪比例用 Auto 或 Custom（1.25/1.50/3.55 等）。
- 模组需要在启动时强制某个比例时，在 `mod.ini` 写 `startup_aspect = 4:3`（或任意 N:M/N/M/数值）：宿主在配置/窗口/渲染器/FSR/HDR 初始化前读取所有已启用 mod；无需 Lua/native 调用，全平台同一路径；后加载者生效，`MHGU_ASPECT` 环境变量优先。
- 窗口/屏幕比例与图片不一致时按图片比例居中留黑边；更窄于 16:9 时 3D 相机保持 16:9 宽度并多看到上下，HUD 按 16:9 压扁/贴边（1:1 也可用）；更宽时向两侧扩展。
- 启用/禁用后重启；manifest 字段由宿主直接读取。未验证（真机 Android/OHOS/Windows、触控布局、装备/过场）见 `evidence/p2/run198-aspect43-mod.txt`。

### 7.4.7 虚拟按键（通用指针轨迹，`rm.touch_button_*`，run201；0.28 初版已撤回）

```lua
-- 隐身触控区 + 自绘轮盘：visible=false 宿主不画默认圆钮，hit=true 保留命中/捕获；轨迹交给模组
local h = assert(rm.touch_button_add{ id='wheel', label='wheel', x=0.5, y=0.5, size=0.8, visible=false, hit=true, buttons='' })
local open, sector = false, 'none'
local panel = rm.ui_panel('Wheel', function()
    if not open then return end
    rm.ui_rect(160, 30, 80, 46, sector == 'up' and 0xFF80C040 or 0xFF404040)
    rm.ui_text_at(150, 200, 'WHEEL sector=' .. sector, 0xFFFFFFFF)
end, { hud=true, x=420, y=140, w=420, h=400 })
rm.event('host.frame', function()
    local s = rm.touch_button_state(h)
    if s.pressed then open = true end
    if s.down then
        local a, d = math.deg(math.atan2(-s.dy, s.dx)), math.sqrt(s.dx*s.dx + s.dy*s.dy)
        sector = d < 0.06 and 'none' or (a >= 45 and a < 135 and 'up' or a >= -135 and a < -45 and 'down' or (a >= 135 or a < -135) and 'left' or 'right')
    end
    if s.released then rm.log('info', 'wheel commit ' .. sector); open = false end
end)
```
- `state` → `{down, pressed, released, canceled, visible, hit, inside, pointers, x, y, start_x, start_y, dx, dy}`；沿读取后清零；`x,y` 窗口比例；`dx=(x-start_x)*aspect`、`dy=y-start_y`（高度单位）。
- `spec`：`x,y,size,opacity,label,buttons,id` + **`visible`**（宿主画不画默认圆钮，默认 true）+ **`hit`**（是否可命中/捕获，默认 true）。`visible=false,hit=true` 隐身触控区；`visible=true,hit=false` 仅展示。
- 捕获后移动被按钮消费（不转给游戏/镜头），松开任意处释放；菜单/输入/聊天/编辑/FocusLost 给 `canceled`；多指/主指针/指针计数；`buttons` 可选喂游戏键（`A/X/Y/ZL/...`，经 scripted 输入进动作层/`rm.input_*`）。
- `rm.touch_button_set(h,{...})` 部分更新（含 `visible/hit`）；`rm.touch_button_remove(h)`；WASM `rm_touch_button_*`（`state` flags 位 + `state2` 取坐标/指针数）；native `rm_native_touch_button_v2`（40B/56B/40B；导出 51）。实机 run201 轮盘见 `evidence/p2/run201-*`；Android/OHOS 真机多指未验证。

### 7.4.8 原始触摸/指针流（`rm.touch_points` / `rm.touch_events`，run201）

```lua
rm.event('host.frame', function()
    local pts = rm.touch_points()          -- 当前按住指针：{id, source='touch'|'mouse', x,y,start_x,start_y,dx,dy}
    local evs = rm.touch_events(32)        -- 自上次读取起的队列（最多 64；phase='down'|'move'|'up'|'cancel'）；未读保留
    for _, e in ipairs(evs) do
        if e.phase == 'down' then rm.log('info', 'finger '..e.id..' down at '..e.x..','..e.y) end
    end
end)
```
- 不需要注册任何按钮，模组可在屏幕任意位置实现轮盘/滑块/摇杆/滑动；Android/OHOS 真实手指（source=touch）+ 桌面左键（source=mouse）；窗口比例坐标，`dx=(x-start_x)*aspect`、`dy=y-start_y`。
- 与虚拟按键独立：按钮捕获的指针仍会出现在原始流；`rm.input_touch` 仍是旧鼠标模拟触控查询。菜单/输入/聊天/布局编辑/FocusLost 清空并暂停投递。
- WASM `rm_touch_points/events`（每行 8/9 doubles）；native `rm_native_touch_stream_v1`（24B；point 32B/event 36B；导出 52）。实机 run201 `raw_points=1 raw_events=1`；真机触屏未验证。

### 7.5 新增模组武器 / 内容 API（P4 起步）

`lib/content.lua`（见 `sdk/runtime-mod/lib/content.lua`，复制到 mod 的 `lib/` 后用 `assert(load(rm.asset_read('lib/content.lua')))()` 加载）：
```lua
local content = assert(load(rm.asset_read('lib/content.lua')))()
local reg = assert(content.register_weapon{ id = 0x7f01, base_id = 1, name = 'Relink Blade', size = 0x200 })
-- 可选：patches = {{offset=0x10,u32=0x...}, {offset=0x20,bytes='XY'}}；kind = 7..21 限定职业（默认任意猎人武器职业）
local h = rm.hook('game.update', rm.AROUND, 0, function(call) -- 在游戏线程应用装备（读档后）
  rm.call_next(call)
  local p = content.local_player()
  if p and p.id ~= 0x7f01 then content.weapon_equip(reg) end
end)
```
- `game.equip.lookup(kind, id)` 钩子：BEFORE 把 `0x7f01` 重写为 `base_id`，AFTER 将基础武器数据克隆到 `guest_alloc`（`size` 字节）+ 应用 `patches` 后返回；按职业缓存。
- `weapon_equip(reg)`：用**托管 2 字节补丁**把本地猎人武器 piece `+6` 改为 `0x7f01`（`weapon_unequip` 或 mod 卸载/禁用时自动恢复原 id）；`local_player()` 返回 `kind/id/look/class/style/record`，标题界面/未读档时返回 nil+原因。
- 现状（2026-12-25）：自定义名称/数值表/等级/已有模型替换/可见图标（详情、大预览、右侧列表、队伍、通用 0x76ea38 行、公会卡）均已实现并实机；真实 save 副本读档→装备→进任务已跑通（run107/108）。原生交易/风格/狩技需用 Relink 内置注册接口（API §5.3.8），不生成独立模型资源/自定义网格；存档会记录 `0x7f01`，禁用 mod 后原版视作未知武器——备份存档（等同 Forge mod 行为）；`lookup` 只能游戏线程 hook/事件调用。详见 `RUNTIME-MODS-API.md` 武器/图标章节。
- 示例：[`examples/mod-weapon`](../sdk/runtime-mod/examples/mod-weapon)（Relink Blade：图标/状态/进度条/Equip·Unequip/How it works 树）；真实游戏截图 `.work/phase0/runtime-mods-mod-weapon.png`（标题界面等待猎人；读档/进任务验证需 save，外部）。

### 7.6 联机/网络（P4.3 起步）

```lua
-- Lua 宿主 socket（POSIX；仅 TCP/UDP IPv4；超时毫秒，0=非阻塞）
local ls, port = rm.net_tcp_listen(0)                 -- 0 = 临时端口；port 为实际绑定端口
local c = rm.net_tcp_connect('127.0.0.1', port, 1000)
local s, why = rm.net_accept(ls, 1000)                -- s 或 nil,"timeout"
rm.net_send(c, 'hello')
local data = rm.net_recv(s, 16, 1000)                 -- data 或 nil,"timeout" / nil,"closed"
local u, uport = rm.net_udp_open(0)
rm.net_sendto(u, '127.0.0.1', uport, 'ping')
local d, host, rport = rm.net_recvfrom(u, 16, 1000)   -- d, host, port 或 nil, reason
rm.net_close(ls); rm.net_close(c); rm.net_close(s); rm.net_close(u)
local ip = rm.net_resolve('localhost')
```

**LDN/vsock 虚拟局域网广播（run191，跨玩家/跨实例；与游戏 `nn::socket` 同一网络，不等同 `rm.net_*` 的宿主 OS socket）**：
```lua
local h = assert(rm.net_ldn_open(47350))          -- 绑定端口（可选第二返回=实际端口）
local n = rm.net_ldn_send(h, packet)              -- 广播到绑定端口（255.255.255.255）
-- 或 rm.net_ldn_sendto(h, '169.254.1.2', 47350, packet)
local data, from_ip, from_port = rm.net_ldn_recv(h, 8000)  -- 非阻塞；无包返回 nil
rm.net_ldn_close(h)
```
WASM 用 `rm_net_ldn_*`；native 用可选导出 `rm_native_net_ldn_v1`（`runtime/mod_native_net.h`）。离线/无大厅时 `send` 返回长度但 `ldn_send` 丢弃、`recv` 无包；
广播会回送本机（按 mod_id/slot 自过滤）；payload ≤65504；每 mod ≤16 句柄，卸载自动关。详见 API M5-6；初始验证见 `evidence/p2/run191-ldn-net.txt`
（**双实例/真实联机广播交付尚未实测**）。
- 限制：Linux/Android POSIX；Windows 构建当前返回不支持（native 可直接用宿主 socket）；WASM 网络 imports 未接；仅 IPv4；最多 64 socket；单次收发 ≤1MiB；不做版本/协议兼容（Forge `forge_socket_*` 的 guest HLE 语义不桥接，协议由作者自定）；在游戏线程调用时用短超时/非阻塞避免卡帧。
- 示例：无头 `net-test`（`tests/test_runtime_mod.c`）覆盖 TCP/UDP 回环、超时、解析。

### 7.7 输入/鼠标（P4.3 起步）

```lua
-- 每帧由宿主快照；在钩子/事件/动作/UI 回调里查询（键名同 [Keybinds]，手柄名带 "Pad " 前缀）
if rm.input_pressed('Space') then rm.log('info', 'space pressed') end
if rm.input_down('Pad A') then rm.notify('Input', 'holding A') end
local m = rm.input_mouse()           -- { x, y, buttons, inside, dx, dy }；窗口像素；buttons: 1 左/2 中/4 右/8,16 侧键
if m.inside and (m.buttons & 1) ~= 0 then rm.notify('Mouse', string.format('%.0f,%.0f', m.x, m.y)) end
local key = rm.input_key_pressed()   -- 本帧首个按键/鼠标/滚轮（如 "Space"、"Pad A"），无则 nil（做自定义键位菜单用）
rm.input_mouse_free(true)            -- 鼠标交给 mod 当指针（不被游戏捕获、点击不给游戏）；用完设 false
```
- 键名：`Space`、`W`、`Mouse Left`、`Wheel Up` 等（`config_key_name` 约定）；手柄：`Pad A/B/X/Y/L/R/ZL/ZR/LStick/RStick/Plus/Minus/Up/Down/Left/Right`；也可传原始 code（`rm.input_down(44)`）。`input_pressed/released` 由逐帧快照与前一帧比较得出。
- **摇杆/触摸（P4，本轮）**：`rm.input_sticks()` → `{lx,ly,rx,ry}`（-1..1，左/右摇杆，含死区/映射后的宿主轴）；`rm.input_touch()` → `x,y`（1280×720 屏幕像素）或 nil；native v12 `input_sticks/input_touch`；WASM `rm_input_sticks/rm_input_touch`；在钩子/事件/动作/UI 回调中读取（每帧快照）。
- **键位行（Forge `forge_input_*Keybind` 对等）**：
```lua
local rows = rm.keybind_rows()            -- {"MoveUp",...,"B",...,"ItemRight"}（23 行，同 [Keybinds]）
local mine = rm.keybind_get('B')          -- 玩家自己的键（如 "Space"、"Q, Mouse 4"）
local ok = rm.keybind_set('B', 'G')       -- mod 临时把 B 改成 G（不写 ini；"Q, Mouse 4" 两键；"None" 清空）
local over = rm.keybind_mod('B')          -- "G"（无覆盖则 nil）
rm.keybind_set('B', nil)                  -- 归还玩家的键
```
  - 拒绝：无效键名、空串、聊天/暂停/Forge 菜单键保留键；未知行返回 nil,err。不持久化（mod 卸载/重启恢复玩家设置）。
- 限制：Lua 先接（native/WASM 后续；native 可自行用 SDL/平台输入）；鼠标坐标是窗口像素（非 1280×720 屏幕坐标）；无摇杆/触摸轴；**不能新增键位行**（仅覆盖既有 23 行；Forge 同样不能新增 F1 键位行）；`input_key_pressed` 每帧只保留首个按键（与 Forge `forge_input_getKeyPressed` 同语义）。

### 7.8 游戏资源/FS（P4.3 起步）

```lua
-- 读游戏 RomFS（含 mods/<id>/romfs/ 覆盖层；Forge forge_fs_* 的 app:/ 只读对等）
local bytes = rm.romfs_read('app:/nativeNX/serial.srt')      -- 或 'nativeNX/serial.srt'；可选第二参 max 字节（默认 8MiB，上限 64MiB）
if rm.romfs_exists('app:/nativeNX/serial.srt') then ... end
```
- 只能在 **RomFS 打开后**调用（真实游戏里 `runtime_mods_init` 早于 `romfs_open`：把读取放在首个 `game.update`/`host.frame`/事件/动作/UI 回调）；`rm.asset_read` 读 mod 目录在任何时候可用。
- 只读；路径禁 `..`/反斜杠/其它冒号；含 `mods/<id>/romfs/` 覆盖后的文件；`romfs_list/asset_list/data_list` 枚举已支持分页（max≤4096）；存档读写见 §7.8/`save_*`（直接文件语义，不经过游戏 savedata 挂载/事务锁）；WASM 同名 `rm_romfs_exists/size/read`；native ABI v8 `romfs_read/romfs_exists`。
- 真实验证：`romfs-probe` 读 `app:/nativeNX/serial.srt` → `len=22 head=5f434150`（无覆盖时）。
- **资源覆盖（P4，本轮）**：把要替换的游戏文件放进 mod 的 `romfs/<原相对路径>`（如 `romfs/nativeNX/serial.srt`）；已启用的 mod 的 `romfs/` 会追加到 RomFS 覆盖层（在 `mods/` 之后，同路径后者覆盖前者）。真实游戏验证：覆盖后 `rm.romfs_read('app:/nativeNX/serial.srt')` 返回 mod 的内容。
- **目录枚举（P4，Lua）**：`rm.romfs_list([dir [, offset [, max]]])`（rpath 列表，前缀过滤）、`rm.asset_list([dir [, offset [, max]]])`（递归 mod 目录，相对 mod 路径）、`rm.data_list([dir [, offset [, max]]])`（递归 `data/`，相对 data 路径）；默认 max=256、上限 4096，可分页；均排序。
- native ABI v11 `romfs_list_count/at`、`asset_list_count/at`、`data_list_count/at`；WASM `rm_romfs_list_count/at`、`rm_asset_list_count/at`、`rm_data_list_count/at`；每表上限 256（更多结果需分批）。
- **存档读写（P4.3 起步）**：`rm.save_read('save_0/system' [,max])` / `rm.save_exists(...)` / **`rm.save_write(path, data)`** / **`rm.save_delete(path)`**（`g_save_dir` 下；禁 `..`；读 8MiB 默认/64MiB 上限，写 ≤16MiB 原子临时文件+rename）。**`save_write` 直接写存档文件，不经过游戏存档事务/校验（等同 Forge 插件直接写 savedata）；请备份存档、风险自担**；另提供 `rm.save_tx_begin/write/commit/discard/status/recover` 宿主侧 staged/回滚事务（不经过游戏 nn::fs 挂载计数/提交锁），`forge_fs_mountSaveData` 的挂载语义未做。
- **存档事务（P4，Lua）**：
```lua
rm.save_tx_begin()                         -- 挂载事务（先自动 recover 上次中断的提交）
rm.save_tx_write('save_0/custom.bin', data) -- 暂存：提交前不改存档
rm.save_tx_delete('save_0/old.bin')
local n = rm.save_tx_status()              -- 待提交变更数；未挂载 -1
rm.save_tx_commit()                        -- 备份+清单+应用；失败整体回滚（或 rm.save_tx_discard() 丢弃）
rm.save_tx_recover()                       -- 从 manifest/bak 恢复中断的提交（新建文件无 bak 则删除半成品）
```
  - 语义：宿主 `g_save_dir` 上的 Forge `mountSaveData/openFile/commit` 安全近似（**不经过游戏 nn::fs 挂载/锁/自动 backups**）；请在游戏不保存时使用并保留备份；原子写+失败回滚+崩溃恢复，不是多版本备份。native/WASM 未暴露。
- **模组私有数据（P4.3 起步）**：`rm.data_read(name [,max])` / `rm.data_write(name, data)` / `rm.data_delete(name)` / `rm.data_exists(name)` → `runtime_mods/<id>/data/`（自动建嵌套目录、原子写、≤8MiB、禁 `..`）；跨重启保留，适合内容 mod 保存自定义状态；与游戏存档分离。

#### native 模组在 Android 上（P4）

同一个原生模组可以共用一个目录、一个 ID 和一份 `mod.ini`。在 `[mod]` 中保留原有的 id、version、game、api 等字段，按宿主进程的系统和架构指定入口。例如将两个库与清单并排放置：

```ini
kind = native
native_windows_x86_64 = example.dll
native_android_aarch64 = libexample.so
```

键名为 `native_<os>_<arch>`，系统可写 `windows`、`android`、`linux`、`macos`，架构可写 `x86_64` 或 `aarch64`。仅在宿主支持原生模组时生效。精确匹配优先，与字段顺序无关。没有匹配项时才使用可选的 `native = ...`。两者均缺失，或选中的文件无效、缺失或加载失败时，该模组加载失败。运行时只检查选中的入口，SDK 检查所有声明的库。旧宿主只识别 `native`。每个入口只写同目录文件名，最多 127 个 UTF-8 字节。启用方式不变。

Android 构建已启用 B 层（`native`）：把按设备 ABI（`arm64-v8a`/`x86_64`）编译的 `.so` 放进 `runtime_mods/<id>/` 并在 `mod.ini` 写 `kind = native`、`native = <lib>.so`；宿主将启用的入口库复制到应用内部存储中的独立临时文件，写入前设为只读，关闭写入句柄后调用 `dlopen`，随后移除临时文件。原始模组目录和资源路径不变。交叉编译示例：

```sh
NDK=/opt/android-ndk scripts/cross_rm_native.sh   # 编译 tests/native_*_mod.c（含 content_c.h）为 arm64-v8a / x86_64
```
- Android 的链接器可能拒绝直接从共享存储加载代码，即使绝对路径正确也会报 `not accessible for the namespace`。仅暂存入口库，不会复制同目录的其他依赖库。请只启用可信的原生模组。OHOS 仍禁用 native（`RM_NATIVE_DESKTOP=0`），请用 Lua/WASM。Android 的资源/UI/输入与桌面共用同一实现，实机效果由项目方验证。

### 7.9a 共享状态（P5 M3，opt-in）

```lua
rm.shared_set('forge.snapshot.v1', '{"schema_version":1,"seq":12,"gauge":42}')  -- 生产/测试用
local snap, err = rm.shared_get('forge.snapshot.v1')                             -- 缺失/非法 -> nil, err
if snap then -- 校验 schema_version/seq/tick/quest_instance_id/end_reason 后使用（见 docs/RUNTIME-MODS-API.md）
end
rm.shared_keys()        -- 排序后的 key 列表
rm.shared_exists('forge.snapshot.v1')
rm.shared_delete('forge.snapshot.v1')
```
- 存储 `runtime_mods/shared/<key>`（key 1..64 `[A-Za-z0-9_.-]`，值 ≤64KiB，原子替换，跨重启保留）。默认 Forge 与 RM 独立不桥接；此 KV 是自愿启用的宿主中介共享；**Forge 写、RM 只读**的版本化快照 schema/失效规则见 `docs/RUNTIME-MODS-API.md`。
- 消费助手：`local snap = assert(load(rm.asset_read('lib/forge_snapshot.lua')))()`；`local s = snap.read(rm)`（读 `forge.snapshot.v1` k=v 快照）；`snap.is_current(s, {quest_instance_id=..., seq=last_seq, tick=now_tick})` 自动拒绝 `end_reason!=0`/换任务/旧 seq/旧 tick；`snap-test` 覆盖。native ABI v16 `shared_set/get/delete/exists`、WASM `rm_shared_set/get/delete/exists` 已提供（`keys` 仅 Lua）；Forge 侧写入适配器后续。
- 测试：`shared-test` → **472 checks** 双后端。

### 7.9aa 原生武器名称覆盖（P5 M4-2，实机验证）

- 真实武器条目是 C++ 对象：`lookup(kind,id)` 返回的指针首字是 **vtable**，`+4` 是 id，`+8..` 是数值字段；**不是** slot/对象双层结构。`content.register_weapon` 的 `layout="auto"` 现在会在 `base+4 == base_id` 时判定为 direct（否则仍按首字指针猜 slot）；真实武器请显式 `base_id=<该武器 id>` 或 `layout="direct"`。
- 原生名称由 vtable **+0xbc** 方法返回（`ftable` 实测：`r0=entry` → C 字符串；`+0xc0` 是描述文本）；`content.register_weapon{name=...}` 会对克隆对象安装 AFTER 钩子，把该方法的返回值替换为 mod 提供的 UTF-8 字符串（guest_alloc 分配，随 mod 生命周期）。
- 实机验证（`scripts/real/mods/name-test`，任务 101 → 菜单 `PLUS` → `RIGHT` → `DOWN` → `A` 打开装备详情）：显示为 **“Relink Blade 测试”**（原“真名·麦里特塞盖尔”），攻击/会心/孔位/防御/LV 保持基础武器数值（`.work/p5-real/run20/equip.png`）。
- 示例：`content.register_weapon{ id=0x7f01, base_id=0x67, name='Relink Blade 测试', layout='direct' }`；无头测试 `content-name-test` 验证 direct 判定 + 名称钩子。

#### 7.9aaa 武器数值表与自定义 stats（M4-1，实机验证）

- GU 武器数据分 **base 行**（`rWeaponXXBaseData`，40B）和 **level 行**（`rWeaponXXLevelData`，LS 20B）：管理器（`content.manager()`）
  槽 20+s / 34+s（s = class 紧凑槽，LS class7→s6→槽26/40）；`entry = baseRows + id*40`；`entry+0x26` 是 level 起始行号，
  `entry+0x0d` 是最大等级索引。level 行是带 vtable（LS `0x01939d54`）的对象，字段：`+0x0c` 攻击、`+0x0e` 防御、`+0x0f` 会心、
  `+0x10` 属性值、`+0x12` 孔位、`+0x0a/+0x0b` 斩味类型/等级。详见 [`./RUNTIME-MODS-API.md`](./RUNTIME-MODS-API.md)。
- **读**：`content.weapon_stats(kind, id, level)`（kind = piece kind 7..21；level 0-based，UI=level+1）返回
  `attack/defense/affinity/slots/kire_type/kire_level/element_value/...` 与 base 字段；`content.local_weapon_stats()`。实机 0x67 LV3 →
  330/60/0/3 孔、kire 135/10、模型 171、音效 171、稀有度 9、价格 58000、排序 153。
- **写**：`content.register_weapon{ id=0x7f01, base_id=0x67, name='Relink Stats 测试', stats={attack=777, defense=88, affinity=25,
  slots=2, kire_type=135, kire_level=10} }`（也可 `levels={{...},...}`）会复制原 level 表 + 追加自定义 level 行（保留真实 vtable）
  并让克隆 base 行指向新行；实机装备详情显示 **攻击力 777 / 会心 25% / 防御 +88 / 2 孔**（`.work/p5-real/run47/stats.png`）。
  注意：LV 标签来自记录 `piece+4` 高 bits（`weapon_equip{level=...}` 可改）；自定义行 `+0` 必须保留 level 行 vtable。
- 无头测试 `content-stats-test`（fake manager/base/level 表）→ 749 checks；实机探针 `scripts/real/mods/weapon-tables`、`stats-test`。

#### 7.9aaaa 武器等级与 `weapon_equip{level=...}`

- 武器等级存在记录 piece 的 `+4 u16` 高 bits：`piece+4 = (level << 5) | kind`（`kind=7..21`）。`content.local_player()` 返回 `level`（0-based，UI 显示 `level+1`）与 `piece_raw`；`content.weapon_level(piece)`。
- 实机：`0x004e` → kind=14, level=2 = UI LV3（真名·麦里特塞盖尔，攻击 330，防御 +60，会心 0%，3 孔）；poke 高 bits 0/1/2/3 → LV1/2/3/4，攻击 310/320/330/310（防御/会心/孔位/斩味不变）。名称/描述方法 `vt+0xbc`/`vt+0xc0` 的第二参数 `r1=level`（`r1=0` 直接调用得基础名“宝镰之金属器”，LV3 得“真名·麦里特塞盖尔”）。
- `content.weapon_equip(reg, {level=<0..31>})` 通过管理 patch 设置 piece+4 高 bits（不改变 kind/id/look）；`register_weapon{name=...}` 的名称钩子对所有等级生效；`model_id=...` 决定已有武器模型。

### 7.9aab 已有武器模型替换（P5 M4-4，实机验证）

- 武器条目 `+0x08` 是 **武器模型 id**（不是攻击）：id 0x67 的 entry+0x08=171 → 游戏加载
  `weapon\w07\swo171\ken171`（主武器，joints=3）与 `weapon\w07\swo171\saya171`（刀鞘，joints=1）。
- `content.register_weapon{ ..., model_id=<0..65535> }` 会追加 patch `{offset=8, u16=model_id}`（先于 `patches`，后者可覆盖）。
  实机验证（`scripts/real/mods/model-replace`）：`id=0x7f01, base_id=0x67, model_id=170` → 装备后进入任务，
  模型 draw 日志从 `swo171/ken171` + `saya171` 变为 **`swo170/ken170` + `saya170`**，截图武器从金色大太刀变成另一把长刀
  （`.work/p5-real/run38/replace.png`）。注意：城镇阶段模型可能已加载旧模型；改 id 后**进入任务/重载装备**才切到新模型。
  同一模型替换也可用 `patches={{offset=8,u16=170}}` 或 `game.model.draw` 拦截绘制（见 §7.9ac）。
- 自定义网格/新资源尚未做（现有模型替换、独立图标 TEX 与模型 hooks 已可用）。

### 7.9ac 模型 draw 回调与骨骼矩阵（P5 M5-2/M5-3，实机验证）

- 命名点（真实游戏已实测）：
  - **`game.model.draw`** = `0xa94ff0`（`f_a94ff0(model r0, context r1)`，模型提交入口；`game.model.before_draw` / `game.model.after_draw` 是同一入口的别名，分别配 `rm.BEFORE` / `rm.AFTER` 用）；
  - **`game.model.stage_draw`** = `0x71bed0`（uKowareModel/stage 模型路径）。
- 模型对象字段（`model.lua` 已封装）：`parent +0x30`、`world +0xb0`（4×4，平移在 +0x30）、`resource +0xf0`（路径在 resource+0x08）、`joint count +0x490`、`joints +0x494`；骨骼 **joint stride 0xa0**，`joint+0x10` 是 4×4 world 矩阵（平移在 joint+0x10+0x30）。**蒙皮顶点由 joint 矩阵驱动**；只改 `model+0xb0` world 画面不动。
- 用法（`sdk/runtime-mod/examples/model-shift`）：
  ```lua
  local model = assert(load(rm.asset_read('lib/model.lua')))()
  rm.hook('game.model.before_draw', rm.BEFORE, 0, function(call)
    local m = rm.call_arg(call, 0)
    local ctx = model.context(m)                 -- {model,parent,path,joint_count,joints,world,alpha,cull}
    if ctx.joint_count > 0 then saved[m] = model.shift_joints(m, 300, 0, 0) end
  end)
  rm.hook('game.model.after_draw', rm.AFTER, 0, function(call)
    local m = rm.call_arg(call, 0); if saved[m] then model.restore_joints(saved[m]); saved[m] = nil end
  end)
  ```
  或在 `game.model.draw` 的 `AROUND` 里 `model.on_draw{ before=..., after=... }`。
- 实机验证（run31–run35，真实 save 副本）：任务 101 中猎人根模型 `player\mod\f\pl734\f_body734` joints=19，子模型 arm9/wst8/leg7/helm6/hair3/face1；武器 `weapon\w07\swo171\ken171`（joints=3）+`saya171`（1），`swo171` 的 171 = 武器条目 +0x08。用 `before_draw`/`after_draw` + `model.shift_joints` 改所有 joint 平移 X+300 并恢复 → 截图猎人+长刀整体移到画面右侧（`.work/p5-real/run35/point.png`）。注意：真实游戏里 `model+0x490` 对 stage 场景模型不是有效 joint count；`model.context` 对 >128/无 joints 的情况置 0，`shift_joints` 会拒绝。
- 无头测试 `model-point-test`（fake 模型 joint count=2、world 1.5、joint0 1.5→101.5、restore 回 1.5、别名地址 == 0xa94ff0/0x71bed0）。

### 7.9ab 自定义武器图标（P5 M4 部分）

```lua
-- 自定义武器 class（如 5）使用现有图集 HD_cmn_icon_GSM_NOMIP 里某个 rect（x0,y0,x1,y1，像素坐标；如锤子 56,324,84,352）
rm.hook('game.equip.icon_rect', rm.AFTER, 0, function(call)
  if rm.call_arg(call, 1) == 4 and rm.call_arg(call, 2) == 5 then
    local p = rm.call_arg(call, 3)
    rm.guest_write_u32(p, 0x42600000); rm.guest_write_u32(p + 4, 0x43A20000)  -- 56.0f, 324.0f
    rm.guest_write_u32(p + 8, 0x42A80000); rm.guest_write_u32(p + 12, 0x43B00000) -- 84.0f, 352.0f
  end
end)
```
- 命名点：`game.equip.icon_rect`（`0x760918(manager, kind, value, float rect[4])`；kind 4 = 武器 class；AFTER 改 rect；原函数先执行、AFTER 覆盖）；`game.equip.icon_set`（`0x76e6a8(ui, slot, element, kind, [sp] value)`，观察/着色用）。
- 注意：`icon_rect` 只负责原生图集 rect；**原生名称/完整数值/等级/已有模型替换/私有 64×64 TEX 图标/存档可获取已实现并实机**（见
  [`./RUNTIME-MODS-API.md`](./RUNTIME-MODS-API.md)、[`./RUNTIME-MODS-API.md`](./RUNTIME-MODS-API.md)、
  [`./RUNTIME-MODS-API.md`](./RUNTIME-MODS-API.md)）；推荐直接用 `mhgu.weapon{icon=...}`/`content.register_weapon`，
  不需自己 hook `icon_rect`。用 `rm.guest_write_u32` 写 IEEE 单精度位模式（如 `0x42600000` = 56.0f）。

### 7.9b 命中结算事件（P5 M2，2026-12-24 反馈 v1 修正：HP 以应用阶段为准）

真实游戏里 `0x29d6f8` 只累计部位/状态（**不改 HP**），HP 在 `0x297ddc`（怪物 update 的应用阶段）才扣除。因此：
- **`game.hit.damage`**（`0x29d6f8`，args `enemy, part, damage, kind`）：逐笔累计/pending；BEFORE 可改 `damage`（如减伤）；`rm.hit_context` 此时 `pending=true`, `hp_known=false`, `hp_confirmed=false`, `hp_before/after/loss=nil`, `settle_id=0`, `hit_index=0`；给出 `damage/part/kind`、匹配到的 `attacker/attack*/motion_value`、`contact_tick`、`attribution`（matched/ambiguous/unknown，按同目标待处理攻击匹配）。
- **`game.hit.settle`**（**`0x297ddc`**，实际 HP 应用；与 `game.monster.apply` 同地址别名；**仅当存在 pending 命中时才触发该名字的钩子/事件**）：AFTER 中 `rm.hit_context` 给出**确认后的** `hp_known=true, hp_confirmed=true, hp_before, hp_after, hp_loss=before-after`（过量时为实际扣血，≤damage）、`positive = hp_confirmed && hp_loss>0`、`settled = hp_confirmed && pending_count>0`、`aggregate`, `pending_count`, `settle_id`（每次应用唯一）、`settle_tick`、`contact_tick`（pending 的接触 tick）、`hit_index`（同 attack_instance 第几次确认结算，1 起）。
  - 单个 pending 命中：`attribution` 继承 pending 的 matched/ambiguous/unknown，带完整 attacker/attack/part/damage/hit_index；`aggregate=false`, `pending_count=1`。
  - 多个 pending 命中同一次应用：`aggregate=true`, `pending_count=N`, `attribution="ambiguous"`（有匹配时）或 `"unknown"`, `attacker/attack/attack_instance_id/hit_index/part/kind=0`, `damage` 为 pending 伤害之和, `hp_loss` 为本次实际 HP 差；**不要把整笔 hp_loss 分给每一刀**，按聚合事件处理。
  - 无 pending 但 HP 有差（其它来源）：`game.monster.apply` 钩子仍可看到 `attribution="unknown"`, `hp_confirmed=true`, `settled=false`, `positive=hp_loss>0`。
- 挥空/未开窗：`0x29d6f8`/`0x297ddc` 不会产生 pending/正伤害事件；被中断且未开窗同理。`game.hit.settle` 钩子每只怪每次应用只在有 pending 时运行；`game.hit.settle` 事件同理（`game.monster.apply` 事件仍每次应用触发）。
- 示例：
```lua
rm.hook('game.hit.damage', rm.BEFORE, 0, function(call)
  rm.call_set_arg(call, 2, math.floor(rm.call_arg(call, 2) * 0.5))  -- 半伤（可选；只读时不要改）
end)
rm.hook('game.hit.settle', rm.AFTER, 0, function(call)
  local h = rm.hit_context(call)
  if h.positive then
    rm.log('info', string.format('settle %d: dmg=%d hp=%d->%d loss=%d attr=%s agg=%s pend=%d hit=%d',
      h.settle_id, h.damage, h.hp_before, h.hp_after, h.hp_loss, h.attribution, tostring(h.aggregate), h.pending_count, h.hit_index))
  end
end)
```
- 字段完整表（Lua/native v17/WASM 一致）：`settle_id, attack_instance_id, hit_index, contact_tick, settle_tick, attacker, attacker_is_player, attacker_slot, is_local, target, target_id, part, damage, kind, hp_known, hp_before, hp_after, hp_loss, hp_confirmed, settled, positive, aggregate, pending_count, pending, attack, attack_number, motion_value, attack_kind, attack_type, attack_shooter, attribution`；接触时另取 `motion_id, motion_frame`（攻击者动作与采样帧）、`hitzone`（可解析的物理肉质）、`target_kind`（目标物种号）和 `world_pos`（世界坐标）。Lua 中不可用的字段为 `nil`。目标归因不唯一或一次结算合并多击时不填接触细节，不按比例拆分 `hp_loss`。
- `world_pos` 使用接触快照。原生处理可能在进入 `game.hit` 后才写入本次命中坐标。仅当 `game.hit.damage` 同步嵌套在唯一匹配的这次接触内时，宿主在累积伤害前更新该坐标。后续 `game.hit.settle` 使用保存的值，不重新解引用攻击包。延迟到接触返回后才累积的伤害仍使用入口快照，无法保证坐标已经更新。详见[采样验证](evidence/2027-01-01-hit-position.md)。
- Native 按名解析 `rm_native_hit_detail_v1(api,call,&detail)`；WASM 导入 `rm_hit_detail_v1(call,&detail)`。使用 [RmHitDetailV1](../runtime/mod_native_gameplay.h)，清零后填 `size=sizeof detail, version=1`。返回 0 后按 `flags` 判断：`RM_HIT_MOTION`（1）、`RM_HIT_POSITION`（2）、`RM_HIT_TARGET`（4）、`RM_HIT_ZONE`（8）。无需注册怪物控制器。
- 三后端：Lua `rm.hit_context(call)`；native ABI **v17** `api->hit_context(api, call, &RmHitInfo)`（31×u32）；WASM `rm_hit_context(call, out[31])`。`game.hit.settle` 与 `game.monster.apply` 同地址：`rm.hook('game.hit.settle',...)` 只在有 pending 时运行；`rm.hook('game.monster.apply',...)` 仍每次应用运行。
- 示例 `examples/hit-settle-log` 已切到 `game.hit.settle`（应用阶段）并只记录 `positive` 结算；`scripts/hit_settle_csv.py` 增列 `hp_confirmed/settled/positive/aggregate/pending_count`。
- **反馈 #3（2026-12-24）**：`hit-settle-log` 改为短格式 `settle_v17 [29 字段]`（约 145–180 字节，低于宿主 `rm.log` 单条 500 字符上限；旧 `settle {...}` 仍可被 CSV 读取）；`scripts/hit_settle_csv.py` 对截断/字段数不对的命中行打印 `Skipped N incomplete or invalid hit-settle records` 并返回 1，不再静默丢行。`hit_index` 在交错攻击下按实例保留计数（A 先中 X 再中 Y，期间 B 接触 X，A 对 Y 仍 `idx=2`）。
- 注意：`damage` 与实际 `hp_loss` 在过量/格挡/合并时可能不同；归属多笔/同帧多笔用 `aggregate`；`hp_known` 表示 HP 地址可读，`hp_confirmed` 表示 AFTER 已实测前后值；真实战斗 23 窗口/CSV 对照与 HP 偏移仍需真机验证（外部/项目方）。


### 7.10 整页视图（`rm.ui_page`，P4）

```lua
local page_h
local function open_page()
  page_h = rm.ui_page('Relink Blade', function()
    local w = rm.ui_content_w()
    rm.ui_image_at(tex, 16, 12, 64, 64)
    rm.ui_text_at(96, 20, 'Relink Blade  (mod weapon 0x7f01)')
    rm.ui_progress(16, 96, w - 32, 10, 0.82, 0x50D070FF, 0x223344FF)
    if rm.ui_button('Close Page') then rm.ui_remove(page_h); page_h = nil end
  end)
end
rm.setting_action('open_page', 'mods', 'Open Relink Blade page', 'Full-page custom view', open_page)
```
- 整页窗口：铺满 overlay（1280×720 逻辑缩放到显示尺寸）、标题栏带 X、捕获输入、`AlwaysAutoResize` 关闭（用 `ui_content_w/h` 取可用区域）；`rm.ui_remove(handle)` 或标题栏 X 关闭。
- 入口：F1 Mods 页 `setting_action` 动作行（推荐，见 `examples/f1-page`）、`game.update`/事件/按钮回调；Forge 不能加 F1 顶层 tab，这是等效整页视图（另有 `rm.ui_panel` 面板/HUD）。native/WASM 暂未封装 `ui_page`（后续可用 `rm_host_ui_page_add`）。
- 示例：`sdk/runtime-mod/examples/f1-page`；真实截图 `.work/phase0/runtime-mods-f1-page.png`。

### 7.11 模组武器注册与实机验证（当前入口）

> 本节已更新：旧的无 save `validate_mod_weapon.sh` 流程归档于
> [`./archive/RUNTIME-MODS-WEAPON-VALIDATION.md`](./archive/RUNTIME-MODS-WEAPON-VALIDATION.md)；当前请用声明的注册层 + 存档副本实机。

- **声明式入口**：`local mhgu = load(rm.asset_read('lib/mhgu.lua'))()` → `mhgu.style(...)`/`mhgu.weapon{...}` → `mhgu.finalize()`；
  完整示例 [`sdk/runtime-mod/examples/regdemo/`](../sdk/runtime-mod/examples/regdemo)（名称/数值/图标/风格/设置），
  实机 run105：`注册测试太刀` LV3 777/+88/25%/2 孔 + 自定义 checker 图标 + 风格 0→5→0（`docs/evidence/registry/`）。
- **可获取（存档副本）**：`mhgu.weapon{obtain={box={level=3}}}` 写 `data/obtain.json` →
  `scripts/real/save_custom_weapon.py <src> <dst> --manifest <obtain.json>` → 读档即加载（run108，无运行时 equip/patch）；
  细节见 [`./RUNTIME-MODS-API.md`](./RUNTIME-MODS-API.md)。
- **低层验证脚本**（仍可用）：`scripts/validate_mod_weapon.sh` 自动装 `examples/mod-weapon` 探针记录 `local_player`/`lookup`/装备/截图；
  它能验证加载/诊断，但不再代表当前功能上限。`lookup` 布局由 `content.register_weapon{layout="auto|direct|slot"}` 处理（真实 save 已验证 direct；slot 有夹具）。
- 原生名称/数值/图标/模型/可获取均已实现；仍未覆盖的列表/风格/交易边界见 `RUNTIME-MODS-API.md` §8。

### 8. 依赖、加载顺序与冲突管理

```ini
[dependencies]
dep-lib = >=2.0.0, <3.0.0
[optional_dependencies]
extra = >=1.0.0
[conflicts]
bad-mod = >=0.1.0
[recommends]
nice-mod = >=1.0.0
[suggests]
hint-mod = *
[soft_conflicts]
maybe-bad = >=0.1.0
[load_order]
after = dep-lib
before = other
```
- 版本范围：比较符 `>= <= > < =`、`^`、`~`、`*`/`x`、逗号（AND）、`||`（OR）；`dep-lib` 语义版本。
- **分级（2026-12-30）**：`[dependencies]` 硬依赖（缺失/禁用/失败/版本不符→加载失败）；`[optional_dependencies]` 可选依赖（缺席 OK，存在须满足 range，否则失败）；`[conflicts]` 硬冲突（启用且匹配→失败）；`[recommends]` 可选建议（不失败，记 advisory）；`[suggests]` 提示级（仅 advisory）；`[soft_conflicts]` 软冲突（匹配时 warning/advisory，加载继续）。`[mod] provides = alias1, alias2` 定义别名，所有依赖/冲突/`[load_order]` 段可用别名（精确 id 优先于别名；多 provider 语义见 API §1 / evidence）。
- 加载顺序：依赖先于使用者；`load_order` after/before；循环/缺失/硬冲突会失败并在管理页 `Failed` 显示原因（含 `requires ...`）；排序环报错列出参与者与边（`dependency/load-order cycle among: ... (...)`）；别名参与等待与环检测。
- 跨 kind（Lua/native/WASM）依赖与顺序统一；可选依赖缺失不阻塞，存在则按范围校验；recommends/suggests/soft_conflicts 只产生 advisory，不阻塞加载。
- 启动日志：旧 `[rm] Runtime Mods: N loaded, M failed (...)` 之后追加 `Runtime Mods summary`（loaded/failed/skipped/advisory）、`failed mod <id>: <reason> (fix: <hint>)`、`skipped mods`、`advisory ...`；F1 运行时模组页新增 `Startup diagnostics` 汇总/失败/告警行（旧行保留）。未实施：环境/入口拆分、联机握手、生命周期阶段、离线生成/热重载等（阻塞点见 `evidence/2026-12-30-loader-deps-diagnostics.md` §4）。
- 管理页/统一面板：`* Restart required`（`# off:`/启用变化）、每 mod 名称/版本/kind/author/description/homepage/license、逐条依赖实时状态（ok/missing/disabled/needs/not installed/CONFLICT ACTIVE/clear）、实际加载顺序、按 mod 分组的全部设置、启停动作、`Mod conflicts`（REPLACE 多写/绕过 detour、AROUND 短路、补丁字节冲突、**hook arg/result 覆盖写冲突 `RM_CONFLICT_HOOK_WRITE`**）、最近加载错误。

### 9. WASM（C 与 Rust；Fast-JIT / AOT）

- C 示例：[`examples/wasm-hello`](../sdk/runtime-mod/examples/wasm-hello)；头文件 [`sdk/runtime-mod/wasm/rmod_wasm.h`](../sdk/runtime-mod/wasm/rmod_wasm.h)：
  ```sh
  clang --target=wasm32 -O2 -nostdlib -Isdk/runtime-mod/wasm -Wl,--no-entry \
    -Wl,--export=rmod_init -Wl,--export=on_hit main.c -o wasm-hello.wasm
  ```
- 导出：`rmod_init() -> i32`（0 成功）、hook `fn(i32 call_id)`、event `fn(i32 kind)`、action/panel `fn()`。
- WASM 输入/键位/网络/HUD：`rm_input_down/pressed/released/key_pressed/mouse/mouse_free`、`rm_keybind_rows_count/row/get/mod/set`、`rm_net_tcp_*`/`rm_net_udp_*`/`rm_net_close/resolve`、`rm_ui_panel_ex`（HUD 参数）；与 Lua/native API 语义一致（键位行名/`Pad A` 约定见 §7.7）。
- import 模块 `rm` 列表见头文件：`rm_log`、`rm_notify`、`rm_setting_bool/int/text/float/choice/action`、`rm_setting_locale`、`rm_config_get_bool/int/text/float`、`rm_hook_add/remove/add_addr`、`rm_insn_add/remove/skip`、`rm_event_add/remove`、`rm_call_arg/set_arg/result/set_result/next/skip`、`rm_guest_read/write_bytes`、`rm_guest_call/rm_guest_call8/rm_guest_alloc/rm_guest_free/rm_guest_exec/rm_guest_scan`、`rm_game_base`、`rm_mod_loaded/mod_version`、`rm_point_addr`、`rm_patch_add/remove`、`rm_ui_panel/rm_ui_panel_remove/rm_ui_text/rm_ui_button/rm_ui_checkbox/rm_ui_slider/rm_ui_input/rm_ui_select`；自定义 UI 字体：`rm_ui_font/rm_ui_font_builtin/rm_ui_font_memory/rm_ui_font_use`（run187）。
- Rust no_std 示例：[`examples/wasm-rust`](../sdk/runtime-mod/examples/wasm-rust)（`rustup target add wasm32-unknown-unknown`，`./build.sh`；`#[link(wasm_import_module = "rm")]`）。
- AOT：`sdk/runtime-mod/fetch_wamrc.sh` 取预编译 `wamrc` 2.3.0；`wamrc -o mod.aot mod.wasm`（Android：`wamrc --target=aarch64 -o mod.aarch64.aot mod.wasm`）；manifest 同时给 `wasm = mod.wasm`（fallback）和 `aot_x86_64`/`aot_aarch64`（或通用 `aot`）；运行时按主机架构优先 AOT，缺省回退 wasm；日志 `backend=aot|wasm`。
- 运行平台：Linux 桌面 Fast-JIT 默认（`RM_WASM_INTERP=1` 退回解释器）；Android arm64 interp/AOT（交叉构建）；Windows/OHOS stub。
- 限制：无 WASI libc（freestanding）；AOT 与架构/WAMR 版本绑定；`rm_guest_call`/`rm_guest_call8`/`rm_guest_exec` 仅游戏线程回调（`rm_guest_alloc`/`rm_guest_free` 任意）；回调中不要做长时间阻塞。

### 10. native（B 层，桌面 Linux/Windows）

- 头文件 [`runtime/mod_native.h`](../runtime/mod_native.h)；ABI `RM_NATIVE_API_VERSION = 5`；导出 `rmod_init(const RmHostApi*) -> int`（0 成功）、可选 `rmod_shutdown`、`rmod_last_error`。
- 编译：`cc -O2 -fPIC -shared -Iruntime native.c -o native.so`（Windows：`cl /LD` 或 `cc -shared`，文件名 `.dll`）；manifest `kind = native`、`native = native.so`。
- 回调：`RmHookFn(call, api, user)`（`api->call_arg/call_set_arg/call_result/call_set_result/call_next/call_skip`）、`RmEventFn(api,user,name,dt)`、`RmActionFn(api,user)`/panel draw；`api->log`/`notify`、F1 六类行 + `setting_locale`、`guest_*`、`patch_add/remove`、`insn_add/remove/skip`、`ui_*`、`point_addr/game_base/mod_loaded/mod_version`。
- 崩溃：native 回调内崩溃 → 日志 `[rm] crash attributed to native runtime mod <id>`，进程退出码 **25**（`docs/EXIT-CODES.md`）；Lua/WASM 错误不杀进程。
- 示例：[`sdk/runtime-mod/examples/native-hello`](../sdk/runtime-mod/examples/native-hello)。

### 11. 调试、测试与分发工具

- 日志：`rm.log(level, msg)` → `log.txt`（`[rm:<id>] ...`）；`rm.notify(title,text)` 屏幕 toast；F1→模组→运行时模组 看失败/冲突/最近错误。
- 崩溃/退出码：正常 0；native 崩溃 25；游戏/端口崩溃 20–24；`docs/EXIT-CODES.md`。
- 静态检查：`rmod_check.py MOD_DIR`（未知 API 仅 warning；未知事件/locale 缺键/manifest/依赖/文件 magic 为 error/warning；`--quiet`）。
- 脚手架：`rmod_new.py ID --kind lua|native|wasm [--dest DIR]`。
- 打包/签名/仓库（P3）：
  ```sh
  rmod_pack.py keygen --out keys
  rmod_pack.py pack build/runtime_mods/hello -o hello.rmod --ed25519-key keys/ed25519.key
  rmod_pack.py verify hello.rmod --ed25519-pub keys/ed25519.pub
  rmod_pack.py index repo/ -o repo/index.json --ed25519-pub keys/ed25519.pub
  rmod_pack.py install repo/index.json hello --dest build/runtime_mods --ed25519-pub keys/ed25519.pub
  ```
  `pack` 做 `rmod_check` + 确定性 zip + `rmod.pack.json` 逐文件 sha256；`verify` 校验 hash/签名并解包跑 `rmod_check`；`index` 汇总仓库；`install` 校验 sha256/签名/check_mod 后解包（`--force` 覆盖）；legacy `--key` HMAC 仍支持。生成密钥/索引/安装细节见 `docs/archive/RUNTIME-MODS-PHASE3.md`。
- 硬浮点调用（P5）：`local r0, f0, d0 = rm.guest_call_fp(addr, {ints={...}, floats={...}})` 或 `{..., doubles={...}}`（整数 r0-r3(+栈) 与 float s0-s15 可混用；float/double 混用报错）；native v14 `guest_call_fp`；WASM `rm_guest_call_fp`（指针数组 + r0/f0/d0 输出）；反馈布局 4 int + 3 float（r0-r3=`0x1234,0,5001,0x81`, s0-s2=`6,0,1` → `0x600d`/6.0）已在三后端夹具校验；真实浮点函数调用待外部；路线图见 `docs/RUNTIME-MODS-ROADMAP.md`。
- 平台后端：Linux 默认 LuaJIT、WASM Fast-JIT；**Windows** 默认 Lua 5.4、`RM_LUA=luajit` 可选、**WASM 默认开**（interp+AOT）；**Android** 默认 Lua 5.4、`RM_LUA=luajit` 可选、**WASM 默认开**（interp+AOT）；Windows 工作流跑两套无头测试（Lua 5.4+WASM / LuaJIT+WASM 各 450 checks）；详见 STATUS “平台后端矩阵”。注意 Android 上 LuaJIT JIT 需实机确认（可 `XCFLAGS=-DLUAJIT_DISABLE_JIT`）。
- 测试：`make test-runtime-mods`（Lua 双后端，484 checks）；`make leak-runtime-mod` 385 checks/0 errors、0 lost（native 探针 loader 有 3.8KB still-reachable）；Windows socket 交叉编译/链接通过；Android native 探针交叉编译 + APK 重编通过（实机外部）。native/WASM C content 库探针、Lua save_tx 通过。`make test-rmod-sdk`（checker/打包/脚手架/审计/示例）；`make ci`（SDK + LuaJIT + Lua 5.4；CI `.github/workflows/ci.yml`）；`make leak-runtime-mod`（valgrind，WASM 跳过）；`make bench-runtime-mod`（无头钩子链基准）；`make bench-hooks-game`（真实游戏 RM vs Forge 钩子基准，见 `benchmarks/README.md`）。

### 12. 性能与限制指南

- **纯计算**（同负载）：LuaJIT **5.1 ns/iter**；WASM Fast-JIT **6.1–6.9**；Forge JIT **13.3–14.0**；Lua 5.4 52–57；WASM interp 63–68；Forge 解释器 78.5。计算密集型优先 LuaJIT（桌面）或 WASM Fast-JIT/AOT；Lua 5.4/interp 明显慢，适合逻辑/配置类。
- **入口钩子回调**（真实游戏同 harness，`benchmarks/README.md`）：base `guest_call` 46 ns；Forge detour +57–63 ns；**RM native +62–64 ns（与 Forge 持平）**；RM WASM AOT +~128；RM Lua +~142–156；RM WASM Fast-JIT +~161。需要最低回调延迟选 **native**；Lua 便于开发；WASM 跨平台/可移植，AOT 优于 Fast-JIT（回退/跨平台用 `.wasm`）。
- **运行限制（P3：无固定数量 cap）**：mods、入口钩子、事件、F1 设置、托管补丁、指令钩子、UI 面板、known/冲突均为**动态向量**（按需堆增长，只受内存限制；实测同进程 200 mods / 5000 hooks / 2000 settings / 1000 events / 1000 insns / 300 patches / 100 panels）。少量结构性上限：环绕嵌套 128、调用栈 64、单补丁 64B（总原始字节动态）、`main.lua` 1MiB、依赖声明 64/load_order 32。RM 的 forced-interpret/动态 ranges 不占 Forge/端口共享 2048 hooks/1024 interp/2048 kept/2048 ranges；Forge 插件仍受其自身 **1024 模块（≤1022 插件）**、2048 hooks、1024 interp fns、插件 guest 内存 140 MiB 等限制（run204 提升模块/regions；见 `FORGE-COEXISTENCE.md`）。对比表见 [`RUNTIME-MODS-VS-FORGE.md`](./archive/RUNTIME-MODS-VS-FORGE.md)。
- 建议：能用命名点/入口钩子就别用指令钩子；能 native 就 native；Lua 里避免每帧字符串拼接/大表；WASM 回调里避免重复分配；UI 回调每帧执行，保持轻量。

### 13. 从 Forge 迁移（默认独立，可共存）

| Forge | Runtime Mods |
|---|---|
| `forge_onLoad/forge_onInit/forge_onUpdate` | `rmod_init`（Lua 顶层；WASM/native 导出）；事件 `host.frame` + 入口钩子 `game.update` |
| `forge_log` | `rm_log` / `rm.log` |
| `forge_hook_create(target, detour, &orig)` | `rm.hook(point_or_addr, phase, priority, fn)`；无入口字节改写；可组合/冲突管理 |
| 插件函数内钩（写入口跳转） | `rm.hook_insn(addr,...)` 或 `rm.hook(addr,...)`（任意入口） |
| `forge_patch_create/...` | `rm.patch_add/remove`（叠加/冲突/恢复；代码补丁自动解释执行） |
| 插件 F1 设置（ImGui） | `rm.setting_*` F1 行 + `rm.ui_panel` 自定义面板 |
| 插件 GUI 回调 | `rm.ui_*`；overlay 输入自动捕获 |
| Forge 插件（`.nro`，32 位 guest，`mods/*/romfs/...`） | `runtime_mods/<id>/`，`kind=lua|native|wasm`；128 个 mod，独立表/动态 ranges |
| Forge 2048 hooks / 1024 interp / 2048 kept / 2048 ranges | RM 4096 hooks / 512 insn hooks / 自有 forced-interpret / 动态 ranges；不占 Forge 槽 |
| Forge 运行时（JIT） | LuaJIT（纯计算 ~2.7× Forge JIT）、WASM Fast-JIT/AOT、native |
- **独立注册**：[API §5.3.8](RUNTIME-MODS-API.md) 不依赖 Forge，可保留 `mhgu-sdk.nro` 与旧内容插件。混用时由 Relink 提供旧注册接口，共用表和 ID；先备份整个存档目录。普通 Forge 插件与 RM 可在同一游戏进程加载（`benchmarks/README.md` 的 forge+rm 场景；真实 smoke `forgebench.nro` + RM mods 同场）。顺序：端口 outer → RM BEFORE/AROUND → Forge detour → 原函数 → RM AFTER。
- 注意：Forge 裸写/补丁仍可直接改内存/代码，与 RM 托管层的跨体系冲突不在 RM 冲突页保证内；RM 代码补丁/指令钩子不占 Forge 槽，但同一地址的 Forge 裸写与 RM 托管写入仍可能互相覆盖（用托管 API 可追踪）。

### 14. 排错速查

| 现象 | 原因/处理 |
|---|---|
| 管理页 `Failed` / `load error` | 看 `log.txt` 与 `rmod_check`：manifest id 与目录不一致、依赖缺失/版本不满足、lua/native/wasm 文件缺失、WASM/AOT magic、API/game 版本 |
| 钩子没触发 | 命名点/地址是否重编译函数入口；`game.hit` 需真实命中（village/menu 不会调用）；`game.update` 每帧；检查 `hooks disabled`（3 次错误） |
| 修改参数无效 | 在 `call_next` **之前**用 `call_set_arg`；AROUND 需调 `call_next`；AFTER 改结果用 `call_set_result` |
| 指令钩子慢/游戏卡 | 含钩子函数整函数走解释器；用 `MHGU_INTERP_STATS=1` 看热点；优先入口/命名点；WASM/native 回调保持轻量 |
| native 崩溃 | `log.txt` 看 `[rm] crash attributed...`、exit 25；`rmod_last_error` 提供初始化错误；用 ASan 在宿主侧调试 |
| 事件没收到 | 事件名拼写/大小写；`game.*` 点未执行；WASM kind 映射 1..9；3 次错误后禁用 |
| 配置不保存/不生效 | 行 id 与 key；`rm_ui_save()`/F1 Y；`action` 不持久化；安装/停用/`# off:` 后需重启 |
| 面板不显示/点不到 | UI 回调报错（管理页/日志）；面板存在时 overlay 自动捕获输入；WASM/native 回调导出名/Lua 回调签名 |
| WASM 加载失败 | `WAMR` 仅桌面/Android；AOT 架构/manifest 不匹配；`.aot` 与 WAMR 2.3 版本/ABI；回退 `.wasm`；看 `backend=` 日志 |
| 性能不如预期 | 参考 §12；Lua 5.4/interp 慢；WASM Fast-JIT 首次加载有编译；AOT 无 JIT；避免每帧 `rm.ui_*` 重建大字符串 |

### 15. 示例与参考

- 示例目录 [`sdk/runtime-mod/examples/`](../sdk/runtime-mod/examples)：`hello-f1`、`hit-logger`、`dep-lib`、`dep-user`、`native-hello`、`wasm-hello`、`wasm-rust`、`ui-panel`、`game-events`。
- Lua API：[`sdk/runtime-mod/README.md`](../sdk/runtime-mod/README.md)；WASM ABI：[`sdk/runtime-mod/wasm/rmod_wasm.h`](../sdk/runtime-mod/wasm/rmod_wasm.h)；native ABI：[`runtime/mod_native.h`](../runtime/mod_native.h)。
- 设计/状态：[`./RUNTIME-MODS-STATUS.md`](./RUNTIME-MODS-STATUS.md)、[`RUNTIME-MODS-PHASE2.md`](./archive/RUNTIME-MODS-PHASE2.md)、[`RUNTIME-MODS-PHASE3.md`](./archive/RUNTIME-MODS-PHASE3.md)、[`RUNTIME-MODS-VS-FORGE.md`](./archive/RUNTIME-MODS-VS-FORGE.md)、[`RUNTIME-MODS-PHASE4.md`](./archive/RUNTIME-MODS-PHASE4.md)（替代 Forge 的对等路线）。
- 工具：`rmod_new.py`（脚手架）、`rmod_check.py`（静态检查）、`rmod_audit.py`（风险/审核报告）、`rmod_pack.py`（打包/ed25519/索引/安装）、`fetch_wamrc.sh`（AOT 编译器）；审核清单见 [`./RUNTIME-MODS-API.md`](./RUNTIME-MODS-API.md)。
