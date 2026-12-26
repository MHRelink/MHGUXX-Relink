# Runtime Mods 状态、验收清单与逐轮记录

> 2026-12-25 整理：P1–P4 历史验收清单/逐轮记录已移到
> [`archive/RUNTIME-MODS-STATUS-HISTORY.md`](archive/RUNTIME-MODS-STATUS-HISTORY.md)（其中旧状态标记不再维护）；本文档保留
> **当前快照 + 校正后的 P1–P4 审计 + P2 逐轮记录**。API/规范见 [`RUNTIME-MODS-API.md`](RUNTIME-MODS-API.md) 与
> [`RUNTIME-MODS-GUIDE.md`](RUNTIME-MODS-GUIDE.md)，路线图见 [`RUNTIME-MODS-ROADMAP.md`](RUNTIME-MODS-ROADMAP.md)，
> 实机证据见 [`evidence/README.md`](evidence/README.md)。

## 当前状态快照（2026-12-26）

- **接入前 master 测试/CI**：`make ci` = native-abi 守卫 + `test-docs-links`（81 文件 0 断链）+ SDK/rmod_check + `test-runtime-mod` 双后端
  （LuaJIT + Lua54，**1025 checks**）+ `test-audio-pack` **57 checks**；`make leak-runtime-mod` **945/0**；
  `tools/check_host_symbols.py` **34 项导出**；`rmod_check` 0/0。近期 master CI 运行 success（`git log` / GitHub Actions）。
- **宿主 `rm.*` API**：函数入口/命名点钩子、事件、`guest_call/scan/alloc/exec`、代码/数据补丁、F1 设置/面板/HUD/整页、
  输入/键位/鼠标/触控、TCP/UDP、ROMFS/存档/数据、共享状态、内容目录/全局实例、音频 manifest、UI；三后端 LuaJIT/Lua54/WASM
  （WAMR Fast-JIT/AOT/interp）与 native v17 能力对齐；`MHGU_CONTROL`/`MHGU_INPUT` 注入的 Pad 按键并入 RM input snapshot（run148）。
- **注册层 `mhgu.*`**：`weapon/style/setting/hud/audio/item/equipment/trait/effect/monster/quest/map/recipe` + `finalize`；
  宿主内容 ID 占号/元数据/目录字段校验（`rm.content_claim/alloc/meta/get/list`；weapon_piece 0x100–0xffff、icon_slot 128–255、
  style_id 10–65535、model_id）；`obtain.box` → `data/obtain.json` → `save_custom_weapon.py` → 读档加载（run107/108）；
  全局实例 `rm.instance_*` + `mhgu.give` + native `rm_native_instance_v1`（`obtain.box` 自动建默认实例并写入 obtain.json）。
- **P2.2 风格/动作**：`style_id` 全局数字 ID；`on_damage`/`on_settle`（`game.hit.damage`/`game.hit.settle`）；`art_slots` 经 GU
  `art_capacity`（0x4778AC）覆写、`art_slots=0` 经 `art_ready`（0x4A26C8）禁用、非空 `arts` 数字列表经 `art_compatible`（0x477848）
  过滤；`commands`（run148 实机：两次 `X 6` 各触发一次）；真实怪物结算 run122（on_damage 11→5、HP 2204→2199）、run130
  （HP 2204→2201、loss=3）与猎人自身挥砍 run137（`[plcoll] hit`、on_damage 39→19、dummy damage 19）；**run153**（SUMMON+KEEPHP，无 DUMMY）
