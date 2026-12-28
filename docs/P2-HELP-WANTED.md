# P2 预览版待补全的困境 / Help wanted（欢迎 PR）

> 对应预览版：`0.30.0-preview`（2026-12-28，第六版；上一版 0.29.0-preview；0.28.0-preview 已撤回；更早 0.27.0-preview / 0.26.0-preview / 0.25.0-preview）。**0.30.0-preview 已包含 0.29 之后的 PR #47–#55、Forge 上限 1024 与 #41/#48 清理；当前基线见下；下一次预览版待本页未完成项推进后构建。**这里如实列出 **还没做完 / 卡住 / 缺实机验证** 的部分，以及有意者可以怎样通过 PR 帮忙。
> 当前 master 基线（run207 后；0.30.0-preview 已发布；Forge 上限 1024/1022；内置内容 port 已清理；PR #54/#55 已合入）：`make ci` **1546 checks** 双后端 + audio-pack 57 + docs-links **92/0** + hit-settle-csv 7 + rmod_check **22**（`test_mhgu_ports` 已移除）+ test-layering + native-abi v17 + `test-settings-locale`（6）+ `test-gu-content` 379/379/384/0 hooks；`make leak-runtime-mod` **1299/0**（正常 1559/0）；`make test-settings-panel` 通过；宿主导出 **57 项**（0.26 时为 1025/945/34 项；0.27 新增上游 0.24.2 同步、PR #31–#36、内置原生内容注册、怪物控制器/观察、PCM 混音、run182/183；run187 新增内置字体与 `rm_native_ui_font_v1`；0.29 后 #47/#48/#49 新增 hit_detail、magnet_spike×2、monster_world、monster_combat）。
> 权威 API/规范：[RUNTIME-MODS-API.md](RUNTIME-MODS-API.md)；教程：[RUNTIME-MODS-GUIDE.md](RUNTIME-MODS-GUIDE.md)；路线图：[RUNTIME-MODS-ROADMAP.md](RUNTIME-MODS-ROADMAP.md)。

## 内置内容 ports / 转换器清理（run205，2026-12-28）

- PR #41 的内置 GU 内容 ports（`tonfa`、`magnet-spike`、`accel-axe`、`tarnished`、6 个极之型、6 个怪物包、`frontier-maps`/`mh4u-maps`、`frontier-equipment`、`mhgu-utilities`）、`ports` 内容字段与离线 converter 工具，以及 PR #48 的磁斩锤专用 API/事件/导出（`rm.magnet_spike_v1`、`rm.magnet_spike_command_v1`、`game.magnet_spike`、`rm_native_magnet_spike_v1`、`rm_native_magnet_spike_command_v1`、`RmMagnetSpikeV1`）已全部移除；审计与记录见 [`PR-AUDIT-GENERAL-API.md`](PR-AUDIT-GENERAL-API.md)。保留通用内容注册、自定义招式/狩技、怪物控制器/world/hit/飞行等通用 API。
- 待补：真实游戏逐项验证通用注册/自定义内容（不依赖内置 port）；若以后要做“外部内容包”，应按通用 API/独立 mod 方案设计，不再以核心 feature + 转换器内置具体武器/怪物。

## Forge 窄桥（`FORGE-COEXISTENCE.md`；0.27 之后）

**已做**：不做全量 Forge 桥；`rm_native_forge_v1` scoped companions（支持矩阵/限制/安全启动）见 [`FORGE-COEXISTENCE.md`](FORGE-COEXISTENCE.md)。run185 在 Linux 真实游戏验证了 companion `stage`/`DT_INIT init()`/`onLoad/onInit/onUpdate`/`forge_hook_create`（`main+0x67254`）/`stop`，修复标准 Forge 预设 `DT_INIT` 被误拒（原 `-4`）；同名全局插件返回 `-2` 不覆盖；`MHGU_DISABLE_FORGE=1` 安全启动不加载 Forge 插件、companion stage `-4`、正常到城镇。旧 SDK 内容共存见 API §5.3.8 / `runtime/gu/README.md`。
**仍缺（欢迎 PR/验证）**：
- `rm_native_forge_v1` 的 **Windows/Android/OHOS 真实游戏复测**（Windows companion 仅 PR #14 作者外部验证；本轮未复跑；Android/OHOS 未测）；按需扩展只读/ImGui 白名单（逐个插件评估，不做全 API）；NVN/TLS/静态 `init_array`/热卸载/回滚仍不支持。
- F1 **一键安全启动/停用全部 Forge 模组**按钮（当前 `MHGU_DISABLE_FORGE=1` 环境变量 + Forge-Mod 逐项开关）；RM/Forge 同点 hook 冲突提示。
- 旧 `mhgu-sdk`/`frontier_maps` 内容 → §5.3.8 的迁移清单/脚本（当前手工 + `forge-content-c`/`forge-bridge` 示例）。
- 标杆 parity：用 RM 重写 2–3 个热门 Forge 插件（任务标记、外观联动、装备 UI），记录功能/帧耗/行数对照（不得提交外部插件源码/资源）。
- 共享状态 Forge 侧写入适配器（`rm.shared_*` / `forge_snapshot.lua` 已有 RM 侧，Forge 侧仍外部）。
- **Forge 上限（run204）**：fork 已把 `MAX_MODULES` 128→**1024**（`MAX_PLUGINS=1022`）、kernel `MAX_REGIONS` 1024→**4096**；Linux 实机 1022 个 silent NRO 全部加载、第 1023 个报 `at most 1022 plugins`，游戏正常进 town（`evidence/p2/run204-forge-1024.txt`）。上游 PR #613（512/2048）仍 open；若上游合并需保持/对账。**仍未测**：512/1022 个真实带 hook/回调的 Forge 插件（hooks 2048、interp fns 1024、插件 guest 内存 140 MiB、每 scope gates 256 仍是独立上限，可能先成为瓶颈）；Android/Windows 实机；scoped 与全局混用至 1022。

## Shader/Render 接口 + 视觉同步参考（run190，0.27 之后）

**已做**：
- 可选 native 导出 **`rm_native_render_v1`**（`runtime/mod_native_render.h`；导出 46→**47**）：
  - **GLSL shader transform**：`shader_transform_add(api, user, fn)` 在宿主把游戏 NVN shader 翻译成 GLSL 后、编译前回调；参数 `stage`（VS/FS/CS）、`code_addr`、`code_hash`（FNV-1a 64）、可写 GLSL 缓冲（1 MiB）；返回 0 不变 / 新长度 / >cap 失败保原；链式；`shader_transform_remove`；`rmod_init` 中注册（首次编译前；已编译 program 不回改）。
  - **NVN route hook**：`route_hook(api, "nvn…", wrapper, &original)`；`rmod_init` 中提前注册时 host 预建 slot，游戏稍后 `nvnDeviceGetProcAddress`/`nvnBootstrapLoader` 拿到 wrapper；也可替换已解析路由；`original(cpu)` 转发；`route_unhook` LIFO；失败/卸载自动恢复；最多 64 条、每 mod 每路由 1 条；仅 `nvn*`。辅助：`nvn_args(cpu, "iiiil", x[16], f[8])`（如 DrawElements `iiiil`、BaseVertex `iiiili`）、`arg_u32/arg_f32`、`ret_u32/ret_u64/ret_f32`。
  - 实现：`runtime_mod.c` + `dispatch.c`（`hle_route_replace/restore` 原子 slot）+ `nvn/vulkan/exec.c`（VS/FS/CS 编译前变换）+ `nvn/nvn_args.c`/`main.c` 绑定；headless 测试不链接 dispatch/nvn_args。
  - 验证：`test_render_api`（+14 checks；错误路径/辅助函数/假 nvn_args 桥）、`test_native_abi`（`RmNativeRenderV1` 88B/偏移）、`native_p4_mod` 真实 native fixture 解析导出/错误路径；真实游戏 run190：VS/FS transform 生效并编译、`nvnCommandBufferDrawElementsBaseVertex` wrapper 转发 50 万+次画面正常。
- **视觉同步参考补全**（外部 `MHGURecomp-Multiplayer-Visual-Sync` 为 Forge 插件，不用 shader；它 hook 的渲染/模型函数与本仓库缺的骨架/actor 辅助已补）：
  - 命名点：`game.model.draw_model`（0xb3b124）、`game.model.pose_a`（0xb55c84）、`game.model.pose_b`（0xb56aa0）、`game.actor.draw`（0x739da4）、`game.item.effect`（0x4fafc4）、`game.model.start_clip`（0xb54640）。
  - `sdk/runtime-mod/lib/model.lua`：`kind_index/kind_words/set_kind_words/set_joint_words/root_words/set_root_words/skeleton/apply_skeleton`（kind map +0x498、record 160B/posed +0x10、root +0xb0）；`actor_for_slot/local_slot/actor_for_local/actor_parts`（sPlayer +0x1c+4*slot；actor+0x2384[0..8] 部件模型；id 0=actor 自身）。
  - 实机 run190：frame1500 `draws=52288/actor.draw=51633/pose=6911/start_clip=55`；`probe TOWN actor=203096448 path=player\mod\f\pl734\f_body734 parts=9 kinds=19 root_words=16 apply=19`；town 前（存档选择/预览）`local_actor=nil`，town 内 `slots=…/nil/nil/nil`。
  - 外部视觉同步 Forge 插件单独实测：`mirror init base=00200000 start_clip=00b54640 draw=1 eval=1/1 fx=1 actor=1`、`channel open port=47350 mod=8`，城镇正常；双端真实同步未测。
