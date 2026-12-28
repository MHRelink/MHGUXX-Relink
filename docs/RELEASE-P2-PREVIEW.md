# MHGUXX-Relink 0.30.0-preview — Runtime Mods P2 预览版（第六版）

> 发布日期：2026-12-28 · Tag：`0.30.0-preview` · 性质：**预览版（pre-release）**。
> 上一版：`0.29.0-preview`（第五版，仍可下载；虚拟按键/触摸通用化）。更早：`0.27.0-preview`、`0.26.0-preview`、`0.25.0-preview`；`0.28.0-preview`（第四版）已撤回、release 与 tag 已删除。
> 本预览版通过 GitHub Releases 发布（源码 tag + Linux / Windows / Android 产物），无需网盘；**没有内置游戏文件**。
> 未完成项与招募见 [P2-HELP-WANTED.md](P2-HELP-WANTED.md)；API 规范 [RUNTIME-MODS-API.md](RUNTIME-MODS-API.md)；状态/证据 [RUNTIME-MODS-STATUS.md](RUNTIME-MODS-STATUS.md)；通用 API 审查/清理记录 [PR-AUDIT-GENERAL-API.md](PR-AUDIT-GENERAL-API.md)。
> ABI：Host ABI v17 冻结（992 B）+ **56 项独立导出**（0.29 为 52；本轮新增 `rm_native_hit_detail_v1`、`rm_native_monster_world_v1`、`rm_native_monster_combat_v1`、`rm_native_monster_pose_v1`；#48 曾加的两个 magnet-spike 专用导出已在 run205 随清理移除）。

## 这一版是什么

自 0.29.0-preview 以来的第六个预览版：合入 **PR #47–#55**，并完成 **Forge 上限 1024**、**#41/#48 遗留清理**：

- **PR #47（slamacraft）**：WASM 前景 HUD 绘制（`rm_wasm_hud_*`；通用绘制 API）。
- **PR #48（a3905579045-alt，通用部分保留）**：怪物控制器扩展（动作 10–26：THREAT/VITALS/PART/ZONE/AILMENT/IMPACT/FOLLOW/STAGE_BREAK/HURT_BONE/CAMERA/SYNC/REINFORCE/RELOCATE/WITHDRAW/FLIGHT/PROBE/TARGET）、`rm_native_monster_world_v1`、`rm_native_hit_detail_v1`；**磁斩锤内置 port 与其专用 API/事件/导出已在 run205 移除，不在本版**。
- **PR #49（Akumi-xu）**：opt-in 怪物战斗回执/姿态/命中链：`combat:true` + `rm.monster_combat_v1` / `rm_native_monster_combat_v1`；新动作 **27–30**（`POSE_PAIR`/`AIR_STEP`/`REACTION_GUARD`/`GRIP_JOINT`）、`jump_slain`、`on_slain` 多段、`elemental_damage`、`pose_pair`/`air_step`/`reaction_guard`/`grip_joint` 等；与 #48 的 `air_slain`/flight/world/impact/target 共存。
- **PR #50（Akumi-xu）**：修复独立 `recover_fireblight_with_step`（普通短步消火/元素/爆破并保留泡沫之舞，不触发刃鳞磨/地形；地面/空中回避顺序不变）。
- **PR #52/#53（loki427）**：`[Multiplayer] AcceptModdedDamage`（默认 **Off**；`MHGU_ACCEPT_MODDED_DAMAGE`；F1 → Misc → Hub 开关 + 7 语言文案与警告）。混合 mod 房开启后，主机即使信任检查发现未知武器/风格/招式/伤害不一致也继续采用对方命中报告；检查仍跑/记日志，`AutokickCheaters` 仍独立生效（混 mod 房建议关闭）。无协议/ABI 变化；未做真实双客户端联机验证。
- **Forge 上限 1024（run204）**：`MAX_MODULES` 128→**1024**（Forge 插件上限 1022）、kernel `MAX_REGIONS` 1024→**4096**（`_Static_assert` 守卫）；Linux 实机 1023 个静默插件 → 1022 loaded + 第 1023 个报 `at most 1022 plugins`，无 `too many regions`/FATAL，城镇正常。Hooks 2048 / interp 1024 / kept 2048 / 插件 guest 内存 140 MiB / scoped gates 256 不变；真实带 hook 的大插件包未测。
- **清理 PR #41/#48 遗留（run205）**：删除 `runtime/gu/src/ports/`（254 文件：tonfa/magnet-spike/accel-axe/tarnished/6 极之型/6 怪物包/frontier-maps/mh4u-maps/frontier-equipment/mhgu-utilities/伤害数字）、`Cargo.toml` 14 个 port feature、`ports` content 字段（16→15）、伤害数字/`gu_hud` HUD 通道、`sdk/runtime-mod/converters/` 离线 port 转换器（#42 离线导出也在此目录，一并移除）、`test_mhgu_ports.py`/`gu_ports.py`/`gu_content_replay.py`/`test-gu-replay`；删除 #48 的磁斩锤专用接口（`game.magnet_spike`、Lua/WASM `*_magnet_spike_*`、native `rm_native_magnet_spike_v1`/`_command_v1`、`RmMagnetSpikeV1`/`RM_MS_*`、`gu:magnet_spike`；WASM 事件号 15 移除）。保留通用内容注册/自定义招式/狩技/工房/战灰/怪物控制器/#48 通用 API/#49/#45–#47；详见 [PR-AUDIT-GENERAL-API.md](PR-AUDIT-GENERAL-API.md) 与 `evidence/p2/run205-cleanup-*`。
- **PR #54（Akumi-xu）**：V2 怪物控制器可选**关节变换与相机快照**：`controller.pose_joints`（≤64 个 0..254，需 `actions`）→ Lua `rm.monster_pose_v1()`/`rm.POSE_CAMERA`、WASM `rm_monster_pose_v1`、native `rm_native_monster_pose_v1`（动态查询；导出 55→**56**）；每 tick 只读仿真姿态（世界轴+原点+mask，保留缩放）与可选相机（eye/up/target/near/far/aspect/宿主调整后垂直 FOV 度）；终结动作期间继续采样、不重启攻击/回执/命令。ABI 17/RmHostApi 不变；声明时 GU packet 6076→**9228 B**（快照 3152 B，偏移 6076），未声明时旧 4648/6004/6076 B 长度不变。
- **PR #55（Akumi-xu）**：PCM 可选叠加峰值保护 `RM_PCM_SET_MIX_GUARDED`（11；沿用 `RmPcmMixConfigV1`/`rm_pcm_command`/Lua/WASM；无新导出/ABI）。先按原顺序混 GU/普通/旧总线，再按稳定槽位顺序处理保护总线；`pcm_guard_pair` 与 `services/audio.c` `to_device` 同系数，逐样本检查 5.1 前置左右与立体声下混；允许正负相消、左右联动衰减、约 5 ms（200/rate）恢复；只衰减当前总线，不重写已混信号、不修复既有过载；旧宿主拒绝时可回退 `SET_MIX`。