验证猎人挥砍真实 HP：on_damage raw=95→47 → HP 2196→2149 loss=47、raw=72→36 → HP 2086→2050 loss=36（keephp 一致）。
- **武器/图标/模型/音频**：武器表/自定义 stats/等级（`weapon_equip{level=...}`）、名称覆盖、独立模型替换与 M5 模型 draw/骨骼 hooks；
  可见图标覆盖 详情/大预览/右侧列表/队伍/通用 `0x76ea38` 行/**公会卡 0x7A41A0（run139/140，详情/列表回归 run141）**；
  `tools/audio_pack.py`（manifest/WAV 校验/ARC 校验/source-ARC+MCA 构建/确定性 overlay zip）+ `tools/arc_archive.py`（MIT 归因）；
  内置 DSP ADPCM 编解码 `tools/mhgu_adpcm.py` + `audio_pack --encode-wav`（完整 WAV→MCA→ARC；真实 15.arc 00/05rev 解码→编码→解码
  SNR 40.3/34.4 dB，17 条目/preserve/确定性全部 PASS）；真实 15.arc 校验（`docs/evidence/p2/audio-pack-real15-report.txt`）与重建 ARC 的
  ROMFS overlay 游戏内冒烟（run151）；**run152 读回**：`rm.romfs_read(.../15.arc)` 返回 `--encode-wav` 重建 ARC 的 len=275504/head/hash4k
  （原版 275777），证明游戏 RomFS 覆盖层确实提供重建 ARC。
- **文档**：RM 文档已合并为 `RUNTIME-MODS-API.md`（唯一 API/规范权威）+ `RUNTIME-MODS-GUIDE.md`（教程）+
  `RUNTIME-MODS-ROADMAP.md`（P2/P5）+ `RUNTIME-MODS-STATUS.md`（本文件）+ `RUNTIME-MODS-NATIVE-ABI-POLICY.md`；
  旧版 RM 文档/阶段报告归档在 `docs/archive/`；README 主介绍/多语言已加入 Runtime Mods（RM API）小节。
- **外部/历史**：PR #14（panel focus + scoped Forge companions）、PR #15（OHOS 功耗优化，`74bd3d6`）、PR #16（Android native
  应用内部暂存加载，`4f002c6`）已合并；PR #4–#13 已合并；上游 0.24.0/0.24.1 已同步；外部模组（Eden/Anime Toon）不打包/不内置。
- **Relink 内置注册后端**（[API §5.3.8](RUNTIME-MODS-API.md)）：Lua、Native、WASM 各自提交同一协议；高编号武器交易、私有图标、
  独立武器类别、道具、防具、护石和预设、物种与奖励、任务、地图、资源预载、风格和狩技无需 Forge 或 SDK NRO。
- **三端控制器与内容服务**：[大型怪物](RUNTIME-MODS-MONSTERS.md)支持逐帧选招、异常规则、动态采集与站立平台。Lua、WASM、Native 可共享内容目录和实例，分别提交 PCM 音效、场景特效和私有图集。离线单人可按 A 拾取和放下场景物件。
- **旧 SDK 共存**：可保留 `mhgu-sdk.nro` 及其内容插件。混用时旧 ABI 与新版注册共用表，须避让 ID。仅在当前槽没有新版扩展档时只读加载旧档；不合并、不回写旧档，切换前备份整个存档目录。
- **自定义招式与新狩技**：三端可声明 `moves`、`motion_banks`、`hunter_arts`。支持拔刀地面按键起手、原版槽替换、私有动画库、多段攻击、按键派生、自动接续与狩技取消。自定义狩技选装独立存档，三个槽分别计量、显示和消耗；另支持空中连段、单次命中弹道和 SP 模板。默认离线，`sync` 可选匹配版本的远端动作回放，不重复结算。
- **工房与动作增量**（参考 `mhgu-mods` 至 `0f76432`）：三端共用 `smithy` 分组、14 种质变、按武器实例绑定的 ZR 战灰。支持缩孔退珠、详情翻页、耗耐、转向、坡地直立和可选 HTS 挥击补判。修复整理后新增原版装备挤走扩展武器的问题。
- **本地验证**：Windows 测试宿主 LuaJIT 和 Lua 5.4 各 1222 checks / 0 failures（含 DLL、WAMR）。Relink 解释器和 JIT 已用模拟游戏环境测试启动、拒绝与回滚；
  正式镜像独立模式 362 个钩子、337 个原函数入口；混用 374 个钩子、349 个原函数入口、75 个旧 ABI 服务。模拟钩子表满后回滚到 0 个钩子。
  三端分别通过 GU 1.4.0 独立与混用回放，含旧 JSON、双向 ID 冲突、真实 `frontier_maps.nro` 回调与新版地图共存。三端怪物批次还在同一次回放中注册，使用模拟实例、宿主决策和采集池验证平台边界、采集点移动与耗尽、按 A 搬运、受伤中断及退场清理。
  回放用合成 LMT/HDP/HTS 和部分模拟服务，执行 GU 动作、碰撞、蓄力和装备详情逻辑；覆盖两套质变倍率、工房退珠、V2/V3 往返、跨页整理及两轮读档。宿主导出检查清单 41 项，v17/v13 表布局不变。`test-audio-pack` 57 checks 及 MCA/DSP 混音、Opus 编解码两项测试通过。
- **仍需实机**：怪物行为、交互与音画效果、狩技/换装/工房菜单、战灰操作、贴身挥击、狩技条和实际怪物扣血、交易和图标逐屏显示与恢复、存档往返、真实任务和场景、新编码 Opus 与游戏内 15.arc 语音。
  run171/172 仅验证已有格式 BGM 覆盖。动作/模型/AI 等资源由作者提供，联机收发仅做本地包回放；Windows/Android/OHOS 由项目方或贡献者验收。

## P1–P4 状态校正（2026-12-25；替代历史审计表）

> 2026-12-24 的旧审计把若干已完成项打了 ⚠️/未完成（原生菜单名称/图标、独立模型/数值表、真实 save 读档装备入任务、P1 #15/#16 等）；
> 按当前代码与证据校正如下。旧表见 `archive/RUNTIME-MODS-STATUS-HISTORY.md`。

| Phase | 状态 | 说明 / 剩余 |
|---|---|---|
| P1 | ✅* | 全部验收项已闭环或明确外部/决策：钩子/事件/客机内存/补丁/UI/HUD/整页/输入/键位/网络/ROMFS/存档/数据/崩溃归属/基准；#15 移动端：Android 构建+APK（Lua54/LuaJIT+WASM/native）与原生模组真机加载（PR #16，贡献者设备验证）；OHOS 构建/真机记录见 `PORT-OHOS-MIGRATION.md`；#16 Windows：`windows-runtime` CI 构建通过（Lua5.4+WASM、LuaJIT+WASM）；Windows/OHOS 实机运行仍由项目方（外部）。#17 信任模型（无签名/权限门槛）。 |
| P2 | ✅* | WASM（Fast-JIT/AOT/interp）、指令级钩子、UI 控件/纹理/自绘/HUD/整页、动态上限、性能与三后端对等；实机项见证据。 |
| P3 | ✅* | 工具链（rmod_new/pack/audit/check）、教程/作者文档/审核、CI/valgrind/长跑、冲突合并、动态向量；`rmod_check` 0/0。 |
| P4 | ✅* | **三后端对齐并完成实机闭环**：资源覆盖+三后端枚举、C content 库（native/WASM）、存档事务（三后端 `save_tx_*`）、输入/键位/网络/摇杆触摸/HUD/整页、RomFS/save/data；武器深水区：lookup direct/slot/auto、真实 save 副本读档→装备→进任务（run107/108）、自定义名称/数值表/等级/独立模型/可见图标（含公会卡 run139/140）、`on_hit`/`on_damage`/`on_settle` 真实结算（run122/130/137）、commands（run148）；Windows CI 构建、Android native 真机加载（PR #16）。**剩余外部/边界**：OHOS native 按政策禁用（Lua/WASM）；Windows/Android/OHOS 运行时实机由项目方/贡献者验证；原生商店/工房/强化/派生 UI 与真实内容表注入属于 P2/P5 后续（见路线图），不再算 P4 未完成。 |

## P2 目标轮 1/256：全局内容元数据注册表（P2.1 第一步）

- 宿主 `RmClaim` 增加 JSON 元数据：`rm_host_content_meta_set/get/count/at` + Lua `rm.content_meta/ content_meta_get/content_list`；
  ID 必须由本模组 claim，元数据 ≤8192B，模组回滚/卸载/shutdown 自动释放。
- `mhgu.finalize()` 为每个武器写 `weapon_piece` 元数据（id/name/piece_id/kind/base_id/icon_slot/style/obtain_box/box_level），
  其他模组可在自己的 Lua 状态用 `rm.content_list("weapon_piece")`/`content_meta_get` 枚举/读取（跨模组注册表基础）。
- 无头测试 `test_mhgu_content_meta`：`registry-id-a` + `registry-meta-reader` 跨模组读取 `ok n=1 owner=registry-id-a` +
  `"piece_id":32576`，卸载后 reader 单独 `bad n=0 owner=nil meta=nil`；`make ci` **749 checks** 双后端、valgrind **669/0**。
- 同步更新 `RUNTIME-MODS-API.md` §5.3.3、`RUNTIME-MODS-API.md`、`RUNTIME-MODS-ROADMAP.md`（P2.1 进行中）、`docs/README.md` 快照。
- P2 调研记录：快速验证了任务内暂停菜单（页 1 道具袋/调和/任务确认/随从/猎人笔记/暂停；页 2 能力值/装备详情/动作/选项/放弃任务）与
  营地 `A` 交互（未打开道具箱）——装备箱/商店/工房 UI 不在当前快速任务流程的暂停菜单里，后续需主线/集会所存档或 native 行 hook 定位；
  当前剩余图标行与交易 UI 原型仍待 P2 后续轮次。

## P2 目标轮 1/256：风格全局数字 ID + `style_id` 元数据；据点加载路线

- `mhgu.style` 支持 `style_id=10..65535`（显式占号/自动分配，与 `weapon_piece` 共用宿主 `RmClaim`）；`finalize()` 写 `style_id`
  元数据（`id/name/style_id/base/art_slots/arts/kinds/custom`），与 P2.1 `content_meta` 通道共用；解锁跨模组/后续 native 风格引擎解析。
- 测试：`registry-test` 通知新增 `sid=10`；`registry-meta-reader` 验证 `style_id` 列表与 `{"id":"regtest:valor","name":"Valor Test",
  "style_id":10,"base":5,"art_slots":3,"arts":[],"kinds":[7],"custom":false}`；`make ci` **749 checks** 双后端、valgrind **669/0**。
- 实机路线：确认 `MHGU_QUICKHUNT=town`（停据点）/`MHGU_QUICKHUNT_TOWN=<n>` 与标题自动 A 流程；无 quickhunt 时手工 `A`×5 可依次
  跳过片头→标题→角色选择→确认→进入据点（run114/115，`context: town`，自定义太刀 0x7f31 在据点显示/风格激活）；证据
  `docs/evidence/p2/run115-hub-save-loaded.png`。据点暂停菜单页 1=道具袋/调和/任务确认/随从/好友/对话，页 2 同任务内（能力值/装备详情/动作/选项）。
  商店/工房/装备箱/公会卡仍需据点设施交互或 native 行 hook；后续用 `QUICKHUNT=town`/`QUICKHUNT_TOWN` 继续。

## P2 目标轮 2/256：结算回调 `on_damage`/`on_settle`（P2.2）；据点→Bherna 路线

- `mhgu.style` 新增 `on_damage(ctx, call)`（`game.hit.damage` BEFORE；`rm.call_arg(call,2)` 读原始伤害，`call_set_arg(call,2,n)`
  改写）与 `on_settle(ctx, call)`（`game.hit.settle` AFTER；`rm.hit_context()` 读 hp_before/after/loss）；仅激活风格生效。
- 无头 `test_mhgu_on_damage_settle`：原始伤害 100 → on_damage 改 50 → `game.hit.damage` 累计 50 → `game.hit.settle`
  HP 100→50、on_settle 标记=1、0 错误；`make ci` **749 checks** 双后端、valgrind **669/0**。
- 实机探针 `scripts/real/mods/onhit-real`（存档副本 0x7f31 + 任务 404 + `MHGU_DUMMY=1` + `MHGU_DUMMY_FACE=1` +
  `MHGU_START_AREA=1`）：run119 到达任务、dummy `holding 0c18b9a0`、风格激活；但画面停在营地式区域、X 键 5 次未触发命中日志
  （`[dummy] hit` 未出现），**真实怪物上的 on_damage/on_settle 结算尚未实机确认**；待下轮调整站位/按键或等训练场/任务实测。
- 实机导航（P2 UI 铺路）：`MHGU_QUICKHUNT=town` 停在据点；X 打开村庄移动菜单（Kokoto/Soaratorium/Hunters Pub/Pokke/Bherna/Hub/Hire/Yukumo），
  DOWN+LEFT+A+A → Bherna（`[discord] town 1`）；据点/村庄暂停菜单页 1=道具袋/调和/任务确认/随从/好友/对话（无装备箱/商店/工房入口，
  需设施 NPC/箱子交互或行 hook）；Y=猎人搜索；证据 `docs/evidence/p2/run116-travel-menu.png`、`run118-bherna-village.png`。

## P2 目标轮 3/256：`art_slots` 实际应用（GU `art_capacity` hook）+ 训练场/村庄实机试探

- `mhgu` 在存在带 `art_slots` 的风格时注册 `rm.hook(0x4778AC, rm.AFTER)`（GU `art_capacity(manager, style)`；super-wzk 偏移
  `0x2778AC` + 文本基址 `0x200000`）：激活风格且 `art_slots~=nil` 时 `call_set_result(math.floor(art_slots))`；未激活/未设时
  保留原值。`art_slots` 不再只是元数据（`arts` 列表/狩技表/风格列表仍待 native）。
- 无头 `test_mhgu_art_capacity`：未激活返回原值 `0xABCD`（dispatch stub）→ `hit_call` 触发装备/风格激活 → 返回 2（`art_slots=2`，
  0 错误）→ 卸载后不再覆写；`make ci` **749 checks** 双后端、valgrind **669/0**。
- 实机试探：run120（任务 404 + `START_AREA=4` + `MHGU_DUMMY=1/FACE/FIXED`）到达真实林区（area 4），dummy
  `fixed at 0.0 0.0 240.0, hunter at 0.0 0.0 0.0`、`holding 0c2d0060`，但 X/A 按键 5+ 次仍无 `[dummy] hit` 日志、画面无怪物 →
  **训练场命中与真实 on_damage/on_settle 仍未实机确认**（可能站位/朝向或按键布局原因，待下轮用 dummy 控制命令/其它键位排查）。
- 实机导航：run121 从据点 X→Bherna，`STICK_UP 45` 可向前走向铁匠铺（角色位置变化），仍未能打开道具箱/商店/工房；后续可继续
  走位/交互或直接做 native 行 hook。

## P2 目标轮 4/256：真实怪物上 `on_damage`/`on_hit` 实机验证；on_settle 探针修正

- 实机方法：`MHGU_QUICKHUNT=404 MHGU_START_AREA=4 MHGU_SUMMON=240 MHGU_SUMMON_KEEPHP=1 MHGU_PLCOLL=1` + 存档副本 `save-grant`
  + `scripts/real/mods/onhit-real`（注册 0x7f31、风格 base valor、on_damage 减半、on_hit/on_settle 日志）。
- **run122 成功命中**：`[rm:onhit-real] on_damage raw=11 -> 5 part=3 kind=1` → `on_hit result=0` → `on_settle` 触发；
  `[dummy] keephp: HP 2204/2204` → `HP 2199/2204`（实际扣 5）→ **证明 on_damage 的 `call_set_arg(call,2,n)` 改写了真实伤害结算**，
  且 on_hit/on_settle 在真实怪物命中链路触发；证据 `docs/evidence/p2/run122-ondamage-real.txt`。
- 发现：`rm.hit_context(call)` 需要传 call 句柄；run122 探针写成无参 `rm.hit_context()` → on_settle 的 hp_before/after/loss 为 nil；
  已修正探针并在 run123/124 复测，但这两次 X 挥砍未命中（summon 后站位/时序随机），真实 on_settle 的 HP 上下文待下次命中复测；
  无头 `test_mhgu_on_damage_settle` 已验证 100→50、HP 100→50、on_settle 触发。
- 计数不变：**749 checks / 579 leak**；实机证据入库 `docs/evidence/p2/run122-ondamage-real.txt`。

## P2 目标轮 5/256：P2.3 内容目录 ID/元数据（item/equipment/trait/monster/quest/map/recipe）

- 宿主 `content_kind` 新增 7 个内容命名空间：`item`、`equipment`、`trait`/`effect`、`monster`、`quest`、`map`、`recipe`
  （各 0x100..0xffff；与 weapon_piece/style_id 等共用 `RmClaim`/`content_meta`）。
- `mhgu.item()/equipment()/effect()/trait()/monster()/quest()/map()/recipe()` 新增 `content_id`（显式占号或自动从 0x7000 起按 kind 分配）
  并写 `content_meta`（id/name/kind/content_id；recipe 附 recipe_kind/item/price，equipment/item 附 base_id）；跨模组可 `content_list`。
- 无头 `test_mhgu_metadata_content_ids`：`registry-extras` + `registry-extras-reader` 验证 7 类 ID/meta（item 0x7010、
  equipment/trait/monster/quest/map 0x7000、recipe 0x7011 及 `recipe_kind:"shop"`/`price:120`）；`registry-extras-dup` 同 item 0x7010
  冲突报错 `content id item 0x7010 already claimed by mod registry-extras`，卸载后单独加载成功；`make ci` **749 checks** 双后端、
  valgrind **669/0**。
- 本轮 on_settle 实机复测（run125，SUMMON=240 + 6 次 X）未再命中，真实 on_settle 的 HP 上下文仍待下次命中；无头 100→50 已过。

## P2 目标轮 6/256：P2.4 音频/语音资源管线（manifest + WAV 校验 + 确定性 overlay zip）

- `mhgu.audio` 在 `finalize()` 写 `<runtime_mods>/<mod>/data/audio.json`（id/name/target_arc/mod_folder/slots/preserve/
  preserve_patterns/audio_spec/gain_authority/target_peak_ceiling_dbfs）；修正 `mod_folder` JSON 转义问题（不再把引号替换成 `_`）。
- 新增 `tools/audio_pack.py`：读 `data/audio.json`；`--wav-dir` 逐槽校验 48kHz/单声道/16-bit PCM/峰值≤-1.0 dBFS/非空；
  `--arc` 接收外部工具预构建的目标 ARC；`--out-dir` 生成确定性 zip（固定 2020-01-01 时间戳/0o600/跨平台，条目
  `<mod_folder>/romfs/<target_arc>`）+ `_build_info/build_report.json`（arc/zip sha256、逐槽 WAV 信息、errors/warnings）；
  无 `--arc` 时可作纯 manifest/WAV 校验器；不做 MCA/ADPCM 编码或 ARC 重打包。
- 测试：`tests/test_audio_pack.py` **20 checks**（合法构建/确定性字节一致/zip 内容=ARC/报告、采样率/峰值/缺 WAV、重复 target/
  preserve 重叠/`..`/多级 mod_folder/非正 gain、manifest-only、缺 arc、CLI）；新增 `make test-audio-pack` 并加入 `make ci` 与 CI
  workflow；无头 `test_mhgu_registry` 断言 `data/audio.json` 含 target_arc/槽 target/preserve_patterns（`make ci` 现 **749 checks**
  双后端 + audio-pack 20；`make -j8` 通过；valgrind **669/0**）。

## P2 目标轮 7/256：P2.1/P2.3 交易/获取目录（obtain 摘要 + recipe 元数据）

- `weapon.obtain` 结构校验：`box`/`shop{price,rank,stock}`/`forge{materials,price}`/`upgrade`/`derive`/`notes`；`weapon_piece` meta 新增
  `"obtain":{...}` 摘要（box/shop/forge/upgrade/derive），交易/UI/其他模组可经 `rm.content_list("weapon_piece")` 读取。
- `mhgu.recipe` 校验/元数据：`kind=shop|forge|upgrade|derive`，可选 `content_id`（全局 recipe ID）、`target`、`item`、`price`（≥0）、
  `materials={{item,qty}}`；写 `recipe` meta（含 recipe_kind/target/item/price/materials），跨模组可读。
- 无头 `test_mhgu_trade_catalog`：`registry-trade`（weapon 0x7f60 + recipe 0x7020/0x7021）+ `registry-trade-reader` 验证
  weapon meta 的 obtain 摘要与 recipe 的 target/materials/price（含数字 item id 28673）→ `ok w=true f=true s=true`；
  `registry-trade-bad`（shop.price=-1）报 `obtain.shop.price must be >= 0`；`make ci` **749 checks** 双后端 + audio-pack 20、
  valgrind **669/0**；`make -j8` 通过。
- 边界：交易/获取仍为目录/元数据层；商店/工房/强化/派生真实 UI 行与购买/生产执行待 native 行 hook（P2.1 后续）；`obtain.box`
  维持既有 manifest→save 工具→读档闭环（run107/108）。

## P2 目标轮 8/256：P2.4 ARC 结构校验（audio_pack 二期）

- `tools/audio_pack.py` 新增只读 ARC 校验：解析 MHGU ARC 头/条目表（`ARC\0` + 版本/条目数 + 80B 条目；布局遵循
  MHGUWorkshop ArcTool.py，MIT，(c) 2026 Daze，`tools/licenses/ArcTool-LICENSE.txt`，仅只读解析）、校验条目范围与 zlib 完整性；
  `--arc` 时要求每个 slot target 在 ARC 中存在、显式 preserve 存在、每个 preserve_pattern 至少匹配一条；报告 `arc.version/entries/matched`。
- 测试 `tests/test_audio_pack.py` 扩到 **26 checks**：合成 ARC（含压缩条目）合法构建/确定性/匹配；slot 缺失、preserve 缺失、
  pattern 无匹配、坏 magic 等错误；`make test-audio-pack` 通过；无头计数/valgrind 不变（676/596）。
- 边界不变：不编码 MCA/ADPCM、不重打包 ARC；真实 `15.arc`/录音仍由用户自备、外部 Voice Tools/编码器生成。

## P2 目标轮 9/256：P2.1 native 全局内容目录查询导出 `rm_native_content_query_v1`

- 新增独立导出 `rm_native_content_query_v1`（`runtime/mod_native_content.h`，version 1 `RmNativeContentQueryV1 { size, version,
  meta_get, meta_count, meta_at }`）：native 模组经 dlsym/GetProcAddress 只读查询全局 `RmClaim` 元数据目录（weapon_piece/style_id/
  item/equipment/trait/monster/quest/map/recipe）；字符串 NUL 截断安全；无需 `RmHostApi`；不改变 v17 API 表。
- 导出守卫 `tools/check_host_symbols.py` 26→**27 项**（Windows CI 构建后校验）。
- 测试：新增 native fixture `tests/native_content_mod.c`（dlsym 查询 Lua 注册的 `nativemeta:blade` 0x7f70：count=1、meta_at id/owner/json、
  meta_get 成功、缺失/未知 kind/越界=0、小缓冲截断 NUL 安全）→ notify `native-content/ok`；`tests/test_runtime_mod.c::test_native_content_query`
  断言 loaded=2/failed=0、notify ok、0 错误；`make ci` **749 checks** 双后端 + audio-pack 26、valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-NATIVE-ABI-POLICY.md` 独立导出章节、`RUNTIME-MODS-API.md` §5.3.6、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（679/599、27 导出）。

## P2 目标轮 10/256：P2.1 native 内容 ID 写路径（claim + meta_set 独立导出）

- `runtime/mod_native_content.h` 扩展：`RmNativeContentClaimV1 { size, version, kind, id(0=自动), json, out_id }` +
  `rm_native_content_claim_v1(api, spec)` / `rm_native_content_meta_set_v1(api, kind, id, json)`；native 模组可占号/自动分配/写全局
  内容 metadata，与 Lua `RmClaim` 共用冲突/释放逻辑（metadata 设置失败回滚刚占号）；导出守卫 27→**29 项**。
- 修复内部 `rm_host_content_claim_auto` 对 `rm_host_content_claim` 返回值（1=成功）的判断（此前把成功当失败）。
- 测试：`tests/native_content_mod.c` 扩为只读查询 + 写路径：显式 claim 0x7f71 + metadata、trait 自动分配（0x100..0xffff）、重复占号被拒、
  `meta_set` 更新后读回（weapon_piece 计数=2、owner=native-content、`"updated":true`、trait 计数=1）；`test_native_content_query`
  卸载 native 后启动 `registry-native-free`，Lua 重新占 0x7f71 成功（释放验证）；`make ci` **749 checks** 双后端 + audio-pack 26、
  valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-NATIVE-ABI-POLICY.md`（写路径 + 29 导出）、`RUNTIME-MODS-API.md` §5.3.6、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（681/601、29 导出）。

## P2 目标轮 11/256：真实怪物 `on_settle` HP 上下文实机确认（run130）

- 探针 `scripts/real/mods/onhit-real` 已改为 `rm.hit_context(call)`；环境 `MHGU_QUICKHUNT=404 MHGU_START_AREA=4 MHGU_SUMMON=240
  MHGU_SUMMON_KEEPHP=1 MHGU_PLCOLL=1` + 存档副本 `save-grant`。
- run130 命中：`on_damage raw=6 -> 3`、`on_hit result=1`、`on_settle hp_before=2204 hp_after=2201 loss=3`；`[dummy] keephp: HP
  2201/2204` → **真实结算 HP 前后/损失与 on_settle 读数一致，on_damage 改伤 6→3 生效**；证据 `docs/evidence/p2/run130-onsettle-real.txt`。
- 诚实边界：run122/run130 命中日志 `hate pal` 很高、伤害较小（6/11），攻击来源可能是随从/非玩家挥砍（`kind=0/1`），不是猎人 X 挥砍
  的单独确认；不过走的是真实 `game.hit`/`game.hit.damage`/`game.hit.settle` 怪物结算链路。run129/128 用 `dummy 220/120` 拉到镜头前
  后 X 挥砍仍未命中（待确认攻击键/时机）。计数保持 **749 checks / 601 leak**；文档：REGISTRY §5.3.3、RUNTIME-MODS-ROADMAP.md、evidence README。

## P2 目标轮 12/256：P2.4 source-ARC + 预编码 MCA 构建（audio_pack 三期）

- 新增 `tools/arc_archive.py`（ARC parse/build/replace；改自 MHGUWorkshop ArcTool.py，MIT，(c) 2026 Daze，`tools/licenses/ArcTool-LICENSE.txt`）。
- `tools/audio_pack.py` 新增 `--source-arc FILE --mca-dir DIR`：读源 ARC，按槽读取预编码 `<wav 同名>.mca`（如 `00.mca`/`05rev.mca`），
  替换对应 `target` 条目（zlib 压缩），preserve/preserve_patterns 条目原样保留，校验条目数/替换字节一致，生成新 ARC（不原地改源 ARC）；
  `--out-dir` 写 `_build_info/<target>.arc` 并打包确定性 zip + `build_report.json`（source/output sha256、replaced、zip sha256、mca 信息）；
  无 `--out-dir` 时仅校验/构建并报告 output sha。`--arc` 与 `--source-arc` 互斥；`--mca-dir` 必须配 `--source-arc`。
- 测试 `tests/test_audio_pack.py` **38 checks**（新增 12）：合成源 ARC + MCA 构建成功、替换字节、preserve 不变、源 ARC 不变、条目数、
  确定性、无 out-dir、缺/空 MCA、参数错误；`make test-audio-pack` 通过；runtime 计数/valgrind 不变（681/601）。
- 边界：不编码 MCA/ADPCM（需外部编码器）；真实 `15.arc`/录音由用户自备；游戏内音频替换未实机验证。

## P2 目标轮 13/256：公会卡图标实机证据 + 审查合并 PR #15（OHOS 功耗优化）

- **PR #15**（`fengs2021:port/ohos`，OHOS 功耗优化 28 文件 +822/-50）审查并合并到 master（merge commit `74bd3d6`，PR 提交 `adcb566`/`620ebeb`/`4854fe5`）：
  - 共享改动均在 `MHGU_OHOS`/`__OHOS__` 或移动端守卫内：`ShowPower` 配置（Off/WithFPS/ByItself）、`touch_displays.h` 增加 `display_power` +
    `_Static_assert`、`overlay.cpp` 桌面 `POWER_OFF`、`host_input.c` 的 `power_tier_note_input` 仅 OHOS、`dispatch.c` lr 偏移打印；新文件
    `power_tier.c`/`perfstats.c` 在 Linux 可编译；OHOS 行为由作者 SGT-AL10 真机 + arm64/x86_64/linux/android 构建验证（本地未复测真机）。
  - 合并前本地验证：`make -j8` OK；`make ci` OK（749 checks + audio-pack 38 + docs-links）；`make test-settings test-settings-panel test-touch
    test-touch-hud` OK（touch 7005 checks）。PR CI 在合并时仍 pending（其 branch 基于较早 master，但 merge-tree 干净、本地对应测试通过）。
  - 文档：`docs/PORT-OHOS-MIGRATION.md` 新增“功耗优化 / 性能（PR #15）”章节（LTPO/rate hint/空闲档/ShowPower/推送唤醒/修复/验证边界）。
- **公会卡实机（run136）**：Bherna 菜单页2 含 公会卡片（`run131-village-menu2.png`）；公会卡第 2 页装备行显示自定义名称 `注册测试太刀`，
  图标仍是原版 LS 粉太刀（`run136-guild-card.png`/`run136-guild-card-crop.png`）→ 剩余图标行属 native 行级 hook；`RUNTIME-MODS-API.md`
  增补章节；证据入库 `docs/evidence/p2/`。
- 计数/测试不变：749 checks/601 leak、audio-pack 38 checks、docs-links 80 文件 0 断链。

## P2 目标轮 14/256：P2.1 全局装备/内容实例表（`rm.instance_*` + `mhgu.give`）

- 宿主 `RmInstance`（连续数组 `vec_grow_contig`，自动递增 ID、shutdown 重置）：`rm_host_instance_create/get/count/at/update/delete/release`；
  实例必须引用已占号内容（`RmClaim` 存在）；JSON ≤4096B；level 0..32；update/delete 仅属主；rollback/unload/shutdown 自动释放。
- Lua 绑定：`rm.instance_create(kind, content_id, level, json?)`、`rm.instance_get(id)`、`rm.instance_list([kind])`、
  `rm.instance_update(id, level, json?)`、`rm.instance_delete(id)`；`mhgu.give(weapon_id, {level, meta?})` 为已 finalize 武器创建
  `weapon_piece` 实例（默认 meta `{"weapon":"...","level":L}`）。
- 修复实现期 bug：实例数组最初误用 `vec_new`（指针数组）导致跨模组 count=0，改 `vec_grow_contig` 后正常。
- 无头 `test_instance_registry`：创建 0x7f72 两个实例（level 3 + level 1，ID 1/2）；`registry-instance-reader` 跨模组读 owner/level/meta，
  验证他模组 update/delete 被拒；卸载后 reader 单独列表为空；重启后 ID 重置 1/2；`make ci` **749 checks** 双后端 + audio-pack 38、
  valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-API.md` §5.3.7、`RUNTIME-MODS-API.md`、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（687/607）。实例当前为运行时全局表（不写存档；存档获取仍 `obtain.box`/save 工具）。

## P2 目标轮 15/256：native 实例 API `rm_native_instance_v1`

- 新增独立导出 `rm_native_instance_v1`（`runtime/mod_native_content.h`，version 1 `RmNativeInstanceV1 { size, version, create, get, count,
  at, update, remove }`）：native 模组可创建/查询/更新/删除全局实例，与 Lua `rm.instance_*`/`mhgu.give` 共用 `RmInstance` 表；`create/update/remove`
  传本模组 `api`（`native_api_mod`），`get/count/at` 只读无 api；字符串 NUL 截断安全；属主校验/卸载释放沿用宿主；导出守卫 29→**30 项**。
- 测试：`tests/native_content_mod.c` 为 native 占号 0x7f71 创建 level 2 实例 → count/at/get 校验 kind/content_id/owner/meta → update 到
  level 4 + meta `"up":1` → get 校验 → remove 且 count=0；`test_native_content_query` 随后启动 Lua `registry-inst-free` 断言
  `instance_list("weapon_piece")` 为空（native 卸载释放）；`make ci` **749 checks** 双后端 + audio-pack 38、valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-NATIVE-ABI-POLICY.md`（`rm_native_instance_v1` + 30 导出）、`RUNTIME-MODS-API.md` §5.3.7、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（688/608、30 导出）。

## P2 目标轮 16/256：P2.2 `arts` 允许列表 + `art_slots=0` 禁用（GU `art_compatible`/`art_ready` hook）

- `mhgu.style.arts` 改为**数字狩技 ID 数组**（0..65535，校验）；非空时注册 `rm.hook(0x477848, rm.AFTER)`（GU
  `art_compatible(manager, weapon, art)`；super-wzk 偏移 0x277848 + 基址 0x200000）：激活风格仅列表内 art 兼容（返回 1），其余返回 0；
  空/未设保留原值。`art_slots=0` 时注册 `rm.hook(0x4A26C8, rm.AFTER)`（`art_ready(actor, slot)`）返回 0；其他值保留原值。
- 无头 `test_mhgu_arts_list`：`arts={100,200}` → 100=1、200=1、150=0；`art_slots=2` 时 `art_ready` 不覆写；`art_slots=0` 时
  `art_ready`=0；无 arts 列表时 `art_compatible` 不覆写；卸载后 hook 不再覆写；0 错误；`make ci` **749 checks** 双后端（+audio-pack 38）、
  valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-API.md`（`art_slots`/`arts` 行与 P2.2）、`RUNTIME-MODS-API.md`、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（698/618）。
  仍未做：狩技表/风格列表/换装菜单实际写入（native 风格引擎）、真实狩技菜单实机确认。

## P2 目标轮 17/256：猎人自身挥砍命中实机确认（run137，修复 probe 风格）

- 定位原因：探针 `scripts/real/mods/onhit-real` 之前用 `base="valor", apply=true`；Valor 风格拔刀 X 是 **Guard Point**（不造成伤害），
  所以 run128/129 的 X 未命中；run122/130 的命中来自随从/非玩家挥砍。将探针改为 `base="guild", apply=false`（原生 Guild 拔刀攻击）。
- run137（任务 404 + `START_AREA=4` + `MHGU_DUMMY=1/FACE/FIXED` + `MHGU_PLCOLL=1`）：
  `[plcoll] hit: attack 0c0f6e00 open 10.00` → `on_damage raw=39 -> 19 part=3 kind=1` → `[dummy] hit: part 3, damage 19, kind 1`
  → `on_hit result=0` → `on_settle hp_before=2203 hp_after=2202 loss=1`；**猎人自身挥砍命中并成功改写伤害**。
  说明：`MHGU_DUMMY=1` 固定每击只扣 1 HP 以保持目标耐久（`[dummy] hit` 的 damage 为“本应伤害”）；真实 HP 账本由 run130（SUMMON+KEEPHP）
  证明（on_damage 6→3、HP 2204→2201 loss=3）。
- 证据：`docs/evidence/p2/run137-hunter-hit-real.txt`；`RUNTIME-MODS-API.md` §5.3.3、RUNTIME-MODS-ROADMAP.md、evidence README 同步；
  探针 `scripts/real/mods/onhit-real/main.lua` 已更新 guild 风格。计数不变：749 checks/618 leak、audio-pack 38、docs-links 80 文件 0 断链。

## P2 目标轮 18/256：公会卡装备行图标修复（P2.1 剩余图标行首个闭环）+ 合并 PR #16（Android native 暂存加载）

- **PR #16**（`Akumi-xu:fix/android-native-mod-staging`，3 文件 +65/-11）：Android 上共享存储的原生 Runtime Mod 入口 `.so` 被 linker namespace
  拒绝；`native_open_lib` 仅在 Android 下将入口库暂存到 `SDL_GetAndroidInternalStoragePath()` 临时文件（`O_NOFOLLOW|O_NONBLOCK` 读取常规非空文件、
  `fchmod 0400` 后写入、关闭写句柄再 `dlopen`、随后 `unlink`），不改原始资源路径/ABI、不搬运依赖库；桌面/OHOS 路径不变。作者在 Retroid Pocket 5
  Android 13 实机验证（APK + focused loader harness），本地验证 `make -j8` 与 `make ci`（749 checks/audio-pack 38/docs-links）通过后合并
  （`4f002c6`），PR 已自动关闭。

## P2 目标轮 18/256：公会卡装备行图标修复（P2.1 剩余图标行首个闭环）

- 现象（run136）：Bherna 公会卡第 2 页装备行显示自定义名称 `注册测试太刀`，但图标为原版 LS；原因：公会卡原版绘制路径不经过
  `icon_set` 的通用分支（尝试给 `icon_set` 加 atlas0/part1/group 条件未生效，已移除）。
- 修复：`content.lua` 的 `icon_install` 增加 `rm.hook(0x7A41A0, rm.AFTER)`（super-wzk `weapon/guild.rs` 0x5a41a0 + 文本基址 0x200000）：
  原绘制后取 `group = *(text+0x16310cc)`、`sp = icon_sprite(view, group, 1)`，绑定本武器私有 TEX descriptor（非本武器时 `icon_restore`）。
- 实机：run139/run140 公会卡第 2 页装备行显示 **checker 自定义图标**（`docs/evidence/p2/run140-guild-card-custom-icon.png` 及 crop）；
  run141 同环境复查 装备详情/右侧列表 仍为 checker + `注册测试太刀`/LV3/777/+88/25%/2 孔，无回归
  （`run141-equipment-detail-regression.png`）。
- 测试：`make ci` **749 checks** 双后端 + audio-pack 38、valgrind **669/0**、`docs-links` 74 文件 0 断链（sdk content.lua 改动不改变计数）。
- 文档：`RUNTIME-MODS-API.md` 公会卡章节（已覆盖+证据）、`RUNTIME-MODS-ROADMAP.md`、`evidence/README`、`docs/README`/`STATUS`；仍待实测
  装备箱/商店/工房/强化派生/管理行等独立行绘制路径。

## P2 目标轮 19/256：`obtain.box` 默认实例与 `obtain.json` 联动

- `mhgu`：`weapon.obtain.box` 在 `export_content_meta` 时自动调用 `rm.instance_create("weapon_piece", piece_id, box_level)` 创建默认实例
  （meta `{"weapon":...,"level":L,"source":"obtain.box"}`）；实例 ID 写入 weapon meta 的 `"instance"`；`export_obtain_manifest` 追加
  `"instances":[{"id":N,"level":L}]`；`mhgu.give` 仍可追加实例。
- 无头 `test_mhgu_trade_catalog` 增补：`registry-trade`（0x7f60, obtain.box level 3）生成的 `data/obtain.json` 含
  `"piece_id":32608` 与 `"instances":[{"id":1,"level":3}]`；`make ci` **749 checks** 双后端 + audio-pack 38、valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-API.md` §5.3.5/5.3.7、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（700/620）。

## P2 目标轮 20/256：P2.4 真实 15.arc 数据校验（audio_pack）

- 本机 `build/data/romfs/nativeNX/arc/player/com/f/vo/15.arc`（275,777 B，17 条目，含两个同名 `snd_pl_vo_f15`）为本地 dump（不入库）。
  新增 `scripts/real/audio_pack_real15_check.py`：提取真实 f15_01 体作为 00 的“预编码 MCA”、f15_05rev 作为自身；manifest
  （slot target 用真实反斜杠路径、preserve f15_12/f15_13、preserve_patterns `*snd_pl_vo_f15*`）走 `audio_pack --source-arc --mca-dir`
  manifest-only 构建。
- 结果（全部 PASS）：构建成功；重建 ARC 保持 17 条目；slot 00 体替换为真实 01 体；f15_12/13 preserve 体不变；两个同名
  `snd_pl_vo_f15` 条目体不变；两次构建 zip sha256 相同；zip 条目布局 `<mod_folder>/romfs/nativeNX/arc/player/com/f/vo/15.arc`。
  证据 `docs/evidence/p2/audio-pack-real15-report.txt`（`audio_pack` 报告 unique names=16 / raw entries=17）。
- 边界：manifest-only（无 WAV 解码/编码、无听感验证）；真实 ARC 校验验证了 `arc_archive.py` parse/build 与 audio_pack 的 source-ARC+MCA
  路径在真实数据上可用；`tests/audio_pack` 38 checks 与 runtime 700/620 不变。

## P2 目标轮 21/256：`style.commands` 无头验证（Pad X 边沿）+ 能力值/道具箱界面探查

- 新增 `test_mhgu_commands`：`mhgu.style.commands` 的 `Pad X`（0x2002）在输入快照从空→按下时触发 handler 恰好一次（标记 +1），
  原 `game.update` 仍执行（r0=100）；释放后下一次 update 不再触发；0 错误；`make ci` **749 checks** 双后端 + audio-pack 38、
  valgrind **669/0**、`make -j8` 通过。
- 实机探查（不计为已验证）：run146 用控制文件 `X 6` 按 Pad X 未触发 command 日志（控制文件注入不进 RM input snapshot；物理键盘/手柄输入
  未单独测试）；run143/144 在任务营地尝试走向蓝色道具箱（STICK 相机/移动）未成功打开装备箱；run145 打开 Bherna 暂停菜单页2「能力值」，
  显示自定义武器名称 `注册测试太刀` LV3 但该页无图标（名称/等级路径已覆盖；无新增图标缺口）。
- 文档：`RUNTIME-MODS-API.md` commands 行、`docs/README`/`STATUS` 快照（706/626）。

## P2 目标轮 22/256：脚本注入并入 RM 输入快照 + `style.commands` 实机验证（run148）

- 发现：`MHGU_CONTROL`/`MHGU_INPUT` 的按键只并入游戏输入（`host_input_update` 的 `b`/`script_b`），不在 `host_input_held`（RM input snapshot），
  因此控制文件 `X 6` 无法触发 `style.commands`（run146 未触发）。
- 修复：`runtime/host_input.c` 新增 `host_input_scripted_held()`（当前 presented frame 的脚本/控制文件 Pad 按键 → ACT_PAD+SDL codes，含
  `menu_a_hold` 的 A）；`runtime_mods_frame` 将其去重并入 `H->input_codes`；`runtime/rt.h` 声明。物理手柄/键盘路径不变。
- 无头 `test_mhgu_commands` 增补：脚本注入（stub `host_input_scripted_held`）触发 Pad X command 一次（标记 1→2），释放后不再触发；
  `make ci` **749 checks** 双后端 + audio-pack 38、valgrind **669/0**、`make -j8` 通过。
- 实机 run148（`examples/regdemo`，save-grant，`QUICKHUNT=101`）：style 5 激活后两次 `X 6` → 两次
  `[rm:regdemo] regdemo: command Pad X fired, style=regdemo:valor_ls`；证据 `docs/evidence/p2/run148-command-padx-real.txt`。
- 文档：`RUNTIME-MODS-API.md` commands 行/P2.2、`RUNTIME-MODS-ROADMAP.md`、`evidence/README`、`docs/README`/`STATUS` 快照（708/628）。

## P2 目标轮 23/256：P2.3 目录字段校验/导出（item/equipment/trait 等）

- `mhgu.validate_meta_fields`：数值字段 `base_id`(0..65535)、`rarity/grade/rank`(0..10)、`price`(0..99999999)、`slots`(0..3)、
  `level`(0..32)、`defense/attack`(0..9999)、`duration`(0..999999)、`count/stack`(1..9999)；字符串字段 `category/slot/kind/size`；
  仅对 `METADATA_ID_KIND`（item/equipment/effect/trait/monster/quest/map/recipe）生效。
- `export_content_meta` 将上述字段按原名写入 `content_meta`（如 item `category/price/stack`、equipment `slot/defense/rarity/slots`、
  trait `kind/level/duration`），交易/UI/其他模组可直接 `content_list` 读取。
- 无头：`registry-extras` 增补字段并由 reader 核对 meta；新增 `registry-extras-bad`（`slots=9` → `slots must be a number 0..3`）；
  `make ci` **749 checks** 双后端 + audio-pack 38、valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-API.md` §5.3.4、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（710/630）。

## P2 目标轮 24/256：P2.4 重建 15.arc 的 ROMFS overlay 游戏内冒烟（run151）

- 用 `scripts/real/audio_pack_real15_check.py` 产出的 zip（真实 15.arc，slot 00 替换为真实 01 MCA 体）解出
  `Female15-RealCheck/romfs/nativeNX/arc/player/com/f/vo/15.arc`，放进 `mods/voice15-check/romfs/`（附空 Lua 主文件/`mod.ini`）。
- run151 启动日志：`[romfs] mod .../voice15-check/romfs: 1 files found ... applying them`；
  `1 files in 0.0 s (1 archive(s) checked against the game's, 0 merged)`；`archive checks: 1 read`；游戏正常进标题/读档/进任务
  （`regdemo-save: local piece...`），无 load error。证据 `docs/evidence/p2/run151-voice-overlay-real.txt`/`.png`。
- **未验证**：具体语音播放/替换听感（无音频采集）、"0 merged" 的确切合并语义（仅见 ROMFS 管理器读取并校验我们的 archive 后正常运行）、
  完整语音触发；结论限于 ROMFS overlay 能接收并正常加载我们重建的 ARC。
- 计数不变：749 checks/630 leak、audio-pack 38 checks、docs-links 80 文件 0 断链；文档 `RUNTIME-MODS-API.md` §5.3.2、`RUNTIME-MODS-ROADMAP.md`、`evidence/README`、`docs/README`。

## P2 目标轮 25/256：文档合并与状态校正（用户反馈）

- 原 14 份 RM 文档合并为：`RUNTIME-MODS-API.md`（唯一 API/规范权威）、`RUNTIME-MODS-GUIDE.md`（教程）、`RUNTIME-MODS-ROADMAP.md`
  （P2+P5 路线图）；旧文件移入 `docs/archive/` 并加归档说明；`STATUS` 拆为当前快照+校正审计+P2 记录与
  `archive/RUNTIME-MODS-STATUS-HISTORY.md`；`docs/README.md` 重写索引；`tools/check_docs_links.py` 80 文件 0 断链。
- P1–P4 审计校正：P4 由“部分完成/⏳”改为 ✅*（列明已完成：lookup/真实 save run107/108、名称/数值/模型/图标含公会卡、
  hit 结算 run122/130/137、commands run148、Windows CI、Android native 真机 PR #16）；P1 #15/#16 改为 ✅*；旧审计/Phase 1 表
  仅保留在归档历史中（不再出现当前 `⏳/⚠️` 误导）。
- 项目介绍补 RM API：主 `README.md`/`README.zh-CN.md`/`README.en.md` 增加 Runtime Mods 小节（三后端、可复制示例、能力/证据/边界、
  文档链接），de/es/fr/ja/ko/ru 增加简明英文小节；主表格模组行加入 Runtime Mods 指针。

## P2 目标轮 26/256：P2.4 内置 DSP ADPCM 编解码 + `audio_pack --encode-wav`（完整 WAV→MCA→ARC）

- 新增 `tools/mhgu_adpcm.py`（纯 Python GC/Switch DSP ADPCM；0xD8 头模板 + 8 字节/14 采样体；8 组预测系数；`encode`/`decode`/`snr_db`；
  参考 super-wzk/mhgu-mods `sound/adpcm.rs` 的 MIT 算法，`tools/licenses/super-wzk-LICENSE.txt`）。
- `tools/audio_pack.py`：新增 `--encode-wav`（与 `--source-arc`、`--wav-dir` 联用；以源 ARC target 条目的 0xD8 真实头为模板编码 MCA，
  替换 target、preserve 不变、确定性 zip；`--mca-dir` 仍保留给外部编码器；互斥/缺参校验；report 记录 `encoded/samples`）。
- 测试：`tests/test_audio_pack.py` 38→**57 checks**（合成正弦编解码 SNR 69.8 dB、填充/头字段/模板头/短 MCA；source-ARC+`--encode-wav`
  构建、模板头、解码回 SNR 42.7 dB、preserve/确定性/参数错误/CLI）；`make test-audio-pack` 57/0。
- 真实 15.arc 校验（`scripts/real/audio_pack_real15_check.py`）：把真实 f15_00/f15_05rev 解码为 WAV（28805 samples 等）→ `--encode-wav`
  → 重建 ARC（17 条目/preserve f15_12/13 与两个同名 snd_pl_vo_f15 不变/确定性 zip）→ 再解码与源 WAV 的 SNR **40.3/34.4 dB**；全部 PASS；
  证据 `docs/evidence/p2/audio-pack-real15-report.txt`。
- **未验证**：编码后音频听感/游戏内实际音频播放替换（无音频采集）；内置编码器 SNR 只验证波形误差，不等于实机音频验收。
- 文档：`RUNTIME-MODS-API.md` 音频章节、`RUNTIME-MODS-ROADMAP.md` P2.4、`docs/README.md` 快照、`evidence/README.md`；
  测试 `make ci` **710 runtime checks + audio-pack 57 + docs-links 80 文件 0 断链**、`make leak-runtime-mod` **669/0**。

## P2 目标轮 27/256：重建 ARC 的 RomFS 覆盖读回校验（run152）

- 把 `--encode-wav` 产出（真实 15.arc 解码→内置 DSP ADPCM 编码→重建 ARC，275,504 B，sha256 `24faebf3…fbf`，原版 275,777 B）放入
  `mods/voice15-check/romfs/nativeNX/arc/player/com/f/vo/15.arc`；模组首个 `game.update` 调
  `rm.romfs_read('app:/nativeNX/arc/player/com/f/vo/15.arc')` 并记录 len/head/4KB 校验。
- run152 结果：`romfs_read 15.arc len=275504 head=4152430011001100 hash4k=3417867375`，与 Python 计算的重建 ARC 完全一致；启动日志显示
  `[romfs] mod ... voice15-check ... applying them` / `1 archive(s) checked against the game's, 0 merged`；游戏正常读档进任务
  （`regdemo-save: local piece...`）。证据 `docs/evidence/p2/run152-voice15-romfsread-real.txt`。
- 结论：游戏 RomFS 覆盖层确实以我们重建/编码的 ARC 回应文件读取（补强 run151 的“只检查日志”边界）；**仍未验证**游戏音频解码/播放与
  人耳听感（无音频采集）。
- 文档：`RUNTIME-MODS-API.md` 音频章节、`RUNTIME-MODS-ROADMAP.md` P2.4、`docs/README.md` 快照、`evidence/README.md`、`STATUS`；
  `scripts/real/audio_pack_real15_check.py` 报告增加 encoded arc size/sha256。计数不变：710 runtime + 57 audio + 78 docs/0 broken、630 leak。

## P2 目标轮 28/256：P2.3 recipe 目录交叉引用校验

- `mhgu.finalize()` validate 阶段新增目录交叉引用：`recipe.target`、`recipe.item`、`recipe.materials[].item` 若使用 recipe 自己的
  命名空间（`ns:` 前缀相同），必须指向本模组已注册条目，且类型正确（target=weapon/equipment/item；item/materials=item）；
  数字/原版 ID 与其他命名空间保持开放（跨模组/原版素材）。
- 测试：`registry-trade` 增补 `mhgu.item('trade:ore')` 使 `trade:blade_forge` 的 `materials` 引用成立；新增 `registry-recipe-bad`
  （`recipebad:shop` target=`recipebad:missing`）验证 `recipe.target 'recipebad:missing' is not registered in this mod`；
  `make ci` **749 checks** 双后端 + audio-pack 57 + docs-links 80 文件 0 断链、valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-API.md` §5.3.5、`RUNTIME-MODS-ROADMAP.md` P2.3、`docs/README.md`/`STATUS` 快照（712/632）。

## P2 目标轮 29/256：猎人自身挥砍的真实 HP 账本实机（run153）

- 条件：`onhit-real`（`base="guild", apply=false`，on_damage 减半 + on_hit/on_settle 日志）+ 存档副本（0x7f31）+ `MHGU_QUICKHUNT=404
  MHGU_START_AREA=4 MHGU_SUMMON=240 MHGU_SUMMON_KEEPHP=1 MHGU_PLCOLL=1`（**无 DUMMY**，真实 HP 应用 + keephp 只回血）。
- 实机（run153）：连续 X 拔出攻击 `[plcoll] hit: attack 0c1067f0`：
  `on_damage raw=95 -> 47` → `on_settle hp_before=2196 hp_after=2149 loss=47`（`keephp: HP 2149/2204`）；
  `on_damage raw=95 -> 47` → `on_settle hp_before=2140 hp_after=2093 loss=47`；`raw=72 -> 36` → `hp_before=2086 hp_after=2050 loss=36`；
  后续 `raw=23->11 loss=11` 等也一致。→ **猎人自身挥砍的 on_damage 改写进入真实 HP 结算，HP 前后值/损失与改写值一致**。
- 证据 `docs/evidence/p2/run153-hunter-hit-keepreal.txt`；run122/run130（Palico/其他命中）与 run137（DUMMY）结论保持；
  `RUNTIME-MODS-API.md`、`RUNTIME-MODS-ROADMAP.md`（P2.2/P5 #2）、`docs/README.md` 快照、`evidence/README.md` 同步。
- 计数不变：749 checks / 632 leak、audio-pack 57、docs-links 80 文件 0 断链。

## P2 目标轮 30/256：自定义风格列表/获取目录页面（`examples/p2-panel`）+ `mhgu.equip` 切换修复

- 新示例 `sdk/runtime-mod/examples/p2-panel/`（rmod_check 0 error/0 warning，已加入 `make test-rmod-sdk` 列表）：`rm.ui_page` 全页读取
  `rm.content_list("style_id"/"weapon_piece"/"recipe")` 与 `rm.instance_list("weapon_piece")`，按钮 `mhgu.equip`/`mhgu.give`；F1 Mods
  动作行可打开（演示在启动后自动打开一次便于截图）。
- **发现并修复 `mhgu.equip` 切换 bug**：同模组武器 A→B 切换时 A 的 piece-id 托管补丁仍未释放，B 的 `rm.patch_add` 报
  `patch conflict ... another mod already wrote 63 (wanted 62); first writer kept`。修复：`mhgu.equip` 在应用新武器前先
  `content.weapon_unequip` 释放本模组其他已注册武器仍持有的补丁；无头 `test_mhgu_weapon_switch`（a 0x7f56 → b 0x7f57 → a 0x7f56；0 错误）。
- **实机 run159**（save-grant，`QUICKHUNT=town`，`examples/p2-panel`）：自动装备 0x7f63（style 5 激活）→ F12 截图；`mouseat 272 226 1`
  点 Equip Guild → `equipped Panel Guild Blade (0x7f62)`、`style panel:valor deactivated (base style 5 restored)`；`mouseat 331 267 1` 点
  Equip Valor → `0x7f63`、style 激活；`mouseat 392 376 1` 点 Give → `instance #3 level=5 source=panel-button`；F12 三张截图含 ImGui overlay
  （`docs/evidence/p2/run159-p2-panel-*.png`）与日志 `run159-p2-panel-real.txt`。
- 说明：F12 截图包含 ImGui overlay；`menuat` 在 1280×720 UI 空间映射到游戏画面区域，对于 `ui_page` 上方按钮可用 `mouseat <window_x> <window_y> 1`
  直接点击窗口坐标。`p2-panel` 是 RM 自定义覆盖层页面，不是原生游戏风格/商店/装备箱菜单；原生菜单注入仍待后续。
- 验证：`make ci` **749 checks** 双后端 + audio-pack **57** + docs-links 80 文件 0 断链 + rmod_check 0/0、`make leak-runtime-mod` **669/0**、
  `make -j8` 通过。
- 文档：`RUNTIME-MODS-API.md`（切换修复 + p2-panel）、`RUNTIME-MODS-ROADMAP.md`（P2 自定义 UI 最小闭环）、`docs/README.md` 快照/examples、
  `evidence/README.md`。

## PR 处理记录（2026-12-25 下午）

- **PR #18 已合并（`2c057b6`）**：`Akumi-xu:feat/native-platform-entries`，5 文件 +98/-17；`mod.ini` 支持
  `native_<os>_<arch> = <file>`（windows/android/linux/macos × x86_64/aarch64）按宿主进程 OS/架构选库，显式覆盖优先且与键顺序无关，
  无匹配时回退 `native`；选中入口缺失/非法不重试其他库；SDK 的 `rmod_check` 检查所有声明入口。合并前本地 `make -j8`、`make ci`
  （**749 checks** 双后端 + audio-pack 57 + docs-links 81/0 + rmod_check 0/0）、`make leak-runtime-mod`（**669/0**）通过；PR 分支 CI success；
  已评论并关闭（自动关闭）；保留 `rmod_check.py` 可执行位（额外小提交）。
- **PR #17 / #19 / #20（同一作者 `a3905579045-alt`，Android 自动加载 runtime_mods 尝试）**：实际 diff 是 Android 自动发现
  `runtime_mods/<id>/` + `# off:` 记住停用 + 共享 `runtime_mods_scan()`；但 PR 标题/描述仍写“整合包导入/嵌套包/冲突扫描/自定义集会所 +50% HP”
  与 diff 不符；`test_android_drop_in` 不清理 `drop-in` 目录，重复运行/valgrind 失败（CI 651 checks, 2 failures；内存 0 错误/0 泄漏）。
  - **PR #17**：两轮 review 评论后作者关闭；**PR #19**：与 #17 同 head/commit，重复关闭；**PR #20**（head `9edbf2a`，已 rebase 到新文档）
    **已合并（`cb517f4`）**：维护者本地补了 `test_android_drop_in` 的 per-process `drop-in-<pid>` 目录隔离（修复 `make ci` → `make leak-runtime-mod`
    残留，valgrind 0 内存错误/0 泄漏），并把 PR 标题/描述改为真实改动、在 PR 中注明 Android 自动加载信任策略与旧版迁移；
    `make -j8`、`make ci` **749 checks** 双后端 + audio-pack 57 + docs-links 81/0 + rmod_check 0/0、`make leak-runtime-mod` **669/0** 通过；
    Android 真机自动加载行为未在本机验证（仅 `runtime_mods_scan(1)` 无头路径，外部）。
  - 合并的 PR #20 代码：`runtime_mods_scan()`（Forge/RomFS/loader 共享启动快照，不执行 mod 代码）、Android `runtime_mods/<id>/` 自动发现
    （隐藏目录/`shared/` 跳过，enabled.txt 顺序优先，新目录按名排序）、`# off: <id>` 手动停用优先于自动发现、`load_plans` 重构与
    `runtime_mods_romfs_layers`（仅 boot_enabled 且未失败者）、旧式 enabled.txt/依赖/冲突/回滚语义保持；无头 `test_android_drop_in`
    （桌面显式 opt-in、发现不执行代码、RomFS 层、自动加载/顺序、停用重启、错误版本、BOM/CRLF、坏 enabled.txt）。

## P2 目标轮 33/256：BGM 覆盖播放验证（run171/172）+ 0.25.0-preview 预览版发布准备

- **音频播放验证**：`MHGU_AUDIO_WAV` 捕获最终 48k float 立体声混音；把游戏格式 `sound/bgm/title/wav/bgm_title.opus` 覆盖到 mod romfs
  的 `sound/bgm/map/v0*/wav/*.opus`（38 文件），运行 Bherna 并对比基线 run171/run164 与替换 run172（21–36s 稳态窗口）：
  - 基线两次：log-spectrum corr **0.999**、RMS-envelope corr **0.969**、频段 [0.235,0.557,0.172,0.029] vs [0.239,0.565,0.164,0.027]；
  - 替换后：corr **0.986 / 0.677**、频段 [0.379,0.472,0.091,0.053]、RMS 0.0395→0.0290 → **游戏音频确实解码播放 mod romfs 的 BGM**。
  - 发现：游戏 `.opus` 是自定义容器（头 `2c 4c 0d 00…`，无 `OggS/OpusHead`），raw ffmpeg Ogg Opus 不会被接受（run170 tone 失败）；run165/166
    的 tone 目标（otomo jump / armor 10）在场景中未播放；run162/163/164 的 f/vo tone 也未检测到（目标语音未触发/路径待查）。
  - 证据 `docs/evidence/p2/run172-bgm-swap-audio.txt`；脚本 `scripts/real/audio_bgm_swap_check.py`。
  - 边界：验证的是“以游戏格式文件替换 BGM 的播放路径”，不是自定义 Opus 编码，也不是 rebuilt 15.arc 里 MCA/DSP 语音的直接播放隔离验证
    （15.arc 结构/SNR/romfs 读回 run151/152 仍成立）。
- **发布准备**：新增 `docs/RELEASE-P2-PREVIEW.md`（0.25.0-preview 预览版发布说明：范围/证据/验证基线/升级注意/已知边界）；
  README/API/ROADMAP/evidence/docs/README 同步 BGM 播放验证与预览版链接；`docs-links` 80 文件 0 断链。预览版 scope = P2 基础版
  （原生商店/工房/装备箱 UI 注入、完整风格/狩技表/动作引擎、真实内容表注入、自定义 Opus 编码仍为后续版本）。
- 用户指出的 UI 验证方式更正：道具箱需在村庄走到道具箱处按 A 打开、工房需走到工房 NPC 处交互，不能从任务内/菜单推断；下一轮按此方式
  实际走到道具箱/工房再验证行级图标与交易 UI（本轮未完成）。
- 计数不变：runtime **749 checks**、audio-pack 57、docs-links 81/0、leak 669/0、导出 30。

## P2 目标轮 34/256：0.25.0-preview 预览版发布到仓库（GitHub pre-release + Linux 归档 + Help wanted）

- 按用户要求把预览版直接发布到仓库（不走网盘）：GitHub pre-release `0.25.0-preview`（tag 移至 `dd90527` / tag 对象 `a894ca2`），
  附资产 `Linux-MHGUXX-Relink.0.25.0-preview.tar.gz`（54,046,493 B；sha256 `fdda35f987af6f39cf0155eb4056130b027805b33c510694c8cd57cd91cc336b`）
  与 `SHA256SUMS-0.25.0-preview.txt`；归档含 `mhguxx-relink`、`mhgugame.so`、updater（`0.25.0-preview`）、`libmhgu_cloud.so`、
  pipelines/licenses/CJK 字体与空 data/mods/cheats/bonus，**不含游戏文件**；`sha256sum -c` 验证通过。
- **发布说明/困境招募**：新增 `docs/P2-HELP-WANTED.md`（原生 UI/道具箱/工房行注入、完整风格/狩技引擎、真实内容表、音频 MCA/DSP 播放与自定义
  Opus、Windows/Android/OHOS 打包验证、`generated/` 重生成 + 全量回归、PR 约定）；`docs/RELEASE-P2-PREVIEW.md` 与 GitHub release body 同步
  “当前未完成困境 / 欢迎 PR 帮忙”与发布资产/升级注意；README 全语言加入 `P2-HELP-WANTED` 链接；README 分发政策更新为
  “正式版仍走网盘；预览版可直接在 GitHub Releases 发布（源码+可构建产物）”；自动更新器只跟随正式 latest，预发布需手动安装。
- **构建/打包**：`Makefile` 的 `dist` 版本校验支持预发布后缀（`0.25.0-preview`）；构建二进制/updater 带 `0.25.0-preview` 版本；因
  `generated/gen.id` 与当前 tools 的 `GEN_ID` 不一致（`tools/neon.py` 后续修正），`make dist` 守卫拒绝，本次 Linux 归档用
  `tools/dist.py build dist linux 0.25.0-preview` 直接打包（已在 HELP-WANTED §6 记录；正式版前需重新 `make gen` + 全量回归）。
- 未附 Windows/Android/OHOS 产物：Windows 完整包需 Windows + 游戏文件生成 `mhgugame.dll`；Android 现有 `build-android/MHGUXX-Relink.apk`
  为 12-24 旧构建（早于本次 P2/PR#18/#20），未作为 0.25.0-preview 资产上传；OHOS 需工具链/签名。已在 release/HELP-WANTED 说明并欢迎贡献。
- 文档：`docs/README.md` 索引/快照、`RELEASE-P2-PREVIEW.md`、`P2-HELP-WANTED.md`、README 9 语言链接；`docs-links` **80 文件 0 断链**。
  计数不变：runtime 749 checks、audio-pack 57、leak 669/0；`make -j8`/`make ci`/leak 本地通过；master/tag CI 运行中。

## 预览版资产补充（Windows + Android，2026-12-25）

- 按用户要求把 Windows/Android 版本也发布到 GitHub pre-release（无需网盘）：
  - **Windows**：触发 `windows-runtime.yml`（run 51742193961，ref `0.25.0-preview`）成功，下载 `windows-runtime-no-gamedll`（版本 0.25.0-preview，commit dd90527，
    `gamelib.id=a40a39ccca237293`；`scripts/check_windows_artifact.py` 通过）；本地用 clang/lld 交叉编译 390 个 `generated/{main,sdk}/*.c`
    + `tools/gamelib_entry.c`（`-DGAMELIB_ID='"a40a39ccca237293"'`，`--target=x86_64-w64-windows-gnu`），链接 CI 的 `mhguxx-relink.dll.a`
    生成 `mhgugame.dll`（102,491,648 B；PE32+ x86-64 DLL；导出 `mhgugame_tables`/`mhgugame_cpu_needs`；导入 `mhguxx-relink.exe`+系统 DLL；内嵌 gamelib id）；
    `tools/dist.py` 打包 `Windows-MHGUXX-Relink.0.25.0-preview.zip`（54,917,772 B；sha256 `cefb9fb1…b06a`；`unzip -t` 通过；含 exe/updater/cloud/SDL3/shaderc/libusb/cjk/pipelines/licenses，不含游戏文件与 vulkan-1.dll）。
    未在 Windows/Wine 上启动实测（本机无环境；外部验证）。
  - **Android**：`make PLATFORM=android ABI=arm64-v8a VERSION=0.25.0-preview APP_ID=io.github.morerokk.mhguxxrelink.preview`（NDK 30.0.16248370 + SDK
    build-tools 36 + CMake/Ninja + JDK21）成功；`Android-MHGUXX-Relink.0.25.0-preview-arm64.apk`（149M；versionName `0.25.0-preview`；
    package `io.github.morerokk.mhguxxrelink.preview` 可与正式包并存；**debug 签名** `CN=Android Debug`，不能覆盖正式版；arm64-v8a；
    含 libmain/libmhgugame/libSDL3 + assets）。`apksigner verify --print-certs` 通过；未在 Android 真机安装/实测（外部验证）。
  - **Linux**：`Linux-MHGUXX-Relink.0.25.0-preview.tar.gz`（54,046,493 B；sha256 `fdda35f9…336b`）。
  - 更新 `SHA256SUMS-0.25.0-preview.txt`（3 个资产）；`RELEASE-P2-PREVIEW.md`、`P2-HELP-WANTED.md`、README 分发说明同步。
- 构建说明：Android/Windows 均用仓库现有 `generated/`（GEN_ID 与当前 tools 不一致的遗留问题仍记录在 HELP-WANTED §6；正式版前重生成）；
  Android 构建命令与产物路径已记录；`dist/` 未入库，资产只上传到 GitHub release。

## P2 目标轮 35/256：依赖管理/模组清单 + 统一 Runtime Mods 配置面板（Forge 面板等价物）

用户反馈：参考最多的外部 SDK 原作者已授权使用；Forge 被诟病的“没有依赖管理、没有模组清单”RM 不能有；且 RM 缺少统一的模组配置设置面板（Forge 有 Forge 面板）。本轮把这三块做成 RM 原生的一等功能：

- **统一 Runtime Mods 面板（F1 → 模组 → 运行时模组；`RM_UI_PAGE_MANAGE`）**：`runtime_mod.c` 的 `emit_manage_rows` 重写 + `emit_setting_row` 抽取（与各 F1 页共享同一行 ID/本地化/控件）：
  - 已安装模组清单（含未启用/加载失败）：name/version/kind + 可选清单字段 `author/description/homepage/license` + 每个依赖的实时状态（required: `ok v` / `missing` / `disabled` / `needs range, found v` / `dependency failed to load`；optional: `not installed`/`not enabled`/`ok v`；conflicts: `CONFLICT ACTIVE with id v`/`clear (...)`)；`rm.manage.toggle.<id>` 启停写 `enabled.txt`/`# off:`（重启生效）；失败显示最近错误。
  - 实际加载顺序（`H->mods` 拓扑顺序，`rm.manage.order.<i>`）。
  - **全部 mod 设置按 mod 分组**（`rm.manage.settings.<id>` header + 所有 `rm.<mod>.<setting>` 行；跨 F1 页汇总；调整/保存/重置/选择/文本/浮点行为与页内行一致）。
  - 冲突/错误行保持旧 ID（`rm.manage.conflicts`/`rm.manage.no_conflicts`/`rm.manage.last_error`），旧测试与 F1 入口 `rm.manage` 兼容；旧 F1 页内设置行保留。
  - 新增/更新 8 语言 `settings_locale*.h` 词条（Installed mods/Load order/Mod settings/Settings 及入口 help）。
- **清单元数据**：`mod.ini` `[mod]` 新增可选 `author`(≤63)/`description`(≤255)/`homepage`(≤127)/`license`(≤47)；`RmManifest`/`RmKnown` 解析并显示；`rmod_check.py` 校验长度/控制字符，超长报错；`rmod_new.py` 支持 `--author/--description`；`mod.ini.example`/`dep-lib`/`dep-user` 更新。
- **模组清单/依赖工具 `sdk/runtime-mod/rmod_list.py`**：扫描 `runtime_mods`（或单 mod 目录），输出清单+元数据+依赖状态（`ok/missing/disabled/version-mismatch/absent/clear/conflict`）+确定性拓扑加载顺序+问题；`--json` format 1 机器可读清单；`--check` 有问题退出 1；`enabled.txt` 解析（`# off:`、行内注释）、无 `enabled.txt` 时按全部可加载（对齐 Android 自动发现）；循环依赖由 `rmod_check` 报错并进入 problems。测试 `tests/test_rmod_list.py`（9 用例）；接入 `make test-rmod-sdk`。
- **测试/验证**：`test_mod_panel`（manifest 元数据/依赖状态/加载顺序/全部设置可交互/disabled/错误状态）加入 `tests/test_runtime_mod.c`；`make test-runtime-mod` **773 checks / 0 failures**；`make leak-runtime-mod` **693 checks / 0 failures**，valgrind **0 errors / 0 leaks**；`rmod_check` 0/0；`rmod_list` 对 examples 与测试夹具输出正确。
- **实机截图/证据**：`docs/evidence/p2/run173-runtime-mods-panel.png`（+ `.txt`）：F1 → 模组 → 运行时模组，真实 save 副本 + demo mods（panel-demo 1.2.0 requires dep-lib、optional nicer；disabled-demo 已安装未启用；dep-lib 2.1.0）；截图可见元数据行、`requires dep-lib >=2.0.0, <3.0.0 -> ok 2.1.0` / `optional nicer >=1.0.0 -> not installed`、停用/启用行、加载顺序 Example Library→Panel Demo、按 mod 分组的设置行、未发现冲突；`F1` 打开/点击 Mods tab/Runtime Mods 行后 F12 捕获（含 ImGui overlay）。
- **授权与来源**：API 文档新增“参考与授权”说明：super-wzk `mhgu-sdk`/`mhgu-mods`、Rise-Style 等经原作者授权参考/移植；引用处保留来源；外部模组仍不随仓库打包/内置。
- 文档：`RUNTIME-MODS-API.md`（manifest 字段/统一面板/rmod_list/授权说明）、`RUNTIME-MODS-GUIDE.md`、`sdk/runtime-mod/README.md`（字段表 + §2.2 统一面板与清单）、`docs/README.md` 快照；docs-links 81/0。

## P2 目标轮 36/256：取消 mandatory enabled.txt —— 全平台 drop-in 自动加载 + `# off:` 停用 + 残留行忽略

用户反馈：模组加载列表（`runtime_mods/enabled.txt`）要手写很蠢；删掉模组后还得去改 TXT 删那一行，否则报错。本轮改成与 Android 一致的全平台 drop-in：

- **运行时（`runtime/runtime_mod.c`）**：
  - `RM_AUTO_ENABLE 1` 对所有平台生效：启动扫描 `runtime_mods/`，所有带 `mod.ini` 的文件夹自动加载；**没有 `enabled.txt` 也正常加载**；隐藏目录/`shared/` 跳过。
  - `enabled.txt` 降级为**可选**的停用/排序文件：纯 `id` 行仅保留独立 mod 顺序；`# off: <id>` 停用（F1 统一面板开关在所有平台写入/移除它）；未列出的 mod 默认启用。
  - **删除模组不再报错**：enabled.txt 中指向不存在文件夹、或文件夹已无 `mod.ini` 的条目 → 记日志 `ignored stale enabled.txt entry` 并忽略（不 `set_init_error`、不算 failed）；非法 id/重复条目也只记日志继续。
  - `rm_manage_toggle`：停用写 `# off: <entry>`，启用写普通行；重写 enabled.txt 时顺手丢弃已删除模组的残留行（`known_find` 不存在且非注释则跳过），用户无需手动清理。
  - 依赖/冲突/加载顺序/回滚逻辑不变；`# off:` 停用的依赖不会被强制开启（必需依赖仍报未启用/缺失）。
- **测试**：
  - `tests/test_runtime_mod.c` 的 `start()` 现在为每个未选中的已安装 mod 写 `# off:`（保持各测试精确选择，同时模拟真实 drop-in 语义）；`test_android_drop_in` 改为“全平台 drop-in”验证（默认 `runtime_mods_init` 即加载 2 个，不再要求桌面显式 opt-in）；新增 `test_drop_in_and_stale`：无 enabled.txt 全自动加载、`# off:` 停用、已安装但未列出自动启用、残留 `deleted-mod`/`# off: also-deleted` 行忽略不报错、删除 mod.ini 后残留行忽略、toggle 重写顺带清理残留行；`test_f1_events` 改为断言停用写 `# off: hit-info`、再启用移除；`test_manifest_and_optin` 缺失文件夹残留不再算 failed；`rmod_check` 删除“依赖未列入 enabled.txt”警告并更新测试。
  - `rmod_list.py` 同步：enabled.txt 存在时未列出的 mod 也视为自动启用；新增 `test_off_marker...` 未列出自动启用、`test_stale_enabled_entries_ignored`（10 用例）。
  - `make test-runtime-mod` **785 checks / 0 failures**；`make leak-runtime-mod` **705 checks / 0 failures**，valgrind **0 errors / 0 leaks**；`make test-rmod-sdk` 通过；`rmod_check` 0/0。
- **真实运行验证**：
  - **Linux（master 构建，run175 证据）**：`runtime_mods/gu-levels` 不在 enabled.txt，enabled.txt 只写 `deleted-mod` + `# off: also-deleted` → 日志 `ignored stale enabled.txt entry` 两条、无错误，gu-levels 自动加载 `kind=wasm backend=wasm`，`Runtime Mods: 1 loaded, 0 failed`，`Frontier registry: 543 items, 7513 decoration rows`、`GU skills ready (WASM)`；截图 `evidence/p2/run175-gu-levels-dropin-linux-title.png`。
  - **Windows 版 + Wine 11.23（run174 证据）**：上传的 `MHGU-0.9.4-WASM-点数制-允许免素材.zip`（`runtime_mods/gu-levels`，kind=wasm，MIT super-wzk/mhgu-mods）在 Windows 0.25.0-preview zip 下启动：Vulkan 1896x1014/60fps 正常，`loaded gu-levels ... kind=wasm backend=wasm`、`Runtime Mods: 1 loaded, 0 failed (Lua lua54 + native)`、`Frontier registry: 543 items, 7513 decoration rows`、`GU skills ready (WASM)`、23 romfs 文件/17 archives 合并；F1 → 运行时模组可见 `点数珠·边境 SDK｜允许免素材`；证据 `run174-gu-levels-wine-title.png` / `run174-gu-levels-wine-f1-runtime-mods.png` / `.txt`。仅标题+加载+F1，未走工房/任务；Windows 原生与 Android/OHOS 真机未测。
- **文档**：`RUNTIME-MODS-API.md`、`RUNTIME-MODS-GUIDE.md`、`sdk/runtime-mod/README.md`、`mod.ini.example`、`rmod_new` 模板、`EDEN-BROWSER-COMPAT.md`、`WINDOWS-COEXIST-TEST.md`、根 README（全平台 drop-in/`# off:`/删除模组免改 TXT）；docs-links 81/0。
- **版本说明**：`0.25.0-preview` tag/Release 的 Windows/Android/Linux 资产仍是预览版构建（桌面需 enabled.txt）；新 drop-in 行为在 **master**（本地 Linux 构建与 `make ci` 已验证），下一次构建/预览带出。

## PR #22 审查与合并：native provider 接口发现 + guest arena 统计（Daozaa）

- **审查**：新增 `runtime/mod_native_resources.h`（`RmGuestArenaStats`、`RmInterfaceQuery`、`RmInterfaceHeader`、provider
  `rmod_query_interface`）；两个可选独立导出 `rm_native_query_interface` / `rm_native_guest_arena_stats`，不改 v17/v13
  `RmHostApi`；`tools/check_host_symbols.py` 导出清单 30→32；修复 `rm_host_guest_alloc/free`（best-fit、按地址序、split 前预留
  metadata、free 合并相邻 span 并删除旧项）；`native_p4_mod.c` 导出 `rmod_query_interface` provider；测试覆盖 arena
  split/coalesce/HLE gap/快照与 interface active/failed/disabled/参数/ABI/size/嵌套；文档原为新增 `docs/NATIVE-MOD-RESOURCES.md`。
- **维护者本地处理**：PR 基于旧 master（4f3d6fa），`git merge --no-ff pr22` 自动合并成功（无冲突）；在 master 当前代码（统一面板/
  drop-in 自动加载/785 checks）上重跑 `make -j8`、`make test-runtime-mod` **816 checks / 0 failures**、
  `make leak-runtime-mod` **736 checks / 0 failures**（valgrind 0 errors/0 leaks）；`make ci` 双后端 816 checks、audio-pack 57、
  docs-links 81/0、rmod_check 0/0、native-abi v17 守卫 OK。按文档合并政策把 `NATIVE-MOD-RESOURCES.md` 内容并入
  `RUNTIME-MODS-API.md §9`（删除独立文件，SDK README 改链接），并在 `RUNTIME-MODS-NATIVE-ABI-POLICY.md` 增加独立导出说明；
  导出数/测试计数同步 README/STATUS/ROADMAP。
- **合并**：merge commit `0794627` 已推送 master；PR #22 状态 MERGED（2026-12-25T11:21:47Z）；已评论说明文档并入/本地验证/Windows CI 边界；
  `windows-runtime.yml` 在 master 上手动触发（run 51777173334）验证 32 项 host symbol guard 与 Windows 构建；master CI 运行中。
- **验证边界**：PR 作者在 Windows 实机用 Hunter Wardrobe 3.0.0-beta.6 / Anime Toon 10.0.0-beta.6 / Better Camera
  2.0.0-preview.2（quest 101）验证 interface/arena 读取；本机无 Windows/外部模组二进制，未复现该实机；Windows host symbol guard
  （32 项）由 Windows CI 验证；Android/OHOS native 未验证。PR 将以 merge commit 合并并自动关闭；已评论说明文档并入与本地验证。

## F1 → 模组 → 打开 Forge 菜单按钮修复（2026-12-25）

- **现象/根因**：用户反馈 F1 模组页「打开 Forge 菜单」按钮黑掉不可点；Forge 2.0.0 明明是内置的。`runtime/settings_panel.cpp` 的
  `mods_rows()` 把该 action 的 enabled 绑在 `forge_plugin_titles()>0 || forge_plugins_have(FORGE_IMGUI_RENDER)` 上；干净安装（没有
  已启动的 Forge 插件）两者皆 false → 灰掉。该限制来自上游 `6d81cc3`（controller-only 入口），并非本轮 P2 改动；而 Insert 快捷键
  路径从不检查插件数，Forge 窗口本身（About Forge / Loaded Plugins / Plugin UI）在 0 插件时也能正常打开。
- **修复**：`action(r, "mods.forge", tr("Open the Forge menu"), ...)` 始终可用；移除插件门控。`tests/test_settings_panel.cpp` 在
  无插件 stub（`forge_plugins_have=false` / `forge_plugin_titles=0`）下 `down_to("mods.forge")` + `confirm()` +
  `settings_panel_take_forge()` 断言；`make test-settings-panel` 通过、`make -j8` 通过。
- **实机验证（run176）**：空 `runtime_mods`（0 RM、0 Forge 插件）+ 真实 save 副本；F1 → 模组：「打开 Forge 菜单」白色可点
  （`run176-forge-button-enabled.png`）；点击后日志 `[overlay] forge open, settings open`，F12 截图显示内置 Forge 窗口
  （About Forge / Loaded Plugins / Plugin UI，`run176-forge-menu-open.png`）。证据 `docs/evidence/p2/run176-forge-button-fix.txt`。
- 计数不变：runtime 816 checks、leak 736/0、audio 57、docs 80/0；settings-panel 测试单独通过。

## PR #23 审查与合并：可选场景特效绘制接口（Akumi-xu）

- **审查**：新增可选导出 `rm_native_scene_submit_v1`（`runtime/mod_native.h`：`RmSceneVertexV1`/`RmSceneBatchV1`/`RM_SCENE_*`；`runtime/runtime_mod_scene.h` 队列；
  `runtime/nvn/scene_pass.h` 场景检测；`runtime/nvn/vulkan/scene_fx.h` 管线/绘制；`device.c`/`exec.c` 接入），不改 v17 表/清单/加载器；
  每 mod 16 batches/6144 verts、整帧 64/24576；数据当场复制、每帧最多消费一次、present 丢弃；无着色器/GPU 句柄/回调跨界；
  保守场景检测（同 color/depth 附件、full RGB + 深度写入 >=16 次 + 无深度写入混合绘制、FXAA 前、1280x720 场景尺寸）；导出守卫 32→33。
- **本地处理**：PR 基于 `1f7042f`，`git merge --no-ff` 在 master（含 PR #22/统一面板/drop-in/Forge 按钮修复）上自动合并无冲突；`make -j8` OK；
  `make test-runtime-mod` **983 checks / 0 failures**（LuaJIT；新增 `test_native_scene` 167 checks 与 `native_scene_mod` 真实 native fixture）；
  `make leak-runtime-mod` **903 checks / 0 failures**（valgrind 0 errors/0 leaks）；`make ci` 双后端 983、audio-pack 57、docs-links 81/0、
  rmod_check 0/0、native-abi v17 守卫 OK。文档：PR 在 `RUNTIME-MODS-NATIVE-ABI-POLICY.md` 增加 "Optional depth-tested scene geometry (v1)"
  节；API `§9` 增摘要（单 API 权威），SDK README/导出数/计数同步。
- **实机（Linux，run177 证据）**：用 `tests/native_scene_mod.c` 编译 `scene.so` 作为 drop-in native mod，`MHGU_QUICKHUNT=404 MHGU_START_AREA=4`
  1280x720 1x MSAA：`native-scene-test: native ABI v17` → `[vk] Runtime Mod scene: 3 vertices in 1 batches (1280x720, 1x)`；
  截图可见 `scene accepted` 通知与场景中的白色 additive 三角形；60fps，无错误/崩溃。证据 `evidence/p2/run177-pr23-scene-fx-linux.png/.txt`。
- **合并**：merge commit `bc085c2` 已推 master；PR #23 状态 MERGED（2026-12-25T11:46:37Z）；已评论说明本地 Linux 验证/文档/CI；`windows-runtime.yml`
  （run 51780085238）在 master 上验证 33 项 host symbol guard 与 Windows 构建。
- **边界**：作者在 Windows 1x/4x MSAA 实机验证（含相机移动/恢复/旧宿主回退）；本机未验证 4x MSAA（Linux）、FSR/HDR、菜单/加载跳过路径、
  多 mod 帧预算（headless 覆盖）、Android/OHOS（作者仅编译受影响 C 单元）；PR 分支 CI 成功；合并后 Windows CI 另行触发验证 33 项 host symbol guard。

## 分层架构 Phase 1：底层 Hook/宿主框架（L0）与 MHGU 玩法框架（L1）分开

- 用户建议“把底层 hook 框架跟玩法框架分开”。盘点现状：SDK 已是 `rm.*` 宿主 + `lib/mhgu.lua`/`content.lua`/`registry.lua`/`model.lua` 玩法库两层，但
  `runtime/runtime_mod.c`（6113 行）仍混有 MHGU 专属内容（命名点地址表、`game.hit`/`damage`/`settle` 跟踪与 `hit_context`、`game.equip.icon_rect/icon_set`、
  `game.monster.*`/`reaction.rank`/`net.action`/`equip.lookup` 等），`runtime/mod_native.h` 也混有 `RmHitInfo` 等玩法结构，示例/文档边界不显式。
- **Phase 1（本轮落地，低风险）**：
  - 新增 `docs/RUNTIME-MODS-ARCHITECTURE.md`：三层（Mods→L1→L0）、依赖单向、L0 游戏无关/ABI 冻结、L1 拥有 MHGU 语义与独立版本；当前文件归属表；**Phase 2 抽取清单**
    （`runtime_mod.c` MHGU 点/命中跟踪/图标钩子 → `runtime/runtime_mod_gameplay.c`，L0 只留 `rm_host_point_register`；`mod_native.h` → `mod_native_gameplay.h`；
    `sdk/runtime-mod/lib` 兼容路径不变）；分层守卫建议。
  - `sdk/runtime-mod/examples/README.md` 将 17 个示例按 L0/L1 标注；`lib/{mhgu,content,registry,model}.lua` 文件头标 L1，`lib/forge_snapshot.lua` 标 L0 桥接。
  - API/README（zh/zh-CN/en）/SDK README/docs 索引增加分层链接；本轮只做文档/SDK 边界，**未动 C 代码/ABI**（`rm.*`/v17/manifest/面板保持不变）。
  - 计数：runtime 983 checks、leak 903/0、audio 57、rmod_check 0/0、33 项导出；docs-links 80→**81 文件 0 断链**。
- **Phase 2 待办**：抽 `runtime_mod_gameplay.c` 与通用 `rm_host_point_register`；拆 native gameplay 头；加 L0/L1 分层守卫；如需拆分文档为 Host API +
  Gameplay API 两册再统一迁移链接（当前保留 `RUNTIME-MODS-API.md` 唯一权威 + 架构地图）。

## 分层架构 Phase 2 落地：MHGU 玩法语义抽到 L1（2026-12-25）

- 按计划落地上一步列出的 1–3 项（C 分离 + native 头拆分 + 分层守卫）：
  - 新增 `runtime/runtime_mod_gameplay.c`（382 行）与 `runtime/runtime_mod_gameplay.h`；`runtime_mod.c` 的 MHGU 点名表/地址、
    P5 命中/apply 跟踪状态（原 `RmHost` 中的 `track_*`/`hit_tracks`/`pending_hits`/`apply_*`/`dmg_*`/`inst_cnt_*` 等）与逻辑
    （`hit_player_match`/`hit_context`/`inst_cnt_*`/`hit_sync_pending_args`/hook 前 tracking）全部移入 L1；`rm_host_point_register`/
    `rm_host_enable_tracking` 两个 L0 服务 + `RM_MAX_POINTS`/`H->npoints` 通用点表。
  - host `runtime_mod_hook_enter`/`hook_eligible`/`runtime_mod_hook_has`/`run_terminal`/`rm_host_hit_context`/WASM event kind 改为通用
    分发 + 调用 `rm_gameplay_*`（12 个 L1 入口）；`rm_host_hit_context` 仍找 active call 并转发，v17 槽位/`RmHitInfo` 布局不变；
    `rm_host_point_addr`/`rm.point_addr`/`rm.hook('game.*')` 行为不变（15 个命名点照常注册）。
  - `RmHitInfo` 移到 `runtime/mod_native_gameplay.h`，`mod_native.h`/`runtime_mod_internal.h` 保持兼容 include；`mod_api.h` 移除
    MHGU 点名/地址注释（指向 API/架构文档）。
  - `tools/check_layering.py` + `Makefile test-layering` 接入 `make ci`：11 个 L0 文件禁止 MHGU 点地址/quoted `game.*` 字面量；
    L1 include 白名单/边界头/12 入口/2 服务检查；当前 `layering: OK (11 L0 files game-agnostic; runtime/runtime_mod_gameplay.c L1
    exports 12; boundary services 2)`。
- 验证：`make -j8`；`make test-runtime-mod` **983 checks / 0 failures**；`make leak-runtime-mod` **903/0**（valgrind 0 errors/0 leaks）；
  `make ci`（test-layering + native-abi v17 + docs-links 81/0 + audio-pack 57 + rmod_check 0/0 + 双后端 983）；真实游戏回归
  `docs/evidence/p2/run178-l1-gameplay-hit-regress.txt`（drop-in `onhit-real` + save 副本，quest 404/area 4：on_damage 11→5 → hp
  2204→2199 loss=5；plcoll hit 59→29 → 2199→2170 loss=29；13→6 → 2170→2164；on_hit/hit_context/on_settle 一致）。
- 文档：`RUNTIME-MODS-ARCHITECTURE.md` 更新为 Phase 2 已落地（含归属/清单/验证/未动项）；API 顶部、SDK README §2.3、docs/README、
  ROADMAP/P2-HELP 基线同步；仍保留 `RUNTIME-MODS-API.md` 单一权威（不拆两册）；`lib/` 路径不变。
- 未动/后续：`rm.content_*`/`rm.instance_*` 与 `mod_native_content.h` 仍为 L0 通用内容/实例目录（非 MHGU 表/地址）；Windows CI 需复验
  拆分后的构建（本机 Linux 通过，合并后触发 `windows-runtime.yml`）。

## PR #24 审查与合并：场景图集 / per-mod texture atlases（Akumi-xu）

- **审查**：在 PR #23 场景接口上新增可选 `rm_native_scene_atlas_v1`（`RmSceneAtlasV1`：RGBA8、单 mod 一张、单边≤2048、合计 16 张/16,777,216 像素；
  宿主立即复制；`RM_SCENE_TEXTURED_V1` 仅能采样提交者自己的图集，与 `RM_SCENE_RADIAL_V1` 互斥）；队列加 `atlas` 索引/`RmSceneImage`；
  `scene_shutdown`/`rm_scene_present` 在 present/重启时安全释放图像（不释放被渲染器借用的帧）；Vulkan 首次使用经独立上传命令缓冲 +
  descriptor set/sampler，深测/不写深度/保留目标 alpha 语义沿用；v17 表/清单/加载器不变；导出 33→34。
- **本地处理**：PR 基于 `905309b`，在 Phase 2 master `8c37e10` 上 `git merge --no-ff` 自动合并无冲突；`make -j8` OK；
  `make test-runtime-mod` **1017 checks / 0 failures**（+34 atlas/textured/expiry/shutdown 检查）；`make leak-runtime-mod` **937/0**
  （valgrind 0 errors/0 leaks）；`make ci`（含 test-layering、native-abi v17、docs 81/0、audio 57、rmod_check 0/0、双后端 1017）；
  layering guard OK。文档：PR 的 atlas API/ABI 政策/SDK README 已自动合并，API §9/计数同步（34 项导出）。
- **实机（Linux，run179 证据）**：`tests/native_scene_mod.c` 编译为 `scene.so` drop-in；quest 404/area 4、1280x720 1x：`Runtime Mod scene atlas: 1x1`、
  `Runtime Mod scene: 6 vertices in 2 batches (1280x720, 1x)`、`scene accepted`；无崩溃/错误。证据 `evidence/p2/run179-pr24-scene-atlas-linux.png/.txt`。
- **合并**：merge commit `9b4f571` 已推 master；PR #24 MERGED（2026-12-25T12:40:26Z）；已评论说明本地 Linux 验证/文档/CI；`windows-runtime.yml`（run 51786583981）在 master 上验证 34 项 host symbol guard 与 Windows 构建；Phase 2 拆分本身的 Windows CI（run 51784799077）已 success。
- **边界**：作者 Windows 1x/4x MSAA（1280x908 图集、mesh/billboard/ribbon）为外部验证；本机未验证 4x MSAA/FSR/HDR/Android/OHOS/多 mod 图集预算
  （headless 覆盖）；Windows CI 合并后触发验证 34 项 host symbol guard。

## 0.26.0-preview 第二预览版发布（2026-12-25）

- tag/commit `0.26.0-preview` → `0283af3`（docs 提交；代码=PR #24 合并后的 master `9b4f571`/Phase 2 `8c37e10`）；已推 GitHub pre-release（不靠网盘）：
  - `Linux-MHGUXX-Relink.0.26.0-preview.tar.gz`：54,075,465 B；sha256 `cd20283c46c4f08faedcacf71f8130f80f2997611112f4e59cd1035336cbb4d0`（make -j8 VERSION=0.26.0-preview → tools/dist.py；updater 0.26.0-preview）。
  - `Windows-MHGUXX-Relink.0.26.0-preview.zip`：54,932,871 B；sha256 `3876decbdaaa773664fef75a56c117e92170ad8fa03f29c1c044e88510911cd1`（windows-runtime.yml run 51787850563 on tag success → artifact `windows-runtime-no-gamedll` version 0.26.0-preview、gamelib.id a40a39ccca237293；本地 clang/lld 交叉编译 390 generated C + gamelib_entry → mhgugame.dll 98M；dist.py windows；unzip -t 通过；不含游戏文件/vulkan-1.dll）。
  - `Android-MHGUXX-Relink.0.26.0-preview-arm64.apk`：155,302,529 B；sha256 `d113266a4c37cb12ee3ffd68e6ed2624a9efee1fbe2a267d0f30ba1943d13084`（make PLATFORM=android ABI=arm64-v8a VERSION=0.26.0-preview APP_ID=.preview；versionName 0.26.0-preview、package io.github.morerokk.mhguxxrelink.preview、debug 签名、arm64-v8a；未真机实测）。
  - `SHA256SUMS-0.26.0-preview.txt`；源码 tag 归档由 GitHub 生成。
- 文档：`RELEASE-P2-PREVIEW.md` 重写为第二版（相对 0.25 新增统一面板/依赖/清单、全平台 drop-in、Forge 按钮修复、PR #22–#24、分层 Phase 2、gu-levels Wine/Linux 验证；资产/验证/升级/已知边界/help wanted 链接）；README 示例版本、docs/README、P2-HELP-WANTED 同步为 0.26.0-preview；docs-links 81/0。
- 验证：本地 make ci（1017 checks 双后端 + audio 57 + docs 81/0 + rmod_check 0/0 + test-layering + native-abi v17）、leak 937/0、真实运行 run174–run179；Windows CI（tag）success（5m? 51787850563）；tag/master CI success；无 open PR。
- 边界/未做：generated/gen.id 与当前 tools 不一致的遗留仍沿用现有 generated/ 构建（HELP-WANTED §6，正式版前重生成）；Windows/Android 真机与 OHOS HAP 外部验证；原生商店/工房/装备箱 UI、完整风格/狩技引擎、真实内容表、自定义 Opus/MCA 语音播放仍待后续。

## P2 目标轮 36/256：Bherna 工坊/道具箱实机入口验证（run180，用户实操）

- 用户指出此前 P2.1 道具箱/工坊验证是任务内/暂停菜单推断；本次在 Linux 有头窗口 + 真实存档只读副本（`.work/ui-tour/save`，未改真实存档）+ 空模组（无 mod/Forge/overlay）下，由用户实际操控角色从 Bherna 村口走到工坊→猎人的房子→道具箱；agent 以 `MHGU_LOG_MOVES=1` 日志 + 后台每 2s `shot`（`.work/ui-tour/shots/tour_*.png`）记录，并补按 A 打开道具箱菜单/收纳列表。
- **核验结果**（`docs/evidence/p2/run180-bherna-smithy-itembox-tour.txt` + 8 张截图 + 路线联系表）：
  - 工坊 = 村口左前方着火石棚帐篷；NPC“贝鲁纳村加工商”；A 打开“加工店”：生产武器/生产防具/装备强化/装饰品；B 关闭→告别对话（“下次再来啊”）→A 关对话。
  - 道具箱 = **猎人的房子室内**（床/装备架/随从猫；房子在村口靠近工坊/推车摊位一侧，门外有“贝鲁纳推车摊位老板娘”）；木箱旁出现“道具箱”提示，A 打开 9 项菜单：收纳道具/取出道具/道具的个人组合/调和·出售道具/更改造型/更改·出售装备/装备的个人组合/更改风格·狩技/道具补给队；选“收纳道具”→ “道具袋 1/4”物品列表（RARE 3；帮助“请选择想要收纳的道具。”）。
  - 上下文切换：A 开菜单 `[prompts] context: menus`，B 关回 `town`；`MHGU_QUICKHUNT=town` 当前会自动到 Bherna（21:28:14 `in town`），不必手动 X/DOWN/LEFT/A/A。
  - 修正此前 HELP-WANTED §1 的错误入口假设（道具箱不在村口广场）；§1 更新为“实机入口已核验”，剩余：取出道具 10x10 格（`0x9169dc`）/更改·出售装备、工坊二级列表、行/图标 hook 与交易写入。§2 注明风格/狩技入口为道具箱“更改风格·狩技”。
- 本次未改 C/Lua 代码；`make ci` 1017/937、docs 81、layering 基线不变；仅文档/证据（docs-links 需重跑）。用户操控过程中 agent 的少量 `A`/`STICK_UP` 输入曾与用户操作交错（最终仍完成工坊→房子→道具箱收纳列表）。

## P2 目标轮 37/256：UI hook 参考对照 + 只读探针 + 确定性进家路线（run181）

- 用户指出 agent 不能实时识别视频流做村庄走位；按要求停止实时视觉走位，改为力所能及的三件事：
  1. **确定性入口**：世界地图 `X` → 目的地选 `移动至自己家` → `A` 直接传送进当前村庄的猎人的房子/据点自己的房间（道具箱在身侧，不用从村口走位）；Bherna 时 `X→A→A`；据点时 `X→DOWN→LEFT→A→A` 先到 Bherna 或 `X→A→A` 回当前城镇的家。证据 `run181-bherna-worldmap.png`、`run181-worldmap-dest-home.png`、`run181-home-bherna-room.png`、`run181-home-soaratorium-room.png`。
  2. **只读诊断探针** `scripts/real/mods/ui-hook-probe`（`rmod_check` 0/0；真实游戏加载成功；启动即抓到真实 `icon_set` 调用 `icon_set#13 panel=0xc02d0d0 group=6 part=5 atlas=17 icon=2 …`）；覆盖 super-wzk 参考的 `icon_elem 0x76ea38`、`icon_set`、`grid_name 0x7b973c`、`equip_name 0x76e810`、`open_sale 0x8e9388`、`open_smith 0x8f2b30`、`open_decor 0x8f2fd8`、`shop/smith`、`smith_*/shop_*`、`skill_cmp 0x82a408`、`mgmt_* 0x92c7e0/0x92cec4`。修正：`game.equip.icon_set` 是 named point（abs 0x76e6a8），不是 0x56e6a8。
  3. **参考对照/缺口**：`docs/evidence/p2/run181-ui-hook-map.txt`（super-wzk 文件/offset ↔ abs ↔ 现有 `content.lua` 覆盖 ↔ 缺口）。现有覆盖：行图标 `0x76ea38`、详情 `0x77f468`、概览/列表 `0x830268`/`0x789d50`、公会卡 `0x7a41a0`、队伍 `icon_set`。候选缺口：技能对比 `0x82a408`（icon group 21 part 3/4）、`open_sale`/工坊二级/管理 `0x92cec4`、名称行 `0x7b973c`/`0x76e810`；**不盲加未验证 hook**，先用探针在真实界面确认实际路径再补。
- 本轮未改 C/Lua 核心/0.26 产物；`make ci` 1017/leak 937/0.26.0-preview 不变；新增 mod + 文档/证据（docs 仍 81 文件；rmod_check 探针 0/0）。
- 实机定位尝试如实记录：用世界地图进自己家后多次 `STICK_*`/`A` 仍未触发“道具箱”提示（误触管家/猛喵队），按用户要求停止这类依赖看画面修正的走位；已转为确定性入口 + 探针方案。

## P2 目标轮 38/256：装备详情/替换弹窗图标修复（run182，用户实测）

- 用户实测反馈三连：① 看防具（王座亮铠）时详情面板图标被换成自定义太刀图标；② “选择想要更改的装备”候选为自定义武器时下行为原版粉太刀图标；③ 错修 r2 后连原版候选（真名·耐卜塔杰赛尔）也被换成自定义图标。
- 根因/修复（`sdk/runtime-mod/lib/content.lua` + `regdemo-save` 副本同步）：
  1. `0x77f468` 武器/防具共用详情面板：原逻辑只判断“玩家装备的是自定义武器”，改为按 `r1` 记录的装备 id（u32@record+4 高16位）判断；防具 id=0x42a 不绑，自定义 0x7f31 绑。
  2. 替换弹窗下方面板的 `r1` 是**栈上临时记录副本**（0xefffxxxx，同布局）；`r2` 是“被对比的当前装备记录”，不能用于绑定。`icon_record_id` 原先把 `>=0x80000000` 当无效地址，导致栈记录读不到 0x7f31 → 不绑 → 回退原版职业图标（不是“注册为太刀”导致）。修复为接受 `0x1000..0xff000000`（堆+栈），r2 判断撤销。
  3. 实机验证（run6 日志）：原版候选 `detail_panel#4 record=0xefffcfa0 kind=71 id=0x6f`（不绑）；自定义候选 `#14/15 record=... id=0x7f31`（绑）；防具 `#6..10 id=0x42a`、栈上防具 `#12/13 id=0x42a`（不绑）；用户确认“没问题了 修好了”。
