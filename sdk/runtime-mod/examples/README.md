# Runtime Mods 示例分层

> 分层定义见 [`docs/RUNTIME-MODS-ARCHITECTURE.md`](../../../docs/RUNTIME-MODS-ARCHITECTURE.md)。示例按“主要依赖层”分类；`hit-logger` 等使用 L0 钩子 API 挂 L1 注册的 MHGU 命名点。

| 示例 | 层 | 说明 |
|---|---|---|
| `forge-bridge` / `forge-content-c` | L1 MHGU | 可选原生内容：Lua 或同一份 C 源码构建 native、WASM |
| `hello-f1` | L0 Host | 最小 F1 设置行 + 日志 |
| `f1-page` | L0 Host | F1 action 打开 `rm.ui_page` 整页 |
| `ui-panel` / `ui-image` | L0 Host | `rm.ui_panel` 自定义面板 / 贴图 |
| `hud-panel` | L0 Host | 只读 HUD 面板 |
| `game-events` | L0 Host | 命名点事件（`game.update/hit/...`） |
| `hit-logger` | L0 Host（用 L1 点） | 监听 `game.hit` 并打印 |
| `dep-lib` / `dep-user` | L0 Host | 依赖/版本范围/`[load_order]` 示例 |
| `native-hello` | L0 Host | native ABI v17 最小库 |
| `wasm-hello` / `wasm-rust` | L0 Host | WASM 后端示例 |
| `mod-weapon` | L1 Gameplay | `mhgu.weapon` 自定义武器/数值/图标 |
| `regdemo` | L1 Gameplay | `mhgu` 声明式注册（武器/风格/设置/命令/图标） |
| `p2-panel` | L1 Gameplay | P2 内容目录/实例/风格列表自定义页面 |
| `model-shift` | L1 Gameplay | 模型/骨骼/顶点缓冲钩子 |
| `hit-settle-log` | L1 Gameplay | `on_damage`/`on_hit`/`on_settle` 真实结算日志 |

`rmod_new.py` 生成的脚手架默认是 L0 Host 示例；需要玩法框架时把 `sdk/runtime-mod/lib/{content,registry,mhgu}.lua` 复制到 mod 的 `lib/`（见 `mod-weapon`/`regdemo`）。

## 原生内容示例（三选一）

需要支持 [API §5.3.8](../../../docs/RUNTIME-MODS-API.md) 的 Relink 宿主。旧示例目录名保留，三端均由内置后端注册，不使用 Forge。可保留 `mhgu-sdk.nro` 和旧内容插件，但必须避让同一张表的 ID。三个示例内容相同，只启用其中一个。使用存档副本，启动后确认 `[rm] register_content <id>: registered (rc=0)`。Lua 版复制 `forge-bridge` 到 `runtime_mods/`，再把 SDK `lib/` 的 `registry.lua`、`content.lua`、`mhgu.lua` 复制到 `forge-bridge/lib/`。

另两版无需 Lua。从 Relink 根目录任选一条命令：

```sh
clang -O2 -fPIC -shared -Iruntime sdk/runtime-mod/examples/forge-content-c/main.c -o bridge.dll
clang -O2 -fPIC -shared -Iruntime sdk/runtime-mod/examples/forge-content-c/main.c -ldl -o bridge.so
clang --target=wasm32 -O2 -nostdlib -Isdk/runtime-mod/wasm -Wl,--no-entry -Wl,--export=rmod_init sdk/runtime-mod/examples/forge-content-c/main.c -o bridge.wasm
```

把产物和源码示例中的 `content.json` 放到 `runtime_mods/forge-content-c/`，把 `native.ini` 或 `wasm.ini` 复制为该目录的 `mod.ini`。Linux 将 `native = bridge.dll` 改为 `native = bridge.so`；WASM 需宿主启用 `RM_WASM=1`。示例用相同游戏 ID，不可共装。测试输出目录含故意损坏的输入，不可当作安装包。

### 怪物回调与音效测试源码

[Lua](../../../tests/lua_monster_mod.lua)、[WASM](../../../tests/wasm_monster_mod.c) 和 [Native](../../../tests/native_monster_mod.c) 是 `make test-runtime-mod RM_WASM=1` 同时加载的测试模组。它们使用不同的物种号，依赖测试宿主提供的帧数据，且故意触发错误验证隔离，**不要直接装入游戏**。实际模组的最小动作图、逐帧回调和音效用法见[大型怪物控制器](../../../docs/RUNTIME-MODS-MONSTERS.md)。

### 试玩 Cross Grip 和 Twin Arc（GU 1.4.0，离线）

1. 装备大剑，在道具箱「更改风格·狩技」选择 **Cross Grip**（60001）。两个槽可与已解锁、兼容的原版狩技 1..3 混用。在空槽按左右装备 **Twin Arc**（1001），X 卸下，空槽按 A 选择原版。
2. 任务中拔刀站定，按 **X+A** 起手；松开后在动画第 15..28 帧按 **A** 派生（本风格交换 X/A，配置中为 `x`）。
3. 狩技槽蓄满 100 后，在拔刀待机或起手第 20 帧起按对应槽的狩技指令。Twin Arc 在动画第 12、32 帧发动两次判定，只清空本槽。读档恢复选装，不恢复蓄力。

### 试玩工房质变和 Anchor Cut（同一示例）

1. 在商店购买 **Workshop Edge** 或用素材 100 生产。用素材 101 × 2 升到 Lv2，再用素材 102 派生为 **Workshop Branch**（31002）。
2. 工房 →「装备强化」→ Workshop Branch →「战灰」，选 **Anchor Cut** 并确认。再选「质变」→「魔力」：攻击从 110 变为 105，两孔变为零孔，命中和适用的炼金狩技积累 ×1.2。孔位不足会退珠，请先留出道具箱空间。
3. 装备这把武器和 **Cross Grip**，离线拔刀站定按 **ZR**。Anchor Cut 配置耗耐 90，第 23 帧开始判定，动作值 105，不消耗 Twin Arc 的狩技槽。回工房可分别卸下战灰和解除质变。

示例使用游戏已有动作片段，不附 HTS；自制 LMT、挥击补判、空中连段、弹道、SP 与 `sync` 字段见 [API §5.3.8](../../../docs/RUNTIME-MODS-API.md)。只在备份上试用，切换版本前备份整个存档目录，旧版可能拒绝 `custom_arts` 或 V3 武器参数。