- 文档：`RUNTIME-MODS-API.md`（M5-5 + §9 + model 辅助 + 命名点）、`RUNTIME-MODS-NATIVE-ABI-POLICY.md`（`rm_native_render_v1`）、`RUNTIME-MODS-GUIDE.md` §7.4.2、`ANIME-TOON-COMPAT.md`/`FORGE-COEXISTENCE.md` 注记、证据 `run190-render-shader.*`/`run190-visual-sync-forge-load.*`。

**仍缺（欢迎 PR/验证）**：
- ~~代理模型/资源 API~~：**已做并验证可见（run192）**——`rm.proxy_*`/`rm_native_proxy_v1` 三端开放；资源加载/初始化/骨架写入/绘制/销毁实机跑通，帕利科代理副本在真实 Palico ctx 中可见（900 次绘制无错误）。玩家 body 代理绘制调用成功但截图中未单独辨认；真实多玩家/Windows/Android 未测。
- ~~LDN/vsock 广播网络 API~~：**已做**（run191，`rm.net_ldn_*` / `rm_native_net_ldn_v1`；双实例/跨机器交付仍未实测）。
- **道具效果调用/重放 helper**：`game.item.effect` 命名点可挂钩；但“保存参数并在远端重放一次原函数”还需 `rm.guest_call`/native `guest_call_ex` 手动封装（未正式化）。
- **shader/route 接口边界**：仅 native；GLSL 须保持原 shader 绑定/varying 接口（新增/删除绑定不支持）；变换只影响首次编译前注册的 shader；未做面向新几何的自定义 GLSL pipeline（scene 仍固定 host shader，可走 route hook 接管 NVN）；compute 路径未实机；未与 Anime Toon 10.x 同场实测（Anime Toon 仍走自己的 hle/guest-patch 路线；其路线现可迁到 `rm_native_render_v1`，但未移植/验证）。
- 视觉同步真实双端/多玩家、不同 mod 组合、Windows/Android 实机未测；本次只验证单机加载、hook 与渲染/模型接口。

## PR #54/#55 合入（run206，2026-12-28）

- **#54（Akumi-xu）**：V2 怪物控制器可选**关节变换与相机快照**：`controller.pose_joints`（≤64 个 0..254，需 `actions`）→ `rm.monster_pose_v1()`/`rm.POSE_CAMERA`、`rm_monster_pose_v1`、`rm_native_monster_pose_v1`（动态查询；导出 55→**56**）。每 tick 只读仿真姿态（世界轴+原点+mask）与可选相机（eye/up/target/near/far/aspect/宿主调整后的垂直 FOV），终结动作期间继续采样，不重启攻击/回执/命令；ABI 17/RmHostApi 不变，声明时 GU packet 6076→9228（未声明旧长度不变）。
- **#55（Akumi-xu）**：PCM 可选叠加峰值保护 `RM_PCM_SET_MIX_GUARDED`（11；沿用 `RmPcmMixConfigV1`/`rm_pcm_command`/Lua/WASM，无新导出/ABI）；先混 GU/普通/旧总线，再按槽位处理保护总线；按 5.1 前置左右与立体声下混逐样本联动衰减（约 5 ms 恢复、考虑正负相消），不重写已混信号、不修复既有过载；旧宿主可回退 `SET_MIX`。
- 冲突处理：`sdk/runtime-mod/rmod_check.py` 保留 run205 清理后的 KNOWN_API（无 magnet）并加入 `monster_pose_v1`；`POSE_CAMERA` 自动合并。
- 验证：`make -j12`；`make ci` **1546 checks** 双后端（+1）；`test-runtime-pcm`（Guarded PCM）通过；`test-gu-content` 371/371/383/0；`test_rmod_check.py` 22；`test-native-abi`、layering、docs 92/0；导出 56；`make leak-runtime-mod` 1546/0 正常 / 1298/0 skip-WASM。实机依据来自作者 Windows 60fps 离线任务（pose 52 关节/相机/终结姿态；PCM 全程峰值 −0.34 dBFS、压力测试 3→0 越界）与 Android ARM64 编译；本机未跑 Windows/Android 真机或联机。证据 `evidence/p2/run206-pr54-pr55.txt`。

## 清理 PR #41/#48 遗留（run205，2026-12-28）

- 删除 `runtime/gu/src/ports/`（254 文件）、`sdk/runtime-mod/converters/`（import_ports/ports.json/plugins/frontier 工具）、`tests/test_mhgu_ports.py`、`tests/gu_ports.py`、`tests/gu_content_replay.py`、`test-gu-replay`；`runtime/gu/Cargo.toml` 去 14 个 port features，`ports` content 字段移除（根字段 16→15）。
- 删除 #48 磁斩锤专用接口：`game.magnet_spike`、Lua/WASM `magnet_spike_v1`/`magnet_spike_command_v1`、native `rm_native_magnet_spike_v1`/`rm_native_magnet_spike_command_v1`、`RmMagnetSpikeV1`/`RM_MS_*`、`gu:magnet_spike`、伤害数字/`gu_hud` HUD 桥；导出 57→55；WASM 事件号 15 移除。
- 保留通用 API：#48 monster world/hit_detail/flight/probe/target/controller、#49 combat reports、#25/#27/#30/#34 通用内容/自定义招式/狩技/工房/怪物回调、#45/#46/#47 通用着色器/场景/HUD。
- 验证：`make -j12`；`make test-gu-content` 通过（371/371/383/0 hooks）；`make test-runtime-mod` **1545/0** 双后端；`make test-rmod-sdk`（`test_rmod_check.py` 22）；`make test-native-abi`、`test-layering`、`test-settings`/`panel`/`locale`、`test-cheats`、`make ci`；docs 92/0；清理后实机城镇冒烟（`evidence/p2/run205-cleanup-*`）。详见 `PR-AUDIT-GENERAL-API.md`。

## Forge module/plugin 上限 1024（run204，2026-12-28）

- **改动**：`runtime/rt.h` `MAX_MODULES 128→1024`（Forge 插件上限 `MAX_PLUGINS = 1022`）；`runtime/kernel.c` `MAX_REGIONS 1024→4096`（`_Static_assert(MAX_REGIONS >= 3 * MAX_MODULES + 128)`；每 module 3 regions）；`runtime/forge.c` 修正过期 hook 满错误文案。未改 `MAX_HOOKS 2048`、`MAX_INTERP_FNS 1024`、`MAX_KEPT 2048`、插件 guest 内存 140 MiB、scoped gates 256。
- **验证**：Linux 实机（`.work/forge-limit` 本地 silent NRO 夹具，不提交）：改造前 130 个 → 126 loaded + 4 skipped；改造后 1023 个 → **1022 loaded** + `p1023: skipped, at most 1022 plugins`（1 条），无 `too many regions`/`FATAL`；Forge 加载 1022 个约 156 ms；城镇正常（`run204-forge-1024.png`）；`Runtime Mods: 0 loaded, 0 failed`。证据 `evidence/p2/run204-forge-1024.txt`、`run204-forge-1024.log.txt`、`run204-forge-130-baseline.log.txt`。
- **未验证**：512/1022 个真实带 hook/回调插件；hooks/interp/内存上限；Android/Windows；长时帧率；下一次预览版需重建。

## 内置内容 port 与单武器接口清理（run205，2026-12-28）

- 按 PR #51 判定标准审查往期 PR 后（详见 [`PR-AUDIT-GENERAL-API.md`](PR-AUDIT-GENERAL-API.md)），已**清理**：#41 内置 GU 内容 ports（`runtime/gu/src/ports/` 254 文件、Cargo features、`ports` content 字段、伤害数字/`gu_hud` 通道、`sdk/runtime-mod/converters/` 离线管线、`tests/test_mhgu_ports.py`/`gu_ports.py`/`gu_content_replay.py`、`test-gu-replay`）与 #48 磁斩锤专用 API/事件/导出（`game.magnet_spike`、Lua/WASM `magnet_spike*`、native 2 导出、`RmMagnetSpikeV1`/`RM_MS_*`；导出 57→**55**）。#42 离线导出随 `converters/` 一并移除。
- 保留：#48 通用 monster world/hit_detail/flight/probe/target/controller 等 API、#49 通用扩展、#25/#27/#30/#34 通用内容/战斗注册；`ports` 不再是 content 字段。
- 验证：`make ci` **1545**（−14）、`test-gu-content` **371/371/383/0**、`test_rmod_check.py` **22**、`rmod_check` 0/0、导出 55、docs 92/0；清理后实机城镇冒烟见 `evidence/p2/run205-cleanup-*`。后续类似 PR（内置具体内容/单武器专用 API）默认拒绝；新内容走通用注册/独立 mod。

