# Runtime Mods 分层架构：底层 Hook 框架 vs MHGU 玩法框架

> 目标：把**与具体游戏无关的底层 Hook/宿主框架**和**MHGU 玩法框架**分开，依赖单向、各自演进；Host ABI 保持冻结稳定，玩法层可以快速迭代 P2/P3 内容，而不把 MHGU 地址/语义塞进宿主。
> 相关：[API 参考](RUNTIME-MODS-API.md) · [制作教程](RUNTIME-MODS-GUIDE.md) · [路线图](RUNTIME-MODS-ROADMAP.md) · [Native ABI 政策](RUNTIME-MODS-NATIVE-ABI-POLICY.md) · [状态](RUNTIME-MODS-STATUS.md)

## 1. 三层与依赖方向

```
Mods / 示例（Lua / WASM / native）
        │  只依赖下面两层公开接口
        ▼
L1  MHGU 玩法框架（mhgu.* / gameplay）
        │  只通过 rm.* 宿主 API 与 Host 独立导出调用宿主
        ▼
L0  底层 Hook / 宿主框架（rm.* / host）
```

- **依赖只能向下**：L0 不 include/调用 L1；L1 不直接碰 Vulkan/guest 内存/游戏地址以外的宿主内部；Mods 不绕过 L1 直接依赖 L0 内部实现（可用 L0 公开 API）。
- **L0 保持游戏无关**：不包含 MHGU 函数地址、武器/风格/任务语义；只提供通用机制（钩子/事件/补丁/客机访问/UI/ROMFS/存档/输入/网络/资源/场景提交等）。
- **L1 拥有 MHGU 语义**：MHGU 地址表、内容 ID/目录、武器/风格/狩技/获取/配方、命中结算语义、图标/模型/表、玩法 UI 数据。
- **版本独立**：L0 的 `RmHostApi` v17 冻结 + 独立导出只增不删；L1 的 `mhgu` 玩法框架按 P2/P3 迭代，不因玩法新增而改 v17 表。

## 2. 当前代码/文件归属（现状盘点）

| 层 | 归属 | 当前路径 | 说明 |
|---|---|---|---|
| L0 Host | 宿主 API/ABI | `runtime/mod_api.h`、`runtime/mod_native.h`（host 部分）、`runtime/mod_native_resources.h`、`runtime/mod_native_scoped.h`、`runtime/runtime_mod.h`、`runtime/runtime_mod_ui.h` | v17 表、独立导出（guest/UI/panel focus/Forge/scene/arena/query interface 等） |
| L0 Host | 加载器/清单/依赖/面板 | `runtime/runtime_mod.c`（loader/manifest/依赖/设置/面板/钩子/事件/补丁/guest/ROMFS/save/data/shared/input/net + **通用**命名点表/注册/分发）、`runtime/runtime_mod_lua.c`、`runtime/runtime_mod_wasm.c`、`runtime/runtime_mod_net.c`、`runtime/runtime_mod_ui.c` | 游戏无关；MHGU 专属点/命中/图标钩子已移出（§3） |
| L0 Host | 工具/SDK | `sdk/runtime-mod/{mod_api.h,wasm/,rmod_check.py,rmod_list.py,rmod_pack.py,rmod_new.py,rmod_audit.py}`、`sdk/runtime-mod/lib/forge_snapshot.lua`（Forge 桥接） | 清单/依赖/打包/审核/宿主 ABI |
| L0 Host | 初始化批次 | `runtime/runtime_mod.c`、`runtime/runtime_mod_lua.c`、`runtime/runtime_mod_wasm.c` | 复制有界字节、维护模组归属与初始化回滚；Native/WASM 不经过 Lua |
| L1 Gameplay | GU 原生内容 | `runtime/gu_content.c`、[runtime/gu/](../runtime/gu/README.md) | `main.c` 有批次才启动，使用通用调度、客机内存与存档服务；批次解析、游戏表、菜单和控制器由内置 ARM 代码实现，不经过 Forge 注册 |
| L1 Gameplay | MHGU 玩法 Lua 库 | `sdk/runtime-mod/lib/{mhgu,content,registry,model}.lua`、`sdk/runtime-mod/lib/content_c.h` | 内容 ID/目录/实例、武器/风格/狩技/获取/配方、模型/图标/表；**mod 兼容路径保持不变** |
| L1 Gameplay | MHGU 专属宿主侧（**Phase 2 已抽出**） | `runtime/runtime_mod_gameplay.c`、`runtime/runtime_mod_gameplay.h`、`runtime/mod_native_gameplay.h`：MHGU 命名点地址表、P5 命中/apply 跟踪状态与 `hit_context`、`game.hit.settle` 别名/事件/WASM kind、`game.equip.icon_rect/icon_set` 等 | 只通过 `runtime_mod_gameplay.h` 的 2 个 L0 服务（`rm_host_point_register`/`rm_host_enable_tracking`）与 host 调用边界交互 |
| L1 Gameplay | 玩法示例 | `sdk/runtime-mod/examples/{mod-weapon,regdemo,p2-panel,model-shift,hit-settle-log}` | 依赖 `mhgu` 玩法框架 |
| L0 Host | 通用内容/catalog native 导出 | `runtime/mod_native_content.h`（`rm_native_content_query_v1`/`claim`/`meta_set`、`rm_native_instance_v1`） | 通用内容/实例目录，不含 MHGU 具体表/地址；保留在 host 侧 |
| L2 Mods | 宿主层示例 | `sdk/runtime-mod/examples/{hello-f1,f1-page,ui-panel,ui-image,hud-panel,game-events,hit-logger,dep-lib,dep-user,native-hello,wasm-hello,wasm-rust}` | 只用 `rm.*`/宿主能力（`hit-logger` 用宿主 `game.hit` 点，点由 L1 注册） |

