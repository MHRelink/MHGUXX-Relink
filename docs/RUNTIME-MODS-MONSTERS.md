# Runtime Mods 大型怪物控制器 / Large monster controllers

For GU 1.4.0, a mod can add a motion graph to an independent large species. Register the graph in the ordinary startup batch or use an optional native callback for per-instance decisions. The game consumes converted GU resources. Source-game formats, assets, conversion tools and network replication are outside this API.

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

- 每个模组初始化时提交一次 UTF-8 JSON，整个批次限 65,536 字节，不含 NUL。纯数据图可通过已有的 Lua、WASM 或原生内容接口提交。只有需要逐帧回调的控制器才设置 `native: true`。
- `id` 为未占用的大型物种号，低 8 位非零，第 8 至 11 位表示子种，其余位为零。物种号和宿主分配的私有资源行号相互独立。
- `actor` 可以省略。`native` 对应原有的 `template`，沿用原版行为。`common` 与 `common_no_terrain` 使用通用大型怪物，后者相当于开启 `no_terrain`。`controller` 只适用于通用大型怪物，不能同时使用 `template` 或 `behavior: true`。
- `resource_template` 只继承原版资源，可以配合通用怪物控制器。`resources` 中的条目逐槽覆盖继承值。路径是 ARC 内不含扩展名的键，1 至 63 个 ASCII 字节，用反斜杠分隔，只允许字母、数字、下划线和连字符。
- `name` 是必填回退名。`names` 可按日、英、法、西、德、意、韩、繁中、简中提供最多 9 项，缺少或 `null` 的项使用 `name`。图标沿用 `atlas` 或 `texture`，也接受别名 `icon_tile`、`icon_texture`。没有继承来源和显式图标的控制器使用图块 0。

独立控制器至少需要[资源槽](../runtime/gu/bindings/src/monster/species/resources.rs) 0、4、30、32、33、34，分别用于本体、第一组动作、身体碰撞、基础参数、调参和部位数据。动作库 0 到 5 使用槽 4 到 9，动作库 9 使用槽 10。主攻击和形状表对应 26、28，副表对应 27、29。槽 35 为动作参数，36 保留。`detachable_tail` 还需要槽 1 的独立模型以及 46 至 50 的剥取资源。

## 动作、判定与奖励

| 字段 | 含义 |
|---|---|
| `moves` | 2 至 255 个节点。`id` 唯一且在 0 至 254。`initial` 为 0 至 126 的普通节点，`reaction` 是可选的受击节点。普通动作使用 GU 组 3，物理槽为 `128 + min(id,126)`。读取 `base.move` 区分共用物理槽的逻辑动作。 |
| `clip` | `bank * 256 + slot`，库号为 0 至 5 或 9，库内槽为 0 至 254。`first`、`end`、`interrupt` 使用动作采样帧。`speed` 为 0.01 至 8，默认 1。`blend` 为 0 至 120，默认 3。 |
| `turn`、`track`、`forward` | 每场景帧的最大转角以度为单位，朝向同区最近猎人。`track: true` 使用导入动作的位移轨，不能同时指定非零前进速度。 |
| `next`、`links` | 正常结束时，按顺序使用首个满足条件的 `to`，否则使用必填的 `next`。可按 `target`、距离 `min/max`、角度 `angle`、血量比例 `hp_gt/hp_le`、`enraged` 与百分比 `chance` 选择。 |
| `hits` | `start` 包含起点，`stop` 排除终点。`row` 必须小于 `attack_rows`，从 1000 起使用副表并减去 1000。`channel` 为 0 或 1。同通道重叠窗口必须通过 `require_mask` 与 `exclude_mask` 互斥。`power` 与 `reaction` 只能成对覆盖。 |
| `markers` | 在穿过 `at` 时设置 `bit`，范围为 0 至 31。每个动作的分支、判定和标记各限 64 条。 |
| `sustain`、`hold_frames` | 受控反应可指定 `[循环起点,释放起点]`。可选停留时间以模拟帧计。循环段禁用攻击，释放段可单独配置判定。 |
| `slain`、`captured`、`on_slain` | GU 负责终局。默认死亡动作为 `slain`，`captured` 按落穴、麻痹陷阱给出两个动作。动作上的 `on_slain` 为 `[起点,终点,死亡动作]`，终点不含在内。终局动作必须播到原生结束，不允许普通派生或 AI 主动进入。 |
| `encounter` | 可选的固定难度设定。`attack`、`defense` 是倍率。`flash`、`pitfall`、`shock` 按使用次数给出持续帧，最后一档复用。`riding` 为 `[初值,每次增量,上限]`，只调节原本已开放的骑乘。`boarding_frame` 需与 `reaction` 配合。 |