## PR #47/#48/#49 合入（run203，2026-12-28）

- **#47（slamacraft）**：WASM 前景 HUD 绘制（`rm_wasm_hud_*`；文档/示例/测试；`e0eefbf3`）。
- **#48（a3905579045-alt）**：怪物控制器扩展（动作 10–26：THREAT/VITALS/PART/ZONE/AILMENT/IMPACT/FOLLOW/STAGE_BREAK/HURT_BONE/CAMERA/SYNC/REINFORCE/RELOCATE/WITHDRAW/FLIGHT/PROBE/TARGET）、磁斩锤状态/指令、world 快照/事件、Frontier 导入工具/离线绑定、4 个新导出（hit_detail、magnet×2、monster_world）；导出 52→56（`4125e7e8`）。
- **#49（Akumi-xu）**：opt-in 怪物战斗回执（`combat:true`、`rm.monster_combat_v1`/`rm_monster_combat_v1`/`rm_native_monster_combat_v1`）、4 个新动作（POSE_PAIR=**27**、AIR_STEP=**28**、REACTION_GUARD=**29**、GRIP_JOINT=**30**；PR 原为 10–13，与 #48 冲突后重映射）、`jump_slain` 新键 `{move,impact,gravity,speed}`（`air_slain` 保持 #48 数字 move ID）、`on_slain` 多段、`AIR_STEP`/`FLIGHT`/`FOLLOW` 每帧互斥、`combat` 合计复用世界事件伤害入口、`impact_from`/`pose_track`/`grip_slam.gravity`/`strike`+`carry`/`elemental_damage`/`grip_pose`；与 #48 在 13 文件冲突，先本地合并旧 head，作者随后推送 rebase 合并提交 `8c18cf3c`，master 再次合入作者最终语义（`evidence/p2/run203-pr49-merge.txt`）。
- **验证**：`make ci` **1559 checks**（LuaJIT+Lua54；+85）含 native-abi、layering、docs 91/0、audio 57、rmod_sdk（rmod_check 23、mhgu_ports 25 含 1 skipped、pack/new/audit/list/hit-settle、examples 全 0 error）、runtime-mod 双后端、mod-shaders、touch-buttons、settings-locale 6；`make leak-runtime-mod` **1559/0** 正常 / **1299/0** skip-WASM；`make test-gu-content` 379/379/384/0 hooks；`make test-settings-panel` 通过；导出 **57**；`test_gu_content.c` monster_exchange 覆盖 actions-only/world-only/full/坏 combat instance/size/截断。
- **未完成/风险**：合并后**未跑真实游戏狩猎**（PR 作者在 Windows x64 用 Lunagaron 单机验证；本机 Linux 只做编译/无头/嵌入 GU 测试）；`air_slain` 双形态、`combat`/`elemental_damage`/`pose_pair`/`air_step`/`reaction_guard`/`grip_joint` 实机全流程、Android/联机待复验；`make test-gu-replay` 因缺 `verify_equipment_registry` 模块本地跑不了（既有目标，CI 不含）；下一次预览版（Linux/Windows/Android）尚未构建，需重新 `VERSION`/tag/发布。

## 虚拟按键/触摸 API 通用化（run201，2026-12-28；0.28 已撤回，0.29 重新发布）

- **背景**：0.28 的虚拟按键只有 `down/pressed/visible`，做不了轮盘/滑块/摇杆；`visible=false` 又同时禁用命中。按“API 必须通用、不能局限”撤回 0.28（release+tag 删除）并升级：
  - `spec` 新增 `hit`（默认 true）与 `visible` 分离：`visible=false,hit=true`=隐身触控区（模组 HUD 自绘）；`visible=true,hit=false`=仅展示。
  - `state`：`down/pressed/released/canceled/visible/hit/inside/pointers/x/y/start_x/start_y/dx/dy`（沿读取后清零；多指/主指针；`dx=(x-start_x)*aspect, dy=y-start_y`）；捕获后指针任意移动，松开任意处释放；菜单/输入/聊天/编辑/FocusLost → canceled。
  - **原始触摸/指针流**：`rm.touch_points()`/`rm.touch_events(max)`（Lua）、`rm_touch_points/events`（WASM）、`rm_native_touch_stream_v1`（24B/32B/36B）；真实手指 + 桌面左键；10 指针/64 事件环；`dx/dy` 高度单位。虚拟按键捕获时原始流仍收到同一指针。
  - Native 虚拟按键 `rm_native_touch_button_v2`（40B abi=2；spec 56B；state 40B；0.28 的 v1 移除）；导出 50→**52**。
- **验证**：`test_touch_buttons.c`（轨迹/沿/多指/鼠标/隐身/仅展示/原始流 64 环）+ `make test-touch-buttons` 纳入 CI；无头 **1474**（+3；`touch-button-test` 隐身轮盘按钮 + `touch-stream-test` + native/WASM fixture + ABI）；`make ci` 1474、leak **1474/0** 正常 / **1283/0** skip-WASM、gu、`test-settings-panel` 通过；导出 52。真实游戏 run201（Linux town，本地轮盘探针不提交）：隐身触控区 `visible=false,hit=true,size=0.8` + HUD 自绘轮盘；鼠标按下→`OPEN raw_points=1 raw_events=1`→右上 `dx=0.12 sector=right`→上 `dy=-0.13 sector=up`→F12 截图（`run201-wheel.png`，无宿主按钮、扇区高亮）→松开 `CLOSE sector=up`；证据 `evidence/p2/run201-*`。
- **未验证/边界**：Android/OHOS 真机多指/触屏（本机无头 finger 捕获 + 桌面鼠标实机）；WASM/native 实机；与内置触控/菜单手势重叠；64 事件溢出丢最旧；按钮坐标按窗口比例不随 4:3 黑边对齐；`touch_events` 需每帧读（否则丢最旧）。
- **下一步**：已在 0.30.0-preview 包含（#47/#48/#49 通用部分 + #50/#52–#55 + Forge 1024 + #41/#48 清理）；0.29.0-preview 是合并前历史版。

## 虚拟按键 API（run199，2026-12-28）

- **新增**：Lua `rm.touch_button_add/set/remove/state`；WASM `rm_touch_button_*`；native 可选导出 `rm_native_touch_button_v1`（40B、abi=1、导出 50→**51**；`runtime/mod_native_touch.h`）。模组注册屏幕按钮（窗口比例 `x,y`、`size` 直径/窗口高、`opacity`、`visible`、`label`、`buttons="A"/"X+A"/"ZL"...`、`id`）；宿主绘制（触控风格、F12 截图可见）并路由 Android/OHOS 手指 + 桌面左键；按下时 `buttons` 作为 scripted 手柄输入进入游戏/动作层/`rm.input_*`；`state` 返回 `down/pressed/visible`（pressed 为读取后清零的沿）；每模组句柄、卸载自动清理；菜单/输入/聊天/编辑/FocusLost 释放；独立于 `[Touch] Enable`。
- **实现**：`runtime/touch_buttons.c/.h`（纯逻辑）；`host_input.c`（手指/鼠标路由 + `b/script_b` 注入 + `host_input_scripted_held`）；`touch_hud.cpp` `touch_buttons_draw()`；`overlay.cpp` 绘制条件；`runtime_mod.c` 句柄/owner/native 导出；Lua/WASM 包装；`rmod_check` KNOWN_API；`remove_mod_bits` 清理。
- **验证**：`make test-touch-buttons`（C 单测）通过并纳入 `make ci`/workflow/`scripts/ci.sh`；无头 `test-runtime-mod` **1471**（+17；Lua fixture + native/WASM fixture + ABI 40/56/16B）；`make ci` 1471 双后端、`test-mod-shaders`、audio 57、docs 91/0、hit-settle 7、rmod_check 22、test_mhgu_ports 20、settings-locale 2+6、native-abi/layering；leak **1471/0** 正常 / **1280/0** skip-WASM（valgrind 0/0）；gu-content 376/376/381/0；`test-settings-panel` 通过；导出 51。
  - Linux 实机 run199（town，本地探针不提交）：注册 `VBTN ZL`/`R`；鼠标点按→`vbtn state down=true pressed=true ... gameZL=true` / `h2down=true gameR=true`，松开归零；F12 截图可见两按钮，R 按下触发游戏连接菜单；`evidence/p2/run199-vbtn*`。
