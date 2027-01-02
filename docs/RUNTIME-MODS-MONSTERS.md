# Runtime Mods 怪物控制器 / Monster controllers

For GU 1.4.0, a mod can add a motion graph to an independent large species. Lua, WASM and Native share the same startup JSON. For per-instance decisions, use the V2 callback instead of a plain batch submission. All three support status rules, temporary gather nodes, walkable surfaces, offline solo field carries, independent PCM voices and scene effects. The game consumes converted GU resources. Controllers can also fly, follow other actors and opt into network playback of poses and effects. Playback does not replicate combat state. Source-game formats, assets and conversion tools are outside this API.

这是[启动批次](RUNTIME-MODS-API.md)中 `monsters[]` 的一个可选扩展。原有 `template` 变种、独立资源行和 `behavior: true` 继续走原有路径。模型、骨骼、动作、受击和攻击数据需在离线工具中转换并相互匹配。这里不解析其他游戏的资源格式，也没有提供游戏素材。

## 最小动作图

以下示例假设已准备符合 GU 格式的私有资源。动作库的 1、2、3 号槽分别为待机、攻击、死亡，主攻击表第 0 行引用有效的形状组。示例中的物种号、路径与帧数须配合实际资源修改。要让物种出现在任务中，还需独立的任务声明、出生数据和游戏能找到的资源容器。

```json
{
  "monsters": [{
    "id": 180, "actor": "common", "name": "Test creature", "atlas": 0,
    "resources": [
      {"slot": 0, "path": "enemy\\em180\\em180_00\\mod\\em180_00"},
      {"slot": 4, "path": "enemy\\em180\\em180_00\\mot\\em180_00_0"},
      {"slot": 26, "path": "enemy\\hit_data\\em180_00_attackdata"},
      {"slot": 28, "path": "enemy\\hit_data\\em180_00_hitsize"},
      {"slot": 30, "path": "enemy\\hit_data\\em180_00_bodydata"},
      {"slot": 32, "path": "enemy\\dt_base\\em180_00_dtbase"},
      {"slot": 33, "path": "enemy\\data\\em180_00_dttune"},
      {"slot": 34, "path": "enemy\\data\\em180_00_dtbparts"}
    ],
    "controller": {
      "initial": 0, "slain": 2, "attack_rows": 1,
      "moves": [
        {"id": 0, "clip": 1, "next": 0, "turn": 2.5, "links": [{"to": 1, "max": 500, "angle": 40}]},
        {"id": 1, "clip": 2, "next": 0, "hits": [{"row": 0, "start": 12, "stop": 20}], "markers": [{"at": 12, "bit": 0}]},
        {"id": 2, "clip": 3, "next": 2}
      ]
    }
  }]
}
```