可用现有顶层 `rewards` 按物种和任务等级逐行定义捕获、破坏报酬。对于各等级共用一张表的物种，也可以在 `controller.rewards` 中写 `[{"slot":1,"parts":3,"items":[[60,1,17],[40,2,9]]}]`。两种写法不能覆盖同一物种的同一等级。简写通过同一套 GU 编译器生成 0 至 4 级报酬行。槽 0 为捕获，`parts` 为零。槽 1 至 5 在 `parts` 掩码选中的部位都破坏后上报一次。每个道具条目是 `[权重,数量,道具号]`，同组权重和为 100。

## 原生回调

动态查找 [mod_native_content.h](../runtime/mod_native_content.h) 中的 `rm_native_register_monsters_v1` 或 `rm_native_register_monsters_v2`。传入本次 `rmod_init` 的 API、JSON、长度与回调。它们与 `rm_native_register_content_v1` 共用一次入队机会。返回 0 表示排队成功，最终结果见 `register_content` 日志。注册时至少一个控制器必须设置 `native: true`。独立导出不修改 v17 或 v13 表。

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

- 回调在游戏线程同步执行，只派发给成功登记该物种的活动模组。不要保留帧指针、阻塞或重入 GU。使用 `instance` 分开存状态，`SPAWN` 初始化，`RETIRED` 释放。`preserve_area: true` 在卸载时发送一次 `SUSPEND`，回到同一实例时发送 `ENTRY | AREA_CHANGED`。`SEEK` 表示受控循环或恢复段跳帧。
- V1 提供 104 字节的只读帧。V2 的只读视图为 436 字节，前缀与 V1 一致，另有每次清零的 64 字节控制输出。回调返回的普通动作号只在动作结束或达到 `interrupt` 时生效。`RM_MONSTER_DEFAULT`、无效号和终局号会交回动作图。
- `watch_joints` 最多 16 项。`joint_mask` 表示有效的世界坐标，`drop_watch` 索引该数组。`draw_mask`、`gate_mask` 限定要修改的绘制组和碰撞位。碰撞位 0 由 GU 断尾状态管理。`alt_zones` 可为各部位选择备用肉质。位移、怒态、速度、反应和断尾请求均由 GU 适配器检查后应用。
- 仅在未受伤的首次生成时接受初始生命请求。拘束引导还需要本怪物的已确认命中、猎人实际掉血和指定的倒地动作，且仅允许本地单人。骑乘挣扎只切换动作。检查捕获时先看 `CAPTURED`，同时存在用于 V1 的 `SLAIN` 标志。

## 可选的原生音效

从 [mod_native_pcm.h](../runtime/mod_native_pcm.h) 动态解析 `rm_native_pcm_v1`。所有命令的 `size` 都是最外层结构大小，保留字段置零。声音按模组和非零 `actor` 隔离，怪物可使用 `instance`。宿主在 GU 混音时钟上叠加前置左右声道，暂停时不推进，音频线程不回调模组。

| 命令 | 使用方式 |
|---|---|
| `STORE` | 初始化时复制单声道有符号 16 位样本。每页最多 4,194,304 个样本。不同模组可复用页号。 |
| `PLAY` | 激活后指定 `page,first,count`，偏移和长度按样本计。`rate` 为 4,000 至 192,000 Hz，`delay` 为 0 至 10 秒。左右线性增益为 0 至 4。 |
| `QUERY_SPATIAL`、`QUERY_MIX` | 用清零的基础结构分别查询。返回非零时退回已支持的操作。 |
| `PLAY_SPATIAL`、`UPDATE_SPATIAL` | 每个活动音源使用唯一的非零 `tag`。用短渐变更新左右声级和高低通频率，频率为零时旁路。更新返回 0 表示成功，1 表示已结束，负值表示无效。 |
| `SET_MIX`、`PLAY_MIX`、`UPDATE_MIX` | 可为单个实例配置双声道压限、前瞻与两路混响发送。`SET_MIX` 需零 `tag`。未分配到总线时可回退至移动声源。 |
| `STOP` | 按 `actor,tag` 停止。`tag` 为零时释放该实例所有声部及总线。模组退出或初始化回退时回收采样页与播放状态。 |

宿主总上限为 96 页、96 个同时播放的声部、6 条实例总线。混响和压限仅处理该实例显式送入的声部。模组负责计算声源距离、方向和遮挡。

## 验证与限制

`make test-gu-content` 验证注册、失败路径、交换结构、资源槽和报酬。`make test-runtime-pcm` 使用合成样本。`make test-runtime-mod` 还会加载 V1 和 V2 原生测试库并验证所有权与关停。`make test-native-abi` 检查结构布局。均无需游戏文件。

游戏中还需检查资源装载、受击和结算。首次绑定时遇到空动作槽、越界时间线、无效攻击表或形状组，会关闭该实例判定并记录 `monster id=... disabled`。只使用可信的本地模组。自动测试启动器可设置 `MHGU_QUICKHUNT_MONSTER_MOD` 为原生控制器的模组 ID，登记失败就留在城镇。控制器只驱动本地拥有的活动实例，网络同步需要独立实现和测试。