- **未验证/边界**：Android/OHOS 真机多指/真实触屏（本机无头 finger 捕获 + 桌面鼠标）；WASM/native 实机；与内置触控/菜单手势重叠的实机；图标/摇杆/连发/长按/回调（用轮询或绑定游戏键）；`buttons` 不含键盘/鼠标/自定义动作名；坐标窗口比例不随 4:3 黑边对齐。
- **下一步**：0.30.0-preview 已包含（run207）；见 run203/run206/run207。

## 画面比例自适应（1:1..10）+ 4:3 模组（run198，2026-12-28）

- **宿主/启动器**：画面比例下限 16:10→**1:1**（`AspectRatio`/`MHGU_ASPECT` 0.5..10，Auto 跟随窗口/屏幕比例；>10 钳到 10；HUD 在 1:1 仍可用）；**F1 → Display → Aspect ratio** 预设 `Auto / 4:3 / 16:10 / 16:9 / 21:9 / Custom`（Custom 0.05 步进可设 5:4=1.25、3:2=1.50、32:9=3.55 等）；新增 RM manifest `[mod] startup_aspect`（启动前扫描已启用 mod；`MHGU_ASPECT` 优先；非法值报 `bad startup_aspect`）；4:3 只是其中一种比例，奇怪屏幕比例用 Auto/预设/Custom。
- **4:3 模组 `aspect-43`**：**按用户要求不提交到仓库/发布包**，单独交付到用户下载目录（`~/Downloads/aspect-43/`、`aspect-43.zip`；供转交他人）；仓库只含宿主能力、测试、文档与证据。
- **验证**：无头 `test-runtime-mod` **1454**（+4；`test_startup_aspect`）；`test-settings-panel`（F1 Display 行）与 `test-settings-locale` 通过；`make ci` 1454 双后端、`test-mod-shaders`、audio 57、docs 91/0、hit-settle 7、rmod_check 22、test_mhgu_ports 20、settings-locale 2+6、native-abi/layering；leak **1454/0** 正常 / **1263/0** skip-WASM；gu-content 376/376/381/0；导出 50。Linux 实机 run198：4:3 模组/配置/窗口（960x720 居中 1.332；quest 内容框 1.335 HUD 完整；1024x768 铺满）；**Auto 奇怪比例**：5:4 → shape 1.250、1:1 → shape 1.000（HUD 可用）、16:10 → shape 1.600；截图/日志 `evidence/p2/run198-*`。
- **未验证**：Windows/Android/OHOS 真机；触控布局在 5:4/1:1/4:3 下的位置；装备/商店/过场/FMV；FSR/HDR+窄比例；F1 预设的实机鼠标/手柄点击（headless `test-settings-panel` 通过）。
- **后续**：虚拟按键 API（移动端触屏）已完成 run201；0.28 撤回，0.29.0-preview 重新发布；0.30.0-preview 已包含 #47–#55、Forge 1024 与 #41/#48 清理（run207）。

## PR #46 合入：native scene 逐片元边缘光（run197，2026-12-28）

- **已合入**：Akumi-xu `b2a83a47` → `5e5e4b50`（+188/−17、7 文件）；新增可选 `RmSceneRimV1`（`rm_native_scene_submit_v1` 提交；flags 恰为 `ADDITIVE|INDEXED|RIM`；uv 有符号八面体视角法线；`rgb*alpha*gain*(1-|N·V|)^power`；不写深度/目标 alpha）；ABI 17/992 与 28B 顶点布局不变、无新宿主导出（仍 50）；旧宿主/非法参数/超预算拒绝整批；纯 RIM 队列走 sampled-depth 过滤 pass（`abs(z-depth)>tol` 丢弃），混合/旧队列走普通附件深度测试；`scene_fx` pipeline cache 键加 `rim`、push constant 扩到 28B（range 32B 内）。
- **验证**：合并后 `make ci` **1450** 双后端（+24，PR46 `test_native_scene_rim` 等）+ `test-mod-shaders` + audio 57 + docs 91/0 + 其余；leak **1450/0** 正常 / **1259/0** skip-WASM；gu-content 376/376/381/0；导出 50。Linux 实机 run197（本地 native 探针，不提交）：纯 RIM 队列 `filtered depth edges` + 悬空四边形被 sampled-depth 保护丢弃（截图无叠加）；混合队列 `9 vertices in 2 batches` + 可见白色加法边缘光（`run197-pr46-rim.png`）；`rim submit rc=0 (sizeof RmSceneRimV1=56)`。**未验证**：Linux 上 sampled-depth 贴合已有表面的可见边缘光、4×MSAA、Android 设备/多人；作者 Windows 已测 1×/4× 与旧宿主回退。
- 证据：`evidence/p2/run197-pr46-merge.txt`、`run197-pr46-rim.png`、`run197-pr46-sampled-discard.png`、日志。

## PR #45/#44 合入与整合（run195/196，2026-12-28）

**已合入**：
- **PR #45（Daozaa，文件式 shader stage，`9d0acd4a`）**：`shaders/<shader-id>.<vert|frag|comp>.<after|replace>.glsl`，内容寻址 ID；`relink_shader()`/`relink_stock_main()`；保留 stock 声明；binding/编译失败自动回退；Lua/WASM/native 通用。整合：`test-mod-shaders` 已接入 `make ci`/`.github/workflows/ci.yml`/`scripts/ci.sh`；文档 `RUNTIME-MOD-SHADERS.md` + API 交叉说明；与 run190/194 顺序（native/脚本先改 stock → 文件 stage 包装 → debug/HDR/FSR/编译）已核对。实机 run195：`.after` 红（中心 RGB `(100,26,19)` vs 正常 `(101,105,79)`）、`.replace` 绿（约 `(42,109,31)`）均整屏可见；同场 `rm.shader_patch` 也 applied、无错误。**可见 shader 修改已验证**。
- **PR #44（Akumi-xu，通用怪物控制器接口，`a00dc9dc`）**：动画关节局部点 offsets、`ACTION_HIT_ZONE/BREAK_HP/TRAP_BONUS`、`CONTROL_GRIP_TUMBLE`/`HUNTER_GUIDED`/`HUNTER_STUNNED`、`encounter.enraged_attack`、`rewards.min_stage`/`any_part`、`wide_moves`（2–1024 节点）、`grip_frames`/`grip_hits`/`grip_slam`/`drop_watch`；ABI v17/992 与 observation/command 布局不变。私有控制器只是作者验证载体；接口面向所有控制器作者，文档+拒绝用例+Lua/WASM/GU 测试齐全。未验证：Android 设备/多人/作者私有控制器实机复现。
- 合并后基线：`make ci` **1426** 双后端 + `test-mod-shaders` + audio 57 + docs **91/0** + hit-settle 7 + rmod_check 22 + test_mhgu_ports 20 + settings-locale 2+6；leak **1426/0** 正常 / **1235/0** skip-WASM；gu-content 376/376/381/0；导出 50。证据 `evidence/p2/run195-pr45-*`、`run196-pr44-merge.txt`。

## Shader/Render 扩到 Lua/WASM：脚本 shader override/patch（run194，0.27 之后）

**已做**：
- Lua：`rm.shader_override(stage, code_addr, glsl)`（整体替换该 shader 的翻译后 Vulkan GLSL；1..1MiB；`code_addr=0` = 该 stage 全部）、`rm.shader_patch(stage, code_addr, old, new[, {all=true}])`（子串替换 old 1..64KiB → new 0..64KiB；默认第一处）、`rm.shader_clear(handle)`；stage 0=VS/1=FS/5=CS；可在 `rmod_init` 注册（早于首次编译）；模组卸载/回滚自动清理。
- WASM：`rm_shader_override(stage, code, source, len)`、`rm_shader_patch(stage, code, old, old_len, new, new_len, all)`、`rm_shader_clear(handle)`。
- 与 native `rm_native_render_v1` 共存：同一 `rm_render_transform_glsl` 入口，脚本 action 先按注册顺序应用（override/patch；可链式叠加），再调用 native GLSL 回调；之后照旧 HDR wrap / FSR / `MHGU_GLSL_OVERRIDE`。无新宿主导出（仍 **50** 项）。
- 发现 shader：`MHGU_SAVE_GLSL=1` 启动 → 翻译后 GLSL 写到 `<cwd>/build/glsl/<code>_<vs|fs|cs>.glsl`（文件名前缀即 `code_addr`；从 `build/` 启动即 `build/build/glsl/`）。
- 无头：`test-runtime-mod` **1420/0**（+11；`shader-script-test`：patch + wildcard patch + override + 不匹配 + clear 后失效；错误路径；WASM fixture；`rmod_check` KNOWN_API）；`make ci` 通过、leak **1420/0** 正常 / **1235/0** skip-WASM、gu OK。
- 真实游戏 run194（town）：`shader-probe` 纯 Lua 在 `rmod_init` 注册 `patch(1, 0x7af34100, ...)` 与 `override(1, 0x7af72800, <dump 原文+注释>)`；宿主日志 `[shader] mod script override: stage 1 code 7af72800 -> 5145 bytes`、`[shader] mod script patch: stage 1 code 7af34100 (1 occurrence, 4564 bytes)`；frame1200 `clear=true/true`；无 shader/render/hook error，城镇截图正常。
- **边界/未验证**：脚本只做静态 override/patch（无编译期脚本回调；回调/任意 GLSL 逻辑仍用 native `rm_native_render_v1`）；必须保持原 shader 的 uniform/纹理/attribute/varying 接口（不可增删绑定）；`clear` 不影响已编译 program；所选 shader 在最终镜头无明显可见变化，脚本改色/描边的**可见画面效果**未单独验证；compute 路径未实机；route hook 仍仅 native；Windows/Android 未测。