> 说明：`game.hit` 等命名点是 L0 的通用“命名点”机制，但**地址与语义由 L1 提供**；Phase 2 后 L0 只保留 `rm_host_point_register()` 通用注册，L1 负责注册 MHGU 点。

## 3. Phase 2 已落地（2026-12-25）：MHGU 语义抽到 L1

- **点表/地址**：原 `runtime_mod.c::init_points` 的 15 个 MHGU 命名点地址表移入 `runtime_mod_gameplay.c::rm_gameplay_init()`；L0 只提供
  `rm_host_point_register(name, off, id)` 通用注册（`RM_MAX_POINTS`/`H->npoints` 点表）与 `rm_host_enable_tracking(addr)`；
  `point_by_name/addr`、hook/事件分发、`runtime_mod_hook_has` 保持通用。
- **P5 命中/结算跟踪**：`hit_track*`/`pending_hits`/`apply_*`/`dmg_*` 状态从 `struct RmHost` 移到 `RmGameplay G`（`runtime_mod_gameplay.c`）；
  `rm_gameplay_hook_enter`（原 `runtime_mod_hook_enter` 的跟踪块）、`rm_gameplay_sync_call`（原 `hit_sync_pending_args`）、
  `rm_gameplay_hit_context`（原 `rm_host_hit_context` 实现）、`rm_gameplay_hook_allowed`（`game.hit.settle` 仅 pending 时允许）、
  `rm_gameplay_event_names`（`game.monster.apply` + `game.hit.settle` 别名）、`rm_gameplay_event_kind`（WASM `game.*` kind 3..14，不含已移除的磁斩锤专用事件）
  全部归 L1。
- **L0 保留的通用分发**：`runtime_mod_hook_enter` 只做通用 hook/event/around/terminal 调度，调用 `rm_gameplay_hook_enter`/`sync_call`/
  `is_apply_addr`/`apply_pending`/`hook_allowed`/`event_names`；`runtime_mod_hook_has` 用 `rm_gameplay_is_tracking_addr`；`hook_eligible`
  用 `rm_gameplay_hook_allowed`；`rm_host_hit_context` 仅找 active call 并转发 `rm_gameplay_hit_context(c->addr, after, c->args, out)`；
  `rm_host_hit_context`/v17 槽位/`RmHitInfo` 布局不变。