- 探针 `scripts/real/mods/ui-hook-probe`：icon_elem 去重记录所有不同 (panel,group,part,record)（不再刷屏）；icon_set 去重到 150；detail_panel 打印 r1/r2 kind/id 及 r1..r4 前 8 word；新增 compare_weapon/grid_details/grid_draw/grid_draw_sort/skill_cursor/overview/status_list。实机确认：装备箱 `icon_elem ... group=12 part=13 record=0x19c40260 kind=78 id=0x7f31 CUSTOM`（0x76ea38 行图标命中）；替换弹窗 `compare_weapon` 槽 0xa/0xb、`grid_details` 触发；工坊第一趟 `open_smith/smith/smith_page/smith_details` 触发（`smith_rows=0`，自定义武器未进工坊目录）；`open_sale 0x8e9388` 在“更改·出售装备”入口未触发（不是该入口地址）；`skill_cmp/mgmt_*`、道具箱 10x10“取出道具”、更改风格·狩技 未在探针下打开。
- 无头回归：新增 `test_content_icon_record`（`sdk` content 的 `_icon_record_id`：堆 0x7f31→32561、栈 0x6f→111、栈防具 0x42a→1066、零/非法→nil；测试 fake 内存加栈页 0xEFFF0000 映射）。`make test-runtime-mod` **1021 checks / 0 failures**；`make leak-runtime-mod` **941/0**；`make ci` 双后端 1021 + audio 57 + docs 81/0 + rmod_check 0/0 + layering/native-abi 通过。
- 武器类型/WASM 说明（回应用户）：图标按自定义装备 id 绑定，不按“新武器类型”；当前 `register_weapon`/WASM `rm_content_register_weapon` 都只能挂在 GU 现有 kind 7..21（本次 14=太刀）；全新武器类型（独立 WeaponId/私有图标槽）需 native/Forge 类型注册表，写入 HELP-WANTED §1/§2。WASM 能注册武器（`content_c.h`，0x7f01/0x7f02 测试）但不能独立新类型/高层 style/icon 辅助；图标需 `rm_hook_add` 手动挂绝对地址。
- 证据：`docs/evidence/p2/run182-ui-icon-detail-replace-fix.txt`、`run182-bug-armor-detail-icon.png`、`run182-bug-replace-custom-candidate-stock-icon.png`、`run182-bug-replace-native-candidate-custom-icon.png`。