## 道具效果调用/重放（run193，0.27 之后）

**已做**：
- `rm.call_point(name, args[, {original=true}])`（Lua，`args` 0..8 个 u32，返回 r0 或 nil,err）；WASM `rm_call_point(name,name_len,args*,argc,original,out*)`；native 可选导出 `rm_native_call_v1`（24B，导出 49→**50**）：`call_point`/`call_addr(api,name/addr,args,nargs,original,out)`。
- `original=true`（默认）绕过入口所有 hook（RM/Forge/端口），用于重放捕获的参数而不重入自己的 AROUND；`original=false` 走正常 hook 链。仅游戏线程（hook/`host.frame`）可用；最多 8 个整数参数；浮点/双精度未支持（道具效果 4×u32 已实测）。
- 实现：`runtime_mod.c` `rm_host_guest_call_original`（`fnhook_call_original` + `t_guest_cpu` 上下文）/`rm_host_call_point`；`runtime/mod_native_call.h`；Lua/WASM 包装；`rmod_check` KNOWN_API；`test_native_abi` 24B。
- 实机 run193（quest 101；`MHGU_QUICKHUNT=101` + `wheel -1`×2 选道具 + `act ItemUse 4`）：`game.item.effect` 层面捕获 `actor=0c0f3220 slot=0 args=00200001/00200001/00000000`；`call_next` 得 result=0；
  hook 内 inline replay 与 `host.frame` 延迟 replay（`original=true`）均 result=0、`events_after=1`（未重入）；第 2 次触发后 `original=false` → `events_after=3`、`itemfx #3 in_replay=true`；截图任务内用药正常。日志/截图见 `evidence/p2/run193-itemfx-replay.*`。
- 无头：**1409 checks**（+4；`call-point-test` fixture 在 `host.frame` 里测 original=true/false、未知点名、9 参数；native/WASM fixture；ABI）；`make ci`/leak **1409/0** / **1224/0** / gu OK。
- **未验证**：真实双玩家 ITEMFX 同步（本质仍需双实例 LDN + 同步协议实现/测试）；WASM/native call_point 实机；浮点参数/超过 8 参数函数；Windows/Android。

## 代理模型/资源 API（run192，0.27 之后，已验证可见）

**已做（路径跑通 + 帕利科副本可见）**：
- 三端 `rm.proxy_*` + native `rm_native_proxy_v1`（48B、导出 49）：`create(name[, {type,deps}])` → `ready(h)`（轮询 `get_resource` 资源 `+0x50 & 1`；`0x9396a8`→`0x939da4`；校验 `+0xf0==res && +0x490!=0`）→ `model(h)`（guest 0xfd0 模型，可配 `model.lua` `skeleton/apply_skeleton/root/kind/masks`）→ `draw(h, ctx[, masks])`（`0x93b124`）→ `destroy(h)`（`0x93992c` + `0x887660` 释放资源）；每 mod 8 句柄、最多 4 依赖；`remove_mod_bits` 自动清理；ready/draw 仅游戏线程（hook/host.frame），create/destroy 可 rmod_init。
- 实现 `runtime/runtime_mod_proxy.c` + `runtime/mod_native_proxy.h` + Lua/WASM 包装 + `model.lua` `masks/set_masks`；`rmod_check` KNOWN_API；`test_native_abi` 48B。
- 无头：**1403 checks**（+3），`proxy-api-test` fixture（create/model/ready pending/draw 未 ready 错误/destroy/带 type+deps）；native/WASM fixture；`make ci` 通过、leak **1403/0** / **1218/0**、gu OK。
- 真实游戏 run192：玩家 body 资源（同资源指针、joints=19、kinds=19、apply=19）与帕利科资源 `otomo\mod\ot147\o_body147`（同资源指针、joints=14、apply=14）均 `create→ready→apply_skeleton→draw→destroy` 成功；`proxy_draw` 进入 `game.model.draw`（hook 命中）；`proxy_destroy=true`。
- **修正与可见验证**：早先“不可见”是测试 helper 误用：(1) `model.float_from_u32` 是**读地址**的旧接口，矩阵词值被当地址传入 → 平移被写成绝对值 1.5/4.0（落原点附近）并产生大量 unmapped 日志；应使用新增 `model.float_from_bits` / `bits_from_float` / `shift_words(words,dx,dy,dz)`。(2) 帕利科/NPC/extra 模型没有 hunter kind map（+0x498），不能 `skeleton/apply_skeleton`；应使用新增 `plain_skeleton/apply_plain_skeleton` 按 joint 索引读写 +0x494 数组。修正后（基类 vtable、+1.5 x 平移、真实 Palico draw_model ctx）：**画面出现第二个帕利科**（`run192-proxy.png`/`-crop.png`；左代理副本、右原帕利科），`P drawn=900`、unmapped=0；同时玩家 body 代理 `B drawn=900`（19 joints，截图中未单独辨认）。`plain_skeleton/shift_words` 等已加无头 `model-point-test` 断言（1405 checks）。
- **仍未做**：道具效果重放 helper **已做（run193，`rm.call_point`/`rm_native_call_v1`，quest 101 实测）**；真实多玩家同步/双实例 LDN 交付未测；Windows/Android 实机；玩家 body 副本的单独可见确认（可选）；Lua/WASM shader/render（下一步）。
- 边界：真实多玩家同步未测；destroy best-effort（teardown 无 CPU 时只释放 guest 存储）；ready/draw 需游戏线程（hook/host.frame）。

## LDN/vsock 虚拟局域网广播网络（run191，0.27 之后）

**已做**：
- 三端 `rm.net_ldn_*`（Lua/WASM）与 native 可选导出 `rm_native_net_ldn_v1`（getter、48B、导出 47→**48**）：在游戏 vsock/LDN 虚拟网络上开 UDP socket（外部视觉同步插件用 `_ZN2nn6socket*` 的同一链路；`rm.net_*` 仍是宿主 OS socket）。
  - Lua：`rm.net_ldn_open([port]) -> handle, bound_port`；`rm.net_ldn_send(h, data)`（广播到绑定端口）；`rm.net_ldn_sendto(h, "a.b.c.d", port, data)`；`rm.net_ldn_recv(h, max) -> data, from_ip, from_port`（非阻塞；无包返回 nil）；`rm.net_ldn_close(h)`。
  - WASM：`rm_net_ldn_open/send/sendto/recv/close`（`rmod_wasm.h`；recv 暂只返回数据长度）。
  - Native：`RmNativeNetLdnV1{open,send,sendto,recv,close}`，recv 返回发送方 IP/port（`>=0` 字节/0 空包/-1 无包/-2 错误）。
  - 实现：`runtime/net/ldn_mod.h` + `vsock.c`（`vsock_host_*`）+ `runtime_mod_net.c` 句柄表（每 mod 16 个；`remove_mod_bits` 自动关）+ `main.c` 绑定；headless 不链接 vsock（假 ops 测试）。
- 验证：`test-runtime-mod` **1400**（+7；`test_net_ldn_api` + `net-ldn-test` fixture 走真实 Lua 路径、假 ops 断言广播 dst `ffffffff:47350`/单播 `7f000001:1234`/recv 来源 `169.254.1.2:47350`）；native/WASM fixture 错误路径；`test_native_abi` 48B 断言；真实游戏 run191：`open(47350)=1`、`send=4`、`sendto=6`、`recv=nil`（单机离线无大厅）、`close=true`，town 画面正常（`evidence/p2/run191-ldn-net.*`）。
- **未验证**：双实例/真实 LDN 联机的跨进程广播交付（需大厅/双实例自动化；底层即游戏自己的 `ldn_send`/`vsock_deliver` 路径）；Windows/Android 实机。
- 边界：`send` 返回长度不代表有对端接收（离线时 `ldn_send` 丢弃）；无认证/加密，同 LDN 信任域；广播会回送本机 socket（需自过滤，如 MSYNC 的 mod_id/slot）；payload ≤65504。