## 从 0.29 升级：兼容性与迁移

- **ABI**：Host ABI v17 / 992 B、`RmHostApi`、公开控制器视图/命令布局不变；0.29 的 52 项导出全部保留。新增 4 项可选导出必须用 `rm_native_lookup` 动态解析（旧宿主缺失时回退）；`RmMonsterPoseV1` 等新结构需 `size=sizeof`、`version=1`。
- **被移除（0.29 → 0.30 不兼容项）**：content 批次的 `ports` 字段与所有内置 GU 内容 port（tonfa、magnet-spike、accel-axe、tarnished、6 极之型、6 怪物包、古迹/千剑山地图、遗物装备、伤害数字）及其转换器/回放测试；`test-gu-replay`。0.29 使用 `ports` 或内置 port 的配置/模组在 0.30 会被拒绝；请改用通用内容注册/自定义 `moves`/`hunter_arts`/`styles`/`controllers`（或独立 mod）。
- **磁斩锤专用 API**：`game.magnet_spike`、`rm.magnet_spike_v1`/`command_v1`、WASM 同名、native 两个导出在 0.29 中本来不存在（#48 在 0.29 后引入、又在 0.30 前移除）；仅 0.29 之后 master 快照使用过。
- **AcceptModdedDamage**：新增、默认 Off；F1 可见（Misc → Hub），INI/环境变量保留；`AutokickCheaters` 仍独立。
- **Forge**：上限提高，无需配置变更；旧的 Forge 插件/Forge 菜单/窄桥行为不变。
- 更早的 0.29 说明（虚拟按键/触摸通用化、PR #37–#46、画幅自适应、shader/render 等）仍在 `docs/release` 历史与 GitHub 0.29.0-preview release 中；4:3 模组 `aspect-43` 仍按用户要求不随仓库/发布包。

## 验证与基线