## P2 目标轮 39/256：注册机制完善——武器类型层 + 测试/测试/测试（run183）

- 用户要求：“注册机制本来就是为了方便开发……完善一下，然后注册新风格、新武器类型、该类型下新武器，全叫测试”。
- 实现：
  - `sdk/runtime-mod/lib/mhgu.lua`：`mhgu.weapon_type(id, def)` 一等类型（name；载体 kind/class、base_id/base_kind、icon/icon_slot、model_id、默认 style、stats/levels、layout/size；`type_id` 16..65535 由宿主新 claim kind `weapon_type`（runtime_mod.c kind 12）全局占号/分配，0..15 保留 GU 原生 14 类）；`mhgu.weapon{type=...}` 继承等价字段（显式覆盖；武器 kind 必须等于类型载体）；`mhgu.style{ kinds = {"<type id>"} }` 可按类型 ID 绑定；`style_allows()` 统一校验 weapon.style / type 默认 style / style.weapons；finalize 日志加 weapon_type 计数；style content_meta kinds 带类型 ID。
  - `sdk/runtime-mod/lib/content.lua`：`icon_install` 共享状态（`state.ids`，`icon_state_has`）——同 icon path 多武器共用一个私有 descriptor 与一套钩子；类型 icon_slot 只分配一次并继承给武器。
  - `sdk/runtime-mod/lib/content_c.h`（WASM）：`RmWeaponType` + `rm_content_register_weapon_type`/`rm_content_weapon_type`/`rm_content_register_weapon_under_type`；`tests/wasm_weapon_mod.c` 注册类型 0x20（测试，kind 7/base 2）并把 0x7f02 挂在类型下，hit2 通过。限制：WASM 类型 icon 仅元数据，图标钩子/descriptor 仍由 Lua 侧/宿主后续统一。
  - 测试/示例：`scripts/real/mods/register-test/`：风格 测试（base valor、kinds={"registertest:type"}、art_slots=2、on_equip 日志）；类型 测试（class ls、base_id 0x67、icon GUI\registertest\icon、icon_slot 220、默认 style 测试、默认 stats 777/88/25/2/135/10）；武器 测试（type=类型、data_id 0x7f71、obtain.box lvl3）。
  - 无头：`test_mhgu_weapon_type`（`registry-type`）断言 `测试|测试|testreg:type|16|14|0x67|0x7f71|GUI\testreg\icon|200|200|testreg:style|testreg:style|5|true|2|2`（含共享 icon ids=2）；**1025 checks/0 failures** 双后端、leak **945/0**（见下）。