## 怪物共享命中、优先级与地形查询（PR #43，run189，0.27 之后）

**已做**：合并 PR #43（Akumi-xu；`26cabc16`；26 files +800/−32，含 GU Rust、host C/Lua/WASM、测试/文档；无游戏资产/私有控制器）：
- `group`（flags 位 8..15）让同实例同动作的多个显式攻击共享首个有效 GU 攻击序号（同 tick 交接、RESHAPE 保留、动作切换/受击重置、空 tick/新动作断开）；`priority`（位 16..23）在 GU 前插语义下让高优先级先被检测，同值保序，不改变其他实例/非显式槽位置；旧 flags=0 行为不变。
- `RM_ACTION_CLIP_TERRAIN`：ATTACK 创建与每次 RESHAPE 按当前区域地形截断中心线（`end` 为截点）；`rm_monster_hit_group` 内联 helper。
- 可选导出 `rm_native_monster_trace_v1`（Lua `rm.monster_trace_v1` / WASM `rm_monster_trace_v1`）：当前区域地形线段/球体扫掠/原地重叠；返回 flags（HIT/INITIAL/NORMAL/SURFACE）、position/point/normal/distance/fraction/kind/object；每次回调预算 16（线段/重叠 1，移动球 4）；失败保留输出；仅在 `controller.actions` V2 回调有效；`RmHostApi` v17、V2 exchange、80B 命令布局不变；导出 45→**46**。
- 测试：`test_gu_content` synthetic floor/sweep + filter/contact/CPU 寄存器恢复；`test_runtime_mod` scope/budget/失败保留/flags 编码；native/WASM/Lua/`test_native_abi`/`test_rmod_check`；文档 `RUNTIME-MODS-MONSTERS.md`/API/ABI-POLICY。
- 本地验证：`make -j8`（新 GU 镜像构建）；`make test-gu-content` 通过；`make ci` **1379 checks** 双后端 + audio 57 + docs 90/0 + hit-settle 7 + rmod_check 22 + test_mhgu_ports 20 + settings-locale(2+6)；`make leak-runtime-mod` **1379/0** 正常 / **1194/0** skip-WASM（valgrind 0/0）；真实游戏无 mod 城镇启动冒烟正常（`Runtime Mods 0/0`、无 error）。证据：`docs/evidence/p2/run189-pr43-merge.txt`、`run189-pr43-smoke.png`、`run189-pr43-ci-summary.txt`。

**仍缺（欢迎 PR/验证）**：
- **新功能实机行为未在本机复验**：group/priority/CLIP_TERRAIN/地形查询需自定义 `controller.actions` 控制器；作者在 Windows Recomp 离线（私有 v0.8 + 隔离 Anjanath）与 Android ARM64 交叉编译验证（平级只中风压 100 HP、实体优先 74 HP、60/120 FPS、转头喷火、坡面等）；本仓库不含这些控制器/游戏数据；本地仅验证构建、合成 GU 测试、API 测试与无 mod 启动。
- GU 1.4.0 固定地址/结构布局（filter 208B、contact 160B、`0x183240`、`0xc178c0/c17aa0/c179e4/c1c3b8/c1bb28/c31ca8`、stage manager `0x21270e0`）在 Linux 实机未触发；不同地区/版本镜像、真机 Android、多人同步未测。
- 地形查询只读当前区域且仅在启用 `controller.actions` 的 V2 回调内；移动球在棱边可能无法给出表面信息；无其他区域/猎人/动态物查询。

## 边境怪物动作/控制器导出（PR #42，run188，0.27 之后）

**已做**：合并 PR #42（a3905579045-alt；`9f16f9a9`，作者把 master 合入分支 `7fc18b65`；16 files +1000/−43，离线转换器/文档/测试，无运行时与二进制）：
- `build_port_tools.py` 增建 `frontier-monsters`（并生成 `frontier-monsters.json` 控制器常量）；`import_ports.py --frontier-monsters` 从明文 PAC 导出 `fz_pose.lmt`、`timing.json`、`unbound.json`、`index.json`，各包写 `native-only/controller.json` 与 `profile.json motion.status`；仅支持 `--data-only`。
- 四只怪物控制器标记/序列（`em130` 215/44、`em146_b` 84/2、`em095_c` 130/32、`em158` 210/21）；磁斩锤 `--frontier-motions --with-parts` 输出 `w13w.json`（独立部件曲线）；`resolve_clocks` 处理跨片段 `continuation`/1498 不可达/换手与武器片段边界；ECD 封装识别（不拿别的怪物/普通种替代）。
- MIT 归因/README/SDK 文档/API 说明更新；`test_mhgu_ports.py` 18→20（`test_monster_controllers` 从仓库固定端口源码验证计数与边界；`test_monster_pacs` 合成 LMT/FX/mhfdat + 参数/输出/ECD）。
- 本地验证：`make ci` 1346 双后端 + audio 57 + docs 90/0 + hit-settle 7 + rmod_check 22 + test_mhgu_ports 20 + settings-locale(2+6)；`make leak-runtime-mod` 1172/0；用固定 `mhgu-mods` `0f76432b` 实际编译 `frontier-monsters`/`frontier-motions` 成功，生成的控制器 JSON 计数与测试/文档一致；非 PAC/无参数错误路径正确。
- 证据：`docs/evidence/p2/run188-pr42-merge.txt`、`run188-build-port-tools.log.txt`、`run188-frontier-monsters.json`。

**仍缺（欢迎 PR/验证）**：
- **真实 Frontier PC / HY5 归档导出未复验**：本仓库不含 Frontier 游戏数据；作者 README 的真实 PAC 统计（普通 PC 25 组/854 片段、HY5 35 组/1,709 片段、GU 离线回放 35 份 LMT/7,035 次槽位查询等）是作者本地结果，本次合并只验证了合成数据测试 + 工具编译 + 控制器常量提取。
- `--frontier-motions --with-parts` 对真实 `w13w.mot` 的输出与 `w13w.json` 字段（163 片段/27,361 键等）未复核；真实 `--frontier-media` 构建路径未重建。
- 导出物是离线中间数据，**不是可直接安装的完整怪物包**：缺模型、行为表、攻击判定/完整选招；未验证实机蒙皮/粒子/音效/控制器行为。
- 可选 Rust 工具依赖 `mhgu-mods` 固定提交与本地 cargo 缓存；本机离线构建因缺 `mhgu-forge-sys` 索引元数据改为联网解析后通过（脚本默认 `--offline`，缓存齐全时无需改）；Windows/macOS 构建未测。

## 内置字体与模组自定义 UI 字体（run187，0.27 之后）

**已做**：宿主/启动器内置 `JetBrainsMapleMono-Regular.ttf`（主字体）+ `mhguxx-relink-cjk.otf`（韩文/回退）+ `NotoEmoji-Regular.ttf`（单色 emoji；16 位 ImWchar + BMP PUA 映射，Forge ABI 不变）；Linux/Windows/Android/OHOS 打包接线与 OFL 许可；RM 自定义 UI 字体：Lua `rm.ui_font/ui_font_raw/ui_font_use`、native 可选导出 `rm_native_ui_font_v1`、WASM `rm_ui_font*/rm_ui_font_use`；示例 `examples/ui-font`；run187 实机（Linux）验证中文/日文/韩文/俄文 + 单色 emoji；文档/证据见 `evidence/p2/run187-fonts-and-mod-ui-fonts.txt`。Forge 插件字体 API 不变（16 位 ImWchar 静态范围保持兼容）。

**仍缺（欢迎 PR/验证）**：
- **Android APK / OHOS HAP / Windows 实机**加载内置字体与 emoji 未验证（本次仅 Linux 实机；打包接线已改：`android/apk.mk`、`ohos/.../Index.ets` + rawfile、`tools/dist.py`、Windows workflow `build/.`）。
- 颜色 emoji 不支持（ImGui/stb_truetype 不渲染 CBDT/CBLC）；ZWJ/肤色/旗帜等组合序列按独立字形显示；`U+1F000..U+1FAFF` 之外的补充平面字符未映射。
- 系统字体回退仍保留给内置字体覆盖不到的字形（CJK 生僻字、阿拉伯/泰文/希伯来等）；如需全内置需再评估体积（18 MB JetBrains 已使包体 +~19 MB）。
- 自定义字体仅作用于 RM `rm.ui_*` 面板/整页/HUD；宿主 F1 设置行/模组设置、Forge 插件 UI 仍用各自字体；模组字体热重载/卸载未实现（进程内常驻，句柄上限 16）。
- 真实 Forge 插件在 16 位 ABI 下的字体/emoji 文本回归未跑（仅与本仓库 Forge 窄桥夹具/static asserts 验证 ABI 未变）；模组设置行/F1 面板若需自定义字体是后续需求。