- 每个模组在初始化时可提交任意数量的 UTF-8 JSON 批次，每批不含 NUL、单批不超过 1 MiB（GU 适配器固定 scratch）；批次数与合计大小不设固定上限（仅受内存限制）。每个模组最多一个 V1/V2 逐帧决策批次，注册 [RM 通用控制器 V1](RUNTIME-MODS-API.md#rm-通用控制器-v1) 不再限制普通批次数量。纯数据图可通过已有的 Lua、WASM 或原生内容接口提交。只有需要逐帧决策的控制器才设置 `callback: true`。旧写法 `native: true` 仍有效，不能同时写两个字段。
- 大型动作图的 `id` 为未占用的大型物种号，低 8 位非零，第 8 至 11 位表示子种，其余位为零。物种号和宿主分配的私有资源行号相互独立。
- `actor` 可以省略。`native` 对应原有的 `template`，沿用原版行为。`common` 与 `common_no_terrain` 使用通用大型怪物，后者相当于开启 `no_terrain`。`controller` 只适用于通用大型怪物，不能同时使用 `template` 或 `behavior: true`。
- `resource_template` 只继承原版资源，可以配合通用怪物控制器。`resources` 中的条目逐槽覆盖继承值。路径是 ARC 内不含扩展名的键，1 至 63 个 ASCII 字节，用反斜杠分隔，只允许字母、数字、下划线和连字符。
- `inherit_row:true` 需要 `template` 或 `resource_template`，并省略 `name`、私有译名、资源覆盖和 `hunter_rank_points`。它复用模板的资源行，不占额外私有行。GU 仍用单字节缓存行号，独占行范围 137..254（118 行），255 仍是无效值。仅继承资源不会引入模板的 AI。
- 不继承行时，`name` 是必填回退名。`names` 可按日、英、法、西、德、意、韩、繁中、简中提供最多 9 项，缺少或 `null` 的项使用 `name`。图标沿用 `atlas` 或 `texture`，也接受别名 `icon_tile`、`icon_texture`。没有继承来源和显式图标的控制器使用图块 0。

独立控制器至少需要[资源槽](../runtime/gu/bindings/src/monster/species/resources.rs) 0、4、30、32、33、34，分别用于本体、第一组动作、身体碰撞、基础参数、调参和部位数据。动作库 0 到 5 使用槽 4 到 9，动作库 9 使用槽 10。主攻击和形状表对应 26、28，副表对应 27、29。槽 35 为动作参数，36 保留。`detachable_tail` 还需要槽 1 的独立模型以及 46 至 50 的剥取资源。

### 小型模板和批次预检

小型物种也可以有独立 ID：`0x1001..0x1fff`，低 8 位不为零，不能占用已有物种号。必须指定原生小型 `template` 和 `inherit_row:true`；若填写 `resource_template`，须和 `template` 相同。复用原生类和资源行，不克隆大型类表。不能指定私有名称、资源、点数、`controller`、`behavior:true`、`ailments`、`note`、`shared_hit` 或 `bgm`。支持独立订阅、普通选招和限定的直接驱动，不等于注册任意小型模型。注册不创建任务出生行。

例：先在本机核对模板号和空闲 ID。这个 Lua 模组只观察新物种，加载时可以主动否决冲突的批次，运行时缓存各实例的血量。WASM/Native 使用同样的 JSON 和事件号。

```lua
local hp = {}
assert(rm.register_controller_v1(nil, nil, function(e)
  if e.event == rm.HOOK_BATCH_RESULT then
    if e.args[1] == 0 and e.args[2] ~= 0 then return 1 end
    return nil
  end
  local key = e.species .. ":" .. e.set_id .. ":" .. e.revision
  if e.event == rm.HOOK_DESTROY then hp[key] = nil; return end
  local view = rm.monster_op_v1{op=rm.MOP_CONTEXT, slot=0}
  if view then hp[key] = view.result[1] end
end))
assert(rm.register_content([[{"monsters":[{
  "id":4296,"template":4097,"inherit_row":true,"hooks":[5,6,60]
}]}]]))
```

事件 60 是**启动期间**的例外，不依赖 `controller_ready`。成功解码后，每批最多 256 项订阅者声明，按新物种、已有物种顺序逐项报告。阶段 0 在写入前运行；任何一项返回 1 都否决整批。阶段 1/2 报告 GU 适配器成功/失败；若收到过注册事件，宿主在本批提交返回后再报告一次阶段 3，此时 `species=0`，以 `rc==0` 判断本批成功。它不是所有批次完成通知，也不回滚先前成功的批次。无法解析的 JSON、缺少控制器等早期失败可能没有回调。四个阶段都不能执行怪物操作。

## RM 事件与决策

Lua、WASM、Native 使用同一份订阅和返回协议。**通用控制器 V1** 按模组接收事件；**怪物 V2** 是指定实例的选招和命令回调。可以同时使用。事件里不能调用仅限 V2 的观察、动作或世界接口。示例只订阅已有物种、统计其本地更新次数，不需要另造资源或空的 V2 回调：

```lua
local ticks = 0
assert(rm.register_controller_v1(nil, function(w, h, menu)
  if not menu then rm.hud_text(16, 32, 18, 0xffffffff, tostring(ticks)) end
end, function(e)
  if e.event == rm.HOOK_TICK and e.args[1] == 1 then ticks = ticks + 1 end
end))
assert(rm.register_content([[{"monster_overrides":[{"id":43,"slots":[],"hooks":[5]}]}]]))
```

Native 通过 `rm_native_lookup(api,"rm_native_register_controller_v1")` 取 `RmNativeRegisterControllerV1`，把 `int hook(const RmHostApi*,void*,RmMonsterHookV1*)` 赋给 `spec.monster`。WASM 在 `rmod_init` 中调用 `rm_register_controller_v1(4,&exchange)`，导出 `int rmod_monster_hook_v1(RmMonsterHookV1*)`。两端均包含 [`mod_native_content.h`](../runtime/mod_native_content.h)，参见[同源 C 示例](../tests/controller_mod.c)。

- 新物种用 `monsters[].hooks`，已有物种用 `monster_overrides[].hooks`。同一物种允许多个模组监听，但每模组只能订阅一次，不能通过 JSON 指定其他模组。普通批次的已有物种填 `id,slots,hooks`，可加 `hook_options`；不获得 V2 接管权。`takeover`、关节观察、肉质表和顶层 `attack_rows` 仍用独占的 V2 批次。已有物种覆盖不能订阅 9..22、28..30、36..41、45..50、54、61..62。
- 普通批次可用 `{"monster_overrides":[{"id":0,"slots":[],"hooks":[32,33]}]}` 全局监听组 3 的普通 AI 请求。只允许 32、33 中的一项或两项，不声明 `actions`，不能指定替换槽。实际物种号见 `e.species`；全局与物种监听按优先级合并，同级物种监听优先。
- `hook_options.priority` 为有符号 16 位整数，默认 0。所有匹配者均收到原始事件，优先级高的先调用，同级按注册顺序。只采用首个合法决定，不把多个结果相加。订阅 ID 不可重复，非法声明拒绝整批；运行时越界决定不生效。校验事件 36、38、46、49 需明确放行。
- `hook_options.all_variants:true` 仅限普通批次的已有大型基础物种，覆盖该基础号的 16 个变种，不能再重复订阅其中一个。`rank`（0 下位、1 上位、2 斗技、3 G 级）和 `map`（0..99，不分昼夜）只过滤该订阅的事件，不改变物种注册、动作图或 AI 规则；任务信息不可用或任一条件不符时不触发。
- `RmMonsterHookV1` 为 64 字节：`size,event,species,set_id,revision,area,action,hp,args[4],result[4]`，全为 `uint32_t`。`action` 是 `组号*256+槽号`。按物种、任务集合号和修订号区分实例，不传游戏地址。BGM 选择时仅提供物种、集合号和曲目。Lua 使用同名字段，`args` 从 1 计数；Lua 不写 `result` 字段。
- Native/WASM 写 `result` 后返回 1，返回 0 委托原逻辑；Lua 直接返回 1..4 个无符号 32 位数，省略的尾项补零，首项 `nil` 委托。**返回数字 0 不是委托**。宿主只复制结果，不回写上下文字段。下表省略 Lua `rm.HOOK_`、C `RM_HOOK_` 前缀，`—` 表示通知。

| ID / 名称 | `args`（按顺序） | 结果 / 前提 |
|---|---|---|
| 1 SPAWN、5 TICK | 是否本地控制 | 首次观察、每次模拟更新；— |
| 2 AREA、3 PART、6 DESTROY | 旧区和新区 / 部位号 / 无 | 换区、部位阶段重置、销毁；— |
| 4 REQUEST | 组、槽、模式 | 未处理的本地普通请求：`1` 阻止，`2,slot` 替换到组 3，`3,slot,group` 替换到显式声明的其他组 |
| 7 PREDICATE、8 EFFECT | 自定义 ID、参数 | 条件返回 0/1；效果同 REQUEST |
| 9 QUERY | 选择号 | 以有符号 32 位解释返回值，仅注册物种的私有查询 |
| 10 BUILDUP | 异常通道、缩放后剂量、部位、威力 | 需 `ailments`；本地正剂量可改为 0..32767 |
| 11 REACTION | 原生组 10 的槽号 | 需 `ailments`；进入反应后通知 |
| 12 DEATH、13 FLINCH、14 SECONDARY | 无 / 部位 / 部位 | 本地死亡许可、硬直、次级反应，返回 0/1 |
| 15 PAINT、16 COMPLETE、17 MAP_JOINT | 无 | 染色通知 / `2,slot` 恢复动作 / 地图位置关节 0..254 |
| 18 BGM | 默认曲目 | 需 `bgm`，可返回同一 STQR 的曲目号，仍须通过资源检查 |
| 19 PACK、20 UNPACK | 动作包的 4 个字 | 发送可写第 4 个字；接收通过版本、身份、动作及序号校验后通知 |
| 21 PUBLISH、22 RECEIVE | 姿态快照 / 附加快照的 4 个字 | 发送可返回两个数据字；接收从 `args` 最后两项读，校验动作入口及独立序号 |
| 23 DAMAGE | 部位、接受量、模式、是否本地 | 进入队列，不是最终扣血；— |
| 24 AUTHORITY | 新控制者、是否本地、旧控制者、此前是否本地 | 首次观察及控制权变化；未知控制者为 255；— |
| 25 HUNTER_HIT | 猎人标志、攻击、积累、反应（位布局见下） | GU 确认命中后返回 `mask,气绝,雷,反应`。掩码位值 1/2/4 分别写三项，前两项 0..32767，反应 0..255 |
| 26 CREDIT | 猎人槽、归属量、来源类别、模式 | GU 登记正仇恨量后通知；猎人槽 0..3，其他来源 255，不是最终伤害 |
| 27 ATTACK_BONUS | 原生攻击倍率 × 1000、愤怒、疲劳 | 每次 GU 重算后加有符号千分增量 −30000..30000，最低倍率为 0；Lua 负数用 `(-250) % 4294967296` 表示减 0.25 |
| 28 BEFORE_AILMENTS | 骑乘队列、骑乘积累、待结算怒值、骑乘阈值 | 结算前返回 `mask,队列,积累,怒值`。掩码位值 1/2/4，数值 0..32767；积累最高为当前阈值。不返回不消耗队列 |
| 29 RESOLVE_REACTION | 种类、部位、次部位、入射角 | 仅 3、14 两类部位反应；`0` 取消或返回 `种类,部位,次部位`。部位 0..7，种类 3 的次部位可为 255；不替换死亡、拘束或骑乘 |
| 30 BEFORE_LOOK | 朝向、猎人槽、随从槽（未知 255） | 原生视线计算前返回 `模式,配置索引,角度偏移`；1 捕获目标，2 从配置追踪，3 两者。索引从 0 开始，偏移 0..65535 按一圈回绕 |
| 31 EMC | 表、状态、字节偏移、下一动作（没有为 `0xffffffff`） | 仅大型、无动作图且有有效解释器位置。`1` 调度、`2` 继续、`3` 请求原生反应中断、`4,state` 恢复到主表白名单状态、`5` 在下一个动作不同且命中本订阅白名单时保留末姿调度，否则正常继续 |
| 32 AI_BEFORE | 组、槽 | 普通请求进入规则前，结果同 REQUEST；有效决定跳过本次规则求值 |
| 33 AI_AFTER | 组、槽、决定（0 原生、1 阻止、2 替换）、替换动作 | 普通请求求值后，结果同 REQUEST，委托保留当前决定 |
| 34 PART_STATE | 部位 0..3、4..7 各打包 4 个阶段字节（低位在前）、破坏掩码、报酬掩码 | 大型；`部位,阶段,置位掩码,报酬槽`。部位 0..7 或 255 不改，阶段 0..255，掩码 16 位只置位，槽 0 不报、1..5 走 GU 去重 |
| 35 COLLISION | 当前 16 位状态掩码 | 大型；`禁止推挤,mask,enabled`。禁止推挤 0/1；只改 `hook_options.collision_mask` 预授权的位，`enabled` 必须是 `mask` 子集 |
| 36 CHECK_ACTION | 动作包 4 个字 | 接收 20 前校验；仅 `1` 放行 |
| 37 SNAPSHOT | 同步版本、动作入口序号、逻辑动作、采样值的 float32 位 | 不等待姿态包，返回两个数据字才发送；接收用 22 |
| 38 CHECK_SNAPSHOT | 附加快照 4 个字 | 接收 22 前校验 21 和 37 的附加包；仅 `1` 放行 |
| 39 AI_SET | 当前组号、组数 | 返回 `0` 停用本实例的 RM 规则和程序，`1` 主组，`2..16` 备选，越界或委托保持原选择 |
| 40 PAINT_APPLY | 无 | 本地活体更新时返回 `1` 调用原生染色，不递归触发 15 |
| 41 AILMENT_METER | 通道、积累、阈值 | 结算前逐通道返回新积累 0..32767。1..5 为毒、眠、麻、晕、疲劳；跳过无正阈值或负积累的通道 |
| 42 CREATE | 初始化模式、标志 | GU 初始化函数返回后的通知；与首次模拟更新的 1 SPAWN 不同 |
| 43 THINK | 前一动作、当前动作种子 | 本地、存活、活动区、可选招的怪物；`2,slot` 或 `3,slot,group` 主动请求白名单动作，不接受阻止。有效选择跳过同帧其他 think，仍走正常请求流程 |
| 44 DRIVE | 是否本地控制、是否进入动作 | 每个物种仅一个订阅者，不能 `all_variants`。当前区模拟更新时在 5 后调用，包括副本和死亡阶段；通过下方操作接口驱动，事件本身不取返回值 |
| 45 CODEC_PACK | 动作种子、当前动作 | `action` 为待发送动作；返回 4 个数据字，委托或出错时保留未加标记的原生动作 |
| 46 CODEC_CHECK、47 CODEC_UNPACK | 动作包的 4 个数据字 | `action` 为收到的动作；46 返回 `1,serial` 才检查序号，通过后在 GU 应用前通知 47 |
| 48 CODEC_PUBLISH | 无 | 当前区本地活体有联机控制者时可返回 4 个数据字发送独立快照；委托则不发送 |
| 49 CODEC_VALIDATE、50 CODEC_RECEIVE | 快照的 4 个数据字 | 49 返回 `1,serial` 且序号有效后通知 50；拒绝不改变动作流 |
| 51 MODEL_READY | 是否本地控制 | — 当前区首次观察到模型就绪或模型重新可用；离区重入、控制权丢失后可再次通知 |
| 52 BEFORE_DAMAGE | 部位、原始量、模式、猎人槽 | 本地正值入队前。0 否决，1..32767 请求替换；模式 2 只允许否决，倍率或累加不安全时保留原值 |
| 53 DAMAGE_RESULT | 部位 + 猎人槽×256、笔数、接受量之和、实际扣血 | — 按一次原生 HP 结算合并；混合部位或不同来源的相应字节为 255 |
| 54 CAPTURE_CHECK | 陷阱检查标志、当前 HP、上限、原生结果 | 需 `ailments`。仅原生已放行、且本地控制时触发；0 拒绝，1..100 追加 HP 百分比上限，不能放宽任务或陷阱限制 |
| 55 HUNT_RESULT | 终态、原生动作槽 | — 进入组 12 为 1，组 11 为 2，其中槽 16..18 为 3；是动作边沿，不是任务奖励或最终结算 |
| 56 RIDE | 新阶段、前阶段、动作、骑乘积累 | — 大型骑乘阶段变化，编码见下文 |
| 57 METER_CHANGE | 槽、变化位、当前值、阈值 | — 低位 1 触发、2 到期；在后续活动区更新时报告 |
| 58 GROUP_CHANGE | 组号、组 HP、主实体终态、共享标志 | — 加入或组状态改变；终态 4 表示主实体已离组，无强制击杀 |
| 59 WAVE_RESULT | 操作、状态、物种、集合号 + 修订号×65536 | — 0 拒绝、1 已受理、2 名单确认、3 超时；与操作 60 对应 |
| 60 BATCH_RESULT | 阶段 0..2、占用位（1 原生、2 已注册）、行号、剩余私有行；或 3、批号（从 1 起）、rc、总批数 | 仅阶段 0 返回 1 否决；其余为通知。见[批次预检](#小型模板和批次预检) |
| 61 EXCHANGE | 标签、3 个自定义字 | 校验并应用后返回 1 才确认；其余结果不确认，允许重试 |
| 62 EXCHANGE_RESULT | 标签、结果 | — 1 收到确认，0 重试耗尽或目标离开；每个目标分别通知 |
| 63 HIT_ACCEPTED | 部位、猎人槽、接受量、模式 | — 仅本地原生接受的每一击。52、63 的未知来源为 255；接受量不等于实扣 HP |

**战斗和多实体**：12..17、28..30、40..41 仅适用于注册的通用大型怪物，不改原版类表。25..30、41 在本地控制端的对应原生阶段执行；31、34、35、39、40 在本地存活实例的活动区域更新时执行。`monsters[].shared_hit` 控制 GU 的共享命中记录，仅限通用大型怪物，有动作图默认开启，其他默认关闭。同一模组可用 `(species,set_id,revision)` 记录各实例的部位、伤害和目标状态，再在对应实例回调时写回；销毁时清理。共享命中不等于共享血量。动作图可用 V2 `FOLLOW`，直接驱动可用操作 58、59。

25 的四个字从低位到高位分别为：① 猎人槽 8 位、空中 1 位、雷异常 2 位、独立判定 1 位、保留 4 位、有符号雷耐性 16 位；② 命中序号和威力各 16 位；③ 气绝和雷各 16 位；④ 猎人反应和攻击反应各 8 位、入射角 16 位。返回的 `mask` 取 1..7，未选择的项填 0。V2 的 `IMPACT` 先处理，再应用本次猎人命中的决定。

**动作与视线**：替换仅限本地活体、当前区域和允许状态，强制请求不改写。组 3 的替换目标必须在 `hook_slots`（新物种）或 `slots`（覆盖）内，均为 0..127 的原生槽，不是逻辑动作号。`hook_options.actions` 可额外声明最多 256 个不重复的 `[组,槽]`，仅允许组 1 的 0..15 和组 7 的 0..254。额外组的输入和替换目标均须在该监听者的白名单内。`COMPLETE` 只接受替换，不接受阻止。模组需核实模板确有这些动作。

- `hook_options.emc_states` 只用于 31，填不重复的 0..254 号主表状态，最多 255 项；不接收地址或任意跳转。
- `hook_options.look` 只用于 30，最多 32 项。例如 `[{"joint":255,"rate":0.015,"positive":[1,2,3,4,5,6],"negative":[0,0,0,0,0,0]}]`。255 从根位置观察，其他值为关节号；`0 < rate <= 64`，两组各为 6 个无符号 16 位 DTP 份额。
- 19..22、36..38 需要非零 `controller.sync`。19、36 要同报 20；21、37、38 要同报 22。详见[可选联机表现](#可选联机表现)。

例如，只在指定任务等级与地图上调整已有物种的攻击倍率。此例与前面的 HUD 例子是两个独立入口；同一模组应合并到一个控制器中：

```lua
assert(rm.register_controller_v1(nil, nil, function(e)
  if e.event == rm.HOOK_ATTACK_BONUS and e.args[2] == 1 then return 100 end
end))
assert(rm.register_content([[{"monster_overrides":[{"id":43,"slots":[],"hooks":[27],
  "hook_options":{"rank":3,"map":31,"priority":10}}]}]]))
```

### 不使用动作图的 AI

`monsters[].ai` 使用已有行为服务，可组合下列三项，但不能与 `controller` 动作图同时声明。示例中的条件 3、参数 5 由事件 7 判定；替换目标 2 须已在模板中实现。

```json
{"monsters":[{"id":183,"resource_template":43,"inherit_row":true,
  "hooks":[7],"hook_slots":[2],
  "ai":{"profile":[{"slot":1,"when":{"predicate":[3,5]},"then":{"replace":2}}]}}]}
```

- `hook_slots` 是组 3 的替换目标白名单，最多 128 个不重复的 0..127 槽号。非空时须声明 `hooks` 或 `ai`；省略时白名单为空。
- `profile` 最多 256 条。`slot` 省略则匹配所有普通组 3 槽，`priority` 默认 0。`when` 可省略或为 `"always"`，亦可传单键对象 `hp_below`、`hp_at_least`（比例 0..1）、`previous_action:[组,槽]`、`sub_kind`（0..15）、`quest_rank_at_least`（0..3）、`distance`（最小和最大距离）、`enraged`、`fatigued`、`ferocious`（布尔）、`part_broken`、`area` 或 `predicate:[id,arg]`。`then` 为 `"block"`、`{"replace":slot}` 或 `{"effect":[id,arg]}`，最后一种需要事件 8。
- 订阅 39 后，可在 `ai.alternatives` 放至多 15 个备选组。例如主组之外加入 `"alternatives":[{"profile":[{"slot":1,"when":{"fatigued":true},"then":"block"}]}]`，回调返回 2 即切到该组。主组和各备选组都需非空 `profile` 或 `program`；备选不能嵌套或携带 `emc_overlay`。启动时统一验证，按实例切换，销毁后重置为 1。切换不卸载主表的 EMC 片段，不热加载新代码，也不注销 Rust SDK 的注册。
- `program` 使用[行为虚拟机](../runtime/gu/bindings/src/monster/program.rs)的 `code`、`consts`（可省略）和 1..256 个 `entries`。入口为 `{kind,trigger:[组,槽],priority?,start_pc,len}`，`kind=0/1/2` 分别为动作请求、前动作、思考（表号和状态号）。先验证指令、常量、跳转和入口边界，再检查替换白名单和回调。不是 ARM 代码。
- `emc_overlay` 最多 256 个不重复的 `{table,index,bytes}`（表 0..20，槽 0..255）。仅允许顺序片段：`[0,3,slot]` 白名单动作、`0x39` 空操作、`0x3c/0x60/0x64` 加一个参数字节，最后以 `0xff` 结束。完整行为文件仍走 `behavior:true` 的既有资源路径。

## 回调内怪物操作 V1

`monster_op_v1` 只在本模组的 `monster_hook` 内同步执行。宿主绑定本次事件的实例，不接受模组传入的地址。1..10、33..40（36 仅槽 0/1）、61 及 41/42 的只读用法可在实例事件内查询。其余操作要求本模组独占 44 `DRIVE`，并在其回调中执行；例外是初始化 50 仅限 42 `CREATE`，外观 41/42 还可在 42 或 51 `MODEL_READY` 写入。注册事件 60 禁止全部操作。`update`、HUD、V2、其他模组或同步重入均不可用。每次回调最多向适配器提交 64 次操作，失败也可能占用次数。不要在 HUD 里再次查询，应在事件中缓存需要的值。

下例仅展示声明结构。按实际模板确认物种、动作槽、攻击行、碰撞资源和动作片段；不使用的字段可删。`monsters[]` 新物种把 `slots` 换成 `hook_slots`，并按前文声明物种资源。先注册通用控制器，再提交 JSON。

```json
{
  "monster_overrides": [{
    "id": 43, "slots": [2, 3], "hooks": [42, 43, 44],
    "hook_options": {
      "manage": true, "attack_rows": 1, "surfaces": ["enemy\\platform"],
      "sequences": [[
        {"clip": 1, "markers": [0, 12], "transition": 20},
        {"clip": 2, "markers": [0]}
      ]]
    }
  }]
}
```

**Lua 5.4 / LuaJIT**：`slot`、`args`、`values` 默认补零，`json` 仅供 30..32、55 传 JSON 字符串，或 42 传原始材质片段名（不加 JSON 引号）。成功返回含 `result`、`data` 两个数组的表，索引从 1 开始；操作被拒绝返回 `nil`。以下函数作为 `rm.register_controller_v1` 第三个参数，示例在动作进入时按抽样尝试恢复识别，另在 THINK 中按目标区域选招：

```lua
local function monster_hook(e)
  if e.event == rm.HOOK_DRIVE and e.args[1] == 1 and e.args[2] == 1 and e.hp > 0 then
    local a = rm.monster_op_v1{op=rm.MOP_ACTION, slot=9}
    if a and a.result[2] % 4 == 0 then
      rm.monster_op_v1{op=rm.MOP_RESTORE_DETECTION, slot=0}
    end
  elseif e.event == rm.HOOK_THINK and e.action == 3*256+2 then
    local t = rm.monster_op_v1{op=rm.MOP_TARGET}
    if t and t.result[1] == e.area then return 2, 3 end
  end
end
```

**Native / WASM**：在回调内使用独立的 `RmMonsterOpV1`（128 字节，4 字节对齐），不是 `RmMonsterHookV1` 的扩展。包含 `mod_native_content.h`，WASM 另含 `rmod_wasm.h`，Native 用 `mod_native_lookup.h`。操作函数成功返回 0，拒绝返回 -1；这与事件回调的 1/0 约定不同。只在成功时读取输出。旧 Native ABI v17 函数表不变；旧宿主可能查不到独立导出，WASM 导入需要新宿主。

```c
RmMonsterOpV1 q = {.size=sizeof q, .version=1, .op=RM_MOP_ACTION, .slot=9};
#ifdef __wasm__
int rc = rm_monster_op_v1(&q, 0, 0);
#else
RmNativeMonsterOpV1 op = (RmNativeMonsterOpV1)rm_native_lookup(api, "rm_native_monster_op_v1");
int rc = op ? op(api, &q, NULL, 0) : -1;
#endif
if (rc == 0) { /* q.result[0] 是种子，q.result[1] 是第 9 号抽样 */ }
```

下表省略 Lua `rm.MOP_`、C `RM_MOP_`。`A` = `args[4]`，`V` = `values[16]`，`R` = `result[4]`，`D` = `data[4]`，按顺序列出有效项。`A/R` 是无符号 32 位整数，`V/D` 是 float32，输入须有限且绝对值不超过 1,000,000。`slot` 和资源索引从 0 开始。需要实例或资源却不可用时拒绝，BGM 事件只能查物种、记录和资源行。下文称 `A0` 为第一个字（C `args[0]`，Lua `args[1]`），其余类推。负数以 32 位补码传递。

| ID / 名称 | 输入 | 结果或条件 |
|---|---|---|
| 1 ACTION | `slot` 抽样索引 | R：动作种子、可复现抽样、前动作、俯仰角；不推进场景随机数 |
| 2 TARGET | — | R：目标区域、主目标随从是否在空中、已识别猎人掩码、主目标猎人槽；未知的区域或槽为 255 |
| 3 SIGHT | — | R：视野半角；D：基础距离、上限、下限 |
| 4 RECOGNITION | — | D：猎人识别帧数 |
| 5 PITFALL | — | R：此前使用次数；D：落穴基础帧数，未套用连续使用衰减 |
| 6 HIT | 仅事件 25 | R：猎人动作组、动作槽、朝向；D：剩余回避无敌帧、猎人位置 x/y/z |
| 7 EMC | 需有效解释器位置 | R：模式、目标方向是否为正、下一动作（无为 `0xffffffff`） |
| 8 SPECIES | `slot` 物种号 | R：原生、已注册、可用作新物种，分别为 0/1 |
| 9 RECORD | `slot` 已注册物种号 | R：最大、最小、讨伐数、捕获数 |
| 10 RAGE | — | R：原生标志判断、怒状态判断；D：剩余怒时间、剩余异常时间 |
| 11 RESTART_AILMENT | — | 按有效眠、麻、晕调参重启计时，D：帧数；无有效异常或资源拒绝 |
| 12 SET_RAGE | A：0 关、1 开 | `slot=0` 写原生标志；`slot=1` 走原生状态机，开启时 V：持续帧数 |
| 13 EXTEND_RAGE | V：所需剩余帧数 | 延长活动怒计时，不缩短；D：实际剩余帧数 |
| 14 RESTORE_DETECTION | `slot` 同区猎人 0..3 | 按原生战斗和识别状态恢复，未识别则拒绝 |
| 15 OPEN_CHANNEL | A：攻击行、时钟模式、附加标志（仅模式 0/1，掩码 `0x1407`） | 0 普通，1 场景时间（V：已过 0..7200 帧），2 持续，3 继承当前活动通道的命中序号；R：命中序号 |
| 16 EXTEND_CHANNEL | V：所需剩余帧数 | 延长活动判定，不重置延迟或序号 |
| 17 CLOSE_CHANNEL | — | 关闭活动通道 |
| 18 CHANNEL_HIT | A：威力 0..65535、反应 0..255 | 改本通道的命中参数，不改共享资源 |
| 19 FOLLOW_JOINT | `slot` 名单槽，A：父物种、集合号、修订号、关节 0..254 | 按同区存活实例挂接，每帧刷新；拒绝自身、环或多层挂接 |
| 20 RELEASE_PARENT | — | 只释放本实例记录的挂接 |
| 21 COLLISION_ADD | A：`surfaces` 下标、地面 0 / 墙 1 | 占用空槽；资源尚未加载时拒绝 |
| 22 COLLISION_ENABLE | A：0 关、1 开 | 启停动态碰撞 |
| 23 COLLISION_MATRIX | V：列主序 4×4 矩阵 | 仅当活动碰撞接受变换时成功 |
| 24 COLLISION_REMOVE | — | 移除指定碰撞 |
| 25 MOTION_POSE | A：朝向 0..65535、附加轨迹 clip | `slot=0` 按 V 的 x/y/z 定位并转向；1 仅无地形通用大型，连同上一采样一起重置；2 按 V 的局部速度和加速度各三项推进一步（每项绝对值 ≤1024）；3 叠加已加载轨迹 |
| 26 MOTION_SEQUENCE | `slot` 序列号，A：首段起始帧，V：混合值 0..60 | R：完成标志、本次跨过的标记掩码、当前 clip；D：当前采样 |
| 27 RESTART_SEQUENCE | — | 重置当前动作的序列游标 |
| 28 FINISH_SLAIN | 仅死亡组 11、HP 为 0 | 尝试原生死亡收尾；R：本次或此前创建的尸体剥取点是否仍有效 |
| 29 CARVE_VOLUME | V：x/y/z、圆柱总高度（大于 0，至多 4096） | 只操作 28 追踪的有效剥取点，槽被重用后拒绝，不修改掉落表 |
| 30 PROFILE | JSON：`ai.profile` 数组 | 管理本物种的行为规则 |
| 31 PROGRAM | JSON：`ai.program` 对象 | 管理本物种的行为程序 |
| 32 OVERLAY | JSON：`ai.emc_overlay` 数组 | 管理本物种的受限 EMC 片段 |
| 33 CONTEXT | `slot` 页号 0..8 | 实例、任务和状态，见下表 |
| 34 MOTION | `slot` 0 或 1 | R：打包片段号、结束、模型就绪、动作进入。D：0 当前帧、下一帧、末帧、倍率；1 重启帧、混合、场景步长、活动累计帧 |
| 35 JOINT | `slot` 关节 0..254；A：列、直接解析标志 | D：列 0 取世界平移，1..4 取列主序矩阵对应列；标志 0 走映射、1 直接取，未映射则拒绝 |
| 36 FOCUS | `slot` 0 目标坐标、1 相对位移；写入 2 跟踪猎人、3 跟踪随从、4 清空、5 调仇恨；A：成员槽、变化量 ±32767 | 大型。R：主猎人、主随从（无为 255）；读另有目标方向（无为 65536）、识别掩码，D：xyz、距离或相对角度。写入要求本地可选招 |
| 37 MEMBER | `slot` 成员 0..3；A0：页 | 大型，同区。0 R：地面区、第二地面区、腾空、代际有效；1 随从位置；2 R：动作组、槽、代际、是否本机；3 R：武器、装备、风格、强化。0/1/2 D：xyz、场景步长（随从为 0） |
| 38 ROSTER | `slot` 怪物名册槽；A：页、部位 | D：xyz、朝向。R：0 物种、集合号、修订号、区域；1 HP、上限、动作、本地控制；2 破坏状态、阶段、剩余硬直值、控制者 |
| 39 TRACE | A：碰撞层、掩码；V：起点 xyz、终点 xyz、半径 0..2048 | 当前区[地形查询](#实时查询当前区域的地形)。R：标志、类型、对象编号。D：槽 0 中心 xyz、比例；1 接触点或 2 法线 xyz、路程 |
| 40 GROUND | V：xyz | R：角色地面区、第二地面区、是否有第二表面；D：取样地高、第二表面高度、角色当前地高 |
| 41 DRAW | A0=0 读、1 写（A1=0/1），`slot` 组 0..511；A0=2 时 `slot` 字 0..15，A1 掩码、A2 新位 | R0：写后位或整字。掩码 0 为查询，禁止写掩码外的位。要求模型就绪 |
| 42 MATERIAL | `slot` 材质组 0..255；A0=0 查询、1 播放；`json` 传 1..127 字节无 NUL 的片段名 | R：最后匹配索引、匹配材质是否都已选中。无匹配拒绝，重复选择不重播 |
| 43 TRANSITION | `slot` 0 检查、1 请求、2 从白名单源动作中断；A：目标组、目标槽、模式（0 普通、1 Interrupt） | R：目标与当前状态许可、前动作、进入结果（0 未观察到、1 目标、2 被改向）、当前动作。模式 1 要求普通源动作；槽 2 还要求模式 1 和源在白名单 |
| 44 PLAY | `slot` 0 播放、1 从指定帧重播当前片段、2 双片段；A：片段、起始帧、第二片段；V：混合 0..60、双片段权重 0..1 | 检查已绑定的动作库和帧范围。R0：打包片段，D0：采样。槽 1 不做混合 |
| 45 SPEED | `slot` 0 设倍率（V0=0.01..8）、1 暂停 | D0：倍率；恢复要显式设置正倍率 |
| 46 WORLD_CREATE | `slot` 0..31；A：攻击行、类型、yaw + pitch×65536、标志；V：xyz、缩放、延迟、已过帧数 | R0：代际句柄。0 世界攻击缩放 0.001..32、标志掩码 `0x1407`；1 关节攻击要求角度和标志为零。帧数 0..7200 |
| 47 WORLD_UPDATE | 相同 `slot`；A：句柄、方式；V：xyz 或半径 | 0 移动、1 扫掠维持、2 球半径 0.01..4096；句柄过期、类型不适用时拒绝 |
| 48 WORLD_STATE | 相同 `slot` | R：句柄、接触字节（未知 255）、活动标志；空槽全零 |
| 49 WORLD_CANCEL | 相同 `slot`；A0：句柄 | 只取消本实例保存且仍活动的句柄 |
| 50 INITIALIZE | 仅本地离线 `CREATE`；`slot` 0 设置当前及最大 HP、1 设置朝向，A0：值 | 仅满血时可设 1..1000000，R0 为新 HP；朝向 0..65535 |
| 51 HOOK_GATE | `slot` 已声明事件号；A0=0 静音、1 恢复 | 作用于本模组的整项物种订阅，不能新增权限，不能关闭 6、19..22、36..38、44..50、60..62 |
| 52 CONTROL | `slot` 1 直接驱动、0 交还动作图 | R0：当前模式；需 `handoff:true`，只限本地离线、存活可选招 |
| 53 METER | `slot` 0..15；A0=0 查、1 建立或重置（A1 阈值）、2 累加（A1 有符号）、3 删除；V：每帧衰减、持续帧数 | R：积累、阈值、活动、变化位；D：衰减、剩余、时长。阈值 1..1000000，衰减 0..4096，时长 1..7200；触发时清零，持续期间不再累加 |
| 54 RIDING | `slot` 0 查询、1 排队积累、2 设置曲线、3 允许上背、4 恢复积累；A：数值或初值、步长、上限 | 大型。R 同 33 页 7，D0 当前骑乘抵抗阈值。值 0..32767，曲线要求原阈值有效且初值 1..上限。仅在原生上背窗口允许 3 |
| 55 NODE | `slot` 0..7；A：类型、次数、剥取加成开关；V：xyz、半径、高度；`json`：掉落表 | 离线。1 剥取、16 捕虫、18 采矿。次数 1..99，半径和高度 1..4096。R0：含适用加成的次数 |
| 56 NODE_STATE | 同槽；A0=0 查、1 移动（V：xyz）、2 启停（A1=0/1） | R：活动且未耗尽、剩余次数、启用标志。代际失效后只读返回全零 |
| 57 NODE_CLOSE | 同槽 | 注销并腾出槽；不会移除已复用该位置的其他节点 |
| 58 GROUP | `slot` 组号 0..15；A0=0 创建、1 加入、2 离开 | 创建 A1 为共享标志；加入 A1..3 为主实体名册槽、物种 + 集合号×65536、修订号 |
| 59 GROUP_STATE | `slot` 0 或 1 | R：0 组号、组 HP、上限、主实体终态；1 部位 0..3、4..7 的阶段（每字低到高各四字节）、共享标志、是否主实体 |
| 60 WAVE | `slot` 0 请求增援、2 指定落点增援（V：xyz）；A：物种、集合类型、上限。槽 1 撤退，A：名册槽、物种、集合号、修订号 | R 同事件 59。操作成功不代表怪物已出现；检查状态和后续回执 |
| 61 RESOURCE | `slot` 物种号 | R：原生、已注册、资源行（未知 `0xffffffff`）、剩余私有行。查询不占位 |
| 62 EXCHANGE | `slot` 频道 0..7；A：目标猎人槽或 255、3 个自定义字 | R：序号低 16 位、目标掩码、本机槽、控制者槽；成功仅表示排队 |
| 63 CARRY | `slot` 猎人 0..3；A0=0 查、1 开始或许可、2 本机放下、3 清理；V：拾取点 xyz、半径 1..512 | R：状态（0 无、1 搬运、2 放下中、3 已放下）、本机、被此实例占用、猎人代际 |

**权限与容量**：

- 11..14、30..32 需要本地控制且存活。开启或延长计时要求 `0 < 帧数 ≤ 7200`。副本也会运行 `DRIVE`，可按同步结果驱动本地表现与判定，不要在副本上重复决定动作。
- `hook_options.attack_rows`、`surfaces`、`sequences` 和 `manage` 均要求 44。动作图不能同时声明 `manage` 或事件 31、43。默认也不能再声明 `hook_options.attack_rows` 和 `sequences`；仅在 `handoff:true` 时允许预留给直接驱动。动作图持有实例时，15..20、25..32、36 的写入、43..49 均不可用。
- 15..18 的 `slot` 是通道 0/1。开通时检查 `row < hook_options.attack_rows` 以及实际加载的 HDE、HTS；从 1000 起对应副表，与通道选择无关。除关闭外要求活体且不在组 10..12、14。21..24 的 `slot` 是实例自己的碰撞槽 0..15，`surfaces` 至多预加载 16 个 `rCollision` 键。换区、离开活动区或销毁时清理碰撞、挂接和剥取点引用。
- `sequences` 最多 32 条，每条 1..16 段，`clip` 为 0..4095，`transition` 省略则播到片段结束。每段标记严格递增且不晚于转场；每条合计至多 32 个，按段和段内次序分配位 0..31，即使重复片段也各占一位。实际执行前检查已加载动作和帧界限。26、27 仅限白名单动作或死亡组。
- `manage:true` 以物种为单位，不能与事件 39、`rank` 或 `map` 合用。30..32 的 `slot` 为 0 新增、1 新增或替换、2 注销。前两者传至多 8192 字节 UTF-8 JSON，注销不传 JSON。沿用[启动 AI 校验](#不使用动作图的-ai)，不能覆盖或移除其他模组或旧 SDK 的注册。每物种的三类计划合计最多 32 个不可变版本，含纳入管理的启动项；相同操作及相同字节的动态 JSON 复用版本。注销不释放仍可能被 GU 引用的版本。不要逐帧生成不同的 JSON。

### 实例上下文与控制权

操作 33 的 `slot` 选择下表的一页；4..8 只适用于大型。打包动作均为 `组×256+槽`，朝向为 GU 的 16 位角。槽、区域或等级未知时通常为 255。

| 页 | R | D |
|---|---|---|
| 0 | HP、上限、朝向、俯仰 | 模拟位置 xyz、场景步长 |
| 1 | 当前动作、前动作、种子、是否进入动作 | 显示位置 xyz、地高 |
| 2 | 本地控制、活动区、模型就绪、名册槽 | 缩放 xyz、活动累计帧 |
| 3 | 任务号、地图、等级、名册数量（仅任务） | — |
| 4 | 飞行、移动模式、已破坏掩码、联机控制者 | 异常、陷阱、怒剩余帧、攻击倍率 |
| 5 | 战斗、疲劳、狂龙、麻痹标志 | 闪光剩余帧、HP 比例 |
| 6 | A0 部位 0..7 的破坏状态、阶段、破坏奖励掩码、断尾标志 | — |
| 7 | 本帧骑乘队列、骑乘积累、待结算怒积累、空中命中阈值 | — |
| 8 | EMC 表、EMC 状态、受击方向、骑乘活动 | — |

- 在当前区，每次模拟更新先通知 `TICK`，再推进活动时间和状态边沿，最后进入 `DRIVE`。换区、离开活动区或销毁时清理计时、节点、挂接、组关系、在途请求及本实例的世界攻击；丢失控制权时也会清理本地驱动状态。死亡动作仍可管理采集点。`METER` 只维护数值和时长，不代替模组执行异常效果。
- 操作 43..47 仅允许本地存活且可选招的实例，禁止强抢反应、骑乘、死亡等状态。43 的目标必须在白名单，成功发起后跳过同帧其他主动选招。44、45 还要求当前动作在白名单。46 与 15 使用同一套攻击行校验。小型在旧写操作 11..32 中只支持 15..18、26..27、30..31。
- 直接驱动与动作图切换只用于本模组新注册的通用大型，需 `controller`、事件 44 和 `hook_options.handoff:true`，不允许 `rank`、`map` 或非零 `sync`。切换会关闭原攻击并重置游标，交还后图重新建立，不恢复旧播放进度。
- 骑乘事件 56：阶段 0 为非骑乘；1 为组 10 槽 161..165、187 或其他原生活跃状态；2 为动作 1:16；3 为组 10 槽 189、190、193、194、218；4 为组 10 槽 171。不要用这些动作槽冒充原生反应类型。
- `NODE` 的掉落表是 1..32 行 `[权重,数量,道具号]`，正权重合计 100，数量 1..99；自定义道具须已注册。每个模组最多保留 32 张不同的表，重复使用不消耗名额。槽耗尽后先关闭再重建。

### 多实体和增援

操作 53..60 仅限本地 `DRIVE`。离线 `GROUP` 只连接同一模组、同区、未绑定动作图的存活大型实例。不要仅凭名册下标跨帧绑定，须同时核实集合号和修订号。标志 1 分享实际 HP 损失，加入时当前 HP 和上限都须相等；标志 2 按部位取最大的逻辑破坏阶段。两位可组合。共享血池不低于 1，也不降低原生任务保底；主实体仍由原生伤害完成死亡。不会伪造破坏掉落、击杀或捕获，主实体退出后成员收到终态并解除关联。

离线单人 `WAVE` 需要活体大型发起者和当前区未使用的召唤预留行，集合类型 0..255。只接受原生或继承原生资源行的物种；大型上限 1，小型 1..3。指定坐标时落地高差最多 128。撤退只针对本实例召唤的可撤小型。每个发起者一次只能有一个未决请求；受理后按实际名册确认，最多等 300 次活动更新。V2 原有增援仍限小型。

### 联机消息和搬运

新通用大型同时声明 `hooks:[44,61,62]` 和 `hook_options:{"protocol":721}`（62 可省，协议号由模组自行分配，非零 u32），不能用 `rank` 或 `map`。两端均须支持同一协议。`MRX1` 独立于原有动作包和 `MRS1` 快照，限活体、同区、同一物种/集合号/修订号、有效来源和控制者。非控制端只能发给控制者，控制者可定向或用 255 广播。

- 每实例每次更新只接受一次 62 提交。同一目标、频道等待确认时不能覆盖。广播保留该频道最新状态，供同区成员重入时补发；该频道不再接受单发。控制权或本实例所在区域变更会清空连接和缓存，新控制者应重新发布。
- 事件标签低 8 位是频道，次 8 位是对方槽，高 16 位是序号低位。传输按 32 位序号去重。接收者须校验三个数据字再返回 1；同序号同内容只重复确认，拒绝过期或改写的重复包。间隔 15 次更新，含首次最多发送 4 次。连接被整体清理时不保证回执。用广播传可覆盖的状态，不能把它当作全战斗自动同步。
- 操作 63 不从网络消息直接修改玩家。本机拾取需同区存活、在拾取半径内、收刀、非腾空、空手且处于允许动作。对远端只开放 30 次更新的匹配窗口，等待其正常动作；不能代替对方拾取或放下，不授予道具。模组自行通过 61/62 协商物件、占用者及显示。不要把接收到的坐标、索引或数值直接用于本地操作。

## 可选的 V2 时间轴、关节与听者

Lua, WASM and Native V2 controllers can opt in to a value-only snapshot of the
current tick. The existing frame, control reply and 500-byte WASM exchange
stay unchanged. The layouts and flag definitions are in
[mod_native_monster.h](../runtime/mod_native_monster.h).

以下字段放在 `controller` 中。只需要时间轴、听者和命中信息时，JSON 用 `"observations": {}`。Lua 的 `mhgu.native_rows` 会把空表编码为数组，此时请写 `observations = {joints = {}}`。没有启用、暂停、销毁或不在本模组的回调期间均无法读取。读取到的是本次回调的副本，修改副本不会改变宿主的时机和定位计算。

```json
{
  "callback": true,
  "observations": { "joints": [2, 18, 18], "offsets": [[0, 0, 0], [0, 0, 0], [0, 0, 100]] }
}
```

### Lua 5.4 / LuaJIT 快照

可选的 `offsets` 为空或省略时取关节原点。非空时每个 `joints` 条目对应一组三个局部坐标，各分量范围为 -4096 至 4096。允许重复关节。上例第二点是关节 18 的原点，第三点沿同一关节局部 Z 轴偏移 100。检查两个有效位后，用两点差求方向。快照采用本帧动画矩阵，不含绘制阶段的 `ACTION_BONE` 修饰。使用偏移的内容需要支持该注册字段的宿主。

构造注册数据前检查 `rm.monster_observation_v1` 是否存在。兼容旧宿主时省略整个 `observations`，并在回调中跳过这些函数。数组从 1 开始。缺失的关节在 `obs.joint` 内为 `nil`，遍历请使用 `obs.joint_count`。只有查询快照时才构造额外的 Lua 表。

```lua
-- In think(v, out), using the joint list above.
local obs = rm.monster_observation_v1 and rm.monster_observation_v1()
if obs then
    local point = obs.joint[2] -- joint 18
    local s = point and rm.monster_spatial_v1(point, 120)
    local due = rm.monster_cue_v1(30, 0)
    if s and due == rm.CUE_CROSSED then
        -- Use s.distance, s.pan and s.azimuth for a cue on this move.
    end
end
```

### WASM 快照

包含 `mod_native_monster.h` 和 [rmod_wasm.h](../sdk/runtime-mod/wasm/rmod_wasm.h)。新增导入只在使用时才需要。引用这些导入的模块需要支持它们的宿主，旧模块仍可沿用原交换区。结构和坐标缓冲区使用 4 字节对齐的模块内存。每次调用都重新解析地址，支持 `memory.grow`。

```c
// In rmod_monster_think_v2, independent of the existing exchange.
RmMonsterObservationV1 obs = {.size = sizeof obs, .version = 1};
if (rm_monster_observation_v1(&obs) == 0) {
    const float *point = rm_monster_extra_joint(&obs, 1); // joint 18
    RmMonsterSpatialV1 s;
    if (point && rm_monster_spatial_v1(point, 120.f, &s) == 0 &&
        rm_monster_cue_v1(30.f, 0.f) == RM_CUE_CROSSED) {
        // Use s.distance, s.pan and s.azimuth.
    }
}
```

Lua 和 WASM 的时机、定位函数在回调内直接使用宿主原始帧，不需要先读整份快照。没有可用快照时，时机函数返回 `CUE_NONE`，Lua 读取和定位返回 `nil`，WASM 读取和定位返回 -1 且不改写输出。Lua 的容差和耳高均可省略，默认值为 0。

### Native 快照

先在活动宿主中解析独立导出 `rm_native_monster_observation_v1`，缺少时省略整个 `observations`。在 V2 回调期间用初始化时的原始 `api` 和本次收到的 `view` 查询。下例的 `observe` 为已解析的 `RmNativeMonsterObservationV1` 函数指针。成功时返回 0 并复制数据，失败时返回 -1，输出保持原样。不要缓存回调参数。

```c
RmMonsterObservationV1 obs = {.size = sizeof obs, .version = 1};
if (observe && observe(api, view, &obs) == 0) {
    const float *point = rm_monster_extra_joint(&obs, 1); // joint 18
    RmMonsterSpatialV1 spatial;
    if (point && rm_monster_spatial_v1(&obs, point, 120.f, &spatial) == 0) {
        // Use spatial.distance, spatial.pan and spatial.azimuth for this emitter.
    }
    int due = rm_monster_cue_v1(&view->base, &obs, 30.f, 0.f);
    // Dispatch a move-specific cue once when due == RM_CUE_CROSSED.
}
```

### 三端共用规则

- 额外关节按声明顺序返回，最多 48 项，编号 0 至 254。按索引检查两段 `joint_mask` 或调用 `rm_monster_extra_joint`。C 辅助函数对无效关节返回空指针。原有 16 项 `watch_joints` 和控制输出的索引不变。
- `RM_OBS_PREVIOUS` 标记同实例、同区域的上次回调。切换区域时清空连续性。`REPLACED` 表示上次没有收到 END 就换了动作。`POSE_ENTRY` 标记回调选定反应姿势后的首帧，即使 GU 动作号相同也要重置该动作的一次性音效记录。
- `first` 和 `last` 包含首尾样本，`end_exclusive` 受动作图的 `end` 限制。`MOTION_END` 表示动画终止，`LIMIT` 表示到达声明的截止位置，两者可以同时成立。异常状态的 `LOOP`、`RELEASE` 分别表示回到保持段和跳到恢复段，`before_seek` 保留跳转前样本，`REWIND` 表示其他倒退。
- `rm_monster_cue_v1` 通常检查上次样本之后到当前样本的区间。入场时包含首样本，跳转和倒退时只匹配落点。一次性声音可以指定大于 0 且不超过 8 个样本的容差，动画自然提前结束时返回 `RM_CUE_TAIL`。声明的截断、受伤中断、重复 END 和跨区不补尾。持续声起点使用 0 容差。调用方仍按实例、动作及事件去重和停声，不能用补尾驱动攻击或状态转换。
- `LISTENER` 取同区本地猎人，与 AI 目标无关。`CAMERA` 提供镜头位置和朝向。空间辅助函数用猎人加耳高计算距离，用镜头计算左右声像和角度。只有镜头时用镜头作听点，只有猎人时居中，两者都没有时返回失败。`obs.flags` 中的 `RM_OBS_LOCAL_HIT` 检查本地猎人，`view.signals` 中的 `RM_HUNTER_HIT` 检查主目标猎人。两者均不能单独证明扣血。

## 倒地期间的引导

`RM_CONTROL_GRIP` 在本地单人任务中要求本体攻击窗口内已确认猎人受击和扣血。使用 `drop_watch` 选择每帧引导的挂点。默认仅处理 64/4、5、119、120。同时设置 `RM_CONTROL_GRIP_TUMBLE` 可处理由本次命中引起的 64/25、64/26 接 64/33，以及反方向的 64/36 接 64/34。下摔途中可由 64/34 转入 64/33。单独的 64/33 或 64/34 不能发起引导。状态结束、目标离区、怪物受击中断或引导超时后停止。动作和恢复时间仍由 GU 决定。该标志不能独立发起抓取。

猎人气绝时，GU 在 `RM_HUNTER_RESTRAINED` 的基础上同时返回 `RM_HUNTER_STUNNED`。仅希望追击气绝目标的控制器应单独检查后者。 / `RM_HUNTER_STUNNED` identifies GU stun within the broader `RM_HUNTER_RESTRAINED` signal. Other restraints alone do not set it.

### 连续引导和拘束追加伤害

控制器可以设置 `grip_frames`（1..600 个模拟帧），同时指定回调和至少一个 `watch_joints` 挂点。回调必须从本体命中确认时起连续请求 `RM_CONTROL_GRIP`，并在需要短倒地时同时设置 `RM_CONTROL_GRIP_TUMBLE`。`RM_HUNTER_GUIDED` 表示上个模拟帧发生了有效引导，不能用作新的命中凭据。未设置 `grip_frames` 的旧控制器仍使用原有 260 帧上限。

下列片段放在后续动作的 move 对象中。命中起手使用单独的普通 `hits` 动作。

```json
{
  "id": 7, "clip": 12, "next": 0,
  "grip_hits": [[24, 3], [49, 4]],
  "grip_slam": {"at": 80, "distance": 320, "frames": 10, "loss": 12}
}
```

- `grip_hits` 最多 16 个严格升序的 `[采样帧, 固定体力损失]`，单次 1..255。跨过采样点只结算一次。可选的 `grip_slam` 从 `at` 开始，在 1..30 个模拟帧内向怪物前方 1..1200 单位处的地面引导，只有到达落点才结算 `loss` 并立即结束引导。最后一个追加伤害点必须早于下摔。
- 事件需在动作起点及终点之间，须留足飞行时间。同一动作不能带普通 `hits`、`sustain` 或终结姿态。每次有效抓取仅允许一个后续伤害动作。伤害走 GU 的环境扣血函数，无新击飞，不重复计算攻击倍率、防御或属性。回调可在下一帧读取实际 `hunter_hp`。
- 仅支持已确认本人命中并扣血的本地单人任务。中断引导、动作回退、角色恢复、力尽、离区或地形检查失败时，未发生的事件失效。不强制玩家动作，不修改受击无敌，不向其他玩家写入。较早宿主拒绝不认识的字段。

### 猎人姿势轨道

在已有连续引导的控制器上开启 `actions` 和 `grip_pose`，将上下半身的旋转放入同一条 `grip_tracks` 轨道。下例是 `controller` 的附加字段，省略了动作图。轨道 ID 由模组分配，与怪物的 `moves`、LMT 槽位和猎人动作号相互独立。

```json
{
  "callback": true, "actions": true, "watch_joints": [4],
  "grip_frames": 180, "grip_pose": true,
  "grip_tracks": [{
    "id": 42, "frames": 2, "loop_from": 0,
    "offsets": [[0, 50, 0], [0, 52, 4]],
    "joints": [
      {"joint": 0, "rotations": [[0, 0, 0, 1]]},
      {"joint": 7, "rotations": [[0, 0, 0, 1], [0.6, 0, 0, 0.8]]}
    ]
  }]
}
```

- 每个控制器最多 64 条轨道，`id` 在 0..65535 内唯一，`frames` 为 1..600。每条轨道有 1..20 个不重复的逻辑关节（0..19）。每组 `rotations` 提供一个常量或恰好 `frames` 个 XYZW 单位四元数。遗漏的关节继续使用 GU 姿势。整个登记批次仍限 1 MiB。
- 只有含关节 0 的轨道需要且允许提供非空 `offsets`，数量同上。以猎人原点为基准，Y 取 ±240 以内，XZ 水平半径不超过 240。世界朝向 `yaw` 同时旋转根部姿势与偏移。其他关节始终使用局部旋转。用 [Python 辅助函数](../sdk/runtime-mod/rmod_grip.py) 的 `build_track` 可合并互不重叠的关节层，按需将载体的旋转和位移烘焙到根部。已由角色运动承担的位移应省略。
- 回调每帧提供从 0 开始的 `sample`，可用小数。旋转沿最短弧做归一化线性插值，偏移做线性插值。无循环时末帧保持到 `sample >= frames`，之后不再覆盖。设 `loop_from` 时，末帧插值到指定帧并循环区间 `[loop_from, frames)`。循环不延长引导时间。
- 每帧只能请求一条轨道，与 `RM_ACTION_GRIP_JOINT` 互斥。入队成功仅代表命令格式有效。适配器只在该怪物已经引导本地单人猎人或仍处于相应落地反应时采用姿势。省略请求、未知 ID、采样结束或引导失效都会撤销覆盖。指令不会发起抓取、触发伤害或移动碰撞体。旧版宿主会拒绝带新字段的登记。

Lua 回调中，`age` 由模组维护，可按 `v.base.delta` 推进。原有的引导请求仍须单独提交。

```lua
rm.monster_action_v1{
    kind=rm.ACTION_GRIP_TRACK, slot=0, track=42,
    sample=age, yaw=v.base.yaw, weight=0.75
}
```

Native 和 WASM 共用 `RmMonsterActionV1`。将下列命令交给对应的 `rm_native_monster_action_v1` 或 `rm_monster_action_v1`。

```c
RmMonsterActionV1 cmd = {
    .size = sizeof cmd, .version = 1, .kind = RM_ACTION_GRIP_TRACK, .slot = 0,
    .data.grip_track = {.track = 42, .sample = age, .yaw = view->base.yaw, .weight = .75f}
};
```

`RM_ACTION_GRIP_TRACK` (31) samples a controller-local hunter pose for one tick of a confirmed solo hold or its matching landing. Supply a fractional frame and world yaw in degrees. The adapter transforms the root only, leaves absent joints alone and restores the original hierarchy inputs after evaluation. Select a track or individual grip joints each tick. Neither form owns the hunter action, recovery clock or collision root.

### 猎人原地反应轨道

离线单人任务可以让同区猎人在地面待机、收刀行走或奔跑时短暂播放原地反应。适合冰冻、受寒等有挣脱输入的状态。轨道采用上节的关节、插值和循环格式。将以下内容合并进控制器，仍需提供常规动作图。

```json
{
  "callback": true, "actions": true, "reaction_frames": 240,
  "reaction_tracks": [{
    "id": 7, "frames": 2, "loop_from": 0,
    "joints": [{"joint": 7, "rotations": [[0,0,0,1],[0.6,0,0,0.8]]}]
  }]
}
```

- `reaction_frames` 为连续播放的上限，取 1 到 1200 个场景帧，必须与非空 `reaction_tracks` 同时提供。同一控制器不能同时登记 `grip_frames`、`grip_pose=true` 或非空 `grip_tracks`。旧版宿主会拒绝新字段。
- 在 `RM_HUNTER_SOLO` 和 `RM_HUNTER_REACTION_READY` 均为真时，按模组的触发条件提交一次原地姿势。用 `RM_HUNTER_REACTION_ACTIVE` 确认上一拍获准。首拍从 0 计时，其后按场景 `delta` 推进，暂停不推进。切换轨道不重置连续时长。到期、漏交、采样失败、换区、猎人倒地、骑乘、联机或控制器撤销时释放。原生击飞与起身期间应等待。
- 每次获准后只过滤下一次适用的本地战斗输入。相机、菜单和原始手柄状态保留。按下任一面键、初次推杆或方向变化至少 67.5 度可产生 `RM_HUNTER_STRUGGLE`，持续按住同一方向不会重复计数。模组负责决定挣脱条件、状态退出与过渡权重。通过 `RM_HUNTER_COLD_IMMUNE` 和 `RM_HUNTER_HOT_DRINK` 分别读取 GU 的耐寒保护与热饮。
- 对这类控制器，独立攻击的 `RM_EVENT_PROJECTILE_HIT` 通过 `source_row` 返回创建时的 HDE 行。即使多个攻击共用命中序号或后续改变判定形状，行号仍按每个实体保存。字段与 `hitzone` 共用空间。其他控制器仍收到原值 255。判定是否扣血时也要查看目标及 HP 变化。

```c
RmMonsterActionV1 cmd = {
    .size = sizeof cmd, .version = 1, .kind = RM_ACTION_REACTION_TRACK,
    .data.grip_track = {.track = 7, .sample = age, .yaw = 0, .weight = 1}
};
```

```lua
rm.monster_action_v1{kind=rm.ACTION_REACTION_TRACK, slot=0, track=7, sample=age, yaw=0, weight=1}
```

`RM_ACTION_REACTION_TRACK` (32) is opt-in, offline and local to one quest hunter. Yaw is relative to the hunter. The pose affects only hierarchy evaluation. GU retains ownership of the action, position, collision and damage. Renew each tick, check acceptance on the following tick and stop on interruption. The host ABI and packet sizes are unchanged.

## 怪物战斗回执

### Combat reports and per-frame controls

这些选项均默认关闭。逐帧命令需要 `"callback":true,"actions":true`。Lua 和 Native 可在注册前检查本节的战斗回执入口，旧宿主上省略新字段和命令。直接导入新函数的 WASM 模块需要对应的宿主。`RmHostApi`、`RM_NATIVE_ABI`、`RmMonsterViewV2` 和 `RmMonsterActionV1` 的布局与版本保持兼容。

All options below are opt-in. Per-frame commands require `callback` and `actions`. Lua and Native mods can probe for the combat query before registration and omit the new fields and commands on older hosts. WASM modules importing the query need a matching host. The host table and public V2 view and V1 command sizes are unchanged.

| 绑定 / Binding | 当前实例的只读回执 / Read the current instance |
| --- | --- |
| Lua | `rm.monster_combat_v1()` returns a table or `nil`. `accepted[1]` addresses part 0. |
| WASM | `rm_monster_combat_v1(&report)` |
| Native | `rm_native_monster_combat_v1(api, view, &report)` via `RmNativeMonsterCombatV1` |

启用 `"combat":true` 后，在当前活体 V2 回调内读取。C 端以 `RmMonsterCombatV1 report = {.size = sizeof report, .version = 1};` 初始化，返回 0 表示成功，-1 表示不可用。`accepted[8]` 统计上次回调以来各部位已受理的正伤害，`hits` 为次数，`last_part` 无记录时为 255。这些合计值复用世界事件的伤害入口，不受世界事件队列 16 条上限的影响。伤害入队和实际扣血的时间可能不同。`RM_COMBAT_REACTION` 表示有非零反应，`reaction`、`part`、`secondary`、`bearing` 对应该次请求，角度为相对朝向的度数。`RM_COMBAT_GUARDED` 表示该反应受到抑制。

With `combat: true`, initialize the C result as above and query it inside the live V2 callback. Zero means success, -1 means unavailable. Repeated reads agree. `accepted` holds saturating per-part totals of positive queued damage since the previous callback. `hits` counts credits and `last_part` is 255 when empty. The same accepted contact feeds the world observer and these totals. Filling the 16-event world queue does not truncate the totals. HP changes may settle later. `RM_COMBAT_REACTION` identifies the last nonzero reaction, including the part indices and relative yaw in degrees. `RM_COMBAT_GUARDED` marks suppression of that request.

| 指令 / Command | 规则 / Contract |
| --- | --- |
| `RM_ACTION_REACTION_GUARD` | `combat` 启用后用 `slot=0` 和 `data.part.value`（Lua `value`）按位选择 `RM_GUARD_FLINCH`、`RM_GUARD_SECONDARY`。仅在当前动作一帧内抑制对应部位反应。 / Applies for one tick of the same action. Damage, breaks, traps, ailments and death still resolve. |
| `RM_ACTION_POSE_PAIR` | 进入普通动作时用 `slot=0` 和 `data.pose` 指定第二动作 `move` 和权重 `weight`（0..1）。两个动作起始帧相同，不可为终局或维持姿势。 / On entry, blend a second declared pose with the same first sample. Only the primary drives events and hits. Align durations in the assets. One-layer actors keep the primary. |
| `RM_ACTION_AIR_STEP` | `slot=0`，`data.air.dy` 为该帧世界垂直位移，输入 ±1536，每模拟帧上限 ±192。`probe` 为 -1 或 0..512。 / Submit each tick. Use -1 to defer ground contact and a nonnegative probe to check landing. Omitting the step ends owned flight. A reaction may only descend from an existing flight with ground checks enabled. |
| `RM_ACTION_GRIP_JOINT` | 需 `grip_frames` 和 `"grip_pose":true`。`slot` 为 0..19，`data.grip.rotation` 为 XYZW 单位四元数，`weight` 大于 0 且不超过 1。0 号使用世界旋转与相对猎人原点的世界偏移 `offset`（各轴 ±240），其他关节只用局部旋转。 / Applies during a confirmed solo grip or its matching landing reaction. Only joint 0 takes a nonzero offset. Temporary hierarchy inputs are restored after evaluation. GU owns the action and recovery. |
| `RM_ACTION_GRIP_TRACK` | 需配置 [`grip_tracks`](#猎人姿势轨道)。`slot=0`，`data.grip_track` 含 `track`（0..65535）、`sample`（0..65535）、`yaw`（−360..360 度）和 `weight`（大于 0 且不超过 1）。 / One pose per tick, mutually exclusive with individual grip joints. |
| `RM_ACTION_REACTION_TRACK` | 需配置 [猎人原地反应轨道](#猎人原地反应轨道)。复用 `slot=0` 和 `data.grip_track`，`yaw` 相对猎人朝向。每拍与两种抓取姿势命令互斥。 |

跳跃步进保留水平根运动。完整飞行会接管水平与垂直位移。在 AIR_STEP、FLIGHT、FOLLOW 中，每帧最多选择一种。已声明的飞行轨道优先。跳跃死亡使用 jump_slain，普通飞行死亡继续使用数字 air_slain。

AIR_STEP preserves horizontal travel. FLIGHT owns the entire trajectory. Submit only one of AIR_STEP, FLIGHT and FOLLOW per tick. A declared flight track takes precedence over a jump. Use jump_slain for a stepped jump and the existing numeric air_slain for ordinary flight.

> **合并后的动作编号与键（PR #49）**：`RM_ACTION_POSE_PAIR=27`、`RM_ACTION_AIR_STEP=28`、`RM_ACTION_REACTION_GUARD=29`、`RM_ACTION_GRIP_JOINT=30`（#48 已占用 10–26：THREAT/VITALS/PART/ZONE/AILMENT/IMPACT/FOLLOW/STAGE_BREAK/HURT_BONE/CAMERA/SYNC/REINFORCE/RELOCATE/WITHDRAW/FLIGHT/PROBE/TARGET；当前 `RM_ACTION_LIMIT=64`）。Lua/WASM/Native 用符号常量；数值以 `runtime/mod_native_monster.h` 为准。`jump_slain` 是 #49 新键（`{move,impact,gravity,speed}`，配合 `AIR_STEP` 控制器跳跃）；`air_slain` 保持 #48 的数字 move ID（垂直 `flight` 落地）。`combat` 的 `accepted`/`hits` 合计复用世界事件受理伤害入口，不受 16 条事件队列上限影响。`AIR_STEP`、`FLIGHT`、`FOLLOW` 每帧最多一种（已声明飞行轨道优先）。

Lua 的指令名省去 `RM_`，参数直接放在命令表中。`RM_MONSTER_IN_FLIGHT` 和 `RM_MONSTER_LANDED` 分别报告控制器飞行和刚着地。受击动作可用 `impact` 指定着地帧，有 `sustain` 时须在循环前。`jump_slain` 在飞行中被击杀时选用独立终局动作，例如 `{"move":5,"impact":40,"gravity":0.3,"speed":24}`。重力为每模拟帧的下落加速度（0.001..8），末速度上限 0.01..192。捕获不走此分支。`grip_slam.gravity` 可取 -4..0，默认 0。成功落地后同一猎人持续同一倒地动作时，`RM_HUNTER_SLAMMED` 最长保留 180 帧。

Lua omits the `RM_` prefix and flattens command payloads. Check `RM_MONSTER_IN_FLIGHT` and `RM_MONSTER_LANDED` on the next callback. For an airborne reaction, `impact` skips the remaining lead-in on landing. Place it before the sustain loop, if any. A one-shot impact cannot have hits, track or interrupts. Optional `jump_slain` selects a separate terminal pose only for death in an owned flight. The host integrates downward acceleration and caps speed until landing without accepting post-death commands. `grip_slam.gravity` defaults to zero. `RM_HUNTER_SLAMMED` remains valid for at most 180 frames of the same landing reaction.

受击和空中死亡动作可选用 `impact_from` 指定必须播完的开场时段。提早触地时先完成开场，再跳至 `impact`。可用 `pose_track: true` 从当前受击或死亡动作的 LMT 读取水平位移。捕获、陷阱生效期间、骑乘或跳帧时不移动。不得同时设 `track`、非零 `forward` 或 `interrupt`。

An optional `moves[].impact_from` must precede the impact sample, including for the move selected by `jump_slain`. Early contact waits for that sample before seeking to impact. Set `pose_track: true` on a reaction or terminal move to consume only its bound LMT's XZ displacement, up to 96 units per scene frame. This skips entry, seeks, active traps, riding and captures. It never enables callback travel during a reaction. Do not combine it with `track`, nonzero `forward`, `interrupt` or a capture pose.

### 动作命中与属性 / Contact windows and elemental damage

- `moves[].hits[].strike` 可取 1..255。同一通道的连续命中窗使用同一个非零值时，允许更换 HDE 行并保留 GU 的命中编号。若要延续到控制器选出的下一动作，在下一动作起始帧的同通道命中窗填写相同值及 `"carry":true`。 / Use the same nonzero strike key on consecutive windows of one channel to change geometry without a second hit. Carry into the next selected move requires an explicit first-sample opt-in. A closed channel, seek, unrelated restart or area change breaks continuity. This is separate from the dynamic attack `group`.
- `controller.elemental_damage` 最多 1024 个不重复的 `[HDE 行号, 总威力, 属性威力]`，属性份额须大于 0 且小于总威力，总威力上限 32767。仅对该物种的匹配行、总威力及单一属性生效。例如 `[[2,50,20]]` 中只有 20 点按猎人属性耐性缩放。 / For matching single-element contacts the hunter's resistance scales only the declared elemental share. The example leaves 30 physical power. GU still handles defense, guard, blight and rounding. A row or power mismatch retains the native calculation.

## 部位与陷阱调整

启用 `callback` 和 `actions` 后，在当前活体的 V2 回调中提交下列命令。Native 和 WASM 使用 `RmMonsterActionV1.data.part.value`。Lua 传 `value`。以下命令不占用攻击槽。同一回调中每个种类的每个槽只接收一次。返回成功表示通过了请求检查，实际写入仍须满足下表条件。未支持这些命令的旧宿主会拒绝请求，V2 和 ABI 表大小不变。

| 种类 | slot | value | 生效条件 |
|---|---|---|---|
| `RM_ACTION_HIT_ZONE` | 肉质槽 0–7 | 备用 DTT 行 0–7 | 备用表已加载。在普通 `RM_CONTROL_ZONES` 整表重置和同号行切换后执行，持续到下次改写或重置。 |
| `RM_ACTION_BREAK_HP` | 部位 0–7 | 1–32767 | 仅模拟所有者可修改当前仍为正的独立破坏耐久。不会创建耐久槽、增加破坏次数或改写怯硬值。 |
| `RM_ACTION_TRAP_BONUS` | 0 | 1–7200 帧 | 仅模拟所有者，在 GU 已接受陷阱且对应 `encounter.pitfall` 或 `encounter.shock` 曲线首次应用于本次陷阱的回调中加时，总时长上限 7200 帧。不能凭空触发陷阱或逐帧续期。 |

```lua
if v.breaks[1] == 1 and previous_stage == 0 and v.break_remaining[1] > 0 then
    rm.monster_action_v1{kind=rm.ACTION_BREAK_HP, slot=0, value=900}
end
previous_stage = v.breaks[1] -- keep this per instance
```

## 独立弹体、动态判定与外观控制

Set `"callback": true, "actions": true` on the controller for per-spawn projectile and hit volumes, draw-time joint transforms and material overrides. Call only from that controller's live V2 think callback. This extension does not change V2 or the host API table. It includes the world snapshot below. Network playback requires separate opt-in.

`actions` 和 `observations` 可分别启用。使用旧宿主时，Lua 和 Native 在注册前检查两个新入口，缺少时省略整个 `actions` 字段及相关调用。使用新 import 的 WASM 模块需要支持该 import 的宿主。所有命令和状态都是值副本。不要保留宿主指针。

| 运行方式 | 提交 | 查询攻击槽 |
|---|---|---|
| Lua 5.4 / LuaJIT | `rm.monster_action_v1{...}` 返回布尔值 | `rm.monster_action_state_v1(slot)` 返回表或 `nil` |
| WASM | `rm_monster_action_v1(&cmd)` | `rm_monster_action_state_v1(slot, &state)` |
| Native 独立导出 | `rm_native_monster_action_v1(api, view, &cmd)` | `rm_native_monster_action_state_v1(api, view, slot, &state)` |

C 端使用 [mod_native_monster.h](../runtime/mod_native_monster.h) 中的 `RmMonsterActionV1` 和 `RmMonsterActionStateV1`，结构体清零后填写 `size = sizeof 结构体` 和 `version = 1`。Native 传入本模组的原始 API 和当前视图。成功返回 0，失败返回 -1 且不写输出。WASM 另需 [rmod_wasm.h](../sdk/runtime-mod/wasm/rmod_wasm.h)。Lua 将 `data.attack`、`data.flight` 等联合体成员的字段直接写在命令表中，常量用 `rm.` 替换 `RM_`。

### 从嘴部发射

以下示例假设动作 1 的标记位 0 表示发射，`watch_joints` 的第一项是嘴部，攻击行 0 已绑定。动作图里不要再给同一次攻击添加重复的 `hits` 窗口。

```lua
-- Inside think(v, out), after checking the exports at registration.
local s = rm.monster_action_state_v1(0)
if s and v.base.move == 1 and v.base.markers % 2 == 1
   and v.joint_mask % 2 == 1 and s.status ~= rm.ACTION_ACTIVE then
    rm.monster_action_v1{kind=rm.ACTION_LAUNCH, slot=0, row=0,
        start=v.joint[1], velocity={0, 4, 24}, gravity=-0.2,
        radius=32, frames=60}
end
```

- 每个实例有 32 个独立攻击槽（0 至 31），与动作图的两个通道互不占用。每次回调最多 64 条命令，同一攻击槽、同一关节、同一材质各允许一条，三类可以使用相同编号。回调中读到的是提交前的状态，提交成功表示进入队列。实例切区、暂停、死亡、销毁或回调失败时清理命令和活动效果。
- `LAUNCH` 用 GU 世界坐标 `start`、每场景帧速度 `velocity`、Y 轴加速度 `gravity` 发射。每步用胶囊覆盖起止点，切换动作后仍独立飞行。默认沿中心线检测地形并在首个接触或寿命到期时结束。`PIERCE` 允许接触后继续飞行，`IGNORE_TERRAIN` 跳过地形检测。需要轨迹、模型或音效时可用状态中的坐标单独驱动。
- `ATTACK` 在 `start` 至 `end` 之间建立胶囊，相同端点表示球。Lua 省略 `end` 时取起点，显式填写时需用 `["end"]`。`RESHAPE` 调整活动判定的端点和半径，保留攻击序号及命中历史，`frames = 0` 保留原截止时间。切换动作或进入受击反应会取消动态判定。`CANCEL` 提前结束活动弹体或判定。
- 新建时 `row` 必须在控制器声明的 `attack_rows` 以内，并对应当前实例实际绑定的 HDE 行及 HTS 组。由 GU 执行命中与伤害结算。`OVERRIDE` 同时指定 `power`（0 至 65535）和 `reaction`（0 至 255）。变形时不指定覆盖则保留当前值。坐标绝对值至多 1000000，速度各分量至多 ±4096，加速度至多 ±256。半径须大于 0 且不超过 2048，寿命须大于 0 且不超过 3600 场景帧。
- 状态含 `instance, kind, slot, status, contact, start, end, remaining`。`status` 为 `IDLE, ACTIVE, HIT, TERRAIN, EXPIRED, CANCELLED, REJECTED` 之一，常量前缀为 `RM_ACTION_`。终态保留至复用。读取 `contact` 检查 GU 接触值，255 表示未报告接触。接触本身不能证明扣血，也不触发动作通道的抓取许可。新建后检查后续回调，攻击行不可用或接触池不足都可能导致 `REJECTED`。

### 多个判定共用一次命中

新建 `ATTACK` 或 `LAUNCH` 时可选填两个 0 至 255 的整数。Lua 直接填写 `group` 和 `priority`。Native 和 WASM 在设置 `kind` 和原有 `flags` 后调用 `rm_monster_hit_group(&cmd, group, priority)`，返回 0 表示写入成功。旧命令两个字段均为 0，结构体大小保持不变。

- `group = 0` 让每个判定持有独立的 GU 攻击序号。相同实例、同一动作中的非零同组判定共用首个有效成员的序号。GU 按受击者处理命中历史，一个目标被击中后其他目标仍可中招。各槽的 `contact` 仍只反映本槽的接触情况。
- `RESHAPE` 保留组号和优先级。最后一个成员在本次更新到期或取消时，可在本次回调用另一槽接续该组。一次更新结束时没有成员，下一次使用该编号就开始新的一击。动作切换或受击时重新分组，已经飞出的独立弹体保留原序号。
- `priority` 越高，同一实例的独立攻击判定越早交给 GU 检测。同值保持原有顺序。不改变其他实例、原生攻击和动作图通道的位置，也不绕过防御与无敌。若需要固定先后，请给出不同优先级。

例如，尾根与尾尖属于同一次甩尾，外围风压是独立效果。下面假定三个槽都空闲，只在攻击窗口开始时提交一次。后续更新可用 `RESHAPE` 移动各段。

```lua
if rm.monster_trace_v1 then
    rm.monster_action_v1{kind=rm.ACTION_ATTACK, slot=0, group=1, priority=9,
        row=0, start=root, ["end"]=middle, radius=70, frames=6}
    rm.monster_action_v1{kind=rm.ACTION_ATTACK, slot=1, group=1, priority=9,
        row=0, start=middle, ["end"]=tip, radius=55, frames=6}
    rm.monster_action_v1{kind=rm.ACTION_ATTACK, slot=2, group=2, priority=1,
        row=1, start=root, ["end"]=tip, radius=100, frames=6}
end
```

### 实时查询当前区域的地形

仅在启用了 `controller.actions` 的 V2 回调中可用。查询立即返回，只读当前实例所在区域的关卡碰撞，不能选择其他区域或查询猎人。查询不创建攻击，也不占用命令或攻击槽。Lua 和 Native 可探测本节新增的查询函数来判断宿主是否同时支持分组、优先级和地形截断。旧宿主应使用原动作命令并省略新增字段。静态导入新函数的 WASM 模块需要对应版本的宿主。

| 入口 | 调用 | 返回值 |
|---|---|---|
| Lua | `rm.monster_trace_v1{start=p, ["end"]=q, radius=r}` | 结果表，查询失败时为 `nil` |
| WASM | `rm_monster_trace_v1(&query, &result)` | 成功为 0，失败为 -1 |
| Native | `rm_native_monster_trace_v1(api, view, &query, &result)` | 成功为 0，失败为 -1 |

Native 和 WASM 使用 `RmMonsterTraceV1` 和 `RmMonsterTraceResultV1`，两者都要先填 `size` 与 `version = 1`，失败保留原输出。Native 需要当前回调的原始 API 和视图。Lua 的 `start` 必填，省略 `["end"]` 时取起点。坐标是 GU 世界坐标，各分量绝对值至多 1000000。`layers = 0` 选择弹体常用的 `2 | 16 | 32`，`mask = 0` 使用默认过滤。

| 条件 | 形状 | 每次开销 |
|---|---|---|
| `radius = 0`，起终点不同 | 有限线段射线 | 1 |
| `0 < radius <= 2048`，起终点相同 | 球体重叠 | 1 |
| `0 < radius <= 2048`，起终点不同 | 从起点扫至终点的球体，先检查起点重叠 | 4 |

每次回调有 `RM_TRACE_BUDGET`（16）个单位。额度不足或地形服务不可用表示查询失败。成功后检查 `flags`，Lua 也可直接读 `hit`。

- `RM_TRACE_HIT` 表示碰到地形。`position` 为路径上的中心，`distance` 为已走距离，`fraction` 为 0 至 1 的路径比例。未命中时返回终点、全长和 1。
- `RM_TRACE_INITIAL` 表示起点球体已重叠，即使移动方向正在远离地面也会返回起点，距离和比例都为 0。
- `RM_TRACE_NORMAL` 表示 `normal` 为有效单位法线。`RM_TRACE_SURFACE` 表示 `point`、`kind` 和 `object` 有效，分别是表面点、碰撞类型位及地形对象编号。球体在棱边接触时可能只能确定碰撞，不能确定表面信息。

```lua
-- 在持续喷射期间，每次回调使用本帧的嘴部和远端坐标。
local h = rm.monster_trace_v1{start=mouth, ["end"]=tip, radius=35}
if h then
    rm.monster_action_v1{kind=rm.ACTION_RESHAPE, slot=0, start=mouth,
        ["end"]=h.position, radius=35, frames=2}
end
```

仅需沿中心线截断时，在新建 `ATTACK` 时加上 `RM_ACTION_CLIP_TERRAIN`。创建和每次 `RESHAPE` 都按本次请求端点重查，后续状态中的 `end` 为实际截点。多段喷射可先查整条路径，再按 `fraction` 分段，避免继续在墙后创建后续判定。

### 按帧控制外观

```lua
-- Use the logical joint and material indices of the loaded model.
if v.rage_left > 0 then
    rm.monster_action_v1{kind=rm.ACTION_BONE, slot=9,
        offset={0, 3, 0}, rotation={0.1, 0, 0}, scale={1, 1.12, 1}}
    rm.monster_action_v1{kind=rm.ACTION_MATERIAL, slot=0,
        flags=rm.MATERIAL_LIGHT + rm.MATERIAL_BASE_MAP,
        light={1.2, 0.7, 0.6}, source=1}
end
```

- `BONE` 的 `slot` 为逻辑关节号（0 至 254）。在动画采样后的该关节局部空间依次缩放、绕 X/Y/Z 旋转、平移。`scale` 每轴 0.01 至 8，Lua 默认全 1，C 端须填写。`rotation` 用弧度，每轴 ±64 以内。`offset` 每轴 ±4096 以内。不改变动画、关节观察值或原生受击判定；显式绑定 `ACTION_JOINT` 的独立攻击会跟随变换。
- `MATERIAL` 的 `slot` 为模型材质号（0 至 255）。`MATERIAL_COLOR` 设置 `color` RGBA，`MATERIAL_LIGHT` 设置 `light` 漫反射光 RGB。RGB 分量范围 0 至 8，透明度范围 0 至 1，实际显示取决于着色器。`MATERIAL_BASE_MAP`、`MATERIAL_NORMAL_MAP`、`MATERIAL_SPECULAR_MAP` 可组合，从同一模型的 `source` 材质号借用对应底色、法线、高光贴图。所有来源均按本次绘制前的绑定读取，允许两个材质互换贴图。
- 只在对应绘制阶段应用并随即恢复。持续效果需每次回调重发。不支持的着色器输入、缺少的贴图、无效模型槽和已移除的关节会被跳过。

### 关节变换与相机

#### Attachment transforms and camera

在控制器中声明 `"callback":true,"actions":true,"pose_joints":[9,24]`。当前实例的 V2 回调可读取一次模拟姿态快照，同一帧多次查询得到相同内容。列表顺序决定返回槽位。上例中槽位 0 对应逻辑关节 9，槽位 1 对应逻辑关节 24。最多 64 个编号，每个为 0 至 254。省略列表或留空会关闭采集。可以单独使用，无需开启 `combat`。

Set `callback` and `actions` to true and declare `pose_joints` in the controller. The active V2 callback can read the same simulation snapshot repeatedly. Up to 64 logical joint IDs in 0–254 are accepted. Slots follow declaration order, so `[9,24]` puts joint 9 in slot 0 and joint 24 in slot 1. Omit the list or leave it empty to disable sampling. Combat reports are independent.

| 绑定 / Binding | 读取当前快照 / Read the current snapshot |
| --- | --- |
| Native | `rm_native_monster_pose_v1(api, view, &pose)` via `RmNativeMonsterPoseV1` |
| WASM | `rm_monster_pose_v1(&pose)` |
| Lua | `rm.monster_pose_v1()` returns a table or `nil` |

C 端初始化 `RmMonsterPoseV1 pose = {.size = sizeof pose, .version = 1};`。返回 0 后用 `rm_monster_pose_joint(&pose, slot)` 读取，查询失败返回 -1。单个关节缺失时，对应的 `joint_mask` 位为 0，辅助函数返回 `NULL`，其余槽位不变。Lua 从 1 开始编号，按 `joint_count` 遍历并跳过空槽。每个关节依次存放 X、Y、Z 轴和世界坐标原点四个三维向量，保留轴长。快照采样早于仅供绘制的骨骼修改。

Initialize the C result as shown above. On success (0), read a zero-based slot through `rm_monster_pose_joint(&pose, slot)`. The query returns -1 if unavailable. Missing joints clear the corresponding bit in `joint_mask[slot / 32]` and the helper returns `NULL`. In Lua, iterate from 1 to `joint_count` and skip nil entries. Each transform holds four float3 columns in order, the X, Y and Z axes followed by the world origin. Axis lengths are preserved. The snapshot precedes draw-only bone edits.

```lua
local pose = rm.monster_pose_v1()
if pose and pose.joint[1] then
    local z, origin = pose.joint[1][3], pose.joint[1][4]
    -- Local offset (0, 0, 8) in GU units.
    local point = {}
    for i = 1, 3 do point[i] = origin[i] + 8 * z[i] end
end
```

仅在 `flags` 包含 `RM_POSE_CAMERA_V1`（Lua 为 `rm.POSE_CAMERA`）时读取 `eye`、`up`、`target`、`near_z`、`far_z`、`aspect` 和 `fov`。垂直视角以度为单位，已应用宿主的视角调整。缺少相机时仍可读取关节。终结动作中的后续回调仍会更新姿态，战斗回执和动态攻击不会重启。若要绘制场景特效，可在控制器回调中保存数值，再由 `host.frame` 一次提交本次更新的图元。不要保留回调中的视图指针。旧宿主上，Native 和 Lua 模组应在注册前探测查询入口，缺少时省略 `pose_joints`。直接导入新函数的 WASM 需要支持此接口的宿主。

Read the camera fields only when `flags` contains `RM_POSE_CAMERA_V1` (Lua `rm.POSE_CAMERA`). The vertical FOV is in degrees and includes the host projection adjustment. Missing camera data leaves joints usable. Later callbacks in a terminal motion still receive fresh transforms after combat reports and live attacks have ended. For scene effects, copy values in the controller callback and submit that update's batches together from `host.frame`. Never retain the callback's view pointer. Native and Lua mods can probe for the query before registration and omit `pose_joints` on older hosts. A WASM module importing the function requires a compatible host.

## 飞行与落地

仅用动作图就能飞。以下是 `controller` 示例，替换为自己的动作槽和速度。`links` 在片段结束时检查本次移动后的飞行状态与是否受阻。起飞失败重新尝试；落地尚未完成时重复下降段。

```json
{
  "initial": 0, "slain": 3, "air_reaction": 4, "air_slain": 5,
  "moves": [
    {"id":0,"clip":1,"next":0,"flight":{"mode":1,"velocity":[0,10,0]},
     "links":[{"to":1,"flying":true,"blocked":false}]},
    {"id":1,"clip":2,"next":2,"turn":3,"flight":{"mode":3}},
    {"id":2,"clip":1,"next":2,"flight":{"mode":4,"velocity":[0,-30,0]},
     "links":[{"to":0,"flying":false}]},
    {"id":3,"clip":2,"next":3},
    {"id":4,"clip":1,"next":0,"flight":{"mode":4,"velocity":[0,-4,0]}},
    {"id":5,"clip":2,"next":5,"flight":{"mode":4,"velocity":[0,-7,0]}}
  ]
}
```

- `flight.mode`：1 `FLIGHT_TAKEOFF` 起飞（Y 正），2 `FLIGHT_MOVE` 三维移动或俯冲，3 `FLIGHT_HOVER` 悬停（速度全零），4 `FLIGHT_LAND` 着陆（Y 负）。`velocity` 是每场景帧的 `[X,Y,Z]`，向量长度最多 96。`relative:1` 按转向后的朝向旋转，+Z 向前；默认 0 使用世界坐标。暂停不推进。
- 飞行与同节点的 `track` 或非零 `forward` 互斥。`radius` 默认 0，只检查中心线；大于 0 且不超过 2048 时，另检查初始重叠和球扫，球心在根部上方 `radius + 0.5`。按模型尺寸选择半径，这不是逐翼碰撞。没有可用地形、撞墙或下降时地面未知则不前进。普通俯冲不能穿过地面，只有 `LAND` 经 GU 确认接地才切回地面模式。
- 可选 `air_reaction` 和 `air_slain` 分别指定空中硬直与死亡的坠落节点。前者是普通节点，后者是终局节点；都只允许无攻击的垂直 `LAND`。GU 决定死亡时机，捕获另走 `captured`。坠落片段先播完时，等待接地再结束硬直或完成死亡动作，暂停不计时。为防地形缺失卡住任务，最多额外等待 300 场景帧。未配置坠落节点、等待超时、换区或回调失败时会清理本控制器启动的飞行，不强制取消原版 AI 自行启动的飞行。

逐帧控制需启用 `callback` 和 `actions`。例如，给飞行中的普通动作加一段沿朝向俯冲的指令（Lua 5.4 / LuaJIT）：

```lua
local function has(flags, bit) return math.floor(flags / bit) % 2 == 1 end
local function think(view, out)
    local w = rm.monster_world_v1()
    local f = view.base
    if not w or has(f.flags, rm.MONSTER_REPLICA) or has(f.flags, rm.MONSTER_SLAIN)
       or has(f.flags, rm.MONSTER_REACTION) then return end
    if f.move == 1 and has(w.flags, rm.WORLD_FLYING) and has(w.flags, rm.WORLD_FLOOR)
       and f.position[2] > w.floor + 40 and not has(w.flags, rm.WORLD_BLOCKED) then
        rm.monster_action_v1{kind=rm.ACTION_FLIGHT, slot=0, mode=rm.FLIGHT_MOVE,
            velocity={0,-4,12}, relative=1, radius=20}
    end
end
```

`ACTION_FLIGHT` 只替换该帧的动作图飞行，也覆盖 `CONTROL_TRAVEL`。命令入队不是移动成功，下一次回调查看 `WORLD_BLOCKED` 和 `WORLD_FLYING`。普通动作结束不会自动落地，须安排下降段。

## 世界快照与战斗事件

`actions` 不依赖 `observations`。以下接口只在本模组的对应 V2 回调内可用，提供按值复制的 `RmMonsterWorldV1`。使用新命令前检查世界接口是否存在；旧 WASM 交换区仍是 500 字节，输出另备 4 字节对齐的 1356 字节缓冲区。C 端将输出清零并填 `size = sizeof out, version = 1`。

| 后端 | 读取本次快照 | 成功 / 不可用 |
|---|---|---|
| Lua | `rm.monster_world_v1()` | 表 / `nil` |
| WASM | `rm_monster_world_v1(&out)` | 0 / -1 |
| Native | 按名解析 `rm_native_monster_world_v1(api, view, &out)` | 0 / -1 |

- `instance` 对应 `view.base.instance`。`roster` 前 `count` 项是当前任务名册（最多 10 项），每项含 `slot, species, set_id, revision, area, hp, max_hp, action, local, position`。`action` 为组号 × 256 加槽号。Lua 读 `m["local"]`，数值 1 表示本地所有。不要把列表序号当槽号，也不要单独缓存可复用的槽号。
- `hunters, palicos, airborne, detected` 是掩码。`hunter` 和 `palico` 各有四个位置，先看对应槽位是否有效。`target_kind` 为 0 无、1 猎人、2 随从；`target` 是 0 至 3 的槽号或 255。Lua 数组从 1 开始，协议槽号从 0 开始。`ground` 是原生地面缓存，`WORLD_FLOOR` 为真才使用当前位置查询的 `floor`。
- `events` 只读前 `event_count` 项，最多 16 项，超出的数量在 `dropped`。`EVENT_DAMAGE` 是 GU 接受的伤害，提供 `part, amount`，可归因时还有 `hunter, hitzone, position`。`EVENT_SETTLEMENT` 才是一次结算的实际 HP 减少，可能合并多击；**不能与前者相加，也不能拆成每击扣血**。终局回调可读最后一次结算，不能再提交动作。`base.damage` 仍只是帧间 HP 差。
- `EVENT_HUNTER_HIT` 和 `EVENT_PROJECTILE_HIT` 是怪物向猎人命中的反馈，后者指独立判定。`amount` 是攻击威力，不是猎人的实际 HP 损失；另有 `serial, reaction, position`（猎人根位置）。不可用的猎人、部位或肉质编号用 255。
- `ailments` 是原生状态位，`ailment_frames` 为共用拘束时间，`poison_elapsed` 为中毒经过时间。`buildup`、`threshold` 的五项按毒、眠、麻、晕、疲劳排列。

### 命令字段

下面省略 `RM_ACTION_` 前缀。Lua 写 `rm.ACTION_…`，C/WASM 填 `cmd.data` 对应成员。`slot` 必填，未另注明时为 0。命令共用每次回调 64 条上限，同种同槽不能重复。除独立攻击外不占用 32 个攻击槽。宿主检查参数，GU 在执行时再次核对当前实例和资源。

`FLIGHT`、`PROBE`、`TARGET` 的命令号分别为 24、25、26。7、8、9 已用于 `HIT_ZONE`、`BREAK_HP`、`TRAP_BONUS`。使用旧试验编号的 Native/WASM 模组须按新头文件重新编译；Lua 请使用命名常量。

| 命令 | 字段与作用 |
|---|---|
| `FLIGHT` | `mode, velocity, radius, relative`，见上节。 |
| `PROBE` | 从 `start` 到 `end` 的线段（Lua 用 `["end"]`）。下帧 `WORLD_PROBED` 表示执行过，`WORLD_HIT` 时读 `point, terrain`，`WORLD_PROBE_FLOOR` 时读终点的 `probe_floor`。同帧查询用 `monster_trace_v1`。 |
| `TARGET` | `mode` 为 `TARGET_AUTO` 恢复自动、`TARGET_CLEAR` 清空、`TARGET_LOCK` 锁定猎人、`TARGET_PALICO` 锁定随从。后两者都用 `hunter` 填有效槽号。锁定持续到改选或目标离场。 |
| `THREAT` | `slot` 为有效猎人，`delta` 为 −32767 至 32767 的仇恨增量。 |
| `VITALS` | `hp` 只修改活体当前生命，按上限截断；`min_hp` 每帧续期，仅在结算时提高原生下限，二者最大 1,000,000。`attack` 与 `defense` 同时给出，分别为 0.01 至 30 和 0.01 至 8。零值不改当前生命和倍率。 |
| `PART`、`ZONE` | `slot` 为 0 至 7 的部位。`PART` 写 `stagger, durability` 剩余量，1 至 32767，零值不改。`ZONE.row` 从 0 索引本控制器 `zones` 中最多 256 行、每行 10 字节的肉质表。 |
| `AILMENT` | `slot=0` 改当前睡眠、麻痹、眩晕的 `frames`（0 解除，最大 108000）。1 至 5 写 `buildup, threshold`（0 至 32767，阈值 0 保留）。6 原生解毒，7、8 分别调整正在生效的闪光、陷阱时间（1 至 7200 帧）。不凭空创建陷阱。 |
| `IMPACT` | 本轮命中追加 `stun, thunder`（0 至 32767），`reaction` 为 0 至 255，256 保留原反应（Lua 默认）。动作图还可按攻击行填 `controller.directions`，如 `["native",{"owner":0},{"hunter":8192}]`，有符号 16 位 GU 角度偏移，行数不超过 `attack_rows`。 |
| `FOLLOW` | `slot, species, set_id, revision` 指定同区、本地、存活的另一实例。`joint=255` 跟随根，否则跟随关节。`mirror_hp=1` 单向按父体比例更新子体 HP；`2` 还把子体的实际结算损失回传给同模组、相同 HP 上限且未跟随其他实例的父体。回传遵守父体原生下限及 `min_hp`，至少留 1 HP，最后一击由 GU 在父体上处理。每帧重发，不能与 `FLIGHT` 命令并用，目标失效报告 `WORLD_BLOCKED`。 |
| `HURT_BONE` | 字段同 `BONE`，还在 GU 身体判定期间临时应用再恢复。同一关节同帧不能同时提交两种命令。`ATTACK` / `RESHAPE` 加 `ACTION_JOINT` 后，`joint` 指定关节，`start,end` 是局部端点，半径仍用世界单位；变换后再按需截断地形。 |
| `CAMERA` | 也可填 `moves[].camera`。`weight` 大于 0 且不超过 1，`height` 在 ±2048 内，`fov` 为 15 至 110，`radius` 为 10 至 4000，后二者填 0 沿用原值。同区最早实例优先，逐帧请求覆盖节点参数。仅影响本地普通任务镜头，让位给特殊镜头和武器镜头。 |
| `STAGE_BREAK` | 指定当前任务 `map`（0 至 99）和区域破坏物 `slot`（1 至 49）。仅触发尚未启动或破坏的对象；下帧 `WORLD_STAGE_TRIGGERED` 表示已触发。 |
| `SYNC` | 仅在 `WORLD_SYNC` 下可提交一条，见下文。 |

### 单人增援、撤退与换区

以下命令只在离线单人任务的当前区域（1 至 12）生效。发令者必须是有任务 `set_id` 的本地存活实例，视图暂停、硬直、死亡或处于远端回放时不执行。每种命令每次回调限一条。**命令入队不等于怪物已经出现、退场或抵达**。在下一次回调检查下表中的 `world.flags` 位，再读名册确认结果。

| 命令 | 字段和限制 | GU 接受请求后的标记 |
| --- | --- | --- |
| `REINFORCE` | `slot=0`，`species` 为带小型标记的物种号，`set_type` 为任务行类型（0 至 255），`limit` 为本区同一召唤者的原生同组数量上限（1 至 3）。一次申请一个。首个匹配的待机行必须是本区的召唤预留行，不挪用普通波次；同一召唤者已有待处理请求时拒绝。 | `WORLD_REINFORCE_QUEUED` |
| `WITHDRAW` | 从名册复制 `slot, species, set_id, revision`。目标必须是发令者召唤的同区、地面、小型实例，处在普通动作组 1 或 3。请求原生 12:255 退场，不直接扣血或销毁对象。 | `WORLD_WITHDRAW_REQUESTED` |
| `RELOCATE` | 同样复制目标身份，另填 `area`（1 至 12）。可向原生 AI 管理的大型怪物、或开启 `preserve_area:true` 的动作图自身请求换区。GU 按物种寻址，因此重名实例、旧身份、同区目的地、已有请求或目的地不在可达掩码时拒绝。不能指挥其他动作图实例，也不保证请求后抵达。 | `WORLD_RELOCATE_REQUESTED` |

例如在增援节点进入时调用一次 `rm.monster_action_v1{kind=rm.ACTION_REINFORCE,slot=0,species=4119,set_type=2,limit=2}`，具体物种和类型以任务资源为准。C/WASM 分别填 `data.reinforce`、`data.withdraw`、`data.relocate`。更换随从怪物应先请求退场，确认旧身份从名册消失后再申请另一预留行。两步不保证同时成功，不能凭空创建或强制替换任务目标。

### 接管已有物种与图鉴

在 V2 注册批次顶层使用 `{"monster_overrides":[{"id":57,"slots":[1],"takeover":true}]}`。精确匹配原版物种、同批未启用 `behavior` 的 `template` 变种或带小型标记的物种号。可声明 `watch_joints, attack_rows, zones`；自动提供世界快照和命令。冲突注册会拒绝。回调返回值只允许选择 `slots` 内真实存在的原生组 3 动作（槽号 0 至 127，须按物种核对）。空列表可只观察或提交命令。`takeover` 默认关闭，开启时要求非空列表，并可用本次选择改写后续普通 AI 请求；强制动作、事件、受击、死亡仍交给 GU。

接管只对任务已生成的实例生效，不替代任务的初始出场数据。可用的[增援、撤退与换区](#单人增援撤退与换区)仍受任务预留行和原生路线约束。

新增物种的 `monsters[].note` 可填 `{"description":[null,"Description"],"tips":[null,"Tip"],"danger":5,"family":2,"capturable":true,"after_hunt":true}`。描述至少一项非空，提示可省略，沿用 `names` 的九语言顺序。危险度 0 至 8，可选分类 0 至 13；`after_hunt` 默认关闭，`capturable` 是图鉴信息，不改变实际捕获规则。

### 可选联机表现

**自定义格式**：只有 `monsters[]` 新增的通用大型物种可订阅 45..47（三项必选），可另加 48..50（三项必选）。不能与非零 `controller.sync`、订阅的 `rank` 或 `map` 混用。动作包和快照各有 4 个小端 `uint32_t`，由模组约定版本、内容和 16 位序号放在哪些位。模组要自行检查字段和版本；例如将序号放在第四字的低 16 位，校验通过后 Lua 返回 `1, e.args[4] % 65536`，否则返回 `nil`。

接收端先匹配发送者和实例，再由 46/49 校验。无回复、回调错误、非 `1,serial` 或序号超出 0..65535 均拒绝，不消耗序号；通过后才按 16 位回绕顺序去重，再通知 47/50。两路序号互相独立，控制者交接或实例重建后重新跟踪。47/50 是通知，不是第二次校验。双方须安装协议相同的模组；这不是完整战斗状态同步。

**内置动作图格式**：通用大型控制器设置 `sync:73`（1 至 65535，双方约定同一布局版本，默认 0 关闭）。所有者在动作进入、跳帧或累计 12 场景帧时发送逻辑节点、采样、朝向和飞行状态。接收端核对成员、物种实例、区域、版本、序号、动作和已挂载动作资源。远端不运行该实例的战斗决策。启用 `wide_moves` 时，姿态和特效均传递完整的 0 至 1023 号动作；更改动作图时请同步更新双方的 `sync` 版本。

[事件 21、37](#rm-事件与决策) 的附加快照各自有独立序号。21 随姿态包发，37 在有联机控制者且模拟推进、非受击或死亡阶段时可以每次更新发送；只在状态变化时返回两个字可减少流量。22 和 38 收到 `[版本×65536+序号,标签+入口序号,数据字一,数据字二]`，标签 `0x9f000000` 对应 21、`0x9e000000` 对应 37。错版本、错入口和重复包不会进入校验回调。订阅 36、38 后，不回复、异常或返回非 1 均丢弃该包且不消耗序号。双方按同一格式配置，改布局时要更新 `sync`。不启用附加快照就不为它发包。

另设 `callback:true, actions:true, sync_effects:true` 后，可发 `rm.monster_action_v1{kind=rm.ACTION_SYNC,slot=255,phase=3,state=81}`。`phase` 与 `state` 各为 0 至 255。`slot=255` 只传状态，0 至 15 取活动 `LAUNCH` 端点，用相对怪物位置的有符号 16 位整数传输。远端在对应动作生效后收到 `MONSTER_REPLICA` 回调，从 `EVENT_REPLICA` 读 `slot, phase, state, position`，由模组绘制表现。动作队列只读，返回值和控制输出被丢弃，不产生第二次伤害。不是可靠事件通道或完整战斗状态同步。

## 动作、判定与奖励

| 字段 | 含义 |
|---|---|
| `moves` | 默认 2 至 255 个节点。`id` 唯一且在 0 至 254。`initial` 为 0 至 126 的普通节点，`reaction` 是可选的受击节点。普通动作使用 GU 组 3，物理槽为 `128 + min(id,126)`。读取 `base.move` 区分共用物理槽的逻辑动作。 |
| `wide_moves` | 可选，默认关闭。启用后最多 1024 个逻辑动作，编号 0 至 1023，可跨动作库。起始动作仍限 0 至 126，每个库的槽位上限不变。回调选择、派生、受击与终结动作均使用完整编号。 / Opt in to 2–1024 moves with IDs 0–1023. Keep the initial ID at 0–126 and each bank slot at 0–254. Callbacks, links, reactions and terminal poses use full logical IDs. |
| `extended_moves` | 与 `wide_moves:true`、`sync:0` 配合，允许 2..4096 个逻辑动作（0..4095），`POSE_PAIR` 也可引用。`world.flags` 含 `WORLD_EXTENDED_MOVES`。不增加原生动作库槽数；联机仍用上一行的上限。 |
| `clip` | `bank * 256 + slot`，库号为 0 至 5 或 9，库内槽为 0 至 254。`first`、`end`、`interrupt` 使用动作采样帧。`speed` 为 0.01 至 8，默认 1。`blend` 为 0 至 120，默认 3。 |
| `turn`、`track`、`forward` | 每场景帧的最大转角以度为单位，优先朝向 `TARGET` 锁定的对象，自动模式选同区最近猎人。`track: true` 使用导入动作的位移轨，不能同时指定非零前进速度。 |
| `next`、`links` | 正常结束时，按顺序使用首个满足条件的 `to`，否则使用必填的 `next`。可按 `target`、距离 `min/max`、角度 `angle`、血量比例 `hp_gt/hp_le`、`enraged`、`flying`、`blocked` 与百分比 `chance` 选择。 |
| `hits` | `start` 包含起点，`stop` 排除终点。`row` 必须小于 `attack_rows`，从 1000 起使用副表并减去 1000。`channel` 为 0 或 1。同通道重叠窗口必须通过 `require_mask` 与 `exclude_mask` 互斥。`power` 与 `reaction` 只能成对覆盖。 |
| `markers` | 在穿过 `at` 时设置 `bit`，范围为 0 至 31。每个动作的分支、判定和标记各限 255 条。 |
| `sustain`、`hold_frames` | 受控反应可指定 `[循环起点,释放起点]`。可选停留时间以模拟帧计。循环段禁用攻击，释放段可单独配置判定。 |
| `slain`、`captured`、`on_slain` | GU 负责终局。默认死亡动作为 `slain`，`captured` 按落穴、麻痹陷阱给出两个动作。动作上的 `on_slain` 为 `[起点,终点,死亡动作]`，终点不含在内。多段可传按时间排列、互不重叠的 1 至 64 组三元组。 / Accepts a single half-open `[start,end,terminal]` triplet or 1 to 64 ordered, non-overlapping triplets. 终局动作必须播到原生结束，不允许普通派生或 AI 主动进入。 |
| `encounter` | 可选的固定难度设定。`attack`、`defense` 是倍率。可选的 `enraged_attack` 为怒态生效的绝对攻击倍率，与 `attack` 的范围相同，均为 0.01–30。`flash`、`pitfall`、`shock` 按使用次数给出持续帧，最后一档复用。`riding` 为 `[初值,每次增量,上限]`，只调节原本已开放的骑乘。`boarding_frame` 需与 `reaction` 配合。 |

可用现有顶层 `rewards` 按物种和任务等级逐行定义捕获、破坏报酬。对于各等级共用一张表的物种，也可以在 `controller.rewards` 中写 `[{"slot":1,"parts":3,"items":[[60,1,17],[40,2,9]]}]`。两种写法不能覆盖同一物种的同一等级。简写通过同一套 GU 编译器生成 0 至 4 级报酬行。槽 0 为捕获，`parts` 为零。槽 1 至 5 在 `parts` 掩码选中的部位都破坏后上报一次。部位槽可指定 `min_stage`（1–255，默认 1）和 `any_part`（默认 false）。开启后任一选中部位达到该阶段即可。两项都不能用于捕获槽。每个道具条目是 `[权重,数量,道具号]`，同组权重和为 100。

## 异常状态与场景交互

`monsters[].ailments` 可直接用于变种和独立物种，不要求回调。比如 `{"buildup_percent":[100,50,100,0,200],"allow_capture":false}` 表示毒积累减半、捕获麻醉积累为零、爆破积累翻倍，并禁止捕获。

- `buildup_percent` 按睡眠、毒、麻痹、捕获麻醉、爆破排列，每项 0..1000，默认全 100。只缩放正的有符号 16 位积累值，向下取整，非零倍率结果限制在 1..32767。不改变部位威力或来源。
- `allow_ground_hold`、`allow_capture` 默认 `true`。`base_thresholds` 忽略任务对眩晕和异常阈值的倍率，`hold_poison_threshold` 在中毒期间保留阈值并暂停衰减，均默认 `false`。`first_poison_tick` 为首次毒伤帧，0 或超过毒伤周期沿用原时序，最大 32767。

下面是 `monsters[]` 中的一行，可加入自己的批次。`resource_template` 和动作槽仅为示意：

```json
{
  "id": 3641, "name": "Mining example", "resource_template": 57,
  "controller": {
    "callback": true, "initial": 0, "slain": 1,
    "moves": [{"id":0,"clip":1,"next":0}, {"id":1,"clip":2,"next":1}],
    "gather": {"kind":"mining","count":2,"radius":50,"height":30,"items":[[100,1,43]]},
    "platform": {"radius":55,"offset_y":5}
  }
}
```

- 声明 `gather` 或 `platform` 后，还须在 V2 回调**每帧**设置相应的 `RM_CONTROL_GATHER`、`RM_CONTROL_PLATFORM`。省略 `watch` 时跟随怪物位置；指定时按 `watch_joints` 的 **0 起始序号**定位。未设置标志、锚点失效、死亡、卸载或换区时撤销旧交互。
- `gather.kind` 可为 `bug_net`、`mining` 或 `carve`。`count` 为可采次数（1..65535），`items` 为 1..32 行 `[权重,数量,道具号]`，各权重为正且合计 100，数量 1..99，自定义道具须已登记或同批定义。耗尽后维持标志不会补满，关闭再开才是新一轮。
- `platforms` 数组和 `platform` 合计最多 16 个站立面。`collisions` 可另声明最多 16 个动态碰撞资源，如 `[{"path":"field\\floor","joint":8,"wall":false}]`，`joint` 是实际关节 0..254，`wall` 默认为 false（地面）。同样要求 V2 回调每帧设置 `RM_CONTROL_PLATFORM`。资源须预加载成功且关节有效；取消标志或实例离场时注销。
- `platform` 提供水平圆形站立面，`offset_y` 默认 0，绝对值不超过 4096。两种交互的 `radius` 和采集点的 `height` 为 1..4096。平台跟随锚点，不自动搬运猎人。
- `view.signals` 的 `RM_GATHER_ACTIVE`、`RM_GATHER_SPENT` 反映现有节点状态；`RM_HUNTER_HIT` 表示确认命中当前主目标猎人，不代表满足拘束的全部条件。

### 本地单人搬运

在 `controller` 内添加 `"carry":{"radius":40}`，可选 `watch` 和 `offset_y`，范围同 `platform`。回调在允许拾取和维持搬运的帧设置 `RM_CONTROL_CARRY`。这表示**猎人搬运模组绘制的物件**，不是平台带着猎人移动。

- 仅限离线、队伍只有本地猎人、同一区域。收刀且在拾取球内时按 A 开始，松开再按 A 申请放下。武器出鞘、空中、已在搬运原版道具或使用道具选择器时不能拾取。拿起后可走出拾取范围。
- `view.signals` 中 `RM_CARRY_ACTIVE`、`RM_CARRY_RELEASING`、`RM_CARRY_RELEASED` 分别表示搬运中、放下动作中、到达放手帧。模组决定何时显示、隐藏或消耗该物件。移除控制标志或退场时清理本实例的搬运动作，不覆盖受伤动作，不分发道具或原版模型，不同步给远端。

## 三端逐帧回调

每个模组至多提交一批绑定 V1/V2 逐帧决策的内容。该批次须有至少一个 `controller.callback: true` 或非空的 `monster_overrides`，可同时提交其他内容。多个物种可在同一回调内按 `view.base.species` 区分。该批次使用回调入口，**不要再用 `register_content` 重复提交**。Lua 返回 `true`、C/WASM 返回 0 仅表示入队，最终结果看 `register_content` 日志。

### Lua 5.4 / LuaJIT

可直接调用 `rm.register_monsters_v2(json, think)`。若已用 `mhgu.lua`，则用下例，`monster` 是上面的行转成的 Lua 表。数组从 1 开始，例如首个关节的 X 为 `v.joint[1][1]`，但 `drop_watch` 等协议数值仍从 0 开始。常量用 `rm.` 代替 C 的 `RM_` 前缀。

```lua
mhgu.native_rows({monsters = {monster}}, function(v, out)
    if v.base.hp > 0 and v.base.move == 0 then
        out.flags = rm.CONTROL_GATHER + rm.CONTROL_PLATFORM
    end
    -- 返回可选动作号；nil 表示沿用动作图。
end)
mhgu.finalize()
```

### WASM (wasm32)

用 `-Iruntime -Isdk/runtime-mod/wasm` 编译。交换区须至少 4 字节对齐并且在整个模组生命周期内有效，**不要使用 `rmod_init` 的局部变量**。导出的签名是 `(i32) -> i32`，不是 Native 的双指针签名。

```c
#include "mod_native_content.h"
#include "rmod_wasm.h"
static RmMonsterExchangeV2 exchange;
// 在 rmod_init 中：return rm_register_monsters_v2(json, len, &exchange);
RM_EXPORT("rmod_monster_think_v2")
uint32_t think(RmMonsterExchangeV2 *x) {
    if (x->view.base.hp && x->view.base.move == 0)
        x->control.flags = RM_CONTROL_GATHER | RM_CONTROL_PLATFORM;
    return RM_MONSTER_DEFAULT;
}
```

### Native

动态查找 [mod_native_content.h](../runtime/mod_native_content.h) 中的 `rm_native_register_monsters_v2`，传入本次 `rmod_init` 的 API、JSON、长度与回调。旧 `rm_native_register_monsters_v1` 仍可选招，但没有 V2 控制输出。独立导出不修改 v17 或 v13 表。

```c
static uint32_t decide(const RmMonsterViewV2 *v, RmMonsterControlV2 *out) {
    const RmMonsterFrameV1 *f = &v->base;
    if (v->version != 2 || v->size != sizeof *v ||
        f->version != 1 || f->size != sizeof *f) return RM_MONSTER_DEFAULT;
    if (f->flags & (RM_MONSTER_RETIRED | RM_MONSTER_SUSPEND)) {
        // Stop sounds for f->instance. On RETIRED, also release its state.
        return RM_MONSTER_DEFAULT;
    }
    if (f->flags & (RM_MONSTER_SLAIN | RM_MONSTER_REACTION)) return RM_MONSTER_DEFAULT;
    if (f->move == 0 && (f->flags & RM_MONSTER_TARGET)) {
        out->flags |= RM_CONTROL_SPEED;
        out->speed = 1.1f;
        if ((f->flags & RM_MONSTER_END) && f->distance < 300.f) return 1;
    }
    return RM_MONSTER_DEFAULT;
}
```

### 共同约定

- Lua 得到帧副本和空的 `out` 表；WASM 得到 500 字节的 `view + control` 副本。Lua 出错或 WASM trap 时不采纳本次控制输出，回退到动作图。累计 3 次回调错误后宿主停用该模组的钩子和事件并回收其声音，其他模组仍可使用。
- 回调在游戏线程同步执行，只派发给成功登记该物种的活动模组。不要保留帧指针、阻塞或重入 GU。使用 `instance` 分开存状态，`SPAWN` 初始化，`RETIRED` 释放。`preserve_area: true` 在卸载时发送一次 `SUSPEND`，回到同一实例时发送 `ENTRY | AREA_CHANGED`。`SEEK` 表示受控循环或恢复段跳帧。
- V1 提供 104 字节的只读帧。V2 的只读视图为 436 字节，前缀与 V1 一致，另有每次清零的 64 字节控制输出。回调返回的普通动作号只在动作结束或达到 `interrupt` 时生效。`RM_MONSTER_DEFAULT`、无效号和终局号会交回动作图。
- `watch_joints` 最多 16 项。`joint_mask` 表示有效的世界坐标，`drop_watch` 索引该数组。`draw_mask`、`gate_mask` 限定要修改的绘制组和碰撞位。碰撞位 0 由 GU 断尾状态管理。`alt_zones` 可为各部位选择备用肉质。位移、怒态、速度、反应和断尾请求均由 GU 适配器检查后应用。
- 仅在未受伤的首次生成时接受初始生命请求。拘束引导还需要本怪物的已确认命中、猎人实际掉血和指定的倒地动作，且仅允许本地单人。骑乘挣扎只切换动作。检查捕获时先看 `CAPTURED`，同时存在用于 V1 的 `SLAIN` 标志。

## 独立音效与场景特效

- Native 动态解析 `rm_native_pcm_v1(api,cmd)`；WASM 导入 `rm_pcm_v1(cmd)`，按目标平台的 [mod_native_pcm.h](../runtime/mod_native_pcm.h) 编译，`samples` 是本模块内的指针。两者 `size` 都填最外层结构的大小，保留字段置零。
- Lua 用 `rm.pcm_v1{op=rm.PCM_STORE, page=0, samples=pcm}` 在初始化时复制二进制单声道 S16 字符串。播放时用 `rm.pcm_v1{op=rm.PCM_PLAY, actor=v.base.instance, page=0, count=#pcm/2, rate=48000, left=1, right=1}`。基本字段与扩展字段放在同一张表里，无需 `size`；`room` 最多两项，各自的 `delay_ms` 为 12 项数组，`send` 为两项数组。用 `rc == 0` 判成功，不要用 Lua 真值判断。

声音按模组和非零 `actor` 隔离，怪物可使用 `instance`。宿主在 GU 混音时钟上叠加前置左右声道，暂停时不推进，音频线程不回调模组。

| 命令 | 使用方式 |
|---|---|
| `STORE` | 初始化时复制单声道有符号 16 位样本。每页最多 4,194,304 个样本。不同模组可复用页号。 |
| `PLAY` | 激活后指定 `page,first,count`，偏移和长度按样本计。`rate` 为 4,000 至 192,000 Hz，`delay` 为 0 至 10 秒。左右线性增益为 0 至 4。 |
| `QUERY_SPATIAL`、`QUERY_MIX` | 用清零的基础结构分别查询。返回非零时退回已支持的操作。 |
| `PLAY_SPATIAL`、`UPDATE_SPATIAL` | 每个活动音源使用唯一的非零 `tag`。用短渐变更新左右声级和高低通频率，频率为零时旁路。更新返回 0 表示成功，1 表示已结束，负值表示无效。 |
| `SET_MIX`、`PLAY_MIX`、`UPDATE_MIX` | 可为单个实例配置双声道压限、前瞻与两路混响发送。`SET_MIX` 需零 `tag`。未分配到总线时可回退至移动声源。 |
| `SET_MIX_GUARDED` | 使用与 `SET_MIX` 相同的参数。叠加时根据剩余余量临时衰减当前总线。失败时可尝试 `SET_MIX`。 |
| `STOP` | 按 `actor,tag` 停止。`tag` 为零时释放该实例所有声部及总线。模组退出或初始化回退时回收采样页与播放状态。 |

宿主总上限为 96 页、96 个同时播放的声部、6 条实例总线。混响和压限仅处理该实例显式送入的声部。模组负责计算声源距离、方向和遮挡。

#### 叠加峰值保护 / Optional mix headroom

单独压限的音源与 GU 的打击声相加时仍可能超过满幅。可在激活后使用命令 11 `RM_PCM_SET_MIX_GUARDED`，结构仍为 `RmPcmMixConfigV1`。成功后照常使用 `PLAY_MIX` 和 `UPDATE_MIX`。旧宿主会拒绝新命令，可以用原参数重试 `RM_PCM_SET_MIX`。Lua 先检查 `rm.PCM_SET_MIX_GUARDED` 是否存在，WASM 与 Native 通过返回码判断。`QUERY_MIX` 只确认基础总线能力。

宿主先按原顺序混合 GU 和普通音源，再按槽位顺序加入开启保护的总线。每条受保护总线按样本同时检查 5.1 前置左右和立体声下混，左右联动降低增益，约 5 毫秒内恢复。已经混入的信号保持不变。这个功能不能修复原有失真，也不限制设备端的额外增益。

An isolated actor limiter can still overload the output when combined with game hits. After activation, pass `RM_PCM_SET_MIX_GUARDED` (11) in the existing `RmPcmMixConfigV1`. Continue with `PLAY_MIX` and `UPDATE_MIX` on success. On an older host, retry with `RM_PCM_SET_MIX`. Check for `rm.PCM_SET_MIX_GUARDED` in Lua. WASM and Native can use the return code. `QUERY_MIX` checks basic mixing only.

GU and ordinary sources retain their existing mix order. Guarded buses follow in slot order. Each protected bus checks both the front pair and stereo fold for every sample. Its channels share the reduction and recover in about 5 ms. This leaves previously mixed signals intact. It cannot repair existing clipping or protect against additional device gain.

场景图集与绘制同样适用于三端。Lua 用 `rm.scene_atlas_v1(w,h,rgba)` 注册 RGBA8 字符串，再用 `rm.scene_submit_v1(flags, vertices, depth_span)` 提交三角形，顶点依次为 `{x,y,z,w,u,v,rgba}`，前四项是齐次裁剪坐标。WASM 用 `rm_scene_atlas_v1`、`rm_scene_submit_v1` 或 `rm_scene_submit_indexed_v1`，Native 用 `rm_native_scene_atlas_v1`、`rm_native_scene_submit_v1`。图集每模组一张，返回 0 表示已复制，不保证当前帧存在可绘制场景。见 [SDK 限制](../sdk/runtime-mod/README.md)。

## 验证与限制

`make test-gu-content` 在合成环境验证注册、失败路径、交换结构、资源槽和报酬，包括 1 MiB / 512 行边界、私有死亡与查询回调、异常剂量调整和开场声明。还回放创建、主动选招、通道开关、重复片段标记、挂接清理、剥取点失效、动态 AI 版本上限与旧 SDK 接管、两路自定义包拒绝及重试。`make test-runtime-pcm` 使用合成样本。`make test-runtime-mod RM_WASM=1` 还会同时加载 [Native](../tests/native_monster_mod.c)、[Lua](../tests/lua_monster_mod.lua) 和 [WASM](../tests/wasm_monster_mod.c) 测试模组，检查回调路由、异常恢复、混音、场景提交与关停。`make test-native-abi` 检查结构布局。均无需游戏文件。

游戏中还需检查资源装载、受击和结算。首次绑定时遇到空动作槽、越界时间线、无效攻击表或形状组，会关闭该实例判定并记录 `monster id=... disabled`。只使用可信的本地模组。自动测试启动器可设置 `MHGU_QUICKHUNT_MONSTER_MOD` 为带回调的模组 ID，登记失败就留在城镇。选招只驱动本地拥有的活动实例，`DRIVE` 还会收到同区副本的更新。离线 ARM 回放用合成实例和替代的游戏函数验证分支；不能替代真实地图的碰撞、动作资源、任务结算及双机联机测试。