- 实机（Linux run183；真实存档副本 + 0x7f71 patch；mods 仅 register-test；`QUICKHUNT=town`）：`weapon_type registertest:type (type_id=16, carrier kind=14, base_id=103, icon=GUI\registertest\icon)`、`finalized: 1 weapon(s), 1 weapon_type(s), 1 style(s)`、`cloned base weapon kind=14 -> mod id 0x7f71`、`local piece from save kind=14 id=0x7f71`、`style registertest:style activated ... base style 0 -> 5`、`style 测试 equipped`；截图 `evidence/p2/run183-weapon-type-test.png`；log 存 `.work/wtype-test/run/log-final.txt`。
- **用户实机反馈的边界（如实记录）**：加工店→生产武器只有原版 14 类、道具箱→更改风格·狩技只有原版 6 风格，看不到“测试”。原因：本轮完成的是**注册/运行时身份**层（lookup 克隆、名称/数值/图标绑定、类型/style 元数据与占号、装备时 base 风格应用），未注入 GU 原生菜单：① 更改风格列表是 GU 6 条原生记录+8 行控件（需按 super-wzk `weapon/style/menu.rs`：0x548b7c open/0x5490fc update/0x557d78/0x54edec/0x54ee34/0x557d90/0x5c5500/0x5c55b0/0x637958/0x561270 注入自定义风格行、选择/应用/保存 style_id）；② 生产武器是 GU 14 类类别行 + 原生生产目录（需按 `weapon/trade/menu.rs`+`native.rs`：0x592fe0/0x593514 类别、0x6f2b30 open_smith、0x6f9438/0x6f53e4/0x6f8648/0x6f9b18 目录/行/详情、提交/素材等）；③ 自定义 style_id/type_id 的存档/联机同步（super-wzk profile/multiplayer）亦未接入。文档 HELP-WANTED §1/§2 与 evidence run183 已把“注册层可用 ≠ 原生菜单已显示”和下一步写清。
- 测试计数更新：1021→1025 checks、941→945 leak（新增 `test_mhgu_weapon_type` +4 checks；`test_content_icon_record` 已在 run182）。
