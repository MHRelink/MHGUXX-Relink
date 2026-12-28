# Runtime Mods 路线图（P2 原生引擎 + P5 开发者反馈）

> **2026-12-26 工房与装备箱**：已接入 `mhgu-mods` 至 `0f76432` 的通用改动。三端通过 `smithy` 配置质变和 ZR 战灰，招式可配置耗耐、转向、坡地直立和挥击补判。配置与资源要求见 [API §5.3.8](RUNTIME-MODS-API.md)。不含专属武器资产、战技特效或地裂随坡逻辑。

> **2026-12-26 动作与狩技**：三端现可声明地面近战招式、私有 LMT 库和独立狩技。选装、蓄力、消耗、连段和命中构造已做 GU 1.4.0 离线回放；完整客户端验收见[测试清单](P2-HELP-WANTED.md)。空中动作、远程弹道、SP 与可选的联机动作回放也已接入；网络验证限于本地收发回放。

> **Forge 共存/窄桥**：不做全量 Forge 桥；`rm_native_forge_v1` scoped companions、安全启动与迁移对照见 [FORGE-COEXISTENCE.md](FORGE-COEXISTENCE.md)（run185 实机验证）。
> **旧 SDK 共存**：新批次与旧 NRO 通过两套入口登记到同一套表。增加独立武器类别、护石和效果/特性预设、独立物种和奖励、地图多语言、图标和任务资源预载。存档回退规则见 [API §5.3.8](RUNTIME-MODS-API.md)。

> **原生接口增量**：Lua/Native/WASM 共用的 Relink 内置内容注册（不依赖 Forge）、音频工具及离线验证见 [API §5.3.8 / §5.3.2](RUNTIME-MODS-API.md)。下文为接入前的计划，验收以 [当前状态](RUNTIME-MODS-STATUS.md) 为准。

> 2026-12-25 合并整理：原 `RUNTIME-MODS-P2-NATIVE-ROADMAP.md` 与 `RUNTIME-MODS-ROADMAP-P5.md` 合并为本文档；
> 原 `RUNTIME-MODS-M4-M5-REAL-PLAN.md` 已归档（历史计划）。当前状态/证据见 [`./RUNTIME-MODS-STATUS.md`](./RUNTIME-MODS-STATUS.md)，
> API 见 [`./RUNTIME-MODS-API.md`](./RUNTIME-MODS-API.md)。下面 P2/P5 正文保留研究/计划记录；**截至 2026-12-25 的已完成项与剩余项
> 以 STATUS 快照和本文开头/各节“当前”标注为准**。

## 目录