- **Native 头分层**：`RmHitInfo` 移到 `runtime/mod_native_gameplay.h`；`mod_native.h` 与 `runtime_mod_internal.h` 以
  `#include "mod_native_gameplay.h"` 保持旧 include 兼容（不改 ABI/布局）。
- **L0 游戏无关**：`runtime_mod.c` 不再含 MHGU 点地址/`game.*` 字面量（仅剩通用 `"game."` 事件前缀校验与注释）；`mod_api.h`
  的 MHGU 点列表注释改为指向 API/架构文档。
- **守卫**：`tools/check_layering.py`（接入 `make ci` 的 `test-layering`）检查 11 个 L0 文件无 MHGU 点地址/`game.*` 字面量、L1 仅
  include 允许的边界头并通过 12 个入口/2 个服务、`mod_native_gameplay.h`/兼容 include 存在；当前输出
  `layering: OK (11 L0 files game-agnostic; runtime/runtime_mod_gameplay.c L1 exports 12; boundary services 2)`。
- **验证**：`make -j8`；`make test-runtime-mod` **983 checks / 0 failures**；`make leak-runtime-mod` **903/0**（valgrind 0 errors/0 leaks）；
  `make ci`（含 test-layering、native-abi v17、docs-links、audio-pack 57、rmod_check 0/0、test-settings-locale、双后端 1546；run205 移除 `test_mhgu_ports` 与内置 port 回放；run206 合入 PR #54/#55）；真实游戏回归
  `docs/evidence/p2/run178-l1-gameplay-hit-regress.txt`（`onhit-real` drop-in + save 副本，quest 404/area 4：on_damage 11→5 →
  `hp 2204→2199 loss=5`；plcoll hit 59→29 → `2199→2170 loss=29`；13→6 → `2170→2164`；hit_context/on_settle 一致）。
- **未动/后续**：`rm.content_*`/`rm.instance_*` 与 `mod_native_content.h` 仍为 L0 通用内容/实例目录（非 MHGU 表/地址，保留在 host；
  若未来做多游戏复用可按需抽 L1）；文档仍保留 `RUNTIME-MODS-API.md` 单一权威 + 本架构地图（不拆两册）；`sdk/runtime-mod/lib/`
  路径不变以兼容现有 mod。

## 4. 分层守卫（已落地）

- `make ci`：native-abi v17 守卫、**`test-layering`**（`tools/check_layering.py`）、docs-links（92/0）、audio-pack 57、rmod_check 0/0、
  `test-runtime-mod` 双后端 1546（run206）。
- `make leak-runtime-mod`：1546/0 正常、1298/0 skip-WASM（valgrind 0 errors/0 leaks）。
- L1 真实回归：`run178` 命中账本；P2 场景/面板/音频证据见 `docs/evidence/p2/`。
- 迁移期保持：`rm.*` API/v17 表、`mod.ini`/依赖/清单、mod 路径与示例行为不变。

## 5. 为什么这样分

- **稳定性**：Host ABI v17 冻结，外部 native mod（Hunter Wardrobe/Anime Toon/Better Camera 等）不被玩法迭代牵连；新能力走独立导出（PR #22/#23 已是范例）。
- **可维护性**：MHGU 地址/表/命中语义集中到 gameplay 层，换游戏/换版本时只替换 L1；L0 可复用到其他游戏（README 已有多游戏 port 方向）。
- **作者体验**：只写玩法的作者只学 `mhgu.*`；写底层工具/移植的作者只看 `rm.*`/ABI；依赖/清单/面板仍由 L0 统一提供。
- **测试**：L0 用无头 host 测试 + 真实游戏 smoke；L1 用内容/结算/表测试 + 实机证据；边界清晰后回归范围更小。