## 0. 怎么帮忙（PR 约定）

- 从 `master` 开分支，**一个小 PR 解决一件事**；标题/描述写清“改了什么、为什么、证据是什么”（不要像 PR #17/#19 那样标题/描述与 diff 不符——已被关闭/合并处理）。
- 必跑：`make ci`（LuaJIT + Lua54 + audio-pack + docs-links + rmod_check）、`make leak-runtime-mod`、`make -j8`；改 native 导出/ABI 时加跑 Windows CI / `tools/check_host_symbols.py`。
- 文档跟着改：API/规范 → `RUNTIME-MODS-API.md`，教程 → `RUNTIME-MODS-GUIDE.md`，状态/证据 → `RUNTIME-MODS-STATUS.md` + `docs/evidence/`；不要再新增平行的 RM API 文档。
- 实机证据放 `docs/evidence/p2/`（截图/日志/命令/存档副本 SHA 或生成方式）；**不要提交游戏文件、真实存档、外部模组二进制**（Eden Browser/Anime Toon 等不打包/不内置）。
- 实机测试只用**存档副本**（如 `scripts/real/save_custom_weapon.py --manifest` 生成），绝不改真实存档。
- 涉及危险/未知 native 地址：先只读/安全失败，保留原版 fallback；注明 hook 地址来源（super-wzk 偏移 + 基址 0x200000 等）与失败行为。

## 1. 原生 UI 行注入：道具箱 / 商店 / 工房 / 强化 / 派生（待实机验收）