1. [Runtime Mods 下一阶段（P2）：Native 内容/装备/风格引擎路线](#runtime-mods-下一阶段p2native-内容装备风格引擎路线)
2. [Runtime Mods P5 路线图（模组开发者反馈的 5 项）— 调研 + 计划 + 进度](#runtime-mods-p5-路线图模组开发者反馈的-5-项-调研--计划--进度)

---

## Runtime Mods 下一阶段（P2）：Native 内容/装备/风格引擎路线

> 2026-12-25 研究稿（由 P1 收尾后启动）。目的：明确 P2 做什么、怎么切入、与 super-wzk/mhgu-mods `92d9118`、
> CatGrowth、Voice Tools 的对应关系，以及首轮可落地切片。当前 P1 状态见 [`./RUNTIME-MODS-API.md`](./RUNTIME-MODS-API.md)
> 与 [`./RUNTIME-MODS-STATUS.md`](./RUNTIME-MODS-STATUS.md)。

### 1. P1 已到位的边界

- 已实现：声明式 `mhgu.weapon/style/setting/hud/audio` + `registry`/`finalize`；宿主内容 ID 占号（`rm.content_claim/alloc`）；
  武器名称/数值（含 kind7 多级）/已有模型/私有 64×64 TEX 图标/存档可获取（manifest+save 工具+读档）；原生 base 风格 0–5 应用/恢复、
  `on_frame/on_hit/on_equip/on_unequip`、commands、gauge；图标覆盖详情/大预览/右侧列表/队伍/通用 `0x76ea38` 列表行。
- 未覆盖/需 native：**完整自定义招式/狩技/风格列表/控制器/联机回放**；**商店/工房/强化/派生/装备箱 UI 行**与剩余图标行
  （`0x760c5c`/`0x0162E7DC` 类别图集之外）；**全局装备实例存储/交易/模型表**；**词条/道具/防具/护石/怪物/任务/地图**；
  `on_hit` 真实怪物结算实机；gauge overlay 截图；Prowler/猫等新玩法面。

### 2. 参考实现拆解（P2 要“学什么”）

| 来源 | 核心机制 | P2 对应 |
| --- | --- | --- |
| super-wzk/mhgu-mods `92d9118` | 全局 `EquipmentId` 256–65535 统一高编号原生武器与独立武器；参数化实例（弩配件/猎虫，V2/V3 存档）；`NWP1`/`ARM1`/`AML1`/`WPN9`/`EQM1`/`ITM1` 服务；`trade::register_shop/recipe/upgrade/derivation`；`StyleRegistryV4`（动作/运动/控制器/规则/联机回放）；HUD/特效/词条模板；`verify_*` 回放 | 全局装备/交易/风格注册表 + native ABI 服务；ID/实例/存档/联机规范直接对齐 |
| Rise-Style（Akumi-xu） | `style.c` + ARC/动作表 + 风格列表/狩技/手册/设置；NRO+ARC 打包 | 自定义风格必须同时有“动作/资源/菜单入口/卸载恢复”；作为 P2.3/P2.4 验收样例 |
| CatGrowth-RE148 | 单 C 文件 + `.inc`/静态表 + Python 离线夹具/压力测试；`zig cc`+`ld.lld` 手拼裸 Forge NRO；`-DCAT_HUD` 双变体；Prowler 玩法系统 | native 模块最小构建/可选 HUD 变体/离线测试方法；Prowler 属新玩法面（无许可，仅参考） |
| MHGU_Voice_Tools | 槽位表 + manifest + 构建前断言 + 确定性 zip + build_report；无游戏原始文件；换槽位校验 | 资源/音频包（`audio` kind 已声明）接构建工具/资源注册表；断言/报告/可复现构建规范 |
| Forge 生态（Eden/Anime Toon/PR #14） | Forge NRO/插件 API、scoped Forge companions、asset/heap views、面板焦点 | P2 可选提供 Forge companion/子进程式隔离或继续走原生 ABI；不破坏既有 Forge 共存 |

### 3. P2 目标与里程碑

> **当前进度（2026-12-25）**：P2.1 全局内容 ID/元数据/交易获取元数据/全局实例（Lua+native）/公会卡图标/目录字段校验已落地；
> P2.2 `style_id`、`on_damage`/`on_settle`、`art_slots`/`arts`、commands 与真实结算（run122/130/137/148）已落地；P2.3 目录 ID/
> 字段校验/recipe 元数据已落地；P2.4 音频 pack 工具/真实 15.arc 校验/overlay 冒烟已落地。**剩余**见各节“待做”与 §4。

#### P2.1 全局装备/内容注册表 + 实例闭包（进行中）

**已落地（2026-12-25）**：宿主 `RmClaim` 增加 JSON 元数据（`rm.content_meta(kind,id,json)` / `content_meta_get` / `content_list`），
`mhgu.weapon` 自动写 `weapon_piece` 描述（id/name/piece_id/kind/base_id/icon_slot/style/obtain_box/box_level）；跨模组可枚举/读取，
卸载自动释放（`test_mhgu_content_meta`，749 checks/630 leak）。装备实例/全局实例表/`obtain.box` 默认实例/目录字段/公会卡图标已落地；
下一步：交易/获取原生 UI 行与剩余图标行。

**P2 自定义 UI 最小闭环（2026-12-25，`examples/p2-panel`）**：`rm.ui_page` 全页列出 `rm.content_list("style_id"/"weapon_piece"/"recipe")`
与 `rm.instance_list("weapon_piece")`，按钮 `mhgu.equip`/`mhgu.give`；真实 run159（F12 截图 + `mouseat` 点击）：自动装备 0x7f63 → 按钮切到
0x7f62（style 恢复）→ 切回 0x7f63（style 激活）→ 生成实例 #3；同时修复 `mhgu.equip` 同模组 A→B 切换的托管补丁冲突。**注意**：这是
RM 自定义覆盖层页面，不是原生游戏风格/商店/装备箱菜单；原生 UI 行注入仍待做。

**待做**：
- 宿主 native 注册表：`EquipmentId` 256–65535（类型+条目+等级+模型+图标+名称/说明+获取/配方），与现有 `RmClaim` 衔接；
  同名/跨类重号/越界/缺资源 fail-fast（同 super-wzk 校验）。
- **装备实例**：持有实例 ID、强化/等级、珠子、可选参数（如弩配件/猎虫）；至少内存模型 + 通过 `save_tx_*`/侧车持久化；
  支持“发放/装备/换装/存档读回”。
- **交易/获取 UI**：先做一个可落地切片：把注册表的 `obtain.box`/`obtain.shop`/`recipe` 接到真实装备箱/商店/工房行（native hook），
  含图标行覆盖（剩余 `0x76ea38` 外路径）、金额/素材/确认校验；以 save 副本实机验证（run108 已有 box 读档基础）。

#### P2.1 全局装备/内容实例（已落地，2026-12-25）
- 宿主 `RmInstance` + Lua `rm.instance_create/get/list/update/delete` + `mhgu.give(weapon_id,{level,meta})`：实例引用已占号内容，
  自动递增 ID（shutdown 重置）、跨模组可读/枚举、update/delete 仅属主、卸载/回滚自动释放；`test_instance_registry`（ID 1/2、跨模组读、
  越权拒绝、释放/重启复用；native `rm_native_instance_v1` 同表；`obtain.box` 自动建默认实例并写入 `obtain.json`；749 checks/630 leak）。
  当前为运行时全局实例表（不写存档；存档获取仍走 `obtain.box`/save 工具）。

#### P2.1 剩余图标行（公会卡已覆盖，2026-12-25）
- 公会卡：`QUICKHUNT=town` → X 村庄移动 → DOWN+LEFT+A+A 到 Bherna；`PLUS→RIGHT→DOWN×3→A→A` 打开公会卡，`R` 切 8 页。先用 run136 定位
  “名称自定义、图标原版 LS”；随后在 `content.lua` 增加 `rm.hook(0x7A41A0, AFTER)`（super-wzk `weapon/guild.rs` 0x5a41a0 + 基址）绑定
  `icon_sprite(view, *(text+0x16310cc), 1)` 私有 descriptor → **run139/140 公会卡第 2 页装备行显示 checker 自定义图标**；run141 复查
  装备详情/右侧列表无回归（`docs/evidence/p2/run140-*`、`run141-*`）。
- 仍待确认/可能需行级 hook：装备箱/商店/工房/强化派生/管理行等不走 `0x76ea38` 的独立绘制路径（未实测该界面集合）。

#### P2.1 native 全局目录查询/写入（已落地）
- 独立导出 `rm_native_content_query_v1`（只读：`meta_get`/`meta_count`/`meta_at`，截断安全）+ `rm_native_content_claim_v1` /
  `rm_native_content_meta_set_v1`（写路径：显式/自动占号 + metadata，与 Lua 共用 RmClaim、卸载释放）；native fixture 验证显式 0x7f71、
  trait 自动分配、重复占号拒绝、metadata 更新/读回、卸载后 Lua 复用；导出守卫 **30 项**（含 `rm_native_instance_v1`）；749 checks/630 leak。

#### P2.1 交易/获取目录（已落地元数据基础）
- `weapon.obtain` 全量结构校验（box/shop/forge/upgrade/derive + materials/price/rank/stock）并写入 `weapon_piece` meta 的 `"obtain"` 摘要；
  `mhgu.recipe` 支持 `target/item/price/materials/content_id` 并写 `recipe` meta；跨模组可 `content_list` 读取（`test_mhgu_trade_catalog`，
  749 checks/596 leak）。真实商店/工房/强化/派生行注入与购买/生产执行仍待 native 行 hook。

#### P2.2 风格/狩技/动作最小引擎（基建进行中）

**已落地（2026-12-25）**：风格全局数字 ID（`style_id` 10–65535 占号/自动分配）+ `style_id` 元数据（id/name/base/art_slots/arts/kinds/custom）；
与 P2.1 的 `content_meta` 共用跨模组查询通道；**结算回调 `on_damage`（`game.hit.damage` BEFORE 改伤害 arg2）与 `on_settle`
（`game.hit.settle` AFTER 读 `rm.hit_context()`）** 已实现并无头验证（100→50 改伤、HP 100→50）；**`art_slots` 已实际应用**：
激活风格时经 `rm.hook(0x4778AC, AFTER)` 覆写 GU `art_capacity`，无头验证未激活原值/激活=2/卸载不覆写（`test_mhgu_art_capacity`）；
749 checks/601 leak。**真实怪物实机**：run122 `on_damage` 11→5、HP 2204→2199、`on_hit`/`on_settle` 触发；run130（探针修正
`rm.hit_context(call)`）`on_damage raw=6→3`、`on_settle hp_before=2204 hp_after=2201 loss=3`、`keephp HP 2201/2204` 全对上
（`docs/evidence/p2/run122-ondamage-real.txt`、`run130-onsettle-real.txt`；run122/130 命中来自随从/非玩家挥砍）。**猎人自身挥砍实机
（run137）**：探针改 `base="guild", apply=false` 后 `[plcoll] hit` → `on_damage raw=39→19` → `[dummy] hit: damage 19, kind 1`；
`docs/evidence/p2/run137-hunter-hit-real.txt`（DUMMY 模式固定每击扣 1 HP，真实 HP 账本见 run130）。**run153**（SUMMON+KEEPHP，无 DUMMY）
补齐猎人自身挥砍的真实 HP 账本：`on_damage raw=95→47` → `on_settle HP 2196→2149 loss=47`、`raw=72→36` → `HP 2086→2050 loss=36`，
`keephp HP` 一致（`docs/evidence/p2/run153-hunter-hit-keepreal.txt`）。
**arts 列表应用（2026-12-25）**：`style.arts` 为数字狩技 ID 数组，非空时经 `art_compatible` hook（0x477848）仅允许列表内 ID；
`art_slots=0` 时 `art_ready` hook（0x4A26C8）返回 0；无头 `test_mhgu_arts_list`（749 checks/628 leak）。**commands 实机（run148）**：
`MHGU_CONTROL`/`MHGU_INPUT` 注入的 Pad 按键并入 RM input snapshot 后，`examples/regdemo` 的 `Pad X` command 两次按压各触发一次
（`docs/evidence/p2/run148-command-padx-real.txt`）；无头 `test_mhgu_commands` 覆盖物理/脚本两条边沿路径。**待做**：狩技表/风格列表/
换装菜单写入（native 风格引擎）、`art_capacity`/`art_compatible`/`art_ready` 菜单实机验证。
- `StyleRegistry` 版 ABI：风格 ID（10–65535）、武器类型绑定、`art_slots`/狩技表、基础动作/命令映射、`on_*`/规则/相机/物理倍率回调；
- 先实现 **原生 base 风格 + 狩技槽/狩技编辑 + 动作/命令覆写（既有 GU 动作/输入钩子）** 的最小闭环，再扩展自定义动作/运动/控制器/联机回放；
- `custom=true` 不再直接拒绝：由 native 风格模块接管（Lua 层保留声明，native 模块实现动作）。
- 验收：真实游戏训练场/任务逐招 + 风格列表/手册/卸下恢复；参考 Rise-Style 与 super-wzk 武器插件。

#### P2.3 词条/装备效果 + 其他内容注册（目录 ID 基建进行中）

**已落地（2026-12-25）**：`item/equipment/effect/trait/monster/quest/map/recipe` 全局 `content_id` 占号/自动分配（0x7000 起，
每 kind 独立命名空间）+ `content_meta`（id/name/kind/content_id + recipe_kind/item/target/materials + 目录字段），跨模组可枚举；冲突/释放
由宿主 `RmClaim` 处理；目录字段校验/导出（item category/price/stack、equipment slot/defense/rarity/slots、trait kind/level/duration 等，
非法值 fail-fast）；recipe 同命名空间交叉引用校验（target/item/materials 必须指向已注册且类型正确的条目；`registry-recipe-bad` 报错测试）；
`test_mhgu_metadata_content_ids` 与 `test_mhgu_trade_catalog`（749 checks/632 leak）。

- 装备 effect/trait 模板（命中/受击/斩味/会心/艺术槽/状态），生命周期与装备实例绑定；道具/防具/护石/任务/地图/怪物
  （先做数据表与静态校验，再逐项接 native 表）；Prowler/猫玩法另评估（参考 CatGrowth）。
- 网络/联机：装备身份/风格/实例资料同步（参考 super-wzk `WID2`/位置包/回放）；至少单人/本地验证后再做联机。

#### P2.4 资源/音频/构建工具链（进行中）

**已落地（2026-12-25）**：`mhgu.audio` 写 `data/audio.json`；`tools/audio_pack.py` 校验 manifest/槽位 WAV（48k/mono/16-bit/峰值
≤-1.0 dBFS）、校验预构建 ARC（`--arc`）、从源 ARC + 预编码 `<slot>.mca`（`--source-arc --mca-dir`）或 **内置 WAV→MCA 编码**
（`--source-arc --wav-dir --encode-wav`，`tools/mhgu_adpcm.py` GC/Switch DSP ADPCM；以源 target 的 0xD8 头为模板）构建 overlay ARC；
替换目标条目、preserve 不变、条目数/替换结果校验、不原地改源 ARC；确定性 overlay zip + `build_report`；`tests/test_audio_pack.py` **57 checks**
接入 `make ci`；ARC parse/build 在 `tools/arc_archive.py`（ArcTool MIT），MCA 编解码在 `tools/mhgu_adpcm.py`（参考 super-wzk MIT）。
**真实 ARC 校验（2026-12-25）**：对本地 `15.arc`（275,777 B / 17 条目）：① 预编码 MCA 构建输出 17 条目、00 替换为 01 体、f15_12/13 与
两个同名 `snd_pl_vo_f15` 条目 preserve 不变、zip 确定性；② **完整 WAV→MCA→ARC**：真实 00/05rev 解码为 WAV → `--encode-wav` → 重建 ARC
（17 条目/preserve 不变/确定性）→ 再解码与源 WAV SNR **40.3/34.4 dB**；`scripts/real/audio_pack_real15_check.py` +
`docs/evidence/p2/audio-pack-real15-report.txt`。**overlay 冒烟（run151）**：把重建 ARC 放入 `mods/voice15-check/romfs/`，游戏 ROMFS
管理器读取/校验该 archive（`1 archive(s) checked against the game's`）并正常运行（读档/进任务无报错），证据 `run151-voice-overlay-real.*`；
**读回校验（run152）**：`--encode-wav` 重建的 15.arc（275,504 B）放入 overlay 后，模组 `rm.romfs_read(...15.arc)` 返回 len=275504 / head=4152430011001100 /
hash4k=3417867375，与 Python 计算的 ARC 完全一致（原版 275,777 B）→ 覆盖层确实提供重建 ARC（`run152-voice15-romfsread-real.txt`）。
**BGM 覆盖播放验证（run171/172）**：`MHGU_AUDIO_WAV` 捕获 Bherna 混音；把游戏格式 `bgm_title.opus` 覆盖到 `sound/bgm/map/v0*/wav/*.opus`
后捕获频谱/包络显著变化（基线 corr 0.999/0.969 → 0.986/0.677；RMS 0.0395→0.0290）→ 音频确实解码播放 mod romfs 的 BGM；
脚本 `scripts/real/audio_bgm_swap_check.py`、证据 `run172-bgm-swap-audio.txt`。边界：游戏 `.opus` 为自定义容器，raw Ogg Opus 不接受；
BGM 替换验证的是“游戏格式文件覆盖播放”，不是自定义 Opus 编码；rebuilt 15.arc 的 MCA/DSP 语音直接播放未隔离验证（tone 目标未触发）。
外部编码器仍可通过 `--mca-dir` 使用。

- `audio` kind → 构建工具（Voice Tools/ArcTool 接口）+ 断言/报告/确定性产物；资源包 overlay 校验与冲突；
- native NRO/裸 C 构建模板（CatGrowth 模式）与可选 HUD 变体；发布包/许可/源文件边界。

### 4. 首轮可执行切片（建议下一目标从这开始）
> 更新（2026-12-25）：原第 3、4 项已完成（`on_damage`/`on_settle`/run122/130/137；实例表/`obtain.box` 联动）；公会卡图标已完成（run139/140）。

1. **装备箱/商店/工房/管理行图标 + `0x760c5c` 调查**：用真实 save（含自定义武器在箱/商店/工房）定位行渲染函数，
   实现记录→自定义图标/私有 descriptor 行级绑定并截图；补齐剩余图标行。
2. **交易/获取 UI 原型**：选商店/工房列表函数，用注册表 `obtain.shop/forge` 注入一行自定义武器（先只读展示+图标，再加购买/生产），
   save 副本实机验证；fallback 原版；`recipe` 元数据已就绪。
3. **风格/狩技收尾**：在 `art_capacity`/`art_ready`/`art_compatible` hooks 基础上实机验证狩技/装备菜单；再做狩技表/风格列表写入
   （native 风格引擎最小闭环）；`custom=true` 动作接管。
4. **P2.4 收尾**：真实 WAV→MCA→ARC 已打通（内置 `mhgu_adpcm.py` + `--encode-wav`，真实 15.arc SNR 40.3/34.4 dB）；BGM 覆盖播放已由
   run171/172 验证；剩余为 rebuilt 15.arc 的 MCA/DSP 语音直接播放隔离验证、自定义 Opus 编码。

### 5. 风险与验证原则
- 逆向风险：动作/菜单/存档/联机函数需真实游戏日志+save 副本；每步先只读/安全失败；保留原版 fallback；不碰真实存档。
- ABI：继续遵守 `RUNTIME-MODS-NATIVE-ABI-POLICY.md`（v17 冻结、独立导出/版本化结构）；新 native 接口走独立导出并更新导出守卫。
- 测试：无头夹具 + `make ci`/leak/`rmod_check`；实机证据入库 `docs/evidence/`；外部 Windows/Android/联机标注验证边界。
- 合规：不打包外部模组（Eden/Anime Toon）；参考源码（CatGrowth 无许可、Voice Tools 第三方工具、super-wzk 许可）只用思路/规范，
  需复用代码/素材时先确认许可。


---

## Runtime Mods P5 路线图（模组开发者反馈的 5 项）— 调研 + 计划 + 进度

> **2026-12-24 外部测试者模组反馈**：Eden Browser 0.6.0 的本地分页受宿主 32 条扫描上限所限；已把 `MAX_FOUND` 提到 128、
> 保留完整过滤/路由元数据、`scan_rows` 仍为 GU 实收行数，并新增只读快照 API `ldn_scan_snapshot`（`runtime/net/ldn_scan.h`）；
> 旧 0.6.0 在 >32 时自动退回原生列表。已给作者准备 `scripts/real/eden-browser-0.6.0-scan255.patch` 与构建包（bridge 用快照、pages 128 槽）供 Windows 实机复测；详见 `EDEN-BROWSER-COMPAT.md`。
>
> **2026-12-24 外部测试者模组**：Eden Browser 0.6.0（基于原生 Runtime Mods API/COFF 符号动态解析）已做兼容性审计并接入宿主符号守卫 `tools/check_host_symbols.py`（Windows CI），见 [`./EDEN-BROWSER-COMPAT.md`](./EDEN-BROWSER-COMPAT.md)。
>
> **2026-12-24 追加**：M4/M5 改为本机真实游戏+真实 save 实机研究与实现，计划/首轮数据见
> [`./RUNTIME-MODS-ROADMAP.md`](./RUNTIME-MODS-ROADMAP.md)；本机已跑通任务 101 实机与 NVN draw 追踪。

来源：模组开发者问题（Windows 试跑、命中结算事件、硬浮点/骨骼矩阵/顶点缓冲、Forge↔RM 状态共享、独立武器自定义模型/名称/图标/数值）。
状态按提交更新；能无头/真实游戏验证的先做，外部实机项明确标注。

### 当前交付状态（2026-12-24 收尾快照）

| 项 | 代码/测试 | 文档/工具 | 外部/待实机 |
|---|---|---|---|
| 1 Windows + Forge 共存 | Windows 构建 + 无头测试两套 Lua 后端（Lua 5.4 / LuaJIT）+ WASM 全绿；`check_windows_artifact.py`/`check_coexist_log.py` | `WINDOWS-COEXIST-TEST.md`（本地构建、artifact 链接 `mhgugame.dll`、只读共存方案、已验证提交/run） | 本机 `mhgugame.dll`/实机 Forge+RM 共存试跑（项目方） |
| 2 命中结算事件 | **反馈 #3 修正**：① 交错攻击 `hit_index` 按攻击实例保留计数（`inst_cnt_id[32]`，保留当前实例 / 仍有 pending 或已接触未伤害的实例；`hit-index-repro` 等价测试 `test_interleaved_hit_index` 3 顺序全过）；② `hit-settle-log` 改短格式 `settle_v17 [29 字段]`（<500 字符，绕开 `l_log` 500 字节截断），`hit_settle_csv.py` 兼容旧 `settle {...}`、拒绝/统计残缺行并返回 1，新增 `tests/test_hit_settle_csv.py`（7 检查）。反馈 #2 修正：`game.hit.damage`(0x29d6f8, pending) + `game.hit.settle`(0x297ddc 应用阶段, 与 `game.monster.apply` 别名) + Lua/native v17/WASM `hit_context`；`hp_confirmed/settled/positive/aggregate/pending_count/pending`；延迟应用/同帧多笔 aggregate/过量/归因 unknown/ambiguous/matched 测试 | `hit-settle-log` 示例、`hit_settle_csv.py`、`WINDOWS-COEXIST-TEST.md` 验收对照 | 基础实机链路已验（run122/130/137/153：on_damage/on_settle/真实 HP/猎人挥砍 95→47→HP loss 47）；23 窗口 CSV 对照与多段极端情况仍待真机 |
| 3 硬浮点/模型 | `guest_call_fp` Lua/native v14/WASM；4int+3float 反馈布局三后端夹具；**M5 模型 draw 回调 + 骨骼矩阵（`game.model.draw`/`before_draw`/`after_draw`、`model.lua`、`content.register_weapon` 名称）** | `RUNTIME-MODS-API.md`、`RUNTIME-MODS-REPLAY-SOURCE-NOTES.md`、`RUNTIME-MODS-GUIDE.md §7.9ac` | 真实游戏：猎人根 joints19/子模型/武器模型路径、joint shift+restore 实机截图；**VB/IB 读取 + 安全同字节写回已实机（M5-4，run62/63）；修改内容上传/自定义网格未做**；外部 Windows/Android 实机除外 |
| 4 Forge↔RM 状态 | `rm.shared_*` Lua + native v16 + WASM；`forge_snapshot.lua`（k=v 快照/失效规则）；`shared-test`/`snapshot-test` | `RUNTIME-MODS-API.md`（schema/k=v/失效规则） | Forge 侧写入适配器/guest 块；真实 Forge 插件联调 |
| 5 独立武器 | 注册/克隆/补丁/装备/UI、**原生名称（vtable+0xbc）**、**已有模型替换（model_id→swo170）**、**完整数值（base/level 表 + stats 扩展）**、**可见图标（含公会卡）**、**`obtain.box` 存档获取（run107/108）** 均已实机通过 | `RUNTIME-MODS-API.md` 武器/图标/获取章节、`RUNTIME-MODS-GUIDE.md` 教程 | 原生商店/工房/强化/派生 UI 注入、装备箱/商店/工房图标行与自定义网格仍待做；外部实机除外 |
| 平台 | Windows：Lua 5.4 默认 + `RM_LUA=luajit` + WASM（WAMR interp+AOT，CI 两套测试）；Android：Lua 5.4 默认 + `RM_LUA=luajit` APK + WASM 默认；Linux 双后端+WASM | STATUS “平台后端矩阵”、README | Windows/Android 实机、Android LuaJIT JIT W^X |

（以上为 2026-12-24 的 P5 收尾快照；当前基线见 `RUNTIME-MODS-STATUS.md`：`make ci` **1546 checks** 双后端 + `test-mod-shaders` + `test-touch-buttons` + audio-pack 57、`make leak-runtime-mod` **1298/0**（正常 1546/0）、**56** 项导出、docs 92/0、`test_mhgu_ports` 已随内置 port 清理移除（run205）；分层架构 Phase 1/2 落地（L0 Host Hook 框架 / L1 MHGU 玩法框架：`runtime_mod_gameplay.c`、`mod_native_gameplay.h`、`check_layering.py` 守卫）；P2 预览版后新增统一 Runtime Mods 面板/依赖状态/`rmod_list` 模组清单（轮 35）、全平台 drop-in 自动加载/`# off:`/残留行忽略（轮 36）、PR #22 native 接口发现/guest arena 统计、PR #23 可选场景特效接口、PR #24 场景图集。）

### 1. Windows 完整测试版 + 与 Forge 插件共存试跑

**调研**
- `windows-runtime.yml` 只产出 `windows-runtime-no-gamedll` artifact（`mhguxx-relink.exe`、updater、`mhgu_cloud.dll`、DLL/字体/pipelines、`mhgugame.dll.a`、`gamelib.id`）；`mhgugame.dll` 由各自游戏 dump 生成，不能上传/分发（版权 + 体积）。
- **已更新（2026-12-24）**：Windows `RM_WASM=1` 默认（WAMR interp+AOT 已接入并测试）、`RM_LUA=luajit` 可用并测试；Android `RM_WASM=1` 已有、`RM_LUA=luajit` 可交叉构建 APK；平台矩阵见 STATUS。
- Forge 插件在 `mods/nativeNX/plugins/*.nro`，RM 在 `runtime_mods/` + `enabled.txt`，加载器独立；之前真实游戏 smoke 做过 ForgeBench + RM 同场（P4 新 UI/输入未与 Forge 同场复测）。

**计划**
- [x] 修复 Windows 工作流（Lua POSIX、`sampler_init`、CI 依赖；见 STATUS "GitHub Actions 修复"）。
- [ ] `docs/WINDOWS-COEXIST-TEST.md` + 脚本：本地 `make gen` + `make` 或 CI artifact + 本地 `mhgugame.dll` 打包步骤；Forge+RM 共存测试矩阵（目录、F1、HUD/整页与 Forge 菜单互斥、同点 hook 冲突观察、日志检查）。
- [ ] 提供 `scripts/check_windows_coexist.sh`（Linux 侧可先检查产物/清单/日志；Windows 实机由项目方跑）。
- 外部：`mhgugame.dll` 本地构建与实机试跑、Forge 插件共存真机验证。

### 2. 命中结算事件（attacker / target / part / actual damage / attack instance）

> 反馈 v1（2026-12-24，`Relink_接口反馈_v1`）已并入：首版只读、单人本地猎人近战；字段 settle_id/attack_instance_id/hit_index/contact_tick/settle_tick/hp_before/hp_after/hp_loss/attribution 等已实现；验收对照见 `docs/WINDOWS-COEXIST-TEST.md` 末节。

**调研**
- `game.hit`（`0x370968`）是命中分发：`(hit system, attack, target, ...)`；`dummy.c`/`hitsync.c` 提供布局：attack `+0xc` owner、`+0x34` u16 attack number、`+0x38` s16 motion value、`+0x5c/+0x60` 帧窗口、`+0x6d`/`+0x3a` attack kind/type、`+0x70` shooter（shells）。
- 实际扣血：`FN_EN_DAMAGE = 0x29d6f8` `(enemy, part, damage, kind)`（dummy 把它改成 1 即每击 1 HP；说明 r2 是最终伤害、r1 是部位、r3 是伤害类型）；monster HP：`enemy + 0x1428` → status，HP `+0x370`、max `+0x374`（hpscale）；部位/状态字段在 status `+0x488` 等；`0x297ddc` 在 owner 上把本 update 命中结算进 HP/部位/KO。
- 攻击者是玩家还是怪物：owner 指针与 `sPlayer` 4 槽比较；目标 id：status `+0x1b6`。

**计划**
- [x] 命名点 `game.hit` 保留；`game.hit.damage`（`0x29d6f8`，args: enemy, part, damage, kind；逐笔 pending，BEFORE 可改 damage）；`game.hit.settle`（**`0x297ddc` 实际 HP 应用**，与 `game.monster.apply` 同地址别名，仅在存在 pending 命中时触发该名字）；BEFORE/AFTER 均可只读。
- [x] 宿主始终追踪 `game.hit` → attack context 环（attack ptr、owner、attack number、motion value、kind/type、target）；`game.hit.settle` 进入时记录 HP before（BEFORE）并在 AFTER 读 HP after（`H->track_*` + `fnhook_rm_update`）。
- [x] `rm.hit_context(call)`（Lua）返回表 + native ABI v16 `hit_context`（`RmHitInfo*`）+ WASM `rm_hit_context(call, out[25])`：attacker、attacker_is_player、is_local、attacker_slot、target、target_id、part、damage、kind、hp_before/after/loss/known、settle_id、attack_instance_id、hit_index、contact_tick/settle_tick、attribution、attack、attack_number、motion_value、attack_kind、attack_type、attack_shooter。
- [x] 反馈 #3 修正（2026-12-24）：① 交错攻击 `hit_index`：`runtime_mod.c` 新增 per-instance 计数表，保留当前攻击实例以及仍有待处理/已接触未伤害记录的实例计数，聚合仍为 0；反馈测试 `test_interleaved_hit_index`（3 种顺序 A-Y 均 `inst=1 idx=2`）；② `hit-settle-log` 输出 `settle_v17 [29 字段]`（约 145-180 字节，低于 500 字符日志上限），`scripts/hit_settle_csv.py` 同时解析新旧格式、对残缺/字段数不对行报 `Skipped N...` 并返回 1；`tests/test_hit_settle_csv.py` 7 检查并接入 `test-rmod-sdk`。
- [x] 反馈 #2 修正：延迟应用（damage 不改 HP，apply 扣血）、同帧多笔 `aggregate`、过量 `hp_loss<damage`、`unknown/ambiguous/matched` 归因测试；`hit-apply-test`；示例 `hit-settle-log` 切到应用阶段。后端探针：`native_hit_mod.c`/`wasm_hit_mod.c` + `test_hit_context_backends`。无头夹具 `hit-settle-test`（假 attack/status/player + 0x370968 → 0x29d6f8）验证字段/HP 前后/改 damage（30→25，HP 100→75）；结果 127；468 checks 双后端。**真实战斗已实机（2026-12-25）**：run122（on_damage 11→5、HP 2204→2199）、run130（HP 2204→2201、loss=3）、run137（猎人挥砍 39→19、dummy damage 19）；参见 `evidence/p2/`。
- [ ] 可选：Lua `lib/hit.lua` 提供 `on_settle(fn(info))` 便捷封装。

### 3. ARM 硬浮点调用 + 模型绘制前后/骨骼矩阵/顶点缓冲

**调研**
- `Cpu.v`：`f[64]`/`s[64]`/`df[32]`/`d[32]` 联合（s0..s15 = f[0..15]，d0..d7 = df[0..7]）；`f_2b0870(enemy, speed s0)` 实际从 `c->v.f[0]` 取 s0，保存/恢复 `c->v.d[8]`；AAPCS VFP 硬浮点。
- `dummy.c` 已有内部 `guest_call(c, FN_EN_SPEED)` 设 `c->v.f[0]` 的用法；RM 之前 `guest_call` 只暴露整数 r0-r3。
- 图形：RM 尚无 NVN/模型钩子（`runtime/nvn/` 有 device/queue/window/present）；模型/骨架/顶点更新点需用 `runtime/nvn/*` + `generated/main` 调研（Forge 通过 hook NVN 实现）。

**计划**
- [x] `guest_call_fp`（P5 M1）：`rm.guest_call_fp(addr, {ints, floats, doubles}) -> r0, f0, d0`；native ABI v14 `guest_call_fp`；整数 r0-r3(+栈) + floats s0-s15 或 doubles d0-d7（float/double 混用报错；整数+float 可混用）；反馈同布局测试：r0-r3=`0x1234,0,5001,0x81` + s0-s2=`6.0,0.0,1.0` → 返回 `0x600d`/f0=6.0（无串位）；`fp-test` 15 分。
- [x] WASM `rm_guest_call_fp`（ints/floats/doubles 指针 + r0/f0/d0 输出；`wasm_p4_mod` 4int+3float 校验）；native v14 `guest_call_fp`（`native_p4_mod` 校验）；真实游戏已知浮点函数验证（如 `FN_EN_SPEED` 安全场景/独立任务）仍待外部。
- [x] 模型/骨架（2026-12-24 实机通过）：命名点 `game.model.draw`（0xa94ff0，别名 `before_draw`/`after_draw`）+ `game.model.stage_draw`（0x71bed0）；`sdk/runtime-mod/lib/model.lua`（context/parent/path/resource/world/alpha/cull/joint_count/joints、`shift_joints`/`restore_joints`/`on_draw`）；真实游戏：猎人根 19 joints、子模型 arm9/wst8/leg7/helm6/hair3/face1、武器 `weapon\w07\swo171\ken171`(3)+`saya171`(1)；joint stride 0xa0、world +0x10；draw 前改 joint 并在 after 恢复已截图验证（run34/run35）。
- [x] VB/IB 顶点/索引缓冲**读取 + 安全同字节写回**（M5-4，`rm.nvn_draw(s)`，run62/63）；[ ] 修改内容写入/上传（dirty/GPU 同步）与自定义网格（M5-5）待做。
- [x] 顶点缓冲只读影子：`rm.nvn_draw(s)` 暴露 VB/IB `address/size`、index buffer、count、`what/lr/generation`（run62/63）；[ ] dirty/upload 与 Android Vulkan 同抽象待做。
- [ ] 安全：守卫 guest 指针范围（`kernel_mapped`）、矩阵/网格尺寸上限、避免在渲染线程做阻塞调用。

### 4. Forge ↔ Runtime Mods 状态共享

**调研**
- 当前加载器完全独立（`runtime_mods_init` 独立于 Forge；Forge 插件为 NRO，ABI/生命周期/线程模型不同；不互相导出符号）。真实共享不能靠隐式符号。
- 可用中性媒介：`runtime_mods/shared/` 文件 KV（原子写）、guest 内存块（RM `guest_alloc` + 地址发布）、或 host 侧 socket/事件；Forge 插件需能读/写该媒介（Forge `forge_fs_*` 仅 app:/savedata:，guest 内存需其 SDK 能力/地址发布）。

**计划**
- [x] 设计 **opt-in host 中介共享**：`rm.shared_set/get/delete/exists/keys`（`runtime_mods/shared/<key>`，原子写、key 白名单、≤64KiB/值；Lua；`shared-test`）；`sdk/runtime-mod/lib/forge_snapshot.lua`（k=v 快照 `parse/read/is_current`；`snapshot-test`）；`docs/RUNTIME-MODS-API.md` 的 schema/k=v 示例与失效规则；native ABI v16 `shared_*` + WASM `rm_shared_*` 已补齐（`native_p4_mod`/`wasm_p4_mod` 探针）；Forge 侧写入适配器后续。
- [ ] 发布 guest 共享块（`rm.shared_guest_alloc` → 固定布局 KV + magic/version，写地址到 `runtime_mods/shared/guest.addr`），供 Forge 插件通过 guest 内存读取（若 Forge SDK 支持）；并写 `docs/RUNTIME-MODS-FORGE-SHARED-STATE.md` 说明 schema/版本/所有者和 Forge 侧适配器最小示例（NRO 侧伪代码）。
- [ ] 测试：Lua/native/WASM 读写/删除/并发/大小限制/重启持久化；Forge 侧由外部适配器验证。

### 5. 独立武器：自定义模型、名称、图标、完整数值

**调研（截至当前）**
- 已实现：`content.lua`/`content_c.h` 注册（`game.equip.lookup` 钩子重写 base id、克隆槽+对象、`patches` 任意偏移改字节、托管补丁装备/卸载）；`layout=auto/direct/slot`；RM 自定义 UI 图标/名称（面板/HUD/整页）。
- 真实 save 标题界面探针：`manager=0x19ad2350`，装备各表全 0（需读档后才初始化）；`lookup(7,1..3)` 均 0 → 真实对象/槽布局与字段偏移需项目方 save 验证（`scripts/validate_mod_weapon.sh`）。
- 图标：`0x760918(manager, kind, value, float rect[4])`，`kind 4` = 武器 class → 图集 `eng\GUI\99_texture\HD_cmn_icon_GSM_NOMIP` 的 rect；`0x76e6a8(ui, slot, element, kind, value)` 应用。**（历史调研记录）** 原生菜单名称/数值表/图标后来已在 M4/P5 实现并实机，见 `RUNTIME-MODS-API.md` 武器/图标章节与证据。

**计划**
- [x] **P5-A 真实 save 确认（2026-12-25 已实机）**：用存档副本 + `scripts/real/save_custom_weapon.py --manifest` 生成 0x7f31 武器并读档→装备→进任务（run107/108）；lookup direct/slot/auto 与对象 patch 语义已按真实 save 固定；真实存档仍不触碰。
- [x] **P5-B 完整数值（2026-12-24 实机通过）**：武器 base 行（40B）+ level 行（LS 20B）布局已确认（参考 super-wzk/mhgu-mods + 实机 run43/44）；`content.weapon_stats` 精确读出 330/60/0%/3 孔/斩味 135/10/模型 171/音效 171/稀有度 9/价格 58000/排序 153；`register_weapon{stats={...}}` 扩展 level 表并实机显示 **攻击 777 / 会心 25% / 防御 +88 / 2 孔**（run47，`RUNTIME-MODS-API.md`）；见下方旧状态。
- [~] **旧 P5-B 说明**：entry 是 C++ 对象（vtable +0xbc 名称（**带 r1=等级参数**）、+0xc0 描述、+0x1c 稀有度、+0x20 价格、+0x08 模型 id）；`vt+0x98`(+0x15) 属性行；**武器等级 = piece+4 高 bits（0x4e→kind14,level2=LV3）**；poke 等级得攻击 310/320/330/310、防御+60/会心0%/3孔不变 → 330/60 来自等级/强化表；`content.local_player().level`/`weapon_level` 已加；`register_weapon{ stats={...} }`、等级表与 +0x0a 等字段语义待继续。
- [x] **P5-C 原生名称（实机通过，2026-12-24）**：武器条目 = C++ 对象（vtable 在 +0，id 在 +4）；名称方法 vtable **+0xbc**（`0x326dd8`，`r0=entry`→C 字符串）、描述 +0xc0；`content.register_weapon{name=...}` 自动钩住克隆对象的 +0xbc 返回自定义名称（UTF-8），并在实机装备详情显示 **“Relink Blade 测试”**（`.work/p5-real/run20/equip.png`）；修复 `layout=auto` 把 vtable 指针误当 slot 的 bug（`base+4==base_id` → direct）；无头测试 `content-name-test`。
- [x] **P5-C 图标钩子（部分）**：`scripts/validate_mod_weapon.sh` 的 `mod-weapon-verify` 已带 `game.equip.icon_rect` 实机探针；命名点 `game.equip.icon_rect`（`0x760918`，AFTER 重写 rect[4]）+ `game.equip.icon_set`（`0x76e6a8`）；`icon-rect-test`；自定义 class 可映射到现有图集 rect（`icon-rect-test` 503 checks）；纹理图集替换/独立图标、原生**名称**查询入口仍待真实 save 逆向。
- [x] **P5-C 原生名称**：vtable +0xbc 名称方法（+0xc0 描述）；实机验证自定义名显示；文本表/多语言与装备列表其他位置待扩展。
- [x] **P5-D 已有模型替换（2026-12-24 实机通过）**：entry+0x08 = 武器模型 id；`content.register_weapon{model_id=170}`（追加 patch offset 8 u16）实机把任务内武器模型从 `swo171/ken171`+`saya171` 换为 `swo170/ken170`+`saya170`，截图武器外观变化（run38）；`game.model.draw` 也可绘制拦截。
- [~] **P5-D 自定义网格/新资源**：自定义模型/骨骼资源加载、VB/IB 上传（需模型格式与加载器，工作量大）。
- [ ] **P5-E 可获取**：装备箱/道具表/商店/任务奖励入口或 save 写入辅助（结合 `save_tx`），需 save 验证。

### 里程碑顺序（每项含测试/文档/CI）
1. **P5-M1（本批）**：硬浮点 `guest_call_fp`（Lua/native v14/无头测试）+ 本计划文档。
2. **P5-M2（代码完成，待真机）**：`game.hit.settle` + 三后端 `hit_context` + 无头/探针夹具 + 三后端硬浮点校验完成；真实战斗/CSV 23 窗口由项目方实机验证。
3. **P5-M3**：共享状态 KV + guest 共享块（RM 侧三后端）+ Forge 适配说明；Windows 共存测试文档/脚本。
4. **P5-M4**：武器数值命名 patches + 名称/图标钩子调研/实现（需真实 save 反馈）；模型替换首版调研。
   - 已提供 `scripts/hit_settle_csv.py`（把 `hit-settle-log` 的 `settle {...}` 行转 CSV，便于和反馈 `v014b_命中对照_23窗口.csv` 对齐）；模型调研见 `docs/RUNTIME-MODS-API.md`。
   - 已提供只读日志示例 `sdk/runtime-mod/examples/hit-settle-log`，供项目方实机跑 `v014b_命中对照_23窗口.csv` 对照（settle_id/attack_instance_id/hit_index/ticks/hp_loss/attribution 等）。
5. **P5-M5（2026-12-24 部分完成）**：模型 draw 回调（`game.model.draw` 及 before/after 别名）、模型实例/骨骼矩阵（`model.lua`：`parent/world/resource/joints/joint_count`，joint stride 0xa0、world +0x10）、draw 前后修改与恢复已实机验证（run34/run35）；`game.model.stage_draw` 已暴露；VB/IB 读取 + 安全同字节写回已实机（run62/63），修改数据上传/自定义网格待做。

> **2026-12-24**：Anime Toon 10.0.0-beta.2（外部原生渲染模组）兼容性审计：宿主 v17 ABI/导出/材料加载器序言均匹配；守卫新增
> `hle_lookup_impl`/`hle_register` 导出检查（23/23 + 11/11）；详见 `ANIME-TOON-COMPAT.md`。其 `nvn.inc`/`sdk/observer.c` 作为
> 后续 M5 自定义网格/着色与模型观察的参考；不打包/不内置。

> **2026-12-24**：新增 `docs/RUNTIME-MODS-NATIVE-ABI-POLICY.md`：v17 冻结、只追加/独立导出、v17/v13 兼容视图与
> `native_abi_min/max` 协商；规划 call origin/浮点 call 参数与返回/>8 参数 guest_call/多浮点返回/虚表与 HUD 扩展；
> 现有 Anime Toon/Eden 等外部模组默认继续拿 v17 视图，零风险。