- `make ci` **1546 checks** 双后端（LuaJIT + Lua54）；`test-runtime-pcm`（Guarded PCM 用例）；`test-gu-content` **371/371/383/0** hooks；`test_rmod_check.py` **22**；`test-native-abi` v17、`test-layering`、`audio-pack` 57、`hit-settle` 7、`settings-locale` 6、`test-mod-shaders`、`test-touch-buttons`、`docs-links` 92/0。
- `make leak-runtime-mod`：正常 **1546/0**、skip-WASM **1298/0**（valgrind 0 errors/0 leaks）；`make test-settings`/`test-settings-panel`/`test-cheats` 通过。
- 导出 **56**；`rmod_check` 0/0。
- 实机：run204 Forge 1024（1022 个静默插件 + 第 1023 个拒绝，town 正常）；run205 清理后清零城镇冒烟；**run207 = 0.30.0-preview Linux 解包产物冒烟**（`MHGUXX-Relink 0.30.0-preview`、`Runtime Mods: 0 loaded, 0 failed`、town 正常，`run207-linux-smoke.png`）。#54/#55 的实机依据来自作者 Windows 60fps 离线任务与 ARM64 编译；本机未跑 Windows/Android 真机或联机。
- 沿用现有 `generated/`（2026-12-20）构建游戏代码（与 0.29 相同；`make dist` 的 `GEN_ID` 守卫按已知差异未使用，沿用 `make` + `dist.py`）。

## 发布资产（GitHub Releases；无需网盘）

| 资产 | 大小 | SHA-256 |
|---|---|---|
| `Linux-MHGUXX-Relink.0.30.0-preview.tar.gz` | 65,956,279 B | `074ac26f2a2b7aa961ec078183e50470d53177a558d5796e5788e8e3a1945407` |
| `Windows-MHGUXX-Relink.0.30.0-preview.zip` | 66,814,521 B | `c67faf5b7731c3a2fa1319a8c6e2e66538e4d79817122d4228a3ea6cc7c7938a` |
| `Android-MHGUXX-Relink.0.30.0-preview-arm64.apk` | 168,950,725 B | `5cba20ef7f67028933c27b4e05769129cac6e0ec1ef51d0ac7c3aa6e6b0ca505` |
| `SHA256SUMS-0.30.0-preview.txt` | — | 以上三项（以此文件为准） |

- **Linux**：`mhguxx-relink`/`mhgugame.so`/updater/`libmhgu_cloud.so`/pipelines/licenses/CJK 字体/空 data、mods、cheats、bonus；`tar -tzf` 通过（26 项）；updater `0.30.0-preview`；**不含游戏文件**。实机：解包 + 存档副本，town 正常（`run207-linux-smoke.png`/`.log.txt`）。
- **Windows**：`mhguxx-relink.exe`（`0.30.0-preview`）/`mhgugame.dll`（本地交叉链接，gamelib.id `a40a39ccca237293`）/updater/`mhgu_cloud.dll`/SDL3/libshaderc/libusb/CJK/pipelines/licenses；CI `windows-runtime-no-gamedll` run **`52247620286`** success（commit `3732fa1b`，tag `0.30.0-preview`）+ 本地 `mhgugame.dll`（98 MB；PE 导入 `mhguxx-relink.exe`、导出 `mhgugame_tables`/`mhgugame_cpu_needs`）；`unzip -t` 通过；**不含游戏文件与 `vulkan-1.dll`**；未在 Windows/Wine 实机运行。
- **Android**：`versionName 0.30.0-preview`、`versionCode 1495`、`package io.github.morerokk.mhguxxrelink.preview`（可与正式包并存）、**debug 签名**（不能覆盖正式版）；arm64-v8a；含 libmain/libmhgugame/libSDL3+assets（不含游戏文件）；`aapt2`/`apksigner` 通过；未真机。
- `SHA256SUMS-0.30.0-preview.txt`：三个资产的 SHA-256（自身 sha256 `ca2f6f23066dd755a02cf7836203b1e03d3c9f7397fede1d419727a5e4da1e56`）；源码：tag 自动归档。

## 已知限制

- Windows/Android 未真机验证；`AcceptModdedDamage` 未做真实双客户端联机；#54/#55 仅作者 Windows 离线任务 + 本机无头/编译；run205 清理后只做启动/城镇冒烟，未逐项回归通用内容/怪物/自定义招式实机。
- 0.30 起不再提供内置内容 port/转换器/磁斩锤专用 API；有迁移需求的模组作者请按通用 API 重写（见 API 文档与审计记录）。
- 下一次预览版待这些限制与 P2-HELP-WANTED 中的项目推进后构建。