**现状**：`mhgu` 已有 `obtain`（box/shop/forge/upgrade/derive）与 `recipe` 元数据、全局实例与 `obtain.json`、自定义 `p2-panel` 覆盖层页面；图标已覆盖详情/大预览/右侧列表/队伍/通用 `0x76ea38` 行/**公会卡 `0x7A41A0`（run139/140）**。
**实机入口已核验（run180，2026-12-25；用户在真实 Bherna 操控）**：
- **工坊 = 村口左前方着火的石棚帐篷**，NPC 互动名 **“贝鲁纳村加工商”**；走到 NPC 前按 **A** 打开 **“加工店”** 菜单：**生产武器 / 生产防具 / 装备强化 / 装饰品**（B 关闭 → NPC 告别对话“下次再来啊”→ A 关闭回村）。证据：`evidence/p2/run180-bherna-tour-07-smithy-menu.png`、`run180-bherna-tour-08-smithy-npc-dialog.png`。
- **道具箱在猎人的房子室内**（有床/装备架/随从猫）：从村口靠近工坊/推车摊位的门进入房子；走到木箱旁出现 **“道具箱”** 提示按 **A**，打开 9 项菜单：**收纳道具 / 取出道具 / 道具的个人组合 / 调和·出售道具 / 更改造型 / 更改·出售装备 / 装备的个人组合 / 更改风格·狩技 / 道具补给队**；选“收纳道具”显示“道具袋 1/4”物品列表。证据：`run180-bherna-tour-02/03/04`、`run180-bherna-tour-05/06`（房子门口/门外工坊+推车摊位）、`run180-bherna-tour-route-sheet.png`。
- 交互期间 `[prompts] context` 在 `town ↔ menus` 切换；`MHGU_LOG_MOVES=1` 可记录菜单期间 `0002:10xx` 动作。日志/命令/只读存档副本说明见 `evidence/p2/run180-bherna-smithy-itembox-tour.txt`。
- `MHGU_QUICKHUNT=town` 在当前 master 会自动走到 Bherna（`[quickhunt] pressing A to the town` → `in town`），无需手动 X/DOWN/LEFT/A/A；手动按键仍可。

**确定性入口（run181，减少走位/实时识别）**：世界地图 **X** →（据点：DOWN+LEFT 选 Bherna；或已在 Bherna）→ **A** → 目的地子菜单选 **“移动至自己家”** → **A**：直接传送进当前村庄的猎人的房子（或据点自己的房间），**道具箱就在身侧**；不再需要从村口长距离找门。证据/日志/对照：`evidence/p2/run181-ui-hook-map.txt` 与 `run181-bherna-worldmap.png` / `run181-worldmap-dest-home.png` / `run181-home-*.png`。
**UI 行/图标探针（run181 已提交）**：`scripts/real/mods/ui-hook-probe`（只读日志、`rmod_check` 0/0、真实游戏加载成功并抓到启动阶段 `icon_set` 调用）按 super-wzk 参考 hook 了 `icon_elem 0x76ea38`、`icon_set`、`grid_name 0x7b973c`、`equip_name 0x76e810`、`open_sale 0x8e9388`、`open_smith 0x8f2b30`、`open_decor 0x8f2fd8`、`shop/smith`、`smith_*/shop_*`、`skill_cmp 0x82a408`、`mgmt_* 0x92c7e0/0x92cec4`；对 super-wzk 参考 ↔ `content.lua` 现有覆盖 ↔ 缺口的对照表见 `evidence/p2/run181-ui-hook-map.txt`（现有覆盖：行图标 `0x76ea38`、详情/概览/列表/公会卡/队伍；候选未覆盖：技能对比 `0x82a408`（icon group 21 part 3/4）、`open_sale`/工坊/管理/名称行）。

**run182 图标修复（2026-12-26，用户实测）**：装备详情 `0x77f468` 改为按**面板记录 id** 绑定（防具 0x42a/原版候选 0x6f 不再被覆盖）；支持“选择想要更改的装备”候选的**栈上临时记录**（0xefffxxxx；修正 `icon_record_id` 地址范围；不是“注册为太刀”导致）；自定义候选 0x7f31 与装备箱行 `icon_elem` 均命中自定义图标，用户确认修好；无头回归 `test_content_icon_record`（1021/941）。
**武器类型注册层（run183 已实现）**：`mhgu.weapon_type` / WASM `rm_content_register_weapon_type` + `rm_content_register_weapon_under_type` 支持注册类型（`type_id` 16..65535 全局占号；载体 kind 7..21、base_id、icon/icon_slot、默认 style/stats；`mhgu.weapon{type=...}` 继承）与按类型 ID 绑定风格（`style.kinds={"<type id>"}`）；测试示例 `scripts/real/mods/register-test`（风格/类型/武器全叫 **测试**）已实机加载（type_id=16、0x7f71 克隆、style 0→5）。
**run183 注册层的边界（用户实机反馈）**：`weapon_type` 不会自动出现在 GU 原生菜单——`加工店→生产武器` 仍只有原版 14 类、`道具箱→更改风格·狩技` 仍只有原版 6 风格。下列为原生菜单验证点；新版 `styles[].weapon_type` 可以声明独立类别，不会自动转换 `register-test`。请分别确认类别行与已有类别下的武器、风格：
- 风格列表：按 super-wzk `weapon/style/menu.rs`（0x548b7c open、0x5490fc update、光标/列表控件 0x557d78/0x54edec/0x54ee34/0x557d90/0x5c5500/0x5c55b0/0x637958/0x561270）把自定义风格行加入 6 原生行后、处理选择/应用/保存 style_id/狩技页；
- 工坊：按 `weapon/trade/menu.rs`+`native.rs` 核对类别行（0x592fe0/0x593514）、生产目录/行/详情（0x6f2b30/0x6f9438/0x6f53e4/0x6f8648/0x6f9b18）与素材/金额/提交；
- 自定义类型/风格 ID 的存档/联机同步（super-wzk `profile`/`multiplayer`）。

**0.27 新增：内置原生内容注册（§5.3.8）已提供**：Lua/Native/WASM 可通过 Relink 内置 GU 注册后端注册独立武器类别、风格/招式/狩技、工房质变/战灰、道具/防具/怪物/任务/地图等（`RUNTIME-MODS-API.md` §5.3.8、`runtime/gu/README.md`、`RUNTIME-MODS-MONSTERS.md`）；旧“克隆底装”路径仍不会出现在原生工坊/风格菜单。**仍缺真实游戏逐屏验证**与资源/作者内容；`test-gu-replay` 需外部 Unicorn/上游夹具/`main.elf`，本机未跑。

**剩余卡点**：
- 道具箱 **“取出道具” → 10x10 储物格**（`GAME-ACTIONS.md` 记录 item box grid `0x9169dc`、翻页 `0x85f8c4`/`0x85f914`）尚未进入/截图；
- 带 `ui-hook-probe` 的一次短实机（进自己家→道具箱“更改·出售装备”/“取出道具”/“更改风格·狩技”与工坊二级菜单）尚未跑；跑完看 `icon_elem` custom 行/`open_sale`/`skill_cmp`/`mgmt_*` 日志后，再决定补 `0x82a408`、`0x7b973c`/`0x76e810` 或菜单 hook（不盲加未验证 hook）；
- 工坊 **生产武器/防具、装备强化、装饰品** 的二级列表与素材/金额/确认流程尚未进入/截图；
- 尚需实机确认内置适配器对不走 `0x76ea38`/`0x7A41A0` 的独立绘制路径的覆盖，`0x760c5c`/`0x0162E7DC` 类别图集线索尚未接完；
- 原生交易/购买/生产/强化/派生执行（金额/素材/确认/fallback）已做离线回放，待实机验证；`p2-panel` 只是自定义覆盖层。

**当前验收**：新接口见 [API §5.3.8](RUNTIME-MODS-API.md)。在隔离存档上分别用 Lua、Native、WASM 示例（三者共用 ID，任选一个），先确认 `register_content ... registered (rc=0)`。再保留一份 `mhgu-sdk.nro` 和不冲突的旧插件重试，检查 `legacy registrations now share Relink`、双方内容、旧档只读和新版存档重载。无新版批次时另测原 SDK 启动。
- 商店购买 Workshop Edge，工房用素材 100 生产，升级用 101 × 2，Lv2 派生到 Workshop Branch 用 102。核对钱、材料、等级和目标 ID；取消或余额不足时不能扣款。
- 对一把 Branch 绑定 Anchor Cut 并切换魔力质变，另一把不改。核对分组、翻页、返回、预览和确认后的详情页。先用满箱验证缩孔不能确认，再腾出空间确认饰品全数退回；解除质变不应卸下战灰。
- 跨页整理装备箱后再取得原版装备，存读两轮核对位置、等级、饰品和战灰。保留未修改的整套备份，不用旧客户端覆盖 V3 扩展档。
- 自备 64×64 TEX 和私有槽，检查装备箱、商店、工房、强化、派生和管理行，再切回原版检查图标恢复。ARM 回放覆盖记录/槽号，不代替逐屏截图。

## 2. 原生风格 / 狩技

道具箱 →「更改风格·狩技」（run180 入口），选择大剑 Cross Grip。核对 `art_capacity` 0x4778AC、`art_compatible` 0x477848、`art_ready` 0x4A26C8：两槽且限已解锁兼容项；另测零槽只限制本机。拔刀后检查 X/A、组合键与道具选择，再换回原版、重读存档。`registered` 只接受同批声明的 `stock` 或 `swap_x_a`，不链接 NRO。

按照[三端示例](../sdk/runtime-mod/examples/README.md)逐一测试，使用存档副本，不联机：
- 在空槽左右选装 Twin Arc，核对原版狩技不被替换、名称/消耗显示、X 卸下和保存重读。
- 拔刀站定按 X+A，再在第 15..28 帧按实际 A 键派生；另测受击打断、道具选择期间不误触。
- 装备已绑定的 Branch，拔刀站定按 ZR，核对耗耐一次、耗耐期间不自然回复、耐力不足和未绑定时不发动。连招时检查摇杆回中不转向、反向接续最多转 67.5°，斜坡起手不歪斜。
- 补判另用自备 HTS 测试贴身和快速掠过的实际命中，检查同一接触不重复扣血、停帧与切区不多打。普通示例不启用补判。
- 确认实际命中能积累狩技槽、未满不能发动、满 100 后可单独发动或从起手第 20 帧转入。检查两段判定、怪物实际扣血和收招，确认只消耗对应槽。

扩展测试另配风格和资源：检查空中起手、坠落接招、落地接续；弹道命中、撞墙、切区清理；SP 配额、蓄力、菜单标记与同区效果。多人测试限隔离房间，使用相同风格包和 `sync`，对比未启用和版本不匹配时的回退；检查重发、乱序、换区、离队再加入和远端不重复扣血。

## 3. 原生内容表

检查道具 5301、防具 1401 的表查询和显示。怪物变种、任务和地图注册已有回放，但需要配套资源验证出发、加载、生成、退出及读档；`tests/forge_rows.lua` 是无资源测试夹具，不是可玩内容包。另测护石等级和概率池、预设绑定、独立物种及捕获/破坏奖励、地图语言回退与任务资源预载。

## 4. 音频

`make test-audio-pack` 已隔离回放合成 ARC 中重建的 MCA/DSP 并验证 `tools/mhgu_opus.py` 输出。run171/172 只验证现有格式 BGM 的覆盖播放。请用自有测试音，确认 15.arc 的可重复触发动作，捕获 `MHGU_AUDIO_WAV` 比对；另测自编码 Opus 的 STQR、循环边界和实际听感。不要提交游戏音频或存档。

## 5. 平台验证与打包（Windows / Android / OHOS）

**现状**：Linux 本地构建/真实游戏运行/无头测试通过；Windows `windows-runtime` CI 通过（不含游戏 DLL，因为没有玩家游戏文件）；Android native 加载由 PR #16 贡献者真机验证；运行时模组自动加载已推广到**所有平台**（2026-12-25 起全平台 drop-in；无头 `test_drop_in_and_stale`/`test_android_drop_in` 覆盖，Windows/Wine 实机验证 `gu-levels`；Android 真机行为仍为外部验证）；OHOS 有构建/真机记录但本轮未复测。
**卡点**：
- 本预览版已附 **Linux 归档、Windows 包、Android arm64 APK**（见 release 资产），但：
  - Windows 包：runtime 来自 GitHub 工作流 `windows-runtime-no-gamedll`，`mhgugame.dll` 由本地交叉编译并链接同一 `gamelib.id`；**未在 Windows/Wine 上启动实测**；
  - Android APK：arm64-v8a、package `io.github.morerokk.mhguxxrelink.preview`（可与正式包并存）、**debug 签名**（非官方 release 签名，不能覆盖正式版）；**未在 Android 真机安装/实测**（自动加载、native、P2 API、音频、存档/游戏目录选择）；
  - OHOS 仍未附 HAP（需 OHOS 工具链/签名 + 真机验证）。
- 预览版通过 GitHub pre-release 发布，正式版自动更新器只跟随正式 latest；预览包（尤其 Android debug 包/Windows 包）的升级/覆盖安装流程需要真机验证。
**需要帮忙**：在对应平台真机验证 Windows/Android 预览包并记录到 `docs/PORT-OHOS-MIGRATION.md`、`docs/evidence/`；补 OHOS HAP 构建/签名；若正式 Android 包需要同一签名升级，请用维护者的 release keystore 重新签名。

## 6. 重新生成 `generated/` 并全量回归（发布质量项）

**现状**：`tools/neon.py` 在 `generated/`（2026-12-20 生成）之后有 NEON 修正（`ff9c689`、`2668dbe` 等），因此 `make dist` 的 `GEN_ID` 守卫生效（当前 `generated/gen.id=db4b154441ed87b3`，当前工具期望 `6eff9791d1cb95fd`）。本次 `0.30.0-preview`（以及 0.29/0.28/0.27/0.26/0.25）的 **Linux/Android/Windows 构建沿用现有 `generated/`***（运行时/测试/实机均基于它通过）；为快速发预览未在发布前跑完整 `make gen`。
**需要帮忙 / 正式版前必做**：
1. 在持有游戏文件的机器上 `make gen GAME=<含 exefs/romfs 的目录>` 重新生成 `generated/`（会更新 `generated/gen.id`）；
2. `make -j8`、`make ci`、`make leak-runtime-mod`，并重跑真实 save 副本任务（run105/107/108/137/148/153 等）确认 NEON 修正无回归；
3. 用新 `generated/` 重新打包并更新证据/校验和；在正式版之前完成，预览版用户请知悉此限制。

## 7. 其它待验证/小项

- 切回原版武器后的全部列表图标恢复回归；`f_746f84` 恢复路径完整截图。
- gauge overlay 截图（游戏 `shot` 不含 overlay；可用 F12 捕获 overlay，如 run159）。
- 更多 `mhgu.equip` 组合（同模组切换已修 run159；跨模组冲突/回滚/存档读回）；实例表跨重启持久化（当前运行时表不写存档）。
- Windows/Android/OHOS 的输入/音频/触控与 P2 API 真机回归。
- PR #17/#19/#20（Android 自动加载）已合并；欢迎继续反馈 Android 真机行为、旧版迁移/停用状态问题。

## 8. 如何提交成果

- PR 标题建议：`feat(p2.1): ...` / `fix(p2.2): ...`；正文写清验证命令与结果、证据文件路径、已知边界。
- 不确定/半成品也可以先开 Draft PR 或在描述里写“当前卡在哪、需要什么帮助”，我们一起把最小切片做出来。
- 需要游戏内坐标/任务/存档夹具？现有 `scripts/real/`（`save_custom_weapon.py`、`audio_pack_real15_check.py`、`audio_bgm_swap_check.py`）与 `docs/evidence/` 可参考；不要触碰真实存档或提交游戏数据。
