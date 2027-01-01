# Runtime Mods Native ABI V18 RFC（已接受：方案 B 分阶段）

- 状态：**Accepted / 已接受（方案 B，分阶段 B1 → B4；2026-12-31 依据 issue #85 评论与维护者设计定稿）**。**2026-12-31 续**：B4-min 核心协议/离线判定/状态机/离线测试已以纯 C 库落地；**B4-min 接线 Slice 1**（HELLO 经 LDN 虚拟网络 UDP 47360 收发、`MHGU_RM_HANDSHAKE=0` 开关、游戏线程 tick、B1.2b 身份/格式/lag 快照、`compatibility.json.handshake` 对象）已在 `feat/abi-v18-b4min-wiring` 落地（仅 Linux 无头/假传输验证；**B4-min 接线 Slice 2b/2c**（QUERY/ANSWER 门禁状态机、`FN_START`/`0x8c02a4`/XTH 中途加入拦截、`compatibility.json.handshake.last_gate`、单行提示）亦已在 `feat/abi-v18-b4min-gate` 落地，**仅离线**、`FN_START` 改后未再实机；逐项 UX/F1、`RMHS_MODE_JOIN` 接线、T14 双实例/真实联机、F_AUX、B2 格式 v2 仍待；**B4-min 门禁未达成**），见 [B4-min 核心证据](evidence/2026-12-31-abi-v18-b4min-core.md)、[B4-min 接线 Slice 1 证据](evidence/2026-12-31-abi-v18-b4min-wiring.md) 与 [B4-min 门禁 Slice 2b/2c 证据](evidence/2026-12-31-abi-v18-b4min-gate.md)。
- 决策记录：issue [#85](https://github.com/MHRelink/MHGUXX-Relink/issues/85) 公开协商 + 群内投票（B 通过）；维护者 2026-12-31 回复确定 B1 接口与分工。
- 基线：`b225ee2e`（`origin/master`）；实现分支/PR：`feat/abi-v18`、[PR #88](https://github.com/MHRelink/MHGUXX-Relink/pull/88)（draft，B1.1）。
- 相关文档：[Native ABI 政策](RUNTIME-MODS-NATIVE-ABI-POLICY.md)（逐字段契约与历史）、[API 参考](RUNTIME-MODS-API.md)（v18 能力/生命周期/三端入口）、[路线图](RUNTIME-MODS-ROADMAP.md)（U28–U33 状态）、[STATUS](RUNTIME-MODS-STATUS.md)（测试/验收）、[B1 证据](evidence/2026-12-31-abi-v18-b1.md)、[身份规则](RUNTIME-MODS-ABI-V18-IDENTITY.md)、[握手门禁](RUNTIME-MODS-ABI-V18-HANDSHAKE.md)、[注册表上限评估](evidence/2026-12-30-registry-limits.md)。

## 1. 决策记录

### 1.1 结论

采用的路线是**方案 B（分阶段）**，并采纳四位评论者的共同修正：

1. **先落 B1**（v18 最小表/能力查询/生命周期与就绪/环境查询）；**B4 的最小握手提前到 B2 新格式启用之前**（slamacraft、Akumi-xu、XiaoWoNiubBo 均明确要求）。
2. **至少先交付 B1**；U28/U29 分项推进；**U30 等有 headless/服务端运行时**后再做完整环境与入口分离。
3. **U28a**（8 个 catalog-only kind 的 host 侧 u32，不改公共 ABI/guest 格式）作为独立 PR 与 B1 并行/紧随——**已于 2026-12-31 独立交付**（[U28a 证据](evidence/2026-12-31-u28a-content32.md)；`0x0006 content32.catalog` = 1/1）；**U28b**（>0xffff 的 guest/存档/网络 ID）按具体案例再立项，`0x0003 content32` 保持 0/0 占位。
4. **U29 已实现（2026-12-31，仅离线验证）**：保留 WPN9 与旧 `register_icon(u8)`（`Weapon.icon` 仍 u8），新增 u16 链（host `content_kind` 128..65535 + `0x0004 icon16 = 1/1/0` + Lua `mhgu.lua` 按能力门控 + GU `ICONS`/`draw`/weapon_type/native `icon_slot` 全 u16）与独立单函数端点 `mhgu_register_icon_v2`（不新增 WPN10）；图标仍不落存档/网络。
5. **V18 最小表 = 992 → 1016 B**：只在 `last_error` 后追加 3 个指针，不预留 `reserved[N]`；`RmCapabilityQueryV1` 采用 **24 B 含 `flags`**（默认；如后续多数意见改为 20 B 再按政策走新结构，不在本 RFC 内静默改布局）。
6. **v17 视图固定 992 B**（不再用 `sizeof *api`），v13 固定 944 B；旧模组不改源码、不重编。
7. **就绪/状态查询不占第 4 个表指针**：用独立可选导出 `rm_mod_ready_v1` / `rm_mod_state_v1`，与 CDD“保留独立查询入口”一致；`RmHostApi` 保持 1016 B。
8. **能力查询回答“宿主是否提供接口/版本/是否实验性”**，不回答“子系统资源此刻是否可用”（后者由就绪状态/子系统自身报告；见 §7 与 CDD 的 Effekseer 资源库意见）。
9. **ABI 表与数据格式分别冻结**；预览期 ≥2 个 preview；v18 稳定后 v17 至少再保留一个完整发布周期。
10. 身份规则（逻辑键/归属/映射版本）与 B1.2 机器可读诊断：B1 交付规则设计（[身份规则](RUNTIME-MODS-ABI-V18-IDENTITY.md)）；**B1.2 报告部分、B1.2b 身份映射均已实现（Linux 无头；2026-12-31）**；effects owner 计数/回滚与 B4-min 握手仍未实现，见 §3/§8；B4-min 握手门禁设计见[握手门禁](RUNTIME-MODS-ABI-V18-HANDSHAKE.md)。

### 1.2 采纳的协商意见（摘要）

| 来源 | 关键意见 | 采纳结果 |
| --- | --- | --- |
| slamacraft（崛起大剑，B） | 先 B1、B4-min 握手在 B2 前；能力名/版本跨三端；缺必需能力在注册前报错、可选降级；注册与就绪分离（内容已登记/控制器绑定/可使用）；按实际启用协议与内容依赖判断握手；显式区分最低 18 与 17..18；旧端无握手保留旧组合；≥2 preview、ABI 与格式分开冻结 | 写入 §4/§5/§6/§9；U32 阶段与就绪、能力协商、握手门禁按此设计 |
| Akumi-xu（怪物移植/任务合集，B） | B1 先解决“柜台何时能出发”和身份归属；逻辑键/映射版本/owner；`mod_state` 失败阶段与原因；按任务实际依赖判断握手；原位测试与 Windows 实机场景 | 写入 §4.4/§4.5/§6；身份规则进入 [IDENTITY](RUNTIME-MODS-ABI-V18-IDENTITY.md)；B1.2 机器可读诊断 |
| XiaoWoNiubBo（源码核对） | U28 仅 2 个 kind 真需格式 v2；U28a host-only 先行；U28b 暂缓；U29 全链 16 处/图标不落存档与网络，WPN9 冻结；992→1016B 三指针；24B 含 flags；未声明仍 `{17,13}`；`v13/v17/v18` 动态报错；EFFECTS 动态 | 直接采纳为 B1 接口与矩阵；map 72 槽另开 issue、不并入 V18 首发 |
| CDD0321（Effekseer，B） | 普通版与启用版同为 v17/992B 但渲染能力不同；能力查询要带 flags/实验性；资源状态由子系统报告；v17 视图固定 992；特效 owner 失败回滚测试；未知可选能力降级、缺必需注册前报错 | `0x0005 render.effects` 动态能力 + 独立导出保留；§4.1/§7；effects owner 回滚列入验证矩阵（B1 自动化/Windows 真机边界见 §9） |

### 1.3 不做什么（B1 明确延后）

- 不改 u16/u8 guest 字段、存档、WID2/TAG、WPN9；U28a 是独立 host-only PR（不升 ABI）。
- 不实现 U30 服务端/headless 入口分离；`environment` 能力=1/1 只表示查询接口就绪（当前只报 client），不宣称 server 模式已实现。
- 不实现完整联机握手协议（B4 完整）；B4-min 只定义门禁与最小交换内容，具体承载随 B2/U31 设计落地（见 [HANDSHAKE](RUNTIME-MODS-ABI-V18-HANDSHAKE.md)）。
- 不做热重载；不承诺 `map` 72 槽（另开 issue）；不把既有实验性导出全部搬进主表（继续走 v17 独立导出/按名解析）。
- 不宣称 B1 已覆盖 Windows 实机、真实游戏、特效 owner 回收或联机双实例（见 §9 与证据）。

## 2. 目标与非目标

**目标**：为 U28–U32 提供稳定、可演进的 ABI 载体；统一能力发现；把生命周期阶段、就绪与失败原因做成三端可查询；**v17 模组零重编、零行为变化**；把“何时升 ABI、能力怎么发现、数据格式怎么并存、失败如何回滚”写成可验证的契约。

**非目标**：不重写 loader/注册器；不引入 Forge/MHguSDK 依赖；不改游戏原生表语义；不一次性冻结 v18/v2 格式（预览期 ≥2 个 preview）；不把未实机验证的项宣传为稳定。

## 3. 阶段与范围（B1–B4）

| 阶段 | 范围 | 状态（2026-12-31） | 前置/门禁 |
| --- | --- | --- | --- |
| **B1.1** | v18 最小表（1016 B，追加 3 指针）、能力查询（0x0001–0x0005 已宣告；0x0006 当时预留/提案，U28a 起 1/1；flags）、生命周期阶段钩子（native/Lua；WASM 只查询）、就绪/状态查询（`rm_mod_ready_v1`/`rm_mod_state_v1` + Lua/WASM）、环境查询（client）、manifest `requires_capabilities`/`optional_capabilities`、v17/v13 固定视图、协商/回退矩阵、测试/文档/证据 | **已合入（PR #88）**（Linux 无头验证；Windows/真实游戏/特效 owner 实机见 §9 未验证项） | 无（v17 基础设施已就绪） |
| **B1.2** | 身份规则落地（逻辑键/归属/映射版本）、机器可读扩展诊断报告（合并 `compatibility.json` schema，供兼容库与 RM-Tools 消费）；effects owner 计数/失败回滚 follow-up | **报告部分已落地并合入（2026-12-31，PR #89，Linux 无头验证）；U28a 已独立交付（PR #90）；B1.2b 身份映射已实现（2026-12-31，`feat/abi-v18-b12-identity`，Linux 无头验证）**：`compatibility.json` **schema 2**（`host`/`modules` 扩展/`hook_order`/`identity`/`resources` 静态子集/`formats` 静态当前值/`handshake:null`；schema-1 键全保留）；逻辑键/`mapping.json`/`mapping_version`/`digest`/`content_hash`/预留/逻辑键冲突/`identity` 完整视图，见 [IDENTITY](RUNTIME-MODS-ABI-V18-IDENTITY.md)、[COMPAT](RUNTIME-MODS-COMPAT.md) 与 [B1.2b 证据](evidence/2026-12-31-abi-v18-b12-identity.md)。**未做**：effects owner 计数/回滚、`identity.mapped`、`unresolved` 引用解析、迁移/孤儿清理/跨端合并工具 | B1.1 已合入；不阻塞 B4-min 设计 |
| **B1.2b** | 逻辑键声明（`content_meta.logical_key`）、`<runtime_mods>/.identity/mapping.json`（schema 1/`mapping_version`/`digest`）、`content_hash`、预留、逻辑键冲突（`RM_CONFLICT_IDENTITY`）、报告 `identity` 完整视图与顶层 identity/预留冲突行；effects owner 计数/回滚 follow-up | **身份映射部分已实现（2026-12-31，Linux 无头/CI；无 ABI/API/导出变化）**：`runtime/runtime_mod_identity.h`+`runtime_mod_identity.inc`、`runtime_mod.c`（claim/meta/init/shutdown）、`runtime_mod_report.inc`、`runtime_mod.h`（枚举 7）、`test_identity_mapping`；**未做**：effects owner 计数/回滚（Windows `EFFEKSEER=1` 构建）、`legacy_ids` 自动创建/迁移、孤儿清理/`unresolved`、F1 身份展示、跨端合并 | 无；B1.2 报告 schema 2 与 U28a 已在基线；真实游戏/Windows/Android/联机未实机 |
| **B4-min** | 最小联机握手门禁：B2 新格式（u32 内容 ID / WID3 / 存档 v4（提案）/ WPN10）启用前必须就绪；按本次任务/会话实际依赖判定 OK/DEGRADE/BLOCK；离线单人跳过；旧端无握手保留旧组合 | **核心已实现（2026-12-31，纯 C 协议库 + 离线测试）**：冻结 wire format（HANDSHAKE §3.3）、`rm_hs_eval*` 判定/聚合（§4.1）、peer/pending/ANSWER 缓存/限速/自过滤/开关解析（§5.3）、`tests/test_handshake.c`（1380 checks，`make test-handshake` 接入 `make ci`）。**接线 Slice 1 已实现（2026-12-31，`feat/abi-v18-b4min-wiring`；仅 Linux 无头/假传输）**：HELLO 经 LDN 虚拟网络 UDP 47360 广播/`vsock_deliver` 端口拦截、`MHGU_RM_HANDSHAKE=0` 开关、游戏线程逐帧 tick、B1.2b 身份/格式/lag 快照、`compatibility.json.handshake` 对象（未初始化/关闭后 `null`；禁用 `enabled:false`+空 peers；peer 映射/ABI/formats/lag/age/stats）；`tests/test_handshake_host.c`（472 checks，`make test-handshake-host` 接入 `make ci`）+ `test-runtime-mod` 3247/0 双后端（+77，`test_compat_report_handshake`）；见 [HANDSHAKE](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) §5.4/§7.1 与 [证据](evidence/2026-12-31-abi-v18-b4min-wiring.md)。**依赖/判定纯模块 Slice 2a 已实现（2026-12-31，`feat/abi-v18-b4min-deps`；仅 Linux 纯 C 离线）**：`runtime/mod_handshake_deps.{h,c}`（`content_meta` 顶层可选 `"online"` 解析、提供者快照查找、`D`/`F` 构建、`hit_settlement`、ANSWER 校验、answer-derived 判定与自检），`tests/test_handshake_deps.c`（739 checks，`make test-handshake-deps` 接入 `make ci`，valgrind 0/0），见 [HANDSHAKE](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) §4.4 与 [Slice 2a 证据](evidence/2026-12-31-abi-v18-b4min-deps.md)。**未做**：QUERY/ANSWER 发送/应答/超时重试、宿主/游戏拦截接线、门禁/UX/F1、F_AUX、真实双实例（T14）、真实游戏回滚/报告、B2 格式 v2。**B4-min 门禁未达成**（**接线 Slice 2b/2c 已实现（2026-12-31，`feat/abi-v18-b4min-gate`；仅离线、`FN_START` 改后未再实机）**：QUERY/ANSWER 门禁状态机、`FN_START (0x5bf934)` 出发拦截 + `0x5b7b94` 恢复 + `0x8c02a4` 兜底、XTH 中途加入 `phase=8`、`compatibility.json.handshake.last_gate` 与单行提示；`tests/test_handshake_host.c` 551 checks、`test-runtime-mod` 3280/0 双后端（+33）、`tests/test_handshake_gate.c` 326 checks（`handshake_gate.c` 无头模型测试），见 [HANDSHAKE](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) §5.5/§7.2 与 [证据](evidence/2026-12-31-abi-v18-b4min-gate.md)） | **必须先于 B2 新格式启用**；见 [HANDSHAKE](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) §7/§8.1 与 [B4-min 核心证据](evidence/2026-12-31-abi-v18-b4min-core.md)、[接线 Slice 1 证据](evidence/2026-12-31-abi-v18-b4min-wiring.md)、[依赖纯模块 Slice 2a 证据](evidence/2026-12-31-abi-v18-b4min-deps.md)、[门禁 Slice 2b/2c 证据](evidence/2026-12-31-abi-v18-b4min-gate.md)；**W2 明细日志（2027-01-01）**：`MHGU_RM_HANDSHAKE_LOG=1` 已补（仅离线，见 [evidence/2027-01-01-abi-v18-handshake-detail-log.md](evidence/2027-01-01-abi-v18-handshake-detail-log.md)） |
| **B2** | U28（32-bit 内容/实例 ID：U28a host-only 已独立交付；U28b 仅 >0xffff/guest 类）+ U29（u16 图标槽，已交付）+ **格式 v2**（guest 表/存档/WID2/TAG 或 WID3/存档 v4（提案）） | **U28a 已交付（2026-12-31 独立 PR，host-only；不改 ABI）**；**U29 已交付（2026-12-31 独立 PR，离线验证：u16 图标槽全链 + 独立端点 `mhgu_register_icon_v2`；WPN9 u8 保留；不改 ABI/导出/存档/网络）**；U28b/格式 v2 未实现，待具体需求与设计 | B4-min 门禁就绪；存档自动备份/迁移/回滚脚本；格式 v2 单独冻结 |
| **B3** | U30 环境/入口分离：阶段 1（`[mod] environment = client\|server\|both` 清单守卫与 SDK 校验）已落地；阶段 2（headless 游戏服务端入口、服务端禁 render/HUD/touch、`RM_ENV_SERVER`） | **已搁置 / 暂不推进（2027-01-01 决策）**：MHGU 为单机 + 中转联机架构（联邦服务端仅做房间/数据中转），无权威游戏逻辑服务端；保留 `RM_ENV_SERVER` 宏占位与阶段 1 客户端守卫，不建 headless 服务端 | —（不再作为 V18 里程碑） |
| **B4（完整）** | U31 完整握手：协议版本 + mod 清单摘要 + api/native_abi + 关键内容 ID + 拒绝/降级策略 + 双实例网络验证 | 未实现 | B2 格式与 B4-min；双实例测试环境 |

冻结节奏：

- **ABI 表**与**数据格式**分开冻结：B1 合入后 v18 表进入“预览”状态（字段只追加、不重排；未列出字段不得依赖）；B2 格式 v2 单独冻结；稳定前 ≥2 个 preview；v18 稳定后 v17 至少保留一个完整发布周期。
- 任何 B2/B3/B4 新增字段/结构都必须遵守 [Native ABI 政策](RUNTIME-MODS-NATIVE-ABI-POLICY.md) 的“末尾追加 / 新导出优先 / 旧视图固定 / 废弃保留两个 ABI 版本”。

## 4. 接口契约（B1.1）

头文件：[`runtime/mod_native.h`](../runtime/mod_native.h)（结构/函数表/导出）、[`runtime/mod_capabilities.h`](../runtime/mod_capabilities.h)（能力 ID 与 flags，三端共享）。三端入口的完整说明见 [API 参考](RUNTIME-MODS-API.md) 的 v18 节。

### 4.1 版本与视图

| 常量/结构 | 值/大小 | 说明 |
| --- | --- | --- |
| `RM_NATIVE_API_VERSION` / `RM_NATIVE_ABI_MAX` | `18` | B1 宿主最新表版本 |
| `RM_NATIVE_ABI_MIN` | `13` | 宿主仍支持的最旧视图 |
| `RM_NATIVE_ABI_V13_SIZE` | `944` | v13 固定视图（显式映射，非 v17 前缀） |
| `RM_NATIVE_ABI_V17_SIZE` | `992` | v17 固定视图 = v18 前 992 B 前缀 |
| `sizeof(RmHostApi)` | `1016` | 由 `runtime/runtime_mod.c` 的 `_Static_assert` 锁定；**不是**旧视图长度 |
| `capability_query` 偏移 | `992` | v18 追加第 1 个指针 |
| `lifecycle_register` 偏移 | `1000` | v18 追加第 2 个指针 |
| `environment_get` 偏移 | `1008` | v18 追加第 3 个指针 |

- v18 只追加 3 个指针，**不预留** `reserved[N]`；可增长性靠结构内 `size/version` + 能力 ID 稳定不复用 + 政策末尾追加。下一次需要表内字段时升 `RM_NATIVE_API_VERSION` 并继续末尾追加；旧视图长度必须显式固定（永远不要用 `sizeof *api` 构造旧视图）。
- **注意 old-view 长度 ≠ 新头 `sizeof`**：v17/v13 视图缓冲只有 992/944 B。用新头编译但声明只接受 v17/v13 的模组不要做
  `RmHostApi copy = *api;`（会按 1016 B 读越过旧视图）或直接访问 v18 追加字段；按字段访问/检查 `api->size`，需要整表拷贝
  或 v18 字段时声明含 18 的范围。旧二进制按旧头编译不受影响。
- `v17 view`：`version=17, size=992`，内容为 v18 表前 992 B（`build_api_v17` 只拷贝前 992 B 并改写头 8 B）。`v13 view`：`version=13, size=944`，按字段语义分段复制（去掉 v15–v17 新增的 6 个指针）；偏移由 `_Static_assert` 保护（`call_next@176`、`data_delete@600`、`guest_scan@912` 等）。
- 未声明 `native_abi_min/max`（且无导出）的模组候选固定为 `{17,13}`，**永远不会**拿到 v18；显式声明范围含 18 时才可能选 v18。

### 4.2 能力查询：`RmCapabilityQueryV1`（24 B）

```c
typedef struct RmCapabilityQueryV1 {
    uint32_t size;                // in: sizeof == 24
    uint32_t version;             // in: RM_NATIVE_CAPABILITY_V1 == 1
    uint32_t capability_id;       // in: RM_CAP_*（高 16 位子系统 | 低 16 位特性；稳定不复用）
    uint32_t supported;           // out: 1 可用 / 0 未知或不可用
    uint32_t capability_version;  // out: 从 1 起；不支持时 0
    uint32_t flags;               // in: 0；out: bit0 = RM_CAP_FLAG_EXPERIMENTAL
} RmCapabilityQueryV1;
```

- 表项：`int (*capability_query)(const RmHostApi *api, RmCapabilityQueryV1 *query)`。
- 成功返回 **0**（已应答，包含 `supported=0`）；参数非法返回 **-1** 并写 `last_error`：`api` 不属于当前执行模组/为空、`query==NULL`、`size < 24`、`version != 1`、入参 `flags != 0`。
- **能力 ID 表（2026-12-31；0x0001–0x0005 为 B1.1 宣告集，0x0006 自 U28a 起宣告为 1/1）**：

| ID | 宏 | supported / version / flags（v18 宿主） | 含义 |
| --- | --- | --- | --- |
| `0x0001` | `RM_CAP_LIFECYCLE_V1` | `1 / 1 / 0` | 生命周期回调（`RmLifecycleOpsV1`）+ 阶段/就绪查询 |
| `0x0002` | `RM_CAP_ENVIRONMENT_V1` | `1 / 1 / 0` | 环境查询（`RmEnvironmentV1`；当前 client，server/headless 留给 U30） |
| `0x0003` | `RM_CAP_CONTENT32_V1` | `0 / 0 / 0` | U28b 占位（>0xffff guest/存档/网络内容 ID）；未实现 |
| `0x0004` | `RM_CAP_ICON16_V1` | `1 / 1 / 0` | U29 已实现（u16 图标槽 128..65535；WPN9 `register_icon(u8)` 保留；独立端点 `mhgu_register_icon_v2`） |
| `0x0005` | `RM_CAP_RENDER_EFFECTS_V1` | 动态：宿主导出 `rm_native_effects_v1` 时 `1 / 1 / 0x1`（experimental）；否则 `0 / 0 / 0` | 区分“同为 v17/992 B 的普通版 vs 启用 Effekseer 的 build”；**不表示资源库此刻可用** |
| `0x0006` | `RM_CAP_CONTENT32_CATALOG_V1` | `1 / 1 / 0`（U28a 起宣告） | U28a：8 个 catalog-only kind（item/equipment/trait/monster/quest/map/recipe/custom）host 侧 u32；guest 绑定类仍 u16/u8；与 `0x0003 content32`（U28b 格式 v2，0/0）区分；见 [U28a 证据](evidence/2026-12-31-u28a-content32.md) |
| 其它/未知/0 | — | `0 / 0 / 0`（返回 0 已应答） | 未知能力按“不可用”处理；不得因未知 ID 报错或拒绝宿主 |

- 能力回答的是**接口是否存在、版本、是否实验性**，**不回答**“资源/子系统此刻是否可用”（如 Effekseer 资源库加载中/回收中、内容批次尚未 drain）；后者由 `rm_mod_ready_v1`/`rm_mod_state_v1`、子系统状态接口或独立导出（如 `rm_native_effects_v1` + 资源状态）回答。这是 CDD 与维护者明确拆开的两层。
- 既有 v17 独立导出（`rm_native_*_v1`、`rm_native_lookup`）继续保留、按名解析；**不搬进 1016 B 主表**，也不因 v18 出现而废弃。新能力优先走独立导出；稳定后若确需表内入口再按政策追加。
- 能力 ID 命名约定：高 16 位子系统、低 16 位特性；`0` 非法；分配后**永不复用**；新增 ID 只追加，不改变既有 ID 语义；未知可选能力允许降级，缺失必需能力在实例化前失败（§4.5）。

### 4.3 生命周期：`RmLifecycleOpsV1`（32 B）

```c
enum {
    RM_STAGE_PRE_REGISTER = 0,  // 初始/尚未开始加载
    RM_STAGE_REGISTER = 1,      // 加载器实例化 mods（init 期间）
    RM_STAGE_SETUP = 2,         // 全部 mod 已实例化，内容批次/注册结果尚在收尾
    RM_STAGE_READY = 3,         // 无待处理内容批次，可进入玩法
    RM_STAGE_SHUTDOWN = 4       // 关闭前触发；之后清理注册/关闭 mod
};
typedef void (*RmLifecycleFn)(const RmHostApi *api, void *user, int stage);

typedef struct RmLifecycleOpsV1 {   // 32 B
    uint32_t size;      // in: sizeof == 32
    uint32_t version;   // in: RM_NATIVE_LIFECYCLE_V1 == 1
    uint32_t stage;     // in: RM_STAGE_SETUP | READY | SHUTDOWN
    uint32_t flags;     // in: 0（保留）
    RmLifecycleFn fn;   // in: 回调
    void *user;         // in
} RmLifecycleOpsV1;
```

- 表项：`int (*lifecycle_register)(const RmHostApi *api, const RmLifecycleOpsV1 *ops)`。
- **只在 `rmod_init`（当前正在初始化的 native 模组）中注册**；其它时机（回调里、已激活/失败后、shutdown 中）返回 `-1`，错误 `lifecycle_register: only the initializing mod may register (during rmod_init)`。每次调用注册**一个**回调（一个 stage）；同一模组可多次调用；每个模组最多 **16** 个活动 stage hooks（`lifecycle register: too many stage hooks for this mod (max 16)`），全局最多 **256** 个（`lifecycle register: too many stage hooks (max 256)`）。
- 参数校验：`ops==NULL`、`size < 32`、`version != 1`、`flags != 0`、`fn==NULL`、`stage` 不属于 `SETUP/READY/SHUTDOWN` → `-1`，错误 `lifecycle_register: invalid ops (need size=32 version=1 flags=0, stage=setup|ready|shutdown, fn)`。`PRE_REGISTER`/`REGISTER` 不可注册回调（但查询阶段可见，见 §4.4）。`v1` 不提供显式 remove（需要再议；失败回滚/关闭时由宿主按 owner 自动清理）。
- **触发**：某个 stage 进入时（`set_stage` 仅在阶段变化时触发）按**注册顺序**调用该 stage 的所有活动 hooks；每个 hook **只触发一次**（触发前即失活）；回调内发生错误/异常不得破坏宿主状态（Lua 由 pcall 隔离并记日志；native 异常由平台/宿主既有崩溃归属处理，回调不应抛异常）。
- **清理**：`rollback`/失败初始化时，`remove_mod_bits` 按 owner 释放该模组尚未触发的 hooks（不调用）；`runtime_mods_shutdown` 先进入 `SHUTDOWN` 并触发 SHUTDOWN hooks，再 `stage_hooks_clear_all`，最后移除注册/关闭 mod。已触发过的 hook 不会重复；回调中再次进入同阶段/嵌套初始化不属于 v1 支持范围。
- **阶段序列（运行时）**：初始 `PRE_REGISTER` →（`runtime_mods_init` 开始，`load_plans` 之前）`REGISTER` →（全部已启用模组按序实例化，`rmod_init`/Lua/WASM 启动、内容批次入队）→ `SETUP` → 若 `runtime_mods_content_pending()` 为假立即 `READY`；否则在内容批次 drain/处理结束后进入 `READY`；关闭时 `SHUTDOWN`（触发 hooks），清理结束后重置为 `PRE_REGISTER`。阶段变化写日志 `[rm] lifecycle stage: <name>`。`SETUP` hooks 在进入 SETUP 时触发；`READY` hooks 在进入 READY 时触发。
- 说明：`SETUP` 时内容可能仍在队列中（`runtime_mods_content_pending()` 为真，等待游戏线程 drain/接受/拒绝），`READY` 才是“无待处理内容批次”的整体阶段；单个模组的可用性还要看 §4.4 的 ready 条件（控制器/风格 hooks/失败状态）。`READY` 进入后若后续内容批次被拒，不影响全局 `READY`，但该模组状态变为 `FAILED` 且 `rm_mod_ready_v1` 返回 0（见 §4.4）。
- **三端**：native 用 `lifecycle_register`；Lua 用 `rm.on_stage("setup"|"ready"|"shutdown", fn)` / `rm.stage_hook_remove(handle)`（回调 `fn(stage)`，`stage` 为 `"setup"|"ready"|"shutdown"` 字符串，与 `rm.stage()` 同格式；无参 `function() ... end` 忽略参数亦可用；仅 mod 初始化/加载期间可注册；同 16/256 上限；回调错误由宿主 pcall 捕获并记日志 `[rm:<id>] stage hook '<stage>' error: ...`，不中止宿主；错误文本如 `on_stage: stage must be 'setup', 'ready' or 'shutdown'`、`on_stage: callback function required`、`on_stage: only during mod init`；见 [API](RUNTIME-MODS-API.md)）；WASM B1 **不提供 stage hook 注册**，只提供查询导入（`rm_stage`/`rm_mod_ready`/`rm_mod_state`/`rm_capability_version`/`rm_capability_flags`），需按查询结果降级。

### 4.4 就绪与状态查询（独立可选导出）

不占 `RmHostApi` 第 4 个指针；随 v18 宿主提供，旧宿主缺失时按名解析不到即跳过（native: `rm_native_lookup`；Lua: `rm.mod_ready`/`rm.mod_state` 存在性；WASM: 需要新导入，旧宿主会拒绝该模块）。

```c
RM_NATIVE_EXPORT int rm_mod_ready_v1(const RmHostApi *api, const char *id);          // 1 就绪 / 0 否
RM_NATIVE_EXPORT int rm_mod_state_v1(const RmHostApi *api, const char *id, RmModStateV1 *out); // 0 ok / -1 invalid

enum {
    RM_MOD_STATE_ABSENT = 0,       // 未知/未安装/未出现在本次加载计划
    RM_MOD_STATE_REGISTERING = 1,  // 注册阶段或尚未 active
    RM_MOD_STATE_SETUP = 2,        // 已加载但整体/自身尚未 ready
    RM_MOD_STATE_READY = 3,        // 活跃且满足全部就绪条件
    RM_MOD_STATE_FAILED = 4,       // 加载/初始化失败、回滚完成、或内容批次被拒/适配器不可用
    RM_MOD_STATE_DISABLED = 5      // 已知但未启用（enabled.txt off/未 boot enabled）
};
typedef struct RmModStateV1 {      // 144 B
    uint32_t size;      // in: sizeof == 144
    uint32_t version;   // in: RM_MOD_STATE_V1 == 1
    uint32_t state;     // out: RM_MOD_STATE_*
    uint32_t stage;     // out: 当前全局 RM_STAGE_*
    char reason[128];   // out: 失败/拒绝原因（UTF-8，NUL 结尾；无则空串；超长按 UTF-8 边界截断到 ≤127B）
} RmModStateV1;
```

- **`rm_mod_ready_v1(api, id)`**：`api` 仅作上下文（实现忽略，可 `NULL`/任意）；`id` 为空/`NULL`/未知/未安装 → 0。返回 1 当且仅当该模组 `active && !failed && !rollback_done && 全局 stage == READY && style_hooks_ready && (!controller.version || controller_ready)`。也就是说：**内容已登记、控制器已绑定、可以使用**三者都满足才算 ready；`SETUP` 阶段、内容批次 pending、控制器未就绪、风格 hooks 未就绪、失败/回滚后都返回 0。内容批次被拒/适配器不可用时 `state=FAILED` 且 ready=0。
  - `style_hooks_ready` 在 `activate_content_callbacks` 中置位：无内容批次的模组在初始化末尾调用；有批次的模组在 `content_drain` 中**全部批次成功**后调用（同时置 `monster_ready`、有 controller 时置 `controller_ready`）。存在 pending 批次时它保持 false → 不 ready；批次被拒/适配器不可用时不调用 → 不 ready。
- **`rm_mod_state_v1(api, id, out)`**：`api` 忽略；`id` 为空/`NULL`、`out==NULL`、`out->size < 144`、`out->version != 1` → `-1`（不写 `out`）；否则返回 0 并写入（**未知但格式合法的 id** → `state=ABSENT`、`stage=当前全局阶段`、`reason` 为空）。`state` 映射：
  - 模组在本次加载列表中：`failed/rollback_done` 或内容批次 `rejected/unavailable` → `FAILED`；ready 条件成立 → `READY`；`stage == REGISTER` 或 `!active` → `REGISTERING`；其余 → `SETUP`（含 `stage==READY` 但 controller 未 ready、或内容批次仍 pending 的模组）。
  - 模组不在加载列表但已知（扫描/计划）：`failed` 或内容批次失败 → `FAILED`；未启用（`!enabled && !boot_enabled`）→ `DISABLED`；`REGISTER` 阶段 → `REGISTERING`；否则 `SETUP`。
  - 其它 → `ABSENT`。
  - `stage` = 当前全局阶段；`reason` 仅 `FAILED` 时填：优先已知诊断（`RmKnown.diagnostic`，如内容批次拒绝原因），否则取最近一次以 `<id>:` 开头的初始化错误；无则空串。
- 注：`SHUTDOWN` 阶段活跃模组未失败、非 `READY`，按映射为 `state=SETUP`、`ready=0`（测试 fixture 在 shutdown 回调内即断言此值）。
- **与内容批次的关系**：`runtime_mods_content_pending()` 只在仍有未处理的待注册批次时为真；`runtime_mods_content_drain` 处理完（接受/拒绝/适配器不可用）后，若处于 `SETUP` 则进入 `READY`。批次被拒的模组整体 `READY` 后仍是 `FAILED`/not ready，模组可据此阻止依赖它的菜单项/任务出发（Akumi 的“柜台确认”场景）。
- **Lua**：`rm.mod_ready(id)` → `true/false`；`rm.mod_state(id)` → 字符串 `"absent"|"registering"|"setup"|"ready"|"failed"|"disabled"`（失败原因/阶段通过 `rm.stage()` 与既有日志/诊断读取；v1 不返回 reason 字符串，详见 API）。
- **WASM**：`rm_mod_ready(id_ptr, id_len) -> i32`、`rm_mod_state(id_ptr, id_len) -> i32`（字符串一律 `(ptr,len)`；非法缓冲/未知 id → 0=absent/0=not ready；不写回原因；模块可结合 `rm_stage()` 与自身注册结果判断）。`rmod_wasm.h` 只声明导入并注释数值表，不定义 `RM_STAGE_*`/`RM_CAP_*` 宏（避免与 `-Iruntime` 头冲突；需要常量可 include `mod_capabilities.h`）。
- 已知边界：`reason` 不是完整诊断报告；**B1.2 报告部分**已把 ABI/能力/注册结果/安全 `reason` 码/hook 顺序/claim 归属（unkeyed）与资源计数统一进 `compatibility.json` schema 2（见 [COMPAT](RUNTIME-MODS-COMPAT.md) 与 [证据](evidence/2026-12-31-abi-v18-b12-report.md)）；依赖列表、逻辑键/映射、`effects_owners` 计数与 `identity.mapped` 待 B1.2b（[IDENTITY](RUNTIME-MODS-ABI-V18-IDENTITY.md) §4）。

### 4.5 环境查询：`RmEnvironmentV1`（16 B）

```c
#define RM_ENV_CLIENT 1u
#define RM_ENV_SERVER 2u   // 预留（U30）
typedef struct RmEnvironmentV1 {
    uint32_t size;     // in: sizeof == 16
    uint32_t version;  // in: RM_NATIVE_ENVIRONMENT_V1 == 1
    uint32_t mode;     // out: RM_ENV_CLIENT
    uint32_t flags;    // out: 预留（0）
} RmEnvironmentV1;
```

- 表项：`int (*environment_get)(const RmHostApi *api, RmEnvironmentV1 *out)`；成功 0，参数非法（`api` 不属于当前模组、`out==NULL`、`size < 16`、`version != 1`）→ `-1`（错误 `environment_get: invalid out (need size=16 version=1)`），不写 `out`。
- B1 只报告 `mode=RM_ENV_CLIENT(1)`、`flags=0`；`server` 值留给 U30，不宣称已实现。`flags` 预留给 U30 的 render/HUD/touch 能力位；在实现前必须为 0，调用方不得依赖未定义位。
- `environment` 能力=1/1 只表示**查询接口就绪**；判断“当前是 client 还是 server/headless”在 B1 恒为 client。U30 落地时 capability 版本/`mode` 语义按政策演进（不改变已有 client=1 值）。

### 4.6 Manifest 能力协商

`mod.ini` 的 `[mod]` 节新增两个可选键：

```ini
[mod]
requires_capabilities = 0x0001, 0x0002, 0x0005@1
optional_capabilities = 0x0005
```

- 语法：逗号/空格/制表符分隔的 token；每个 token 为 `ID` 或 `ID@MIN_VERSION`；ID 接受十六进制（`0x0001`）或十进制（`1`），值域 `1..0xffffffff`（C 侧 `strtoul(base 0)`，前导 `0` 按八进制；`rmod_check` 按相同规则）；`@N` 为 1..0xffffffff 的十进制最小能力版本（缺省 `1`）。每个列表最多 **16** 项；同一列表内重复 ID、空列表、格式错误、超长（≥512B 原始字符串）→ 清单解析失败，该模组加载失败（错误文本如 `bad capability id '...' (expected 0x.... or decimal)`、`bad capability version in '...' (expected id@N)`、`duplicate capability id 0x....`、`too many capability entries (max 16)`、`empty capability list`、`capability list too long`）。同一 ID 同时出现在 required 与 optional 时运行时允许（按 required 判定），`rmod_check` 仅 warning。
- 语义：能力满足 = `supported == 1 && capability_version >= min_version`。**必需能力不满足**：在实例化（`rmod_init`/Lua/WASM 启动）**之前**失败，错误 `missing required capabilities: 0x0001, 0x0005@1`（缺项按声明顺序列出）；该模组 `failed`、回滚、不会运行初始化。**可选能力不满足**：记日志 `[rm] <id>: optional capabilities unavailable: <tokens>`，允许加载并降级；模组自行用能力查询二次确认（`rm.capability`/`api->capability_query`/`rm_capability_version`）。
- 旧模组忽略新键（旧宿主也忽略未知 `[mod]` 键）；旧宿主本就无法运行依赖 v18 能力的模组，缺少新键/新查询时按既有 ABI 协商/可选导出降级。`requires_capabilities` 在旧宿主上**不会**被识别（旧宿主忽略该键），因此需要 v18 能力且必须硬失败的模组仍应声明 `native_abi_min = 18`（或对应导出）以避免旧宿主静默加载；见 §5 与 [API](RUNTIME-MODS-API.md)。
- 能力名：native 用数值 ID（`RM_CAP_*`）；Lua/WASM 共用同一 ID 表（`rm.capability(id)`/`rm_capability_version(id)`）；B1 不引入字符串能力名（issue 讨论中的“带版本的能力名”以稳定 ID + 版本表达；如后续需要别名，另立映射表，不改 ID 语义）。
- `rmod_check.py`：**error**（结构性错误）：空列表、非法 token、非法版本、同列表重复 ID、超 16 项；**warning only**：未知能力 ID、保留占位 `0x0003`（content32；`0x0004` icon16 自 U29 起为 v1）、`@min_version` 高于本宿主能力版本、同 ID 同时出现在 required/optional。已知能力表与 v18 一致（0x0001 lifecycle v1、0x0002 environment v1、0x0003 content32 保留、0x0004 icon16 v1（U29 起）、0x0005 render.effects v1 experimental/动态、**0x0006 content32.catalog v1（U28a 起）**）。warning 文本如 `needs reserved capability 0x0003 (content32) @1, this host provides v0 (...)` 或 `needs capability 0x0006 (content32.catalog) @2, this host provides v1 (...)`；`0x0006` 无版本或 `@1` 不再告警。运行时以宿主解析为准；旧 `rmod_check` 不认识新键时按未知键忽略（不报错）。具体报错文本以 `sdk/runtime-mod/rmod_check.py` 与 `tests/test_rmod_check.py` 为准。

### 4.7 协商矩阵与失败用例（native）

声明来源优先级：导出 `rmod_abi_min`/`rmod_abi_max` **高于** `mod.ini` 的 `native_abi_min`/`native_abi_max`；两者都没有 = 未声明。声明范围 `[req_min, req_max]`，候选按 **18 → 17 → 13** 降序并与范围求交；未声明候选固定 `17 → 13`（永不含 18）。

| # | `rmod_abi_min/max` 导出 | `mod.ini` `native_abi_min/max` | 候选/选择结果 | 说明 |
| --- | --- | --- | --- | --- |
| 1 | 无 | 无（未声明） | `17`（成功）/ `17→13`（仅当 v17 干净失败） | 旧模组默认；`17` 已注册宿主状态后失败则不重试 `13`，报错含 `not retrying older ABI` |
| 2 | 无 | `13..13` | `13` | 只接受 v13 的旧模组；加载 `v13 (size=944 declared)` |
| 3 | 无 | `17..17` | `17` | `v17 (size=992 declared)` |
| 4 | 无 | `17..18` | `18` | 最高共同版本；`v18 (size=1016 declared)`；二进制若在 18 上干净失败可继续试 17 |
| 5 | 无 | `13..18` | `18`（干净失败可降到 17/13） | 先试 18；如只认 17 的旧夹具（manifest 写宽 + 二进制在 18 干净拒绝）→ 17 成功（现有 `abi_case(17, "13..18", "17")`） |
| 6 | 无 | `18..18` | `18`；旧宿主无交集 → 明确报错 | 仅声明 18；旧宿主报 `v13 and v17`（或动态候选） |
| 7 | `18..18` | `17..17` | `18` | **导出优先**：导出压过 manifest（mode `218`） |
| 8 | `17..18` | `17..17` | `18` | 导出优先（mode `318`） |
| 9 | `17..18`（仅导出） | 无 | `18` | 未声明 manifest 也按导出范围；不会退回 17 |
| 10 | `13..17` | 无 | `17` | 范围内没有 18；选择最高共同版本 |
| 11 | `19..19` | 无 | 无交集：`no compatible native ABI: mod needs v19..v19, host supports v13, v17 and v18` | 动态列出宿主候选（mode `119` 断言含 `v13`/`v17`/`v18`） |
| 12 | `17..18`（或 manifest 含 18） | 无（或 `17..17`） | 先试 `18`；若 v18 初始化失败且已注册宿主状态/内容批次/控制器 → **不回退**，报错 `init failed after registering host state; not retrying older ABI (...): <原因>` | mode `418`；只有干净失败（无 hooks/events/settings/panels/patches/conflicts/claims/instances/guest blocks/guest slots/stage hooks/内容批次/控制器变化）才继续尝试下一候选 |
| 13 | `17..18` | 无 | 先 `18`，干净失败可试 `17`；已注册宿主状态后失败则不降 | 范围回退仅在无副作用时允许 |
| 14 | 声明非法（`min > max`） | — | 失败 `bad native ABI range vX..vY` | 加载前拒绝 |
| 15 | 无 | 无，且只接受 v13 的旧式 mod（`rmod_init` 对 v17 干净失败） | 先 `17` 失败 → 回退 `13` 成功 | 既有兼容路径保留（mode `13`/`113` 语义） |

失败用例补充：

- **v18 专属错误**：`18..18` 在旧宿主上无候选；新宿主错误串动态列出 `v13`/`v17`/`v18`（不是硬编码旧串 `v13 and v17`）。
- **已注册状态后失败**：`native_registration_count()` 统计 hooks/insns/settings/panels/events/patches/conflicts/claims/instances/guest blocks/guest slots/stage hooks（B1.1）；内容批次与控制器另行检查。存在任意残留 → 禁止换 ABI 重试（防止重复注册/重复分配/重复 stage hook）。v18→v17 与 v17→v13 两条回退路径都受此约束。
- **能力缺失**：必需能力不满足在实例化前失败（不算 ABI 回退场景）；可选能力缺失只记日志。
- **旧宿主缺少可选导出**：`rm_mod_ready_v1`/`rm_mod_state_v1`/v18 表字段均按名解析/按版本判断，缺失时跳过或回退到既有 `rm.mod_loaded`/自身状态；不因缺失而破坏 v17 模组。

## 5. 兼容红线（不可碰）

1. **v13 944 B / v17 992 B 视图与偏移不变**；v17 前缀 = v18 前 992 B；`RmHostApi` 永远只在末尾追加并升版本；不中间插入/重排/改签名/改已有字段语义。
2. **旧模组零重编**：未声明 ABI 的旧模组继续按 `{17,13}` 协商；v17 模组不自动升 18；只声明 17 不自动拿到 18；显式 `17..18`/`13..18` 取最高共同版本。
3. **副作用后禁止换 ABI 重试**：失败初始化若已留下宿主可见状态（尤其 stage hooks、内容批次、控制器、特效 owner 等），不重试旧视图；错误必须可读且指向声明范围/无副作用失败。
4. **禁止截断/回绕/静默重映射/静默改号**：u16/u32 边界与哨兵语义在 B2 设计中逐类核对（见 [注册表上限](evidence/2026-12-30-registry-limits.md) 与 [IDENTITY](RUNTIME-MODS-ABI-V18-IDENTITY.md)）；旧值/旧哨兵保留。
5. **旧存档可迁移 + 迁移前自动备份**；旧版不能安全回写时明确拒绝写入并给恢复方式；不静默丢弃/改号。
6. **保留旧 SDK、WPN9、原生图标槽 0..127**；U29 不破坏旧 `register_icon(u8)`/WPN9 布局。
7. **联机按实际依赖判断**：可选表现差异（Effekseer 刀光 vs 原生刀光）不阻止组队；关键协议/内容映射/存档格式不兼容才拦截受影响任务；旧端无握手时保留旧组合，绝不向它发送它无法解码的 v2 数据；离线单人不等握手。
8. **能力查询不承诺资源可用**：不能把“宿主提供 Effekseer 接口”当成“特效资源此刻可用”；资源就绪由子系统/就绪查询报告。
9. **v17 支持窗口**：v18 稳定后 v17 至少再支持一个完整发布周期（具体时长由发布节奏决定，见 §8/§10）。
10. **未验证不宣传为稳定**：Windows/真实游戏/Android/联机/存档迁移/特效 owner 回收等实机项未验证前只标“仅离线/待实机”；v18 与格式 v2 在 ≥2 个 preview 后才冻结。

## 6. 身份规则摘要（B1.2b 已实现；B2 迁移/格式仍未做）

完整规则见 [身份规则](RUNTIME-MODS-ABI-V18-IDENTITY.md)。要点：

- 在现有 `kind + 数字 ID` 与 `content_meta` JSON 之上引入**稳定逻辑键** `<mod-id>/<kind>/<local-key>` + `mapping_version`（**B1.2b 已实现**：`content_meta` 可选 `logical_key`；无 key 保持 unkeyed）；数字 ID 仍是运行时/guest 物理键；逻辑键用于跨加载顺序、停用/重启用、存档与联机比对（B1.2b 只做 host 映射/诊断，不触碰 guest/存档/网络/握手）。
- `owner` = 声明该逻辑键的模组（宿主判定，不信任 JSON）；宿主在 `<runtime_mods>/.identity/mapping.json` 记录 `logical_key ↔ (kind, id) ↔ mapping_version/digest/content_hash`；加载顺序不改变已映射身份；停用/卸载/重启后归属记录保留并继续预留（运行期释放物理 ID/claim；孤儿清理/迁移属 B2，未实现）。
- 冲突分两类：**数字 ID 冲突**沿用 first-claim-wins + `RM_CONFLICT_CONTENT_CLAIM`（映射预留的显式抢占同样记数字冲突，带 `reserved`/`key`）；**逻辑键冲突**（同 id 不同 key/owner、同 key 不同 id、legacy 预留）记 `RM_CONFLICT_IDENTITY` 并拒绝本次绑定，绝不静默改号/改映射；报告给出 key、双方 owner、id、mapping_version/digest。内容摘要更新（同 owner/key/id、`content_hash` 变化）视为本地新版本，不报冲突。
- 宽度分级：8 个 catalog-only kind（item/equipment/trait/monster/quest/map/recipe/custom）**已走 U28a host 侧 u32**（`0x100..0xffffffff`；`custom` `1..0xffffffff`；`0xffff` 保留显式/旧号语义）；guest 绑定类（weapon_piece/style_id/model_id/weapon_type）在 guest 记录/存档/WID2/TAG 仍是 u16，超过 0xffff 的 guest 类只在 U28b/格式 v2（WID3/新 `mAttr` 编码/存档 v4（提案；当前存档 `VERSION=2`、`PARAMETERS_VERSION=3` 已占用）/WPN10 或独立导出）处理；禁止截断/回绕/静默重映射。
- U28a 能力信号（已定）：`0x0003 content32` 保留给 U28b 格式 v2；U28a 新增并宣告 `0x0006 content32.catalog`（supported=1/version=1/flags=0），避免把 `0x0003` 置 1 却只支持 8 类。
- B1 先保留 `content32` 占位（0/0）；**U28a 已交付**（host 侧 catalog u32 + `0x0006`）；**B1.2 报告部分已落地并合入**（`compatibility.json` schema 2）；**B1.2b 已实现**逻辑键/`mapping.json`/`mapping_version`/`digest`/`content_hash`/预留/逻辑键冲突/报告 `identity` 完整视图（`unresolved` 恒 `[]`，不伪造）；effects owner 计数/回滚仍未实现；B2 实现格式 v2（U28b/U29）与迁移/回滚/孤儿清理/跨端合并。

## 7. 握手门禁摘要（B4-min，先于 B2）

完整设计见 [握手门禁](RUNTIME-MODS-ABI-V18-HANDSHAKE.md)。要点：

- **B2 新格式启用前必须先落 B4-min**：u32 内容 ID / WID3 / 存档 v4（提案；当前 `VERSION=2`/`PARAMETERS_VERSION=3`）/ WPN10 一旦跨端/跨存档使用，就必须先有最小握手/版本核对。U29 的 u16 图标槽只在定义 JSON 与注册期使用（不落存档/网络），不触发此门；其独立端点 `mhgu_register_icon_v2` 不依赖握手。
- 按**本次任务/会话实际依赖**判定（任务 ID、目标物种、地图提供者、关键行为协议、装备/报酬映射等），不要求两端全部模组清单/平台/native ABI 完全一致；可选表现差异（Effekseer vs 原生刀光）→ `DEGRADE` 回退，不拦；关键内容/协议/映射不兼容 → `BLOCK` 并指出冲突项；离线单人跳过握手；旧端无握手时保留旧组合，禁止发送其无法解码的 v2 数据。
- 判定结果 `OK / DEGRADE / BLOCK` 与缺失/冲突项需可诊断；双实例网络验证列入验证矩阵（§9）。

**实现状态（2026-12-31，接线 Slice 1 + Slice 2b/2c 后）**：B4-min **核心**（冻结 wire format、离线判定/聚合、peer/pending/ANSWER 缓存、限速/自过滤、开关解析与诊断摘要）已作为独立纯 C 库落地：`runtime/mod_handshake.h` + `runtime/mod_handshake.c`，离线测试 `tests/test_handshake.c`（`make test-handshake`，1380 checks；接入 `make ci`），详见 [HANDSHAKE §3.3/§4.1/§5.3/§7/§8.1](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) 与 [B4-min 核心证据](evidence/2026-12-31-abi-v18-b4min-core.md)。**接线 Slice 1** 已把 **HELLO** 接入 LDN 虚拟网络 UDP 47360（`vsock_host_open_udp/sendto/close` + `vsock_deliver` 端口拦截）、`MHGU_RM_HANDSHAKE=0` 开关、游戏线程 tick、B1.2b 映射版本/digest 与 LagCompensation 快照、`compatibility.json.handshake` 对象（未初始化/关闭后 `null`；运行时对象；禁用 `enabled:false`+空 peers）；`runtime/mod_handshake_host.{h,c}` + `runtime/net/handshake.c`、`tests/test_handshake_host.c`（472 checks，`make test-handshake-host` 接入 `make ci`）、`test-runtime-mod` 3247/0 双后端（+77）；不改 ABI（v18 1016 B）、导出（仍 69 项）、claim/identity 映射语义；详见 [HANDSHAKE §5.4/§7.1/§8.1](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) 与 [Slice 1 证据](evidence/2026-12-31-abi-v18-b4min-wiring.md)。**接线 Slice 2b/2c** 已把 **QUERY/ANSWER 门禁**接进宿主层（`rm_hs_host_gate_begin/poll/cancel`、750 ms 重试/1500 ms 超时、`NEED_RESOLVED` 回填、T12/T16/本机 v2 自拦）、`runtime_mods_handshake_providers/quest_online`，并在游戏侧挂 `FN_START (0x5bf934)` 出发拦截（取消走 `0x986a14`、`0x5b7b94` 置 `READY|DEPART` 恢复）、`0x8c02a4` 兜底、XTH 中途加入 `phase=8`，报告追加 `handshake.last_gate`；`tests/test_handshake_host.c` 551 checks、`test-runtime-mod` 3280/0 双后端（+33）、`tests/test_handshake_gate.c` 326 checks（`FN_START` 挂起/`BLOCK` 不写游戏对象、`FN_SEL_UPDATE` 恢复、`0x8c02a4` 兜底还原的模型级测试）；不改 ABI/导出/映射语义；详见 [HANDSHAKE §5.5/§7.2/§8.1](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) 与 [门禁证据](evidence/2026-12-31-abi-v18-b4min-gate.md)。**仅离线**：改到 `FN_START` 后的新二进制未再实机。**未做**：逐项门禁 UX/F1、`RMHS_MODE_JOIN` 接线、F_AUX、T14 双实例/真实联机、真实游戏回滚、B2 格式 v2；`handshake` 无本地 `mapping` 摘要/逐项 `missing[]/conflicts[]` 数组（仅 `last_gate.summary`）。**B4-min 门禁未达成，B2 格式 v2 仍不得启用。** **2027-01-01 W2 明细日志**（`feat/abi-v18-handshake-detail-log`，仅离线）已补 `MHGU_RM_HANDSHAKE_LOG=1` 逐事件日志（`test-handshake` 1388/0、`test-handshake-host` 613/0；默认关闭零输出；见 [HANDSHAKE §5.6](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) 与 [evidence/2027-01-01-abi-v18-handshake-detail-log.md](evidence/2027-01-01-abi-v18-handshake-detail-log.md)）；不改 ABI（v18 1016 B）/导出（73）/报告 schema（2）/wire format。

## 8. 回滚、所有权与特效 owner

- **既有回滚语义保留**：失败的 `rmod_init`/Lua/WASM 初始化要尽量无副作用；失败时宿主按 owner 撤回该模组本次注册（hooks/insns/events/settings/panels/patches/claims/instances/guest blocks/guest slots/内容批次/控制器/特效句柄/stage hooks），不得影响其它模组；v17→v13 与 v18→v17 的重试仅在无残留时允许（§4.7）。
- **B1 新增 stage hooks 的 owner 清理**：`remove_mod_bits` 调用 `stage_hooks_drop_owner`（未触发 hooks 直接移除并释放 Lua ref）；shutdown 开头 `set_stage(SHUTDOWN)` 触发已注册的 SHUTDOWN hooks，随后 `stage_hooks_clear_all` 释放剩余 Lua ref。
- **特效 owner（CDD 场景）**：`rm_native_effects_v1` 的客户端/资源句柄与 `native_registration_count()` 应把特效 owner 纳入统计，确保“A 取得特效 owner 后初始化失败”时：A 的资源按 owner 单独撤回、B 继续播放不受影响、最后一个客户端退出后资源库可正常排空、未完整回滚前禁止换 ABI 重试。**B1.1 状态**：`native_registration_count()` 已纳入 stage hooks/内容批次/控制器；**特效 owner 计数与失败回滚自动化测试明确不实现于 B1.1，列为 B1.2/U32 follow-up**（`runtime/effects` 是 Windows x64 `EFFEKSEER=1` 独立构建，需要 effects-build helper/导出；本机 Linux 默认构建不编译 effects，无法验证）。**B1.2/B1.2b 状态（2026-12-31）**：`host.effects` 仅报 `rm_native_effects_v1` 导出是否存在，`resources.effects_owners` 仍为 `[]`（owner 计数/回滚未实现，归 U32 follow-up；B1.2b 只交付身份映射，不含 effects owner）；B1/B1.2b 在证据与验证矩阵中记录该边界，不宣称已覆盖；CDD 提供的 Windows 普通版/启用版/旧插件/特效回收用例列入 §9 待验项。**U32 状态（2027-01-01，仅离线）**：`runtime/effects_owner.h` + `runtime/effects/owner_bridge.c` + `runtime/effects/owners.inc` 落地 effects owner 标签/计数/撤回桥：`F21Api.open()` 捕获当前 native mod 标签（`rm_effects_owner_set_host_tag`，宿主返回 `g_native_running`）；`native_registration_count()` 计入 `rm_effects_owner_state_count()`（活动 owner + 在途 staged job + committed F22 resident）；`init_native` 失败清理与 `remove_mod_bits` 按标签撤回（`rm_effects_owner_revoke_tag`）；报告 `resources.effects_owners` 按模组 id 分组 `[{"owner":"<id>"|"null","count":N}]`；`0x0004`/ABI/导出/报告 schema 不变。Linux 无头用真实 `mailbox.inc` 状态机（`tests/test_effects.cpp`）与假 ops（`tests/test_runtime_mod.c`）验证；**Windows `EFFEKSEER=1` 实机/真实 GPU/真实插件未跑**；无标签 owner（非 native 回调中打开）不被模组回滚撤回，committed resident 由渲染侧 `hot22` 在 GPU 用完后回收（期间 `state_count` 仍非零）。
- **能力/资源分离的所有权**：能力查询只读；环境查询只读；`rm_mod_ready_v1`/`rm_mod_state_v1` 只读；生命周期回调由注册模组 owner 所有；宿主不跨模组调用回调。
- **失败重试**：未完整回滚（`native_registration_count` 变化、内容批次/控制器已存在、特效 owner 未撤回）禁止换 ABI 或重复初始化；应在错误中说明并保留诊断（B1.2 报告 schema 2 提供模块 `reason` 安全码、`registration`/`identity.claims` 与 `resources` 计数；B1.2b 追加 `identity` 映射/逻辑键/冲突；自由文本仍在 F1/日志；effects owner 待后续）。

## 9. 验证矩阵与 owner

状态口径：`自动化` = Linux 无头/CI（`make ci` 等）；`实机/外部` = 真实游戏/Windows/Android/联机/存档迁移，未完成前不宣称稳定。owner 为建议分工，最终以 PR/issue 认领为准；当前 B1 PR 只完成“自动化”列中 Linux 可跑部分，其余为待办/外部验证。**认领与分工**：未完成项与可认领工作项（W1–W12，含 B4-min 剩余、U30、B2、平台实机、本地化）见 [V18 开发协作与认领指南](RUNTIME-MODS-ABI-V18-HELP-WANTED.md)。

| 验证项 | 自动化（Linux 无头/CI） | 实机/外部 | 建议 owner | 当前状态 |
| --- | --- | --- | --- | --- |
| v13 944 / v17 992 / v18 1016 布局、偏移、v17 前缀、v13 映射 | `tests/test_native_abi.c` 断言（含 `_Static_assert`）；`make test-native-abi` | Windows CI `check_host_symbols.py`（导出清单） | 维护者 | 自动化本 PR；Windows CI 待 CI 运行 |
| 旧插件/严格布局回归（Anime Toon、v17/v13 夹具） | `tests/native_abi_mod.c` modes 13/113/17/117/118/18/218/318/418/119；`test_runtime_mod.c` 协商矩阵 | Anime Toon 10.x、Eden Browser 0.6.x 等旧 DLL 实机加载 | CDD0321/维护者 | 夹具自动化本 PR；旧插件实机待办 |
| 能力查询矩阵（0x0001/0x0002/0x0003=0/0/0x0004（U29 起 1/1）/0x0005 动态 + 0x0006=1/1；非法参数） | `test_runtime_mod.c` capability 用例 + native/WASM/Lua 路径（Linux 下 0x0005 为 0/0；0x0004 与 0x0006 为 1/1/0；未知 0x9999 已应答 0/0） | 普通版 vs `EFFEKSEER=1` 启用版 Windows 实机（同为 v17/992B 的 v18 宿主能力差异） | CDD0321/维护者 | B1.1 自动化 + U28a 自动化（`0x0006`）；Windows 普通/启用版对照待办 |
| U28a catalog-only 32-bit 内容 ID（8 类 >0xffff 占号/元数据/列表/实例/自动分配/冲突释放；guest 绑定类仍拒绝 >0xffff；`0x0006`=1/1） | `test_runtime_mod.c::test_u28a_catalog_content32`（LuaJIT/Lua54 各 2906 checks/0 failures）；`native_content_mod.c`（native claim/meta/instance >0xffff）；`wasm_monster_mod.c`（WASM `rm_catalog_v1` 32-bit）；`native_abi_mod.c`/`native_v18_mod.c`/`wasm_v18_mod.c`（`0x0006`） | 无实机需求（不落 guest 表/存档/网络；无格式变化）；真实游戏回归仍属 V18 整体待办 | 维护者 | **自动化已交付（独立 PR，2026-12-31；仅 Linux 无头）**；见 [U28a 证据](evidence/2026-12-31-u28a-content32.md) |
| B1.2b 身份映射（逻辑键/`mapping.json`/`mapping_version`/`digest`/`content_hash`/预留/逻辑键冲突/报告 `identity` 完整视图） | `test_runtime_mod.c::test_identity_mapping`（LuaJIT/Lua54 各 3170 checks/0 failures；含独立 SHA-256 重算 digest/content_hash、文件字节精确比对、重启幂等、预留/自动分配、三类逻辑键冲突、预置 disabled/orphan、损坏/摘要不符/重复 → unavailable 且文件不变、保存失败创建/更新回滚、报告 mapped/unkeyed/numeric/identity、多 kind 排序）；`test_compat_report`/`test_compat_report_schema2` 更新空映射 `implemented:true` + `[]` digest；`make leak-runtime-mod` 0 errors/0 lost | 真实游戏/Windows/Android/联机双实例未验证；F1 映射展示、迁移/清理/跨端合并未实现 | 维护者/lead（Akumi 的旧号/换号工具、CDD 的 owner 场景属 B2/后续） | **自动化已实现（2026-12-31；仅 Linux 无头）**；见 [B1.2b 证据](evidence/2026-12-31-abi-v18-b12-identity.md) |
| 生命周期阶段/钩子（PRE→REGISTER→SETUP→READY→SHUTDOWN；hooks 只触发一次/顺序；失败不触发；rollback 移除） | `test_runtime_mod.c` stage 转换/钩子/回滚用例（native + Lua）；WASM 查询 | 真实游戏启动/任务过场阶段日志与菜单行为 | 维护者/slamacraft/Akumi-xu | 自动化本 PR；真实游戏阶段时机待验 |
| 就绪/状态（pending 内容→SETUP→READY；无内容 SETUP→READY；控制器/风格 hooks 未就绪；批次拒绝/失败原因；`rm_mod_ready_v1`/`rm_mod_state_v1`/Lua/WASM） | `test_runtime_mod.c` readiness/mod_state/manifest 用例 | Akumi-xu 柜台/任务合集实机（内容批次、控制器未就绪、失败阶段/原因） | Akumi-xu/维护者 | 自动化本 PR；实机待办 |
| Manifest 能力协商（缺失必需、可选日志、满足加载、旧模组忽略、非法清单） | `test_runtime_mod.c` + `tests/test_rmod_check.py` + `tests/test_rmod_list.py` | — | 维护者 | 自动化本 PR |
| 特效 owner 失败回滚（A 取得 owner 后失败、B 继续播放、最后客户端退出资源库排空、未回滚不换 ABI） | **U32 已离线覆盖（2027-01-01）**：`tests/test_effects.cpp`（真实 `mailbox.inc` + `owner_bridge.c`：A/B 标签 owner、revoke 只撤 A、B 继续播放、在途 staged 取消、最后 owner 后 `release()` 进入 drain；合成 EFKE 容器 + 模拟 READY）与 `test_runtime_mod.c`（假 ops：`native_registration_count` 计入 owner 状态阻断 ABI 回退、失败/卸载撤回标签、报告 `effects_owners` 分组排序） | Windows `EFFEKSEER=1` 真实启用版双插件/GPU 排空场景（CDD 提供） | CDD0321/维护者 | U32 离线自动化已补；Windows 实机仍待验 |
| 旧存档/迁移/回滚 | B2 设计后增加迁移/回滚脚本与夹具 | 蛮颚龙/秘传珠旧号保留、冲突定位、存档回滚（Akumi-xu）；多 mod 混装 | Akumi-xu/维护者 | B2 前置；本 PR 不涉及格式变更 |
| 联机兼容（B4-min/完整） | **B4-min 核心已离线覆盖**：`tests/test_handshake.c`（1380 checks；wire format 黄金字节/畸形矩阵、T1–T13/T15/T16 离线等价、3/4 peer 聚合、缓存 TTL/离开/requery、限速/自过滤/开关、端到端 HELLO/QUERY/ANSWER 字节流；`make test-handshake` 接入 `make ci`）；**接线 Slice 1 已离线覆盖**：`tests/test_handshake_host.c`（472 checks；HELLO 2 s 节奏/变化立即重发/离线/开关/peer 表/TTL/限速/畸形/日志/报告 `null` 或对象/禁用）+ `test_compat_report_handshake`（真实报告导出路径，`test-runtime-mod` 3247，+77）；**接线 Slice 2b/2c 已离线覆盖**：`tests/test_handshake_host.c` 551 checks（+79；假 2/3 节点内存回环驱动 QUERY/ANSWER 门禁：T12、T2/T3 重试与超时 legacy、T7/T8/T10/T11、本机 v2 自拦、join `NEED_RESOLVED` 回填、T13 3 peer 聚合、T16 关闭开关、`last_gate` 报告）+ `test_handshake_providers_and_gate`（`test-runtime-mod` 3280，+33）；**游戏侧钩子模型级覆盖**：`tests/test_handshake_gate.c`（326 checks；把真实 `runtime/hle/handshake_gate.c` 编进无头桩：`FN_START` 透传/挂起/`BLOCK` 返回 0 且不写游戏对象、`FN_SEL_UPDATE` 重入 `FN_START` 并置 `READY|DEPART`、`0x8c02a4` 兜底 `depart_cancel_restore`），**非真游戏**；均假 ops/假发送，**无真实 socket/双实例/游戏** | Windows 双实例（slamacraft 大剑回归、旧端混房、单端停用、跨武器观察、换区重聚、退房清理、客机上报/HP 核对）；Akumi-xu 四组用例；Ryu/room crossplay UDP + F_AUX 回退（T14） | slamacraft/Akumi-xu | **B4-min 核心 + 接线 Slice 1 + 接线 Slice 2b/2c 仅离线/假传输验证（2026-12-31）**；逐项门禁 UX/F1、`RMHS_MODE_JOIN` 接线、T14 双实例/真实联机、F_AUX、真实游戏回滚（`FN_START` 改后未再实机）未做；**B4-min 门禁未达成**；完整 B4 未实现 |
| Windows x64 / Android ARM64 对等 | CI 构建/COFF/导出检查 | CDD0321 Windows 普通/启用版 + 旧插件；Akumi-xu RP5 Android ARM64；slamacraft Windows 双实例 | 各贡献者 | 本 PR 未在 Windows/Android 实机运行（无环境）；列为待验 |
| 文档/链接/工具链 | `docs-links`、`test-rmod-sdk`、`rmod_check`/`rmod_list` 示例 | — | 维护者 | 本 PR 运行并记录于证据 |

测试命令与结果：见证据 [`evidence/2026-12-31-abi-v18-b1.md`](evidence/2026-12-31-abi-v18-b1.md)、[`evidence/2026-12-31-abi-v18-b12-report.md`](evidence/2026-12-31-abi-v18-b12-report.md)、[`evidence/2026-12-31-abi-v18-b12-identity.md`](evidence/2026-12-31-abi-v18-b12-identity.md)、[`evidence/2026-12-31-abi-v18-b4min-wiring.md`](evidence/2026-12-31-abi-v18-b4min-wiring.md) 与 [STATUS](RUNTIME-MODS-STATUS.md)。本 RFC 不写死测试计数，避免与 STATUS 漂移。

## 10. 时间线与冻结节奏

| 时间/节点 | 事项 |
| --- | --- |
| 2026-12-31 | issue #85 协商 + 维护者回复 B1 设计；`feat/abi-v18` 实现 B1.1（v18 表/能力/生命周期/就绪/环境/manifest/测试/文档/证据）；U28a 可独立 PR 并行 |
| 2026-12-31 | B1.1 合入 master（`e419fd0a`）；**U28a 独立交付**（8 个 catalog-only kind host 侧 u32、`0x0006 content32.catalog`=1/1/0）；**B1.2 报告部分**（`compatibility.json` schema 2，PR #89）；**B1.2b 身份映射**（逻辑键/`mapping.json`/`mapping_version`/`digest`/`content_hash`/预留/逻辑键冲突/`identity` 完整视图，PR #92；无 ABI/导出变化）；**B4-min 核心**（纯协议库 + 离线判定/状态机/离线测试，PR #91；未接线，B4-min 门禁未达成）；**B4-min 接线 Slice 1**（`feat/abi-v18-b4min-wiring`：HELLO UDP 47360 传输、`MHGU_RM_HANDSHAKE=0` 开关、游戏线程 tick、B1.2b 身份/格式/lag 快照、`compatibility.json.handshake` 对象；`tests/test_handshake_host.c` 472 checks + `test-runtime-mod` 3247/0；仅 Linux 无头/假传输）；**B4-min 接线 Slice 2b/2c**（`feat/abi-v18-b4min-gate`：QUERY/ANSWER 门禁、`FN_START`/`0x8c02a4`/XTH 中途加入拦截、`handshake.last_gate`；`tests/test_handshake_host.c` 551 checks + `test-runtime-mod` 3280/0；仅离线、`FN_START` 改后未再实机；逐项 UX/T14 未做，门禁未达成） |
| B1.2 之后 | 预览验证：旧模组/v17 回归、能力协商、失败回滚；**effects owner 计数与回滚**；**B4-min 后续接线与联机验证**（逐项门禁 UX/F1、`RMHS_MODE_JOIN` 接线、F_AUX、真实游戏回滚/报告、T14 双实例；HELLO/QUERY/ANSWER 门禁/出发与中途加入拦截/报告已按 Slice 1 + Slice 2b/2c 离线落地但 `FN_START` 改后未再实机，**先于 B2 新格式启用**）；映射迁移/孤儿清理/跨端合并工具（B2/后续）；B2 格式 v2（U28b/U29 按需求）→ B3 U30 → B4 完整握手 |
| B2（U28/U29 + 格式 v2） | U28a 已交付；**U29 已交付（2026-12-31，u16 图标槽全链 + 独立端点，仅注册期）**；U28b/格式 v2（WID3/存档 v4（提案）/WPN10 等）**单独冻结**；迁移/备份/回滚 + 双实例验证 |
| B3（U30） | **阶段 2 已搁置（2027-01-01）**：单机 + 中转服架构无需权威 headless 游戏服务端；阶段 1 清单守卫已落地，`RM_ENV_SERVER` 保持预留常量 |
| B4（完整 U31） | 协议版本/清单摘要/内容 ID/拒绝降级 + 双实例网络验证 |
| 预览期 | ≥2 个 preview；每轮验证旧二进制/能力协商/失败回滚、混装/切区/联机降级（CDD 建议） |
| 冻结 | ABI 表与数据格式**分别**冻结；v18 稳定后 v17 至少保留一个完整发布周期；冻结前未实机项不标稳定 |

## 11. 开放问题（仍待定/待验证）

1. **`RmCapabilityQueryV1` 20 B vs 24 B**：已按 24 B（含 flags）定稿；若后续多数意见要求 20 B，不得改现有结构，只能作为新版本/新能力出现（当前无计划）。
2. **能力 ID 别名/字符串名**：B1 只用数字 ID；三端共用的字符串能力名是否需要在 U28/U29 前引入（映射表/工具链），待生态需求。
3. **生命周期 hook 的顺序/跨模组保证**：当前按注册顺序、每 hook 一次、每模组最多 16/全局 256；是否需要显式优先级/阶段内排序、`v2` 是否提供显式 remove/重注册，待真实模组（如任务合集+怪物多阶段）反馈。
4. **`READY` 的全局性 vs 按模组**：当前 `READY` 是“无待处理内容批次”的整体阶段，模组级 ready 由 `rm_mod_ready_v1` 判定；若真实场景需要“按内容批次/按任务依赖”的细粒度就绪，需在 B1.2/B2 定义（Akumi 的依赖就绪后再开放任务）。
5. **特效 owner 计数与资源库状态（owner 计数已定，2027-01-01）**：已采用宿主内部桥 `runtime/effects_owner.h`（`RmEffectsOwnerOpsV1` 由 `mailbox.inc` 静态注册；非 EFFEKSEER 构建为空实现、不改导出/ABI）：`F21Api.open()` 以当前 native mod 为标签，`native_registration_count()` 计入活动 owner + 在途 staged job + committed resident，失败/卸载按标签撤回，报告 `resources.effects_owners` 分组输出。**未定**：面向插件的“资源加载中/回收中”状态查询（能力查询不回答资源状态；是否需要独立 `rm_native_effects_status_v1`）与 Windows 实机验证，仍待 CDD 与维护者确定。
6. **U28b 触发条件与语义**：何时确有 >0xffff 需求；`content32` 的宽度/哨兵/与 u16 旧值共存；WID3/`mAttr` 新编码/存档 v4（提案；见 [IDENTITY](RUNTIME-MODS-ABI-V18-IDENTITY.md) §3.2）的迁移/回滚细节（Xiao 指出 style 仅 16 位、`WID2` 24B 已满，工作量约 U29 5–10 倍）。**U28a 已定/已交付**：新增 `0x0006 content32.catalog`=1/1/0，`0x0003` 留给 U28b；catalog-only host 侧 u32 不动 ABI/guest 格式。
7. **U29 接口选型（已定，2026-12-31 实现）**：采用独立单函数服务端点 `mhgu_register_icon_v2`（magic `ICN2`，`u16` 槽），不新增 WPN10；WPN9 布局与 `register_icon(u8)` 不变（旧外部模块影响为零）；GU 内部 `ICONS`/`registered`/`available`/`draw`/`room_icon`/`member_weapon`/`equipment` 与 `Presentation.icon`、`Entry.icon`、trade/guild/manual 展示改 u16，`Weapon.icon` 仍 u8（有效槽由 `Entry.icon` 携带）；旧模组（slots 128..255）行为不变。
8. **U30 环境/入口（已定案搁置阶段 2，2027-01-01）**：阶段 1 `[mod] environment = client|server|both`（默认 `client`）清单守卫与 SDK 校验已落地（PR #135）；因 MHGU 本质为单机游戏且联机服务端（含联邦服）仅为房间/数据中转、不承载权威游戏逻辑，**headless 游戏服务端入口与 `RM_ENV_SERVER` 实施已搁置**，仅保留 ABI 预留常量与 `environment_get()` 报告 `RM_ENV_CLIENT`。
9. **U31 握手承载与内容**：LDN 包/独立通道、交换哪些摘要/关键 ID、拒绝/降级 UX、是否参与单人、双实例测试方法；B4-min 的 `OK/DEGRADE/BLOCK` 判定表与 B2 格式激活顺序（见 [HANDSHAKE](RUNTIME-MODS-ABI-V18-HANDSHAKE.md)）。
10. **身份规则细节**：B1.2b 已定/已实现：`local` 正则、owner 由宿主判定、`mapping.json` 路径/schema/canonical digest、`mapping_version` 单调 +1、预留（id+legacy，任意 status）、显式/自动分配规则、逻辑键冲突诊断、停用/重启用保留预留、报告有效状态；**仍未定**：存档回滚/迁移工具与映射备份、旧固定号/未写 key 内容如何补 key、跨端映射合并/恢复、孤儿清理入口、`content_hash` 是否纳入资源/定义文件（见 [IDENTITY](RUNTIME-MODS-ABI-V18-IDENTITY.md) §7）。
11. **`map` 72 槽**：按 Xiao 建议另开 issue，不并入 V18 首发；与 U29 的关系另行跟踪。
12. **实机验证资源/owner**：Windows 双实例/普通版 vs 启用版/旧插件/Android ARM64/真实游戏阶段的负责人与时间窗；v17 支持窗口“至少一个完整发布周期”的具体起止；B1.2/B4-min 的排期与是否与 U28a 并行。
13. **B1.2 诊断报告 schema**：已定/已实现：同一文件 `compatibility.json` 升 **schema 2**（`mhguxx-rm-compat`，加法扩展；schema-1 键全保留；消费者按 markers 校验并容忍未知字段）；B1.2b 在 schema 2 内补全 `identity`（逻辑键/`content_hash`/`digest`/`status`/`conflicts`）并扩展顶层 `conflicts`（`identity` 行、预留 `content_claim` 的 `reserved`/`key`），不升 schema；见 [COMPAT](RUNTIME-MODS-COMPAT.md)、[B1.2 证据](evidence/2026-12-31-abi-v18-b12-report.md)、[B1.2b 证据](evidence/2026-12-31-abi-v18-b12-identity.md)。**仍待后续**：`identity.mapped`、`unresolved` 语义、`formats` 在 B2 的字段形状、`handshake` 的 `mapping/quest/verdict/missing/conflicts`（QUERY/ANSWER 未实现）、`handshake.peers` 脱敏（Slice 1 已输出明文虚拟 IP/instance/映射摘要）、是否需要独立文件或额外汇出开关（当前无）。

## 12. 参考

- [Native ABI 政策](RUNTIME-MODS-NATIVE-ABI-POLICY.md)（v17/v13 冻结、v18 逐字段布局、协商/回退、独立导出）
- [API 参考](RUNTIME-MODS-API.md)（v18 能力/生命周期/就绪/环境/manifest/Lua/WASM；U28–U33 状态）
- [路线图](RUNTIME-MODS-ROADMAP.md)（B1 交付/部分状态与 U28–U33）
- [STATUS](RUNTIME-MODS-STATUS.md)（测试/验证计数，权威）
- [B1 证据](evidence/2026-12-31-abi-v18-b1.md)（本次交付、测试命令/结果、限制）
- [U28a 证据](evidence/2026-12-31-u28a-content32.md)（catalog-only 32-bit 内容 ID：范围/限制/测试）
- [B1.2b 身份映射证据](evidence/2026-12-31-abi-v18-b12-identity.md)（逻辑键/`mapping.json`/预留/逻辑键冲突/报告 `identity`：样本、测试、限制）
- [身份规则](RUNTIME-MODS-ABI-V18-IDENTITY.md) / [握手门禁](RUNTIME-MODS-ABI-V18-HANDSHAKE.md)
- [V18 开发协作与认领指南](RUNTIME-MODS-ABI-V18-HELP-WANTED.md)（现状、W1–W12 可认领项、离线验证命令、红线、评审清单）
- [多语言支持与翻译指南](LOCALIZATION.md)（宿主菜单语言表/回退/随包字体/新增语种步骤）
- [注册表上限评估](evidence/2026-12-30-registry-limits.md)、[加载器依赖/诊断](evidence/2026-12-30-loader-deps-diagnostics.md)
- issue [#85](https://github.com/MHRelink/MHGUXX-Relink/issues/85)（协商记录与维护者 2026-12-31 回复）
