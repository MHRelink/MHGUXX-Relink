# Runtime Mods ABI V18：最小联机握手（B4-min，B2 新格式前置门禁）

- **实机进展（2027-01-02）**：Windows x64 原生 LDN 双实例已验证出发拦截、换任务、看板不匹配拦截和启动时关闭握手，详见 §7.4。下文旧切片的未测项以当时为准；跨环境联机和旧端混房等仍待验证，B4-min 未整体验收，B2 格式 v2 仍关闭。
- 接线 Slice 2b/2c 时点：**核心协议/离线判定/状态机/离线测试已实现；接线 Slice 1 已接入真实 LDN 虚拟网络 UDP 47360 的 HELLO 收发、`MHGU_RM_HANDSHAKE=0` 开关、游戏线程 tick、`compatibility.json.handshake` 对象与 B1.2b 身份/格式/LagCompensation 快照；接线 Slice 2b/2c（2026-12-31，`feat/abi-v18-b4min-gate`）已接入 QUERY/ANSWER 门禁状态机（发送/重试/超时/回填/聚合）、`FN_START (0x5bf934)` 出发拦截与 `0x5b7b94` 恢复、`0x8c02a4` 兜底、XTH 中途加入 `phase=8` 门禁、`compatibility.json.handshake.last_gate` 与单行提示**；**仍是离线/无头验证（Linux 无头 + 假传输 + 纯 C/主机测试）**：改到 `FN_START` 后重新编译的二进制未再实机（`BLOCK` 后可移动/换任务、`OK` 恢复进图、XTH `mode=midjoin`、实机回滚均未验证），逐项对话框/F1 面板、`RMHS_MODE_JOIN` 接线、T14 双实例/真实联机、F_AUX、effects owner 整合未做；**B4-min 门禁未达成**。B4-min 是 **B2 新格式启用前的门禁**：在它落地并通过双实例验证之前，不启用 `>0xffff` 的 guest 内容 ID、`WID3`/新 `mAttr` 编码、新的存档内容版本、`WPN10`/u16 图标槽等跨端或跨存档格式（见 [身份规则](RUNTIME-MODS-ABI-V18-IDENTITY.md) §3）。**已冻结**：§3.3 的 wire format（core v1）与 §4.1 的判定口径、§5.4 的 Slice 1 接线行为、§5.5 的 Slice 2b/2c 门禁行为；**2027-01-01 W2 明细日志**（`feat/abi-v18-handshake-detail-log`；仅离线）已实现 `MHGU_RM_HANDSHAKE_LOG=1` 逐事件明细日志（见 §5.6）；后续 W1–W3 的接线、逐项提示和可选 F_AUX 进度见[工作项清单](RUNTIME-MODS-ABI-V18-HELP-WANTED.md)。
- 依据：issue [#85](https://github.com/MHRelink/MHGUXX-Relink/issues/85) 评论（slamacraft、Akumi-xu、CDD0321、XiaoWoNiubBo，2026-12-31）与维护者 B1 设计回复；[B1 RFC](RUNTIME-MODS-ABI-V18-RFC.md)、[身份规则](RUNTIME-MODS-ABI-V18-IDENTITY.md)、[注册表上限评估](evidence/2026-12-30-registry-limits.md)、[加载器依赖/诊断](evidence/2026-12-30-loader-deps-diagnostics.md)、[B4-min 核心证据](evidence/2026-12-31-abi-v18-b4min-core.md)、[B4-min 接线 Slice 1 证据](evidence/2026-12-31-abi-v18-b4min-wiring.md)。
- 基线：`b225ee2e` + `feat/abi-v18`（B1.1）；B4-min 核心在 `feat/abi-v18-b4min-core`（基于 `origin/master` `5cbe6218`，含 B1.1 + B1.2 报告 schema 2 + U28a）落地；**B4-min 接线 Slice 1** 在 `feat/abi-v18-b4min-wiring`（基于 `origin/master` `0dc8cedf`，含 B1.1 + B1.2 报告 schema 2 + U28a + B1.2b 身份映射 + B4-min 核心）落地。**B1.1 不实现本握手的发包/配置/LDN/存档/报告改动**（B1.1 自身范围见 [B1 RFC](RUNTIME-MODS-ABI-V18-RFC.md) §3）；B4-min 核心只交付纯协议库与离线测试；Slice 1 只接线 HELLO 传输/开关/报告（见 §5.4）；**B4-min 接线 Slice 2b/2c** 在 `feat/abi-v18-b4min-gate`（基于 `origin/master` `f880118f`，含依赖/判定纯模块 Slice 2a；合并前 rebase 到 `88b38bc3`）落地 QUERY/ANSWER 门禁与出发/中途加入拦截（见 §5.5）；逐项 UX、T14 与真实回滚仍待后续。

## 1. 目标与门禁

**目标**：进任务/加入前，按**本次任务/会话的实际依赖**回答“两端能否一起出发、缺什么、是否只能降级”，不再靠口头约定（U31/#85 P4，slamacraft/Akumi-xu/CDD0321 一致要求提前到 B2 前）。

**B2 门禁（必须全部满足才允许启用格式 v2）**：

1. 本文第 3–5 节的协议/字段/判定算法定稿并实现（至少一个传输承载 + 超时/缓存/失败 UX）；
2. 双实例网络验证通过：旧端混房、单端缺地图、同号异物、仅表现不同四组（Akumi 建议；slamacraft 的 Windows 双实例用例可复用）；
3. 旧端无握手/超时时**只走 v1 组合**、不向它发送任何 v2 数据（含 `WID3`/新 `mAttr`、u32 guest ID、新存档版本、u16 图标路径）；
4. 关闭握手的开关与回滚路径验证通过（见 §6）；
5. 身份规则（逻辑键/映射版本/digest）与报告（见 [身份规则](RUNTIME-MODS-ABI-V18-IDENTITY.md) §2、§4）已落地到至少可比较必需依赖项。

**不做**：不要求两端 mod 清单、平台、native ABI 完全相同；不新增账号/大厅服务器/OS socket 依赖；不做完整状态同步、反作弊或存档校验；不把 B4-min 扩成完整 U31（完整握手/协议版本协商仍是后续）。

**当前进度（2026-12-31，接线 Slice 1 + Slice 2b/2c 后）**：B4-min **核心协议库**已实现并离线验证——冻结 wire format（§3.3）、离线判定 `rm_hs_eval*`（§4.1）、peer/answer 缓存状态机（§5.3）与 `tests/test_handshake.c`（`make test-handshake`，1380 checks，接入 `make ci`）。**接线 Slice 1** 已落地（§5.4）：HELLO 通过 LDN 虚拟网络 UDP 47360 广播发送/接收（`vsock_host_*` + `vsock_deliver` 端口拦截）、`MHGU_RM_HANDSHAKE=0` 开关、游戏线程逐帧 tick、按映射/格式/本机 IP/lag 变化立即重发、离线不发不等、B1.2b 身份快照（`mapping_version`/digest 前 16 B）、`compatibility.json.handshake` 对象（未初始化仍 `null`，禁用为 `enabled:false`+空 peers）、`tests/test_handshake_host.c`（`make test-handshake-host`，472→551 checks，接入 `make ci`）与 B1.2b 身份快照/报告接线测试。**接线 Slice 2b/2c** 已落地（§5.5）：QUERY/ANSWER 门禁状态机（广播/单播 QUERY、750 ms 重试、1500 ms 超时按 legacy 评估、`NEED_RESOLVED` 回填、聚合）、`runtime_mods_handshake_providers/quest_online`、`FN_START (0x5bf934)` 出发拦截与 `0x5b7b94` 恢复、`0x8c02a4` 兜底、XTH 中途加入 `phase=8` 门禁、`compatibility.json.handshake.last_gate` 与单行提示；`tests/test_handshake_host.c` 551 checks、`test-runtime-mod` 3280 checks（+33）；**仅离线**（改到 `FN_START` 后未再实机）。门禁 1 的“协议/字段/判定算法 + 传输承载 + HELLO/QUERY/ANSWER 收发 + 出发/中途加入拦截 + 单行提示 + 开关/报告”已具备，但 **逐项失败对话框/F1 面板、`RMHS_MODE_JOIN` 接线、`MHGU_RM_HANDSHAKE_LOG` 未做**；门禁 2（T14 双实例网络验证）**未做**；门禁 3（旧端不接收 v2 数据的实际发送路径）因 B2 格式 v2 尚未启用、v2 载荷未实现，仍只有离线判定与“本 Slice 不发送任何 v2 数据/标志（`supports_v2=false`、格式 1/2/3/8）”的保证；门禁 4（开关与回滚）已接线 `MHGU_RM_HANDSHAKE=0`（仅精确 `"0"`；启动时读取一次，重启生效）并有无头测试，但未做真实回滚演练；门禁 5 依赖的 B1.2b 身份映射已落地，HELLO 已携带其版本/digest 快照。**结论：B4-min 门禁未达成，B2 格式 v2 仍不得启用。**

**W2 明细日志（2027-01-01，`feat/abi-v18-handshake-detail-log`；仅离线）**：`MHGU_RM_HANDSHAKE_LOG`（仅精确 `"1"` 开启；默认关；启动读取一次）→ `RmHsHostConfig.detail_log`；开启后每次 HELLO/QUERY/ANSWER 收发、门禁 begin/pending/retry/timeout/cancel/final 与非 self 入站丢弃各记一条 `[rm] handshake: detail: …`（字段与脱敏说明见 §5.6；不含原始帧/真实网络地址/账号/路径/存档）。`tests/test_handshake.c` 1388 checks、`tests/test_handshake_host.c` 613 checks（+62）、`test-handshake-gate` 326 checks；不改 ABI/导出/报告 schema/网络行为。逐项失败 UX/F1 面板、`RMHS_MODE_JOIN`、T14 双实例、F_AUX、B2 格式 v2 仍未做，**B4-min 门禁未达成**。

## 2. 判定原则（来自协商）

1. **按本次任务/会话实际依赖判定**：任务/会话实际用到的任务 ID、目标物种、地图提供者、关键行为协议、装备与报酬映射才参与判定（Akumi：进任务前核对任务、目标物种、地图提供者、关键行为协议、装备及报酬映射；slamacraft：按实际启用的协议和内容依赖）。
2. **不要求全局一致**：v17 与 v18 可同房（ABI 差异本身不拦）；平台、无关 mod、hub 中其它任务不参与；只拦受影响的任务。
3. **可选表现/本地差异降级不拦**：Effekseer 刀光 vs 原生刀光、本地 HUD/音效/贴图、纯观察表现差异 → `DEGRADE` 或忽略，不 `BLOCK`（CDD：攻击判定与结算一致就不应阻止组队；slamacraft：4.12 的 32 B GSP1 只传表现不传伤害，514 次采样/306 of 308 片段一致）。
4. **关键项不兼容才 `BLOCK`**：关键行为协议、内容映射、必需格式/存档版本不兼容时，只拦相关任务，并给出双方差异与缺失项（Akumi；slamacraft：关键 ID 映射冲突或必需格式无法解码才阻止）。
5. **旧端无握手 → 保留旧组合**：旧端仍按原行为参与 v1 组合；**绝不**向它发送无法解码的 v2 数据；需要 v2 的任务对旧端 `BLOCK`，v1 任务照常（slamacraft、Akumi、维护者红线）。
6. **离线单人跳过**：无对端时不发握手、不等待；本地内容就绪仍由 U32/`rm_mod_state_v1` 与内容批次负责。
7. **复用 LDN/vsock，不新增必选网络依赖**：只走游戏虚拟局域网（与 `rm.net_ldn_*`、MSYNC、hitsync crossplay 同一链路）；不依赖 Forge/旧 SDK/外部服务。
8. **最小摘要 + 不信任对端**：只交换必要字段，不交换完整 mod 列表/路径/存档/资源；对端自述只作诊断/降级依据，不作安全或存档完整性证明；无认证/加密，与 LDN 同信任域；限速、限长、畸形包丢弃（沿用 `ldn`/`modlist`/`hitsync` 的“玩家自述、证明不了什么”口径）。
9. **每任务判定，不永久缓存**：同一 hub 中不同任务可分别 OK/BLOCK；换区/重聚/重开任务/peer 变化时重查。
10. **握手不改变旧数据语义**：`WID2`/`TAG`/v1 组合照旧；握手本身不写存档、不改内容注册。

## 3. 传输与报文（承载/时机/UX 仍为提案；wire format 已冻结，见 §3.3）

### 3.1 承载

| 方案 | 机制 | 适用 | 评估 |
| --- | --- | --- | --- |
| **A（建议主路径；Slice 1 已落 UDP 47360）** | LDN 虚拟网络 **UDP 广播**，固定端口 **47360**（避开 47318 hitsync、47319 latejoin、47321/47322 live-join、47350 MSYNC） | 同时覆盖原生 LDN hub 与 Ryujinx/room crossplay（与 hitsync crossplay、MSYNC 同一虚拟网络链路）；`vsock_host_open_udp/sendto/close` 已复用（`runtime/net/handshake.c`） | 一套实现覆盖两种联机；旧端无监听端口，自然忽略；广播会回送本机，接收层按 `from_ip`/`instance` 自过滤（core `DROP_SELF`）；无认证（同 LDN）；**双实例投递尚未实测**（run191 仅单实例；crossplay 上 hitsync 同链路已用于联机，但 RM 握手需单独验证） |
| B（可选加速） | 新增 F_AUX magic（如 `0xEE`；`0xE5`–`0xED` 已用），沿用 `ldn_send_aux` + 既有 relay/`aux_from` 校验 | 仅原生 LDN（`ldn_send_aux` 在 `ryu`/`room` 直接返回，crossplay 无 F_AUX）；v5 宿主对未知 F_AUX 会转发，旧端忽略 | 可靠有序、hub 内广播；但旧宿主/版本差异与 rate-limit 需逐项验证，且 crossplay 不可用 → 不能作为唯一承载 |

**Slice 1 实现（2026-12-31）**：采用 **A（UDP 47360）作为唯一必需路径**；B（F_AUX）**不在本 Slice**（未实现，留作以后优化/回退）。`runtime/net/handshake.c` 在初始化时 `vsock_host_open_udp(47360)` 打开虚拟 UDP 套接字，`handshake_tick()`（游戏线程，逐帧）经 `vsock_host_sendto(fd, frame, len, 0xFFFFFFFF, 47360)` 广播；`vsock_deliver` 在 XTH sidecar / `quest_B_entry_blocks_native()` / 游戏 socket 分发**之前**拦截 `VPROTO_UDP && dst_port == 47360`，交给 `handshake_udp_received()` → 纯宿主层（§5.4）。不新增常驻线程、不阻塞游戏线程等待。
**端口保留与风险**：47360 为握手保留；所有目的端口 47360 的 UDP 数据报都被握手消费，游戏/mod 套接字不会再收到（游戏侧不返回错误）。`rm.net_ldn_open(47360)` 或游戏自身的 47360 套接字因此收不到流量；47318/47319/47321/47322/47350 不受影响。当前端口写死为 `RM_HANDSHAKE_UDP_PORT`（未做成配置项）；同一进程内多开握手/与外部程序占 47360 的冲突策略未定义（`vsock` 虚拟网络不触达宿主真实端口，无 OS 端口占用）。
**B-entry 隔离注意**：接收拦截在 `quest_B_entry_blocks_native()` 之前，因此隔离期的加入者仍能处理对端 HELLO/QUERY/ANSWER；**Slice 2b/2c** 已在 `ldn_send()` 的隔离门为 UDP 47360 放行（与 47321/47322 同等；`src_port==dst_port==47360`），隔离期本机 HELLO 与门禁 QUERY/ANSWER 均可发送。未改隔离门对其它端口的行为。

现有 `modlist`（F_AUX `0xEC`，Forge 目录名/作弊列表；见 `runtime/net/modlist.h`）与 `roomkind`（advertise 末尾 `RMOD` 标记）都不覆盖 RM 内容/映射/格式，不足以做依赖判定；B4-min 不依赖它们，也不改动它们（可作为“对端是否加载 mod”的辅助日志）。

### 3.2 帧格式（最初提案；字节级冻结布局见 §3.3）

固定头 12 B（小端）+ 负载：必需语义字段见下方结构提案，可选扩展用 TLV（`u8 type, u8 flags, u16 len, bytes[len]`）；总长 ≤ **1024 B**（`vsock_host_sendto` 上限 0xFFE0，但握手保持小包以适配各链路；超限时先删可选描述/非关键项，**不截断**必需项；仍超限则本轮按无握手处理并记诊断）。`magic="RMHS"`、`version=1`；未知 version/type/magic/TLV 一律忽略（不计错误、不回复），保证前向兼容。字符串为长度前缀 UTF-8，不依赖 NUL。

```c
/* 提案（待评审）：仅示意语义字段；不是已冻结的 wire format。实现时固定字节序/对齐/上限并加测试。 */
#define RMHS_MAGIC "RMHS"
#define RMHS_VERSION 1u
enum { RMHS_HELLO = 1, RMHS_QUERY = 2, RMHS_ANSWER = 3 };                 /* type */
enum { RMHS_OK = 0, RMHS_DEGRADE = 1, RMHS_BLOCK = 2 };                   /* verdict */
enum { RMHS_CAT_QUEST = 1, RMHS_CAT_SPECIES, RMHS_CAT_MAP,
       RMHS_CAT_BEHAVIOR, RMHS_CAT_EQUIPMENT, RMHS_CAT_REWARD };          /* dep category */
enum { RMHS_REASON_NONE = 0, RMHS_REASON_MISSING = 1, RMHS_REASON_SAME_ID_DIFF_CONTENT = 2,
       RMHS_REASON_FORMAT_UNSUPPORTED = 3, RMHS_REASON_BEHAVIOR_MISMATCH = 4,
       RMHS_REASON_MAPPING_CONFLICT = 5, RMHS_REASON_NO_HANDSHAKE = 6,
       RMHS_REASON_COSMETIC = 7, RMHS_REASON_ADVISORY = 8 };              /* reason */

typedef struct RmHsHeaderV1 {          /* 12 B */
    char magic[4];                     /* "RMHS" */
    uint8_t version, type;             /* 1; RMHS_HELLO/QUERY/ANSWER */
    uint16_t flags;                    /* bit0: 发送方声明支持内容格式 v2；其余保留 0 */
    uint16_t payload_len, reserved;    /* 负载字节数（≤ 1024-12）；0 */
} RmHsHeaderV1;

typedef struct RmHsPeerV1 {            /* HELLO 负载（提案） */
    uint64_t instance;                 /* 每次启动随机（或 tick 派生），不落盘、不作身份认证 */
    uint32_t ip;                       /* 发送方虚拟 IPv4（4 字节）；F_AUX 由宿主校验=链路地址 */
    uint32_t mapping_version;          /* 身份映射版本（见 IDENTITY §2） */
    uint8_t mapping_digest[16];        /* 映射集合摘要；判定按所需项逐项比较，不只看版本号 */
    uint8_t abi_actual, abi_min, abi_max;   /* 本机宿主实际表版本(v18)与支持视图范围(v13..v18)；仅诊断/能力参考，不要求相等 */
    uint8_t content_fmt, wid_ver, save_ver, icon_bits; /* 内容格式 1|2、WID 1|2、存档 2|3|4、图标 8|16（提案编号） */
    /* 之后为可选 TLV：capabilities[]、启用中的行为协议、自述 lag_compensation 等 */
} RmHsPeerV1;

typedef struct RmHsDepV1 {             /* 依赖项（QUERY/ANSWER 共用；提案） */
    uint8_t category;                  /* RMHS_CAT_* */
    uint8_t flags;                     /* bit0 required；bit1 cosmetic-only；bit2 按 key 解析 */
    uint16_t key_len;                  /* 后随 key_len 字节逻辑键；0=仅数字 ID */
    uint32_t id;                       /* 数字 ID（quest/species/map/behavior/装备/报酬）；0=仅 key */
    uint32_t version_or_hash;          /* 行为协议版本，或定义摘要（0=未知） */
    /* uint8_t key[key_len]; */
} RmHsDepV1;
```

**依赖集字段**：`quest {id, key?, owner?, mod_version?}`；`species[] {key?, id, owner?, mod_version?}`；`map {key?, id, owner?, mod_version?}`；`behaviors[] {protocol_key, version, required, owner?, mod_version?}`（如表现协议、动作/结算协议；现有 mod 如 4.12 的 GSP1 属私有协议，需显式声明）；`equipment[]`/`rewards[] {kind, key?, id, version_or_hash, owner?, mod_version?, required}`——`owner`/`mod_version` 即提供该内容的 **mod id/版本**（有则带上，便于诊断；不要求全局 mod 清单）。`QUERY` 另带 `query_id u32`、`mode`（depart/join/midjoin）、`from_ip`、`instance`、`to_ip`（0=广播）、`required_formats`（最低 content/wid/save/icon 版本）。`ANSWER` 带 `query_id`、`to_ip`=询问者、`instance`、`from_ip`、`overall`、逐项 `{category, key?, id, owner?, mod_version?, verdict, reason}`、`resolved_deps[]`（宿主解析任务时回填）、`mapping{version,digest}`。`HELLO` 只带版本/格式/映射/能力/`providers[]`（只列声明了在线依赖或提供任务/地图/行为/装备/报酬映射的 `{mod_id, version}`，**不是**完整 mod 清单；可省）、可选 `build`；**不广播全部内容 ID 集**（避免变成整份清单）；覆盖情况由 `QUERY` 逐项询问、`ANSWER` 逐项回答。

### 3.3 已冻结 wire format（core v1，2026-12-31 实现）

> **状态**：纯协议核心已实现并冻结（core v1）：`runtime/mod_handshake.h` + `runtime/mod_handshake.c`（C99；无 OS/网络/时钟/游戏/UI 依赖；无堆分配、无全局可变状态；时间由调用方传入 `now_ms`；线程无关）。离线测试 `tests/test_handshake.c`（`make test-handshake`，1380 checks；接入 `make ci`）。接线 Slice 1 已把 **HELLO** 的 LDN 虚拟 UDP 47360 收发、开关、tick、身份/格式/lag 快照与 `compatibility.json.handshake` 对象接到纯宿主层（§5.4）；**接线 Slice 2b/2c** 已把 **QUERY/ANSWER 门禁状态机**接进宿主层并挂到出发（`FN_START`/`0x8c02a4`）与 XTH 中途加入（§5.5）；逐项失败 UX/F1 面板、`RMHS_MODE_JOIN` 接线、T14 双实例与真实回滚未做；B4-min 门禁未达成（§1/§7/§8）。
> 本节是**唯一字节级冻结口径**；§3.2 的 C 结构仅保留为最初提案（字段语义一致，布局以本节字节表为准）。`runtime/mod_handshake.h` 是协议库内部头，不是宿主 ABI/导出；不新增 `rm_native_*`、Lua/WASM 或宿主导出（导出仍 69 项），不改 `runtime_mod.c`/claim/identity 路径。

#### 3.3.1 通用约定、上限与拒绝规则

| 项 | 冻结规则 |
| --- | --- |
| 字节序/对齐 | 全部多字节整数 **little endian**（u16/u32/u64）；字段按表中顺序**紧密排列、无对齐填充**；每个消息独立成帧 |
| 帧 | `12 B header + payload`；总长 = `12 + payload_len`；**≤ 1024 B**；`payload_len ≤ 1012`；`payload_len` 必须**精确等于**传入帧长 − 12（不接受尾随字节、不截断；流式传输由调用方切帧） |
| magic / version / type | `"RMHS"`；`version = 1`；`type`: 1=HELLO、2=QUERY、3=ANSWER。其它 magic/version/type **拒绝**（`RMHS_ERR_MALFORMED`；状态机丢弃、不回复、不计 BLOCK；本地仅计入 malformed 统计；前向兼容=静默丢弃，不尝试解析） |
| header flags（u16） | bit0=`RMHS_HDR_FLAG_CONTENT_V2`：发送方声明支持内容格式 v2；bits 1..15 保留，**任一置位即拒绝**。HELLO/QUERY/ANSWER 均可带 bit0（HELLO 与 ANSWER 的解码结果含 `supports_v2`；QUERY 的解码结果同样回填；格式门只使用 HELLO） |
| header reserved（u16） | 必须为 0，否则拒绝 |
| 字符串/键 | 长度前缀、不依赖 NUL 上线；**键**非空时长度 1..128，字符集严格为 ASCII `[A-Za-z0-9._:/-]`（UTF-8 非 ASCII 字节、空格、NUL、其它标点均拒绝）；空键（len=0）= 无 key（unkeyed 数字依赖）。**键的组成**（`<owner>/<kind>/<local>`，见 [IDENTITY](RUNTIME-MODS-ABI-V18-IDENTITY.md) §2）由身份层保证；core v1 只校验长度/字符集，不强制三段式 |
| 上限 | `RMHS_MAX_FRAME=1024`、`RMHS_MAX_PAYLOAD=1012`、`RMHS_MAX_DEPS=64`（QUERY 依赖项与 ANSWER 结果项各自 ≤64；RESOLVED_DEPS 另 ≤64）、`RMHS_MAX_REASONS=8`、`RMHS_KEY_MAX=128`、`RMHS_MAX_PEERS=4`、`RMHS_MAX_PENDING=4`、`RMHS_MAX_ANSWERS=8` |
| 保留位/保留字节 | 所有 `reserved` 字段写 0、读必须为 0；依赖/结果 `flags` 仅 bit0..bit2 已知，其余保留 0；`required`(bit0) 与 `cosmetic-only`(bit1) **互斥**；`key_resolved`(bit2) 要求 key 非空；`id == 0` 且无 key 的依赖/结果**非法** |
| 未知 TLV | TLV 类型未知时按 TLV 边界**跳过**（忽略其 flags 与负载；不报错、不回复）；TLV 框架本身必须完整（剩余 ≥4 B、`len` 不越界），否则整帧拒绝 |
| 已知 TLV | `flags` 必须为 0；`len`/取值必须合法；**同一已知 TLV 不得重复**；只在所属消息类型内“已知”（见 §3.3.3）；不满足即整帧拒绝 |
| encode | 成功返回帧长（>0）。`RMHS_ERR_ARG = -100`：参数/字段非法；`RMHS_ERR_BOUNDS = -101`：编码后 payload >1012 B 或 `cap` 不足。**永不截断**：超限时整帧拒绝，由调用方删可选/非关键项、减少依赖或按“无握手”处理（并在诊断中记录） |
| decode | 成功返回 0；`RMHS_ERR_ARG = -100`（NULL 参数）/ `RMHS_ERR_MALFORMED = -102`。输出结构先清零；失败时不保证内容；没有“部分成功/尽力解析” |
| 未知项前向兼容 | 未知 TLV 跳过；未知 magic/version/type（非 v1/1..3）丢弃不回复。**不**把未知消息当成 BLOCK 理由；不因畸形/未知包改变 peer 缓存或判定 |

#### 3.3.2 枚举

| 枚举 | 值 |
| --- | --- |
| verdict | `0 OK`、`1 DEGRADE`、`2 BLOCK`（越大越严重） |
| category | `1 quest`、`2 species`、`3 map`、`4 behavior`、`5 equipment`、`6 reward`（0 与 7+ 非法；`item`/道具映射归入 `reward` 或 `equipment`，由调用方按依赖语义归类；wire 只有 6 类） |
| reason | `0 NONE`、`1 MISSING`、`2 SAME_ID_DIFF_CONTENT`、`3 FORMAT_UNSUPPORTED`、`4 BEHAVIOR_MISMATCH`、`5 MAPPING_CONFLICT`、`6 NO_HANDSHAKE`、`7 COSMETIC`、`8 ADVISORY`；`reason` 数组内只能出现 1..8，**严格升序且不重复** |
| dep/result flags | bit0 `required`、bit1 `cosmetic-only`、bit2 `key_resolved`；bit0/bit1 互斥；bits3..7 保留 0 |
| QUERY mode | `0 depart`、`1 join`、`2 midjoin`（3+ 非法） |
| QUERY flags | bit0 `need_resolved`；bits1..7 保留 0 |
| LAG_COMP 值 | `0` = 未声明（**不编码 TLV**）、`1` = on、`2` = off（TLV 内出现 0/3+ 非法） |

#### 3.3.3 header、TLV 与三类消息字节布局

**header（12 B）**

| 偏移 | 大小 | 字段 | 说明 |
| --- | --- | --- | --- |
| 0 | 4 | magic | `'R','M','H','S'` |
| 4 | 1 | version | `1` |
| 5 | 1 | type | 1 HELLO / 2 QUERY / 3 ANSWER |
| 6 | 2 | flags | u16 LE；bit0=支持内容格式 v2；其余保留 0 |
| 8 | 2 | payload_len | u16 LE；0..1012；= 帧长 − 12 |
| 10 | 2 | reserved | 0 |

**TLV**（位于各消息末尾的 TLV 块；`u8 type, u8 flags, u16 len, bytes[len]`，均 LE）：

| type | 名称 | 允许出现于 | flags | len/负载 | 语义 |
| --- | --- | --- | --- | --- | --- |
| 1 | `LAG_COMP` | HELLO | 0 | len=1；值 1=on / 2=off | 发送方自述 LagCompensation 开关；缺省=未声明；重复/越界/值非法 → 拒绝。在 QUERY/ANSWER 中按未知 TLV 跳过 |
| 2 | `RESOLVED_DEPS` | ANSWER | 0 | len ≥1；`u8 count`（0..64）+ `count` 个**依赖项**（布局同 QUERY 依赖项 `12+key_len`） | 宿主解析任务时回填的依赖集；`len` 必须**恰好**等于 `1 + Σ(12+key_len)`；至多出现一次；`count` 后有多余字节 → 拒绝。在 HELLO/QUERY 中按未知 TLV 跳过 |
| 其它 | 未知 | 任意 | 忽略 | 任意（须在 TLV 边界内） | 跳过（前向兼容） |

**HELLO payload**（固定 40 B + TLV 块；常见总长 52 B，无 LAG TLV；带 LAG TLV 为 57 B）：

| 偏移 | 大小 | 字段 | 说明 |
| --- | --- | --- | --- |
| 0 | 8 | instance | u64；本次启动的随机会话 ID（不落盘、不作身份认证；state 自过滤用） |
| 8 | 4 | ip | u32；发送方虚拟 IPv4（**网络字节序解释由调用方决定**；state ingest 要求等于传输来源 `from_ip`，否则按伪造来源丢弃） |
| 12 | 4 | mapping_version | u32；身份映射版本（诊断/ADVISORY 参考；不单独作为判定条件） |
| 16 | 16 | mapping_digest | 映射摘要（诊断/cache 绑定；逐项比较为准；与 `local_mapping_*` 不同只产生 ADVISORY） |
| 32 | 1 | abi_actual | 诊断/能力参考（不要求相等，不参与判定） |
| 33 | 1 | abi_min | 同上 |
| 34 | 1 | abi_max | 同上 |
| 35 | 1 | content_fmt | 内容格式能力上界：1=v1、2=内容格式 v2（B2 前运行值=1） |
| 36 | 1 | wid_ver | WID 编码能力上界：1、2=WID2、3=WID3（B2 前=2） |
| 37 | 1 | save_ver | 内容存档能力上界：当前 2/3（V3 已占用）、4=B2 提案（B2 前=3） |
| 38 | 1 | icon_bits | 图标槽位宽：8 或 16（B2 格式 v2；当前恒 8 —— U29 的 u16 图标槽只在定义 JSON/注册期，不改握手格式） |
| 39 | 1 | reserved | 0 |
| 40 | .. | TLVs | 仅 `LAG_COMP` 已知；其余跳过 |

**格式字段语义（冻结）**：`content_fmt`/`wid_ver`/`save_ver`/`icon_bits` 是发送方**能力上界**（能读写的最高版本/宽度），不是“当前活跃值”；**v2 能力判定 = header flags bit0 置位 且 `content_fmt ≥ 2`**（两信号必须一致；任一不满足即视为不支持 v2，保守拒绝）。格式门按数值比较：`peer.wid_ver ≥ F.wid_min`、`peer.save_ver ≥ F.save_min`、`peer.icon_bits ≥ F.icon_min`；`0` 表示不要求。B4-min 当前构建/对端可声明值为 `content_fmt=1, wid_ver=2, save_ver=3, icon_bits=8`；支持 v2 的端声明 `content_fmt=2`（并在 B2 格式冻结后声明 `wid_ver=3`/`save_ver=4`/`icon_bits=16`）。core 不解释 B2 载荷，只做能力门与逐项判定。

**QUERY payload**（前缀 10 B + 依赖项 × `dep_count` + TLV 块）：

| 偏移 | 大小 | 字段 | 说明 |
| --- | --- | --- | --- |
| 0 | 4 | request_id | u32；由请求方生成，ANSWER 回显；缓存/重查键 |
| 4 | 1 | mode | 0 depart / 1 join / 2 midjoin |
| 5 | 1 | flags | bit0 need_resolved（请求 ANSWER 回填 `RESOLVED_DEPS`）；其余保留 0 |
| 6 | 2 | reserved | 0 |
| 8 | 1 | dep_count | 0..64 |
| 9 | 1 | reserved | 0 |
| 10 | .. | dep items | `dep_count` 个依赖项（见下表） |
| .. | .. | TLVs | QUERY 没有已知 TLV：所有 TLV 跳过，但框架必须合法（可含未知扩展） |

**依赖项 / RESOLVED_DEPS 项**（`12 + key_len` B）：

| 偏移 | 大小 | 字段 | 说明 |
| --- | --- | --- | --- |
| 0 | 1 | category | 1..6 |
| 1 | 1 | flags | bit0 required、bit1 cosmetic-only、bit2 key_resolved；其余保留 0；required 与 cosmetic 互斥；key_resolved 要求 key_len>0 |
| 2 | 2 | key_len | u16 LE；0..128；0=无 key（unkeyed 数字依赖） |
| 4 | 4 | id | u32；数字 ID（key-only 依赖为 0；`id==0 && key_len==0` 非法） |
| 8 | 4 | version_or_hash | u32；行为协议版本或内容定义摘要；0=未知 |
| 12 | key_len | key | 合法键字节（1..128，字符集见 §3.3.1） |

**ANSWER payload**（前缀 36 B + 结果项 × `result_count` + reasons + TLV 块）：

| 偏移 | 大小 | 字段 | 说明 |
| --- | --- | --- | --- |
| 0 | 4 | request_id | 回显 QUERY 的 request_id |
| 4 | 1 | verdict | 0 OK / 1 DEGRADE / 2 BLOCK（回答方对本次依赖集的自算聚合） |
| 5 | 1 | result_count | 0..64 |
| 6 | 1 | reason_count | 0..8 |
| 7 | 1 | reserved | 0 |
| 8 | 8 | responder_instance | u64；回答方实例（缓存/陈旧 ANSWER 绑定） |
| 16 | 4 | mapping_version | 回答方映射版本（绑定/诊断；须与其 HELLO 的 `mapping_digest` 一致才被接受） |
| 20 | 16 | mapping_digest | 回答方映射摘要（state ingest 与 peer HELLO 比对，不一致 → stale 丢弃） |
| 36 | .. | result items | `result_count` 个结果项（见下表） |
| .. | reason_count | reasons | 每个 1 B；值 1..8；**严格升序、不重复**；越界/乱序/重复 → 拒绝 |
| .. | .. | TLVs | 可选 `RESOLVED_DEPS`（至多一次）；未知 TLV 跳过 |

**结果项**（`16 + key_len` B）：

| 偏移 | 大小 | 字段 | 说明 |
| --- | --- | --- | --- |
| 0 | 1 | category | 1..6（回显本地依赖类别） |
| 1 | 1 | flags | 回显依赖 flags（bit0 required / bit1 cosmetic-only / bit2 key_resolved；互斥/保留规则同上） |
| 2 | 1 | reason | 0..8（本项判定原因；`0 NONE` 合法） |
| 3 | 1 | key_len | u8；0..128 |
| 4 | 4 | id | 本地依赖的数字 ID（回显） |
| 8 | 4 | peer_id | 观察到的对端数字 ID（0=无/未知；同一 key 跨映射版本可不同） |
| 12 | 4 | peer_version_or_hash | 观察到的对端版本/摘要（0=未知） |
| 16 | key_len | key | 本地依赖的逻辑键（空=unkeyed） |

**边界/容量（已测试）**：HELLO 最短 52 B、带 LAG TLV 57 B；QUERY 0 依赖 22 B，64 个无 key 依赖 = 790 B（payload 778）；64 个 128 B key 依赖超限 → `BOUNDS`（不截断）；ANSWER 空 48 B；61 个无 key 结果恰好 = 1024 B（payload 1012），64 个结果超限 → `BOUNDS`；带 128 B key 的单结果 = 192 B；64 个无 key `RESOLVED_DEPS` = 809 B payload（帧 821 B）。`RMHS_MAX_DEPS=64` 是逻辑上限，**帧上限 1012 B 可能更早触发**：调用方应优先保留必需项、删可选/非关键项，或按无握手处理并记诊断。

**最小 HELLO 黄金字节（52 B，`supports_v2=1`、无 LAG TLV）**：`instance=0x1122334455667788`、`ip=0xC0A8010A`、`mapping_version=7`、`mapping_digest=00..0F`、`abi=18/13/18`、`formats=1/2/3/8`：

```text
52 4D 48 53 01 01 01 00 28 00 00 00   # "RMHS", v1, HELLO, flags=0x0001 (content v2), payload_len=40, reserved=0
88 77 66 55 44 33 22 11               # instance LE
0A 01 A8 C0                           # ip LE
07 00 00 00                           # mapping_version LE
00 01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F   # mapping_digest
12 0D 12 01 02 03 08 00               # abi_actual=18, abi_min=13, abi_max=18, content_fmt=1, wid=2, save=3, icon=8, reserved=0
```

（`tests/test_handshake.c` 另含 58 B QUERY 与 148 B ANSWER 的逐字节布局断言；真正实现以 `runtime/mod_handshake.c` 与测试为准。）

## 4. 判定算法（口径已冻结并实现，见 §4.1）

`D` = 本次任务/会话实际依赖集；`F` = 使用 v2 数据所需的最低格式；对端集 `P` = hub 中其它已连接游戏（最多 3）。

1. **解析依赖**：出发端由任务/装备/报酬解析 `D`；加入端若只知道 `quest_id`，先发 `QUERY{mode:join, need_resolved:1}`，由宿主在 `ANSWER.resolved_deps` 回填后再自检。
2. **握手存在性**：对每个 `peer ∈ P`，若 TTL 内（建议 5 s，HELLO 每 2 s 重发）无有效 `HELLO` → 该 peer 按 **legacy（无握手）** 处理：仅允许 v1 依赖；若 `F` 需要 v2 → `BLOCK`（`NO_HANDSHAKE`，指明对端未响应）；否则按旧行为放行 v1 组合并标 `OK`+advisory（**未核对**对端内容，不宣称已确认）。
3. **格式门**：`F` 要求 v2（如 >0xffff、`WID3`、存档新版本、u16 图标）而某 peer 的 `formats` 不满足 → `BLOCK`（`FORMAT_UNSUPPORTED`）。**任何情况下都不向该 peer 发送 v2 数据**；也不要尝试先发再降级。
4. **逐项核对**（每个 peer 各自算自己的 `items[]`，再合并）：
   - 找到同 `category` 的提供项：`key` 相同（或 key 未提供时 `id` 相同）且 `version_or_hash` 一致/兼容 → `OK`；v1 依赖只有数字 ID、无 key/摘要时只能按旧组合放行并标 advisory（无法进一步核对同号是否同内容）；
   - 同 `id` 但 key 不同或 `version_or_hash` 不同 → `BLOCK`（`SAME_ID_DIFF_CONTENT`；如蛮颚龙 1.1 与 gu-levels 0.9.21 的道具 3180–3187）；映射版本差异本身不直接拦，按所需项逐项比较；
   - 对端缺少 required 项 → `BLOCK`（`MISSING`，指明 category/key/id；如单端缺地图提供者/物种/任务）；仅 optional/cosmetic 项缺失 → `DEGRADE`（`COSMETIC`）；
   - 行为协议：`protocol_key` 相同且版本在声明兼容范围 → `OK`；不兼容且 required → `BLOCK`（`BEHAVIOR_MISMATCH`）；仅表现/可选 → `DEGRADE`；
   - 同 `(kind,id)` 在两端映射到不同 key、或 key 解析到不同/未知拥有者 → `BLOCK`（`MAPPING_CONFLICT`）。
5. **聚合**：请求方（出发端/加入端）收齐 `ANSWER`（或预算超时，建议 1.5–2 s、可重试 1 次）后：任一 `BLOCK` → 总体 `BLOCK`；否则任一 `DEGRADE` → `DEGRADE`；否则 `OK`。3–4 人时每个 peer 各自回复；宿主在出发前汇总自己的视角并展示对每个 peer 的结果。超时且 `F` 需要 v2 → 按 `NO_HANDSHAKE` 处理；仅 v1 → 按 legacy 放行并给 advisory。
6. **已知风险提示（非兼容判定）**：双方都关闭 `LagCompensation` 等自述设置可由 `flags` 携带，命中/结算相关任务给 `DEGRADE`/advisory（slamacraft：联机诊断应提示已知结算风险）；自述不作为证明，也不单独 `BLOCK`。

### 4.1 已实现判定口径（2026-12-31 冻结，`rm_hs_eval*`）

实现：`rm_hs_eval_peer`（D × 单 peer）、`rm_hs_eval_peers`（0..4 peers + 聚合）、`rm_hs_aggregate`（合并已算好的 peer 结果）、`rm_hs_answer_from_eval`（把一次 peer 判定写成 ANSWER）、`rm_hs_worst_verdict`、`rm_hs_format_peer_summary`/`rm_hs_format_aggregate_summary`。离线测试与逐条断言见 `tests/test_handshake.c`；下表为确定性规则（无随机、无时钟、无浮点、无全局状态）：

| 输入/情形 | 冻结处理 |
| --- | --- |
| 输入 | 本地依赖集 D（`RmHsDep[]`，顺序=展示/结果顺序）、格式要求 F（`RmHsFormatReq`：`content_v2`、`wid_min`、`save_min`、`icon_min`；0=不要求）、选项（`enabled`、`local_lag_comp`、`hit_settlement`、`local_mapping_known/version/digest`）、peer（`has_hello` + HELLO + `lookup` 回调；无回调=查不到提供项）。`fmt==NULL` 视为 v1；`opts==NULL` 视为默认（enabled=true、local_lag_comp=true、其余 false）。D 逐项按 §3.3 校验；非法 → `RMHS_ERR_ARG`（不产生判定） |
| 0 peers（离线/单人，T12） | **OK**，0 reasons，0 peers；即使 F 需要 v2 也不发/不等/不 BLOCK（`rm_hs_eval_peers` 空数组；不调用 lookup）。T1 旧端场景的离线等价=无 peer、无发包路径 |
| legacy（`enabled=false` 或 `has_hello=false`，T2/T3/T16） | `needs_v2(F) = content_v2 或 wid_min>2 或 save_min>3 或 icon_min>8`。**不需要 v2** → OK + `ADVISORY`；每个依赖结果 `ADVISORY`（无法核对对端内容；不调用 lookup；WID2/save3/icon8 属 v1，不算 v2 需求）。**需要 v2** → BLOCK + `NO_HANDSHAKE`；每个依赖结果 `NO_HANDSHAKE`（格式/协议是任务级硬门；不调用 lookup）。开关关闭时即使给了 HELLO 也按 legacy 处理 |
| 格式门（HELLO 有效，T5/T6） | 先于逐项核对：`content_v2` 要求 `rm_hs_hello_supports_v2`（flags bit0 **且** content_fmt≥2）；`wid_min`/`save_min`/`icon_min` 非 0 时要求 `peer.wid_ver ≥ wid_min`、`peer.save_ver ≥ save_min`、`peer.icon_bits ≥ icon_min`。任一不满足 → BLOCK + `FORMAT_UNSUPPORTED`；每个依赖结果 `FORMAT_UNSUPPORTED`；**不调用 lookup**。绝不向该 peer 启用/发送 v2 数据由后续接线保证；核心只给出判决 |
| 逐项：lookup 返回 false（T7/T10） | **opaque unkeyed v1 数字依赖**（`key` 为空且 `version_or_hash==0`）→ `ADVISORY`（旧组合放行并提示未核对；即使 flags=required 也不 BLOCK；T4/T2 的 v1 兼容口径）。其它：required → `MISSING`（BLOCK）；optional/cosmetic → `COSMETIC`（DEGRADE） |
| 逐项：lookup 返回 true，`mapping_conflict=true` 或 `pd.category` 非 0 且 ≠ 本地 category | `MAPPING_CONFLICT`（**始终 BLOCK**，即使该项标 cosmetic/optional：映射/身份问题不是表现差异） |
| keyed（本地 key 非空） | 对端 `!key_known` 或 key 为空 → `MAPPING_CONFLICT`（key 解析到未知 owner/映射）。key 不同：同数字 id（双方 id 非 0 且相等）→ `SAME_ID_DIFF_CONTENT`；否则 → `MAPPING_CONFLICT`。key 相同：`version_or_hash` 任一方为 0 → `ADVISORY`；不同 → behavior 类 `BEHAVIOR_MISMATCH`、cosmetic 标 `COSMETIC`、其余 `SAME_ID_DIFF_CONTENT`；相同 → `NONE`（OK）。**key 相同但数字 id 不同=允许**（同一逻辑键跨映射版本，T9），`peer_id` 回显对端 id |
| unkeyed 且 `version_or_hash != 0` | 对端 `peer_id != 本地 id`（含 peer_id=0 无法按数字匹配）→ `MAPPING_CONFLICT`。id 相同：对端 version/hash 为 0 → `ADVISORY`；不同 → behavior 类 `BEHAVIOR_MISMATCH`、cosmetic 标 `COSMETIC`、其余 `SAME_ID_DIFF_CONTENT`；相同 → `NONE` |
| 严重度（逐项 reasons+flags） | `NONE`/`ADVISORY` → 不改变 verdict；`COSMETIC` → DEGRADE；`MISSING`/`FORMAT_UNSUPPORTED`/`NO_HANDSHAKE`/`MAPPING_CONFLICT` → BLOCK（MISSING 的 non-required 已在上面映射为 COSMETIC）；`SAME_ID_DIFF_CONTENT`/`BEHAVIOR_MISMATCH` → required 则 BLOCK，否则 DEGRADE。**cosmetic 仅对非 behavior 内容不匹配改写为 `COSMETIC`；behavior 不匹配保留 `BEHAVIOR_MISMATCH` 但 severity 仍按 required/cosmetic 取 BLOCK/DEGRADE**（T10/T11 非阻断） |
| lag_compensation（T11） | 仅当 `hit_settlement=true` **且** `local_lag_comp=false` **且** peer HELLO 的 LAG_COMP=off：顶层追加 `ADVISORY`，verdict 至少 DEGRADE（已有 BLOCK 仍 BLOCK）；不改逐项结果。其它组合（任一方 on、对端未声明、非命中/结算任务）不产生效果。最小实现：`local_lag_comp` 与 `hit_settlement` 由调用方按本机设置/任务类型传入；对端值来自 HELLO TLV |
| 映射差异（T9） | 仅当 `local_mapping_known=true` 且（版本或 16 B digest 不同）：顶层追加 `ADVISORY`，**不改变 verdict**；逐项结果照常判定。`mapping_version` 差异本身从不 BLOCK。调用方未提供本地 mapping 时不产生该 ADVISORY（仍可在报告/日志里对比 HELLO 字段） |
| reasons 归并 | 每个 peer 的 `reasons[]` = 所有非 `NONE` 逐项 reason ∪ 顶层 reason（`ADVISORY`/`FORMAT_UNSUPPORTED`/`NO_HANDSHAKE`），按枚举值**升序去重**；0 不出现。`result_count == D 数量`，顺序与 D 一致 |
| 聚合 | 0..4 peers（4 接受以便测试/预留；4 人房正常最多 3 对端）。任一 peer BLOCK → BLOCK；否则任一 DEGRADE → DEGRADE；否则 OK。聚合 `reasons[]` = 各 peer `reasons[]` 并集、升序去重。`verdict` 只由 peer verdict/逐项严重度决定，不由 reason 列表反推（但两者由同一规则产生，保持一致） |
| 回答方向 | `rm_hs_answer_from_eval(ev, request_id, responder_instance, mapping_version, mapping_digest, supports_v2)` 把判定写成 ANSWER（`verdict`/`reasons`/`results`；`resolved_count=0`，resolved 由宿主另填）。请求方与回答方共用同一判定与 wire 结构。**注意**：F 不在 QUERY wire 上；`ANSWER.verdict` 是回答方自算（对端自述），请求方必须用 HELLO 自行做格式门并核对逐项结果；核心不强制 ANSWER.verdict 与请求方本地重算一致，缓存只保存 ANSWER 的 verdict/reasons 作降级/诊断依据（符合“对端自述只作诊断/降级依据，不作证明”） |

**诊断摘要（冻结格式，helper 生成）**：

- 单 peer：`verdict=OK` / `verdict=DEGRADE advisory` / `verdict=BLOCK missing=map:akumi/map/sleeping-bird same_id_diff_content=reward:anjanath-lab/reward/scale`。
- 聚合：`verdict=BLOCK peers=3 missing=map:...`；`peers=N` 固定出现在 verdict 之后；`verdict=OK peers=0`。
- 分桶顺序 = reason 枚举顺序（`missing`、`same_id_diff_content`、`format_unsupported`、`behavior_mismatch`、`mapping_conflict`、`no_handshake`、`cosmetic`、`advisory`）；桶内按 D 顺序/peer 顺序；项 token = `<category>:<key>`，无 key 时 `<category>:<十进制 id>`。
- 同一 `(reason, category, id, key)` 去重（peer 内与聚合跨 peer 都去重）；只有顶层 reason 没有对应项时输出裸 reason 名（如 `advisory`）；聚合只输出 `verdict=` 与 `peers=` 加各 reason 桶。
- 摘要**不含** IP/instance/路径/用户名/存档/资源；`rm_hs_format_*_summary` 返回 snprintf 风格所需长度（`out==NULL`/`cap==0` 仅测量），`cap` 不足时安全截断并 NUL 结尾；建议缓冲 ≥256 B（大依赖集按返回值定长）。

### 4.4 依赖声明模型、提供者快照与 Answer 推导判定（Slice 2a，2026-12-31，纯模块已实现）

实现：`runtime/mod_handshake_deps.h` + `runtime/mod_handshake_deps.c`（纯 C99，无 OS/网络/文件/时钟/游戏/UI/堆依赖，无全局可变状态）；测试：`tests/test_handshake_deps.c`（`make test-handshake-deps`，739 checks / 0 failures，valgrind 0 errors / 0 leaks）。**本 Slice 仅交付纯数据模型与判定衔接库，未接入宿主运行时、网络发送、游戏 hook、F1/UX 或 `mhgu.lua` 自动生成；B4-min 门禁未达成，B2 格式 v2 仍关闭。**

- **背景**：宿主无法枚举 guest 注册批里的 `quest → map/species` 关系，且 guest ID（quest ≥ 10,000,000、map 28..99、物种 ID）与宿主 catalog ID 是两套命名空间；B1.2b 的 `content_hash` 对原始 `content_meta` 字节做 SHA-256（含本地化 `name`），不能直接当作跨端稳定内容哈希。
- **`content_meta` 顶层可选 `"online"` 对象**（`rm_hs_online_parse`）：
  ```json
  {
    "online": {
      "guest_id": 10000101,
      "version": 3,
      "hit_settlement": false,
      "formats": { "content_v2": false, "wid_min": 2, "save_min": 3, "icon_min": 8 },
      "requires": [
        { "category": "map", "key": "akumi/map/sleeping-bird", "guest_id": 78, "version": 2, "required": true, "cosmetic": false }
      ],
      "provides": [
        { "category": "behavior", "key": "akumi/proto/host-sync", "version": 4 }
      ]
    }
  }
  ```
  - 宽容缺失：非 JSON、截断、尾随、非对象根、> 65536 B、嵌套深度 > 24、或无顶层 `"online"` → `present=false, OK`（按 unkeyed/opaque 处理，不产生假 BLOCK）。
  - 严格校验已知字段：`"online"` 非对象、重复已知键、`guest_id == 0`、`flags` 越界/冲突（`required` 默认 `true`、`cosmetic` 默认 `false`，互斥）、`behavior` 缺 `key`/`version >= 1` 或带 `guest_id`/`id`/`kind`、非 behavior 缺少 `key`/`guest_id`/`id` 任一、`equipment`/`reward` 带 `id` 缺 `kind`、推导类别与 `kind` 冲突、键非法或 >128 B、>64 `requires`、>32 `provides` → `RMHS_ERR_MALFORMED`（清零 `out`）。未知字段（含嵌套对象/数组）一律忽略以保持前向兼容。
  - `version_or_hash` 口径（v1）：取显式 `online.version`（或提供者 `version`），缺省 `0`（核心判 `ADVISORY`）；不以原始 meta `content_hash` 判 `SAME_ID_DIFF_CONTENT`。同 id 异键（T8）与缺失（T7）独立于版本号即可 BLOCK。
- **提供者快照与查找**（`RmHsProvider` / `RmHsProviderSet` / `rm_hs_provider_lookup`）：仅 `RMHS_PROVIDER_ACTIVE` 参与查找（跳过 `DISABLED`/`ORPHAN`）。顺序：① `guest_id`（同类别+匹配 `kind`，跳过 behavior）；② `key`（跨类别命中原样返回给核心判 `MAPPING_CONFLICT`）；③ `catalog_id` / `legacy_ids`（同类别+匹配 `kind`）。返回给核心的 `id` 优先 `guest_id`、否则 `catalog_id`。
- **D/F 构建与 `hit_settlement`**（`rm_hs_build_deps` / `rm_hs_build_format` / `rm_hs_online_hit_settlement`）：
  - `D` 按确定性规范顺序输出：`quest 项 → quest requires → implicit map → map requires → implicit species → species requires → behavior → equipment → reward`；类内保持声明顺序。未解析的 requires 原样保留（`diag.unresolved_requires` 计数，不丢弃）；`task.map_id` 与 `task.species[]` 先匹配/补齐未定 id 项，剩余生成隐式必需依赖（重复 `task.species[]` 自动去重）；无提供者时保持 unkeyed `version=0`（opaque → `ADVISORY`）。超过 64 项或 `out_cap` 返回 `RMHS_ERR_BOUNDS`（不截断，`diag.truncated=true`）。
  - `F` = `online.formats` 与所有 `REQUIRED` 依赖解析到的同类别本地提供者 `formats` 合并（`content_v2` OR、`wid_min`/`save_min`/`icon_min` 取最大；optional/cosmetic 不抬高 `F`）。
  - `hit_settlement`：显式 `online.hit_settlement` 优先；否则 `D` 含 `SPECIES` 即为真。
- **Answer 校验、Answer 推导判定与本机自检**（`rm_hs_answer_validate` / `rm_hs_eval_with_answer` / `rm_hs_eval_self`）：
  - 回答方用 `rm_hs_eval_peer(D, fmt=NULL, lag=off)` + `rm_hs_answer_from_eval()` 生成 ANSWER；请求方先校验回显（verdict/reasons/result_count/category/flags/id/key 及 reason 与 flags/category 合法性，拒绝 `FORMAT_UNSUPPORTED`/`NO_HANDSHAKE`），再把逐项 reason 映射成合成 `RmHsPeerDep` 喂回 `rm_hs_eval_peer`，使冻结规则只实现一次；表驱动测试验证每类 reason 与直接 `rm_hs_eval_peer` 的判决/原因完全一致（含 wire 编解码往返）。
  - `rm_hs_eval_self` 以本机 HELLO 与本机提供者快照做内容/格式自检（关闭 lag/映射差异 advisory）。
- **Slice 2b/2c 的取舍（2026-12-31，已实现）**：`mhgu.lua` 仍未改（不自动生成 `online`/`logical_key`，由 mod 用 `rm.content_meta` 直接写）；`version_or_hash` 用显式 `online.version`；参与者枚举取 `ldn_players()` 的已连接节点（`target_ip=0`=全部对端，否则定向该 IP）；门禁重试 750 ms、超时 1500 ms（超时未答对端按 legacy 评估）；`provides[]` 只解析 behavior；原生 LateJoin 提示仍只有单行 `overlay_notice_for`。

## 5. 时机、缓存、UX 与诊断（HELLO/QUERY/ANSWER 已接线；逐项 UX 仍为提案，见 §5.5）

### 5.1 发送时机与失败 UX（HELLO 与 QUERY/ANSWER 已接线；逐项失败 UX 仍为提案）

- **发送时机（HELLO，Slice 1 已实现，见 §5.4）**：进入 LDN 网络（`ldn_net_up()` 且本机 ip 非 0）后首个 tick 立即发 `HELLO`，其后每 2 s 保活；映射版本/digest、格式能力、本机 ip、lag 配置变化立即重发；离开网络/本机 ip 变 0 即停并清 peer。**离线单人**：`ldn_net_up()` 为假或本机 ip 为 0 → 不发、不等、不解析入站；`P` 为空但在线时仍广播 HELLO（否则新 peer 无法发现彼此；与 §7 T12 的口径一致：单人=无 LDN 网络）。
- **QUERY/ANSWER（Slice 2b/2c 已接线，见 §5.5）**：出发（`FN_START` 主路径与 `0x8c02a4` 兜底）前向 hub 中所有已连接 peer 广播/单播 `QUERY`（`to_ip=0` 用 `participants` 逐个单播，无单播回调时退回广播）；XTH 中途加入前定向宿主 IP 发 `QUERY`；收到 `QUERY` 立即按本机提供者快照评估并回 `ANSWER`（`NEED_RESOLVED` 时回填 `resolved[]`）；发送后 750 ms 只对未答对端重试一次，1500 ms 未答对端按 legacy 评估；每次 `gate_begin` 生成新 `request_id` 并重新查询（不跨次复用 ANSWER 缓存）。**仍未做**：逐项失败对话框（§5.2 的 `DEGRADE`/`BLOCK` 文案与归属列表）、F1 门禁面板、`RMHS_MODE_JOIN`（加入他人任务确认）接线、换区/重聚/任务重开时的显式清缓存（当前靠新 `request_id` 与 `rm_hs_state_expire`）。当前 UX 仅为单行 `overlay_notice_for` 提示（BLOCK 7 s、DEGRADE 5 s）。
### 5.2 缓存/刷新与诊断（HELLO/QUERY/ANSWER 传输、日志与报告已接线；逐项失败 UX 仍为提案）

- **缓存/刷新**：按 `(hub会话, peer.instance, mapping_digest, 依赖集摘要, 所需格式)` 缓存 `ANSWER`，TTL 建议 5 s 且不跨任务复用；`HELLO` 更新即失效；peer 离房丢弃。不在战斗/加载帧中查询；不阻塞游戏线程。**核心已冻结的键**为 `(request_id, peer.instance, mapping_digest, deps_digest)`，`deps_digest` 覆盖 D 与 F（§5.3）；hub 会话/任务隔离由调用方换 `request_id`/清缓存保证。Slice 1 只维护 HELLO peer 表；**Slice 2b/2c** 每次 `gate_begin` 生成新 `request_id` 并登记/清理核心 pending（`rm_hs_state_begin_query`/`clear_query`），未做跨次 ANSWER 缓存复用。
- **失败 UX（提案）**：
  - `OK`：正常出发/加入；日志一行摘要。
  - `DEGRADE`：非阻断确认/提示（“部分可选表现将回退/有已知结算风险”+ 逐项），可继续；不自动禁用 mod。
  - `BLOCK`：**拦该任务**，对话框列出缺失/冲突项与归属（“对端缺少地图 `akumi/map/…`”“同号异物：你=…，对端=…”）；不提供“强制出发”给必需 v2/冲突项；引导改用 v1 兼容任务/装备或让双方升级；**其它任务/旧组合不受影响**。
  - 旧端无握手且需 v2：“对端未响应握手（旧版本或不支持）；该任务需要 v2 内容”；可回退到 v1 任务或更新两端。**逐项对话框/F1 面板均未实现**；Slice 2b/2c 只落地了单行 `overlay_notice_for` 提示（`BLOCK`：`Quest Blocked (Mod Handshake)` / `Mid-Join Blocked (Mod Handshake)` + 聚合摘要，7 s；`DEGRADE`：`Mod Handshake Warning` + 摘要，5 s），以及日志一行 `gate done: mode=… quest=… verdict=…`。
- **诊断（Slice 1 已实现部分）**：日志前缀 `[rm] handshake: …`（见 §5.4；限速 5 s 的发送失败/丢包/过期/首包日志，新/变更 peer 日志受核心 8/s 入站限速约束）；`MHGU_RM_HANDSHAKE_LOG=1` 明细日志**已实现**（2027-01-01，见 §5.6；默认关、仅精确 `"1"` 开启）；判决摘要日志（`verdict=…`）已由 Slice 2b/2c 接线（`gate done: mode=<depart|midjoin> quest=<id> <聚合摘要>` 每次门禁完成一条、不额外限速；`query answered: req=<id> from=<ip> deps=<n> verdict=<…>` 限速 5 s）。`compatibility.json`（schema 2）在**显式导出**时写入 `handshake` 节：**Slice 1 已实现**为 `null`（宿主未初始化/关闭后）或 `{enabled, protocol, instance, peers:[…], stats{…}}`，**Slice 2b/2c** 在做过门禁后追加 `last_gate{quest,mode,verdict,peers,timed_out,summary}`（§5.5、[COMPAT](RUNTIME-MODS-COMPAT.md)）；`mapping` 本地摘要仍未加入（不伪造）；逐项 `missing[]/conflicts[]` 未单列（只在 `last_gate.summary` 里）。**注意**：`peers[].ip`/`instance` 是明文虚拟地址/会话随机值（非真实身份、非账号），报告仍含对端 IP；公开分享前请复核；是否默认脱敏/省略仍是开放问题⑧；明细日志只含虚拟 IP/随机 instance/哈希/长度（见 §5.6 脱敏说明）。

### 5.3 核心状态机与缓存实现（2026-12-31，已实现，离线）

实现：`runtime/mod_handshake.h` 的 `RmHsState` + `rm_hs_state_*`；时间全部由调用方传入 `now_ms`（单调毫秒；核心不读时钟），无全局状态、无堆分配（`RmHsState` < 2 KB，可放调用方结构体/栈）。**未接入** LDN 线程/收包循环/发送时机；下述“行为”是纯函数/状态机的离线口径。

| 项 | 冻结口径 |
| --- | --- |
| 状态容量 | peers 4（4 人房正常 ≤3 对端）、pending QUERY 4、缓存 ANSWER 8；满时按“最旧”淘汰（peer=最小 `seen_ms`；pending=最小 `started_ms`；answer=最小 `stored_ms`；并列取低下标） |
| HELLO TTL | 5 s：`age = now - seen_ms`（`now < seen` 按 0 计）；`age < 5000` 有效，`age ≥ 5000` 过期。2 s 保活重发与“格式/映射变化立即重发”是调用方职责（`RMHS_HELLO_INTERVAL_MS=2000` 仅记录）。`rm_hs_state_expire` 清理过期 peer/pending/ANSWER；`ingest` 开头自动调用 |
| 自过滤 | `local_ip`/`local_instance` 为 0 时关闭对应过滤（便于离线/测试）。`from_ip == local_ip` → 丢弃（`DROP_SELF`，在限速/解析前）；HELLO 声称的 `ip != from_ip` → `DROP_SPOOFED`；HELLO 的 `ip == local_ip` 或 `instance == local_instance` → `DROP_SELF`（前者在自 ip 不同源时先被 spoof 捕获）；ANSWER 的 `responder_instance == local_instance` → `DROP_SELF`。自过滤/伪造包不建 peer、不改缓存、不计 BLOCK |
| peer 键与重复 HELLO | 按 `ip` 或 `instance` 匹配槽位：同 ip+instance 且字段完全一致 → **duplicate**：仅刷新 `seen_ms`/`hello_count`，**保留**缓存 ANSWER；字段变化（格式/映射/ABI/lag/flag）→ **updated**：更新字段并**失效该 peer 的缓存 ANSWER**；同 ip 新 instance → 替换槽位并失效旧 instance 缓存；同 instance 新 ip → 迁移槽位并失效缓存。新的不同 peer 在满表时淘汰最旧槽位。`hello_rx` 统计所有被接受的有效 HELLO（含 duplicate/updated） |
| 限速（T15） | 单个确定性令牌桶：容量 **16**、速率 **8/s**（每 125 ms 补 1 个，余量保留；`now < last` 不回补；补满后 `last=now`）。**每收到一个非自 ip 数据报先扣 1 token**（合法、畸形、伪造来源、未知版本都扣），无 token → `DROP_RATE_LIMIT`（在解析前丢弃，不消耗解析工作量）；`disabled` 与 `from_ip==local_ip` 不扣。不回复、不影响判定/缓存 |
| 畸形/未知（T15） | 帧长/头/保留位/版本/类型/结构非法 → `DROP_MALFORMED`（本地 `dropped_malformed` 计数；不回包、不计 BLOCK、不建 peer、不改缓存）。`pkt==NULL`/`len==0` 同样处理。`st==NULL` 返回 `RMHS_ERR_ARG` |
| QUERY 接收 | 解码成功即交付事件（`RMHS_INGEST_QUERY`，含完整 `RmHsQuery`）；不要求 QUERY 方已发 HELLO/已在 peer 表；`query_rx++`。回答方如何用 D/F 生成 ANSWER 由上层决定（见 §4.1 回答方向） |
| pending QUERY | `rm_hs_state_begin_query(request_id, deps_digest, now)`：先 expire；**清除同 request_id 的旧缓存 ANSWER**（requery）；同 id 已存在则刷新，否则占空闲/淘汰最旧。`rm_hs_state_clear_query(request_id)`：移除 pending + 同 id 缓存 ANSWER（超时/中止/重查）。pending TTL 同样 5 s；过期 pending 由 expire 移除，迟到的 ANSWER 按 stale 丢弃 |
| ANSWER 接受（T13） | 依次校验：解码成功 → 非本机 instance → 按 `from_ip` 找到**有效** peer → `peer.instance == responder_instance` 且 `peer.hello.mapping_digest == mapping_digest` → 存在**有效** pending 且 `request_id` 相同。任一不满足 → `DROP_STALE`（不改缓存/不回复）。接受后缓存键 = `(request_id, responder_instance, mapping_digest, pending.deps_digest)`；同键覆盖（`stored_ms` 刷新），否则占空闲/淘汰最旧。`answer_rx++`/`answer_cached++`；事件带解码后的 `RmHsAnswer` 与紧凑缓存副本 |
| ANSWER 缓存 | 每条：`request_id, peer_ip, peer_instance, mapping_digest[16], deps_digest[16], verdict, reasons[], stored_ms`；TTL 5 s（`stored_ms` 起算）。`rm_hs_state_lookup_answer(request_id, peer_instance, mapping_digest, deps_digest, now)` 要求**全部键字段匹配**、ANSWER 未过期、且该 peer 当前仍以同一 ip/instance 在 peer 表中持有有效 HELLO；否则返回 false（不修改状态，const） |
| 失效/离开 | HELLO 变化/新 instance/迁移 ip → 失效该 peer 旧缓存；`rm_hs_state_expire` 中 peer 过期 → 失效其缓存（`answers_invalidated++`）；`rm_hs_state_remove_peer(ip, now)`（先 expire）→ 移除 peer 并失效其缓存，返回是否移除；ANSWER 自身过期 → `answers_expired++`。失效/过期均不回复、不触发 BLOCK |
| 聚合缓存结果 | 读取各缓存 `verdict` 后用 `rm_hs_worst_verdict(verdicts, n)` 合并（任一 BLOCK→BLOCK，否则 DEGRADE，否则 OK；0 个→OK；非法值按 BLOCK 保守处理）。缓存 reasons 可用于日志/报告；完整摘要仍需逐项 `RmHsPeerEval` 或 ANSWER 结果 |
| deps digest | `rm_hs_deps_digest(D, F, out[16])`：确定性非加密摘要（双 FNV-1a 64 位；覆盖 D 的 category/flags/id/version/key 与 F 的四个字段、依赖数量/顺序）；**仅作缓存键**，不是身份/内容哈希，不用于跨端比较/安全判断。调用方改 D/F/任务需换 digest 或 request_id（不跨任务复用） |
| 开关 | `rm_hs_enabled_from_env(value)`：**仅**精确字符串 `"0"` 返回 false；`NULL`/`""`/`"1"`/其它值（含 `"00"`、`" 0"`、`"off"`、`"false"`）均为 true（默认开启）。核心**不读环境变量**；由调用方决定传入 `getenv("MHGU_RM_HANDSHAKE")`（或 ini）并传 `enabled`。`enabled=false` 时：状态机在解析/token 前丢弃全部包（`DROP_DISABLED`）；判定按 legacy（v1 放行+ADVISORY，v2 BLOCK NO_HANDSHAKE）；不发/不答由接线层保证。开关切换应重建/重置状态（`rm_hs_state_init`） |
| 统计 | `RmHsStats`（只诊断，不参与判定）：`hello_rx/duplicate/updated`、`query_rx`、`answer_rx/cached`、`dropped_disabled/self/rate_limit/malformed/spoofed/stale`、`peers_expired/evicted`、`answers_invalidated/expired`；`rm_hs_state_reset_stats`。调用方按需映射为日志；核心不写日志/文件 |
| 发送时机（HELLO 在 §5.4；QUERY/ANSWER 在 §5.5） | HELLO：进网络首 tick、每 2 s、映射/格式/本机 ip/lag 变化立即重发，离线停发并清 peer；详见 §5.4。QUERY/ANSWER：出发（`FN_START` 主路径 / `0x8c02a4` 兜底）与 XTH 中途加入前发 QUERY（`request_id` 单调递增、每次新 id，不跨次复用缓存）、收到即回 ANSWER、750 ms 只重试未答对端、1500 ms 未答按 legacy、换区/重聚/重开由新 `request_id` + 核心 TTL 清理；详见 §5.5 |

### 5.4 接线实现（Slice 1，2026-12-31：HELLO UDP 传输 + 开关 + 报告）

> **范围**：只接线 **HELLO** 的真实传输、开关、tick、身份/格式/lag 快照、日志与 `compatibility.json.handshake`。**不实现** QUERY/ANSWER 发送/应答、任务依赖判定/门禁/F1/UX、F_AUX、B2 格式 v2、effects owner。测试：`tests/test_handshake_host.c`（`make test-handshake-host`，472 checks）与 `tests/test_runtime_mod.c` 新增报告用例（`test_compat_report_handshake`）。证据：[2026-12-31-abi-v18-b4min-wiring.md](evidence/2026-12-31-abi-v18-b4min-wiring.md)。

**模块拆分**：
- **纯宿主层** `runtime/mod_handshake_host.h/.c`：在 `mod_handshake` 核心上维护 host 侧状态（`RmHsHost`：核心 `RmHsState` + 开关/实例/格式/ABI/发送快照/限速日志时钟/计数），所有外部效果经 `RmHsHostOps` 注入（`net_up`、`own_ip`、`now_ms`、`send_broadcast`、可选 `log`/`identity`/`lag_comp`）；无 OS/网络/文件/环境读取、无堆分配；报告格式化 `rm_hs_host_format_report_json()` + 可绑定报告宿主 `rm_hs_host_report_bind()`/`rm_hs_host_report_json()`（供 `runtime_mod_report.inc` 读取，headless 测试可绑定假宿主）。C99 严格编译（`-std=c99 -O2 -g -Wall -Wextra -Werror`）。
- **OS/网络适配层** `runtime/net/handshake.c`（API 声明在 `runtime/net/net.h`）：读取 `MHGU_RM_HANDSHAKE`（`getenv` + `rm_hs_enabled_from_env`，仅精确 `"0"` 关闭；默认开启；**启动时读取一次**，重启生效）；`ldn_net_up()`/`ldn_own_ip()`；`plat_now_ns()/1e6` 单调毫秒；`runtime_mods_identity_snapshot()`；`config_runtime_ready()`/`config_live_lag_compensation()`；`vsock_host_open_udp(RM_HANDSHAKE_UDP_PORT)` / `vsock_host_sendto(..., 0xFFFFFFFF, 47360)` / `vsock_host_close`；日志经 `LOG("[rm] handshake: %s\n")`。单线程模型无新线程：tick 在游戏线程（`runtime/hle/input.c` 的 `fill_state`，与 `hitsync_tick()` 同处），收包在 LDN/vsock 网络线程（`vsock_deliver` 拦截）；适配层用**递归互斥锁**串行 tick/收包/报告快照（递归是必需的：`ldn_send` 会把广播同步回送给本机 `vsock_deliver`，重入 `handshake_udp_received`）。
- **身份快照** `runtime_mods_identity_snapshot(uint32_t *version, uint8_t digest[16], bool *available)`（`runtime/runtime_mod.h`，实现在 `runtime/runtime_mod_identity.inc`）：在 `identity_mu` 下读取映射版本与 `sha256:<32hex>` digest 的**前 16 字节**；映射不可用（含 `runtime_mods_shutdown` 后/未初始化）→ `available=false`、version 0、全零 digest。不改变映射语义/文件/版本；HELLO 无“可用”位，**零 digest + version 0 表示不可用**（与可用空映射 `4f53cda18c2baa0c0354bb5f9a3ecbe5` 可区分）。
- **实例**：进程级随机会话 ID，混合 `plat_now_ns()`、`plat_process_id()`、`ldn_own_ip()`、静态地址与 `arc4random()` 后经 splitmix64 收尾；非零（0 → 1）、不落盘、不持久；同一进程内稳定（HELLO/报告一致）。
- **HELLO 字段**：`magic/version/type` 由核心编码；`instance` 如上；`ip=ldn_own_ip()`；`mapping_version/digest` 取自身份快照（不可用→0/全零）；`abi_actual=18, abi_min=13, abi_max=18`；格式上界 `content_fmt=1, wid_ver=2, save_ver=3, icon_bits=8`（`save_ver=3` 对应当前存档 `VERSION=2`/`PARAMETERS_VERSION=3` 的能力上界，B2 前运行值=3）；header flags bit0=**0**（不声明内容格式 v2；`supports_v2=false`）；可选 `LAG_COMP` TLV：`config_runtime_ready()` 为真时按 `config_live_lag_compensation()` 写 `1(on)/2(off)`，配置未就绪时 `unknown`（不写 TLV，0）。
- **tick（每帧，非阻塞、无等待）**：关闭 → 直接返回（不调任何回调、不开套接字、不发包）。离线（`!ldn_net_up()` 或本机 ip=0）→ 不发包；离线边沿清空全部 peer（显式移除，不计 `peers_expired`）并记一次 `network down: paused (no HELLO sent)`；复位发送节奏使重新上线首个 tick 立即发 HELLO。在线 → 过期 peer（TTL 5 s；过期事件限速日志）；当 `!hello_sent`、距上次成功发送 ≥2000 ms、或**当前 HELLO 内容与上次成功发送不同**时发送；成功后 `hello_tx++`、更新快照/时间；失败（编码或发送回调返回 false）→ `send_fail++`、不更新快照/时间 → **下一 tick 立即重试**（即使变化发生在保活周期内），发送失败日志限速 5 s。本机 ip 在线变化 → 清空旧 peer 并立即重发（视为新网络会话）。变化检测覆盖：映射 version/digest（不可用归一化为 0/零）、本机 ip、格式（`rm_hs_host_set_formats`，为后续 B2/动态格式预留；当前适配层不调用，固定 1/2/3/8）、ABI、lag 值；`supports_v2` 恒 false。
- **接收（`handshake_udp_received`）**：`vsock_deliver` 对 `VPROTO_UDP && dst_port==47360` 在一切游戏侧分发/隔离门之前拦截并 return（游戏不感知、不返回错误）。关闭 → 交核心计数 `DROP_DISABLED`（不解析、不扣限速 token、不建 peer）；离线 → `dropped_offline++`（不解析）；在线 → 核心 `rm_hs_state_ingest`：自 ip/自 instance 丢弃（`DROP_SELF`，含广播回送）、伪造来源（`DROP_SPOOFED`）、限速（16 burst / 8 per s，`DROP_RATE_LIMIT`）、畸形/超长/未知 magic/version/type（`DROP_MALFORMED`；未知 TLV 跳过）、重复/变更/换实例/迁 ip 的 HELLO upsert、QUERY（`query_rx++`，Slice 1 **忽略、不回 ANSWER**）、ANSWER（无 pending → `DROP_STALE`）。新 peer/变更 HELLO 逐条记日志（重复 HELLO 不记）；malformed/rate-limit/spoofed/stale 与 QUERY 忽略记限速日志（5 s）。所有入站路径不阻塞、不抛错给游戏。
- **限速日志口径**：首包/变更 HELLO、发送失败、入站丢弃、QUERY 忽略、peer 过期日志各至多每 5 s 一条（各自时钟；`network down` 为边沿一次）；新/变更 peer 日志按事件记录（受核心入站 8/s 限速约束）；周期保活 HELLO 不记日志。
- **报告**：`runtime_mod_report.inc` 在 `"formats"` 之后输出 `"handshake":`，由 `rm_hs_host_report_json()` 提供：未绑定/宿主未初始化/关闭后 → `null`（现有 headless/单元报告保持 `"handshake":null`）；已初始化 → 对象（禁用时 `enabled:false`、`peers:[]`、`instance` 仍为进程实例、stats 全 0 或计数禁用丢弃）。字段/排序/age/stats 口径见 [COMPAT](RUNTIME-MODS-COMPAT.md) §`handshake` 与 §5.4 上文；报告快照在适配层互斥锁下格式化，与 tick/收包一致；不写路径/句柄/原始字节；`peers[].ip` 为明文虚拟 IPv4。
- **已知限制（Slice 1 / Slice 2b/2c）**：逐项失败 UX/F1 面板、`RMHS_MODE_JOIN`（加入他人任务确认）接线、F_AUX、ANSWER 跨次缓存复用未做（`MHGU_RM_HANDSHAKE_LOG` 已由 2027-01-01 W2 明细日志补上，见 §5.6）；B-entry 隔离期 UDP 47360 已放行（HELLO 与 QUERY/ANSWER 出站均可用）；开关启动时读取一次；端口 47360 写死保留；`FN_START` 之后的新二进制未再实机，真实双实例/跨机/crossplay/Windows/Android/OHOS 均未实测。

### 5.5 接线实现（Slice 2b/2c，2026-12-31：QUERY/ANSWER 门禁 + 出发/中途加入拦截 + `last_gate`）

> **范围**：宿主层门禁状态机 + 适配层单播/提供者/任务声明/参与者 + 游戏侧 `FN_START`/`0x8c02a4`/XTH 中途加入拦截 + `compatibility.json.handshake.last_gate`。**不做**：逐项对话框/F1 面板、`RMHS_MODE_JOIN` 接线、F_AUX、B2 格式 v2、`mhgu.lua` 自动生成 `online`（`MHGU_RM_HANDSHAKE_LOG` 后由 §5.6 补上）。测试：`tests/test_handshake_host.c`（`make test-handshake-host`，551 checks）、`tests/test_runtime_mod.c`（`test_handshake_providers_and_gate`）、`tests/test_handshake_gate.c`（`make test-handshake-gate`，326 checks；游戏侧 `handshake_gate.c` 的无头模型测试，见 §7.2）。证据：[2026-12-31-abi-v18-b4min-gate.md](evidence/2026-12-31-abi-v18-b4min-gate.md)。**仅离线验证；改到 `FN_START` 后未再实机。**

**宿主层 `runtime/mod_handshake_host.{h,c}`**：
- 新 API：`rm_hs_host_gate_begin(h, mode, task, target_ip)`（`mode` = `RMHS_MODE_DEPART/JOIN/MIDJOIN`；`target_ip=0` 用 `participants` 回调枚举全部对端，非 0 只查该 IP）、`rm_hs_host_gate_poll(h, out)`（返回 `RMHS_GATE_IDLE/PENDING/DONE` 并填 `RmHsGateResult{state,mode,verdict,peer_count,quest_id,request_id,timed_out,self_blocked,reason_count,reasons[],summary[256]}`）、`rm_hs_host_gate_cancel(h)`；常量 `RM_HS_GATE_RETRY_MS=750`、`RM_HS_GATE_TIMEOUT_MS=1500`、`RM_HS_HOST_MAX_PROVIDERS=128`。
- `begin`：取消上一个门禁 → 取本机 `quest_online(quest_id)` 与 `providers()` 快照 → `rm_hs_build_deps` + `rm_hs_build_format` + `rm_hs_online_hit_settlement` → `need_resolved = (mode != DEPART && 无 online 声明 && quest_id != 0)` → 收集目标 IP（离线/0 目标：`OK` 立即完成、0 包 0 等待，T12）→ 关闭开关（T16）：对每个目标按 legacy 评估（v1 `OK`+ADVISORY、v2 `BLOCK`+`NO_HANDSHAKE`、0 包）→ 本机 v2 自检：`rm_hs_eval_self` 得 `BLOCK` 且 `rm_hs_format_needs_v2(F)` → `self_blocked` 立即 `BLOCK(FORMAT_UNSUPPORTED)`（不发 QUERY）→ 否则 `request_id = ++next_request_id`（跳过 0）、`rm_hs_state_begin_query`、发 QUERY（`target_count==1` 用单播；多个且无单播回调时广播）、`PENDING`。`build_deps/build_format` 失败返回负错误码且门禁保持 `IDLE`（调用方按无门禁放行）。
- `tick`：网络断开/本机 IP 变化 → 取消 `PENDING`；`PENDING` 时 `elapsed >= 750 ms` 且未重试 → 只对未答目标重发一次；`elapsed >= 1500 ms` → 未答目标按 legacy 评估（`timed_out=true`）并完成。`hs_gate_finalize` 聚合全部目标、`clear_query`、写 `last_gate`、记日志 `gate done: mode=… quest=… <摘要>`（`hs_log` 每次完成一条，不额外限速；按最终化来源的 `log_prefix` 为 `gate timeout`/`gate offline/solo`/`gate disabled`/`gate self-block`/`gate done`）。
- 应答方：收到 `QUERY` → `rm_hs_eval_self(q->deps, q->dep_count, NULL, local_hello, providers)`（`fmt=NULL`，不做格式门）→ `rm_hs_answer_from_eval` → 若带 `NEED_RESOLVED` 且首个 dep 是 quest：用本机 `quest_online` + `rm_hs_build_deps` 回填 `resolved[]`（编码超 1024 B 时去掉 `resolved` 重编码）→ 单播回 `from_ip`；`answer_tx++`，限速日志 `query answered: req=… from=… deps=… verdict=…`。
- 请求方：`hs_handle_answer` 只接受 `PENDING` 且 `request_id` 匹配、来源在目标表且未答过的 ANSWER；`rm_hs_eval_with_answer(deps, fmt, opts, peer_hello, ans)`；`need_resolved && resolved_count>0` 时用 `resolved[]` 重建 F 并 `rm_hs_eval_self` 自检，取更差判决；全部目标答完立即完成。核心的 `rm_hs_state_ingest` 仍负责 peer 新鲜度/实例/映射 digest/pending 校验与 `DROP_STALE`。
- 统计：`RmHsHostStats` 增 `query_tx/answer_tx/answer_rx`（`compatibility.json.handshake.stats` 暂不导出这三项，保持 `hello_tx/hello_rx/drops/malformed` 不变）。
- 报告：`rm_hs_host_format_report_json` 在 `stats` 后追加 `,"last_gate":{"quest":N,"mode":"depart|join|midjoin","verdict":"OK|DEGRADE|BLOCK","peers":N,"timed_out":true|false,"summary":"…"}`，仅当本进程做过门禁（`has_last_gate`）时出现；`summary` 中非 ASCII 字符替换为空格、`"`/`\` 转义。禁用/未初始化/关闭后仍为 `null` 或 `enabled:false` 对象（同 §5.4）。

**适配层 `runtime/net/handshake.c` / `net.h`**：`RmHsHostOps` 追加 `send_unicast`（`vsock_host_sendto(fd, frame, len, to_ip, 47360)`；`to_ip==0` 走广播）、`providers`（`runtime_mods_handshake_providers`）、`quest_online`（`runtime_mods_handshake_quest_online`）、`participants`（`ldn_players(ips, NULL, max)`，离线/0 返回 0）；新增 `handshake_gate_begin/poll/cancel`（与 HELLO 共用递归互斥锁，未初始化返回 `RMHS_ERR_ARG`/`RMHS_GATE_IDLE`）。`ldn.c`：`ldn_players()` 的 `ips`/`names` 均可为 NULL；`ldn_send()` 的 B-entry 隔离门放行 UDP 47360。

**提供者/任务声明 `runtime_mod_identity.inc` + `runtime_mod.h`**：`runtime_mods_handshake_providers(out, cap)` 在 `report_mu` 下遍历活动 claim（`content_kind()` 1..13 → 规范 category/kind：weapon_piece/icon_slot/style_id/model_id/equipment/trait/weapon_type→EQUIPMENT，item/recipe/custom→REWARD，monster→SPECIES，quest→QUEST，map→MAP），解析 `content_meta` 顶层 `online`（`rm_hs_online_parse`）填 `guest_id/version/formats` 并展开 `provides[]` 为 `RMHS_CAT_BEHAVIOR` 提供者；再在 `identity_mu` 下用 B1.2b 映射补 `key`/`legacy_ids[]`/`status`（`disabled`/`orphan`）；上限 128。`runtime_mods_handshake_quest_online(quest_id, out)` 在 `report_mu` 下按 `kind==9`（quest）找 `guest_id==quest_id`（或 `guest_id==0 && claim.id==quest_id`）的 `online` 声明。不改 ABI/导出/映射语义。

**游戏侧 `runtime/hle/handshake_gate.c`（新）**：
- `handshake_gate_init()`（`main.c` 在 `handshake_init()` 后调用）装 3 个 outer hook：`handshake:start_gate`（`FN_START 0x5bf934`）、`handshake:sel_tick`（`FN_SEL_UPDATE 0x5b7b94`）、`handshake:depart_gate`（`FN_TOWN_DEPART 0x8c02a4`）；`handshake_gate_tick()`（`hle/input.c` 的 `fill_state`，紧跟 `handshake_tick()`）推进超时后的恢复标记与提示。
- **主路径 `FN_START`**：离线/任务内（`sQuest+0xd0 != 0`，`latejoin.c` 让中途加入者进场走此路径）/0 对端/无 ordered quest（`sel+0xd68`）→ 直接原函数（零包零等待）。否则 `handshake_gate_begin(RMHS_MODE_DEPART, {quest_id}, 0)`：`PENDING` → 记 `pending/from_start/quest_id` 并返回 0（调用方 `0x9868b8` 跳到游戏自身的取消路径 `0x986a14`，HUD/输入/hub 状态完全不动）；同步 `BLOCK`（自拦）→ 弹 `Quest Blocked (Mod Handshake)` 并返回 0；同步 `OK/DEGRADE`（关闭开关的 legacy / 0 目标）→ 记 `approved_depart` 后原函数（`DEGRADE` 弹 `Mod Handshake Warning`；若原函数返回非 1 则清掉批准标记）。
- **出发状态的有效期**。新查询开始前清除上次出发状态，包含同步完成与启动失败。等待和恢复期间核对选择器、任务、房间与对端 IP 集合，忽略槽位重排。轮询还要匹配模式、任务和请求编号。只清理本地出发状态，避免取消共用宿主门禁上的中途加入请求。选择器更新钩子未安装时由兜底路径负责查询。
- **恢复**：`handshake_gate_tick()` 看到门禁 `DONE` 且非 `BLOCK` → 置 `resume_start`（`DEGRADE` 同时弹提示）；`BLOCK` → 清状态并弹 `Quest Blocked (Mod Handshake)`；`IDLE`（如断网取消）→ 清状态。下一个 `FN_SEL_UPDATE(sel)` 帧钩子里 `resume_start && !in_quest() && sel+0xd68 == quest_id` → 仅在 `call1(FN_START, sel)` 期间置 `approved_start`（重入 `town_start_gate` 后消费许可并置 `approved_depart`）→ 返回 1 时 `sel+0xd65 |= READY|DEPART`，随后调用原 `0x5b7b94`（与 `quickhunt.c` 相同：update 把 bit3 变成 `request=4`，区域 walking update 再到 `0x8c02a4` 出发）；返回非 1 清空。
- **兜底 `0x8c02a4`**：`FN_START` 已批准的同一 quest → 清批准并原函数（不重复查询）；`PENDING` 同 quest → 清 `FLAG_DEPART` 与 `request` 等下一帧恢复；否则自行 `gate_begin`：同步 `DONE BLOCK` → `depart_cancel_restore()`（`sel+0x1e0=3`、清 `DEPART|READY`、区域 `AREA_MODE/AREA_NEXT` 还原为 1、清 `L_8bd330` 的 `+0x199` 输入锁）后返回；`PENDING` → 清 `request` 等恢复；`OK/DEGRADE` → 原函数。
- **取消恢复**。握手来源和兜底是否接管输入锁分别记录。兜底第一次暂停出发时保存区域与输入锁对象。即使握手来自主入口，拒绝、取消、掉线或恢复失败也会释放仍属于本次出发的锁。区域与输入锁分别比对地址，选择器还要核对任务，允许原任务已清零。成功交接和已进任务时不做城镇恢复。多人出发入口在放行或暂停前先处理 `request=3`，等待游戏消费取消请求。重新确认替换旧等待时，释放旧锁和标志位，不把旧取消写进新请求。

**中途加入 `runtime/hle/quest_party_join.h`**：`PJ_GRANT` 选定槽位后、`quest_B_entry_request()` 与 `bentry_quarantine` 之前 `handshake_gate_begin(RMHS_MODE_MIDJOIN, {quest_id, map_id}, host_ip)`：`PENDING` → `pj.phase=8`（保持 `lj_display=1`，不发请求）；同步 `DONE`：`BLOCK` → 弹 `Mid-Join Blocked (Mod Handshake)` + `pj_stop("handshake_blocked")`，否则（`DEGRADE` 弹提示）照常 `phase=3` + `quest_B_entry_request()`；`begin` 失败按无门禁放行。`phase==8` 每轮 `handshake_gate_poll`：`DONE` 同上，`IDLE` 或模式、任务、请求编号不匹配 → `pj_stop("handshake_cancelled")`，超时沿用 `pj.until`（120 s）。达到截止时间时优先执行 `pj_stop("timeout")`，同帧收到批准或降级也不排队入场。每轮核对 `pj_select` 保存的原槽位、IP、GUID、实时连接和本地槽位，身份失效以 `owner_identity` 停止，不请求准备资源。

### 5.6 W2 明细日志（2027-01-01，`feat/abi-v18-handshake-detail-log`，仅离线）

> **范围**：只加 `MHGU_RM_HANDSHAKE_LOG=1` 明细日志；不改 wire format/ABI/导出/报告 schema/开关语义/网络行为；仍仅离线/假传输验证，未实机。

- **开关**：`getenv("MHGU_RM_HANDSHAKE_LOG")` 经 `rm_hs_detail_log_from_env`（仅精确 `"1"` 开启；NULL/""/"0"/"01"/"true" 等均关；默认关）→ `RmHsHostConfig.detail_log`；`handshake_init()` 读取一次，重启生效；与 `MHGU_RM_HANDSHAKE` 独立（关握手时仍可开明细，但此时无收发；禁用时的入站会记 `drop reason=disabled`）。
- **输出**：经既有 `ops->log` → `LOG("[rm] handshake: %s\n")`，每行前缀 `detail: `；**不额外限速**（核心入站 8/s + 16 burst 限速仍生效）；开关关闭时不产生任何 `detail:` 行，原有 5 s 限速日志口径不变。`handshake_init()` 启动行追加 `detail_log=on|off`。
- **事件**（一行一事件）：
  - `tx=hello reason=first|changed|periodic ip=… instance=0x… len=… mapping=v… digest=… abi=a/min/max formats=content/wid/save/icon lag=on|off|unknown`；失败 `tx=hello len=… ok=0 reason=encode|send`；
  - `rx=hello from=… ip=… instance=0x… duplicate=0|1 updated=0|1 len=… …`（重复 HELLO 也记明细；普通 `peer … hello/updated` 日志仍只在非重复时记）；
  - `tx=query req=… mode=depart|join|midjoin quest=… deps=… flags=0x.. to=…|broadcast len=… ok=0|1 retry=0|1`（有单播回调时 `to=<ip>`，广播回退时 `to=broadcast`）；
  - `rx=query from=… req=… mode=… deps=… flags=0x.. verdict=… resolved=… answer=1 len=…`；评估/编码/发送失败 `answer=0 why=eval|encode|send`；
  - `rx=answer from=… req=… accepted=1 verdict=… reasons=a,b resolved=…`；未接受 `accepted=0 why=no-gate|wrong-req|not-target|duplicate|no-hello|eval`；
  - `gate begin mode=… quest=… target=auto|<ip> targets=… need_resolved=0|1 deps=… online=0|1`、`gate pending req=… targets=… started_ms=…`、`gate retry req=… elapsed_ms=…`、`gate timeout req=… elapsed_ms=… unanswered=…`、`gate cancel req=…`、`gate final req=… mode=… quest=… verdict=… peers=… self_blocked=0|1 timed_out=0|1 reasons=…`；
  - 入站丢弃 `drop from=… len=… reason=disabled|offline|rate-limited|malformed|spoofed|stale|invalid`（`self` 回送不记明细，避免每次广播回环刷屏）。
- **脱敏说明**：明细行只含 **LDN 虚拟 IPv4**（如 `10.0.0.x`，与既有日志/报告 `peers[].ip` 同源，不是公网/路由可达地址）、**进程随机 `instance`**（每次启动随机、不持久化）、映射 `version`/16 B `digest`（哈希，非明文内容）、ABI/formats/lag、`request_id`、`quest_id`、verdict/reason 名称与帧长；**不含**原始/十六进制报文、真实 IP/MAC、账号/主机/好友码、mod 文件路径/内容、存档数据或资源路径。开放问题⑧（报告是否默认脱敏）不因本项改变。
- **实现**：`rm_hs_detail_log_from_env`（`runtime/mod_handshake.{h,c}`）；`RmHsHostConfig.detail_log` / `RmHsHost.detail_log` / `hs_log_detail` / `hs_fmt_reasons`（`runtime/mod_handshake_host.{h,c}`）；适配层 `runtime/net/handshake.c` 读环境变量并在启动日志记录；`tests/test_handshake.c`（仅精确 `"1"`，1388 checks）、`tests/test_handshake_host.c`（默认关无 `detail:` 行；HELLO tx first/periodic、rx new/duplicate/updated、self 不记、malformed/offline 丢弃、门禁 begin/pending/tx=query/rx=query/answer/rx=answer/final、retry/timeout/cancel、发送失败；613 checks）。
- **证据**：[2027-01-01-abi-v18-handshake-detail-log.md](evidence/2027-01-01-abi-v18-handshake-detail-log.md)。

## 6. 版本、回滚与旧端行为

- **协议版本化**：`RMHS` 版本只在语义不兼容时递增；同版本内只追加 TLV/字段并忽略未知项；旧端遇到未知版本/类型直接忽略（不回复、不报错）。`formats`/`mapping` 字段各自版本化，与 ABI v18 解耦。
- **回滚开关（Slice 1 已接线环境变量）**：`MHGU_RM_HANDSHAKE=0`（**仅精确字符串 `"0"`**；`NULL`/`""`/`"1"`/`"00"`/`"off"`/`"false"` 等均保持默认开启）在 `handshake_init()` 启动时读取一次（重启生效；无 ini 项、无运行时热切换）→ 行为退化为“无握手”：不打开 47360 套接字、不发 HELLO；入站 47360 数据报由核心按 `DROP_DISABLED` 计数并忽略（不解析、不建 peer）；`compatibility.json.handshake` 输出 `{"enabled":false,"protocol":1,"instance":"0x…","peers":[],"stats":{"hello_tx":0,"hello_rx":0,"drops":<n>,"malformed":0}}`；不写任何持久状态；v1 组合与旧行为不变（核心判定 `enabled=false` 按 legacy：v1 放行+ADVISORY，v2 依赖 BLOCK(NO_HANDSHAKE)）。**Slice 2b/2c**：关闭开关时门禁 `gate_begin` 不发任何 QUERY，立即按 legacy 评估每个对端（v1 任务 `OK`+ADVISORY 直接放行、v2 任务 `BLOCK(NO_HANDSHAKE)` 拦截），`tick` 不做任何事；单行提示与 `last_gate` 仍按评估结果输出。B2 格式 v2 自身独立特性开关仍未实现（本 Slice 恒 `content_fmt=1`、header flags bit0=0，不发任何 v2 数据/标志）；**只有握手判定 OK 且双方声明格式支持时才启用**。真实游戏内回滚演练未做（改到 `FN_START` 后未再实机）。
- **旧端无握手**：旧端不监听 47360、不识别 `RMHS`/F_AUX 新 magic → 无 `HELLO`；新端按 legacy 处理（见 §4.2），保留旧组合，不发送 v2 数据。旧宿主即使不转发 F_AUX 未知消息，也只会让新端互相看不到握手 → 安全退回 legacy（v2 被拦），不会误发。旧端自己发的数据（`WID2`/v1 存档/旧协议）继续被新端按 v1 处理。
- **首次启用顺序**：先合入 B4-min（默认握手开启但 v2 格式仍关闭）→ 双实例验证 → 再启 B2 格式 v2；若回滚，先关格式 v2 再考虑握手开关。
- **B2 前置**：`GSP1` 等 mod 私有协议不在本协议内；它们可在 B4 完整版/各自握手中声明，B4-min 只提供 `behaviors[]` 字段与判定位置，不替 mod 决定语义。

## 7. 测试矩阵（B4-min 验收）与当前离线覆盖

> **口径（2026-12-31，接线 Slice 1 + Slice 2b/2c 后）**：下表“离线核心覆盖”= `tests/test_handshake.c`（`make test-handshake`，1388 checks / 0 failures；纯协议库 + 离线判定/状态机，无真实网络/游戏/UI）；“仍待”列中标明已由接线层离线覆盖的部分见 §7.1（Slice 1，`tests/test_handshake_host.c`，`make test-handshake-host`，现 613 checks / 0 failures；假 ops/时钟/发送/日志/身份，无 OS/网络/游戏/UI）与 §7.2（Slice 2b/2c：QUERY/ANSWER 门禁、出发/中途加入拦截的宿主层状态机、`last_gate` 报告、`test-runtime-mod` 的提供者/任务声明用例、`tests/test_handshake_gate.c` 326 checks 的 `handshake_gate.c` 游戏侧钩子模型测试）。**离线/假传输通过 ≠ B4-min 验收项完成**：T14 双实例、真实旧端混房、真实游戏线程（`FN_START` 改后的新二进制）与回滚演练均未做，逐项 UX/F1 面板未做；B4-min 门禁仍未达成（§1/§8）。

| # | 场景 | 期望 | 离线核心覆盖（已实现，`tests/test_handshake.c`） | 仍待（接线/实机/未实现） |
| --- | --- | --- | --- | --- |
| T1 | 旧端 + 旧端（无握手） | 完全旧行为；不发 `RMHS`；无 v2 | 等价覆盖：`rm_hs_eval_peers` 0 peers → `OK`/0 reasons/0 peers（含 F 需要 v2 仍 `OK`）；legacy+v1 → `OK`+`ADVISORY`；禁用开关 → 忽略包/legacy；核心无任何发送路径 | **Slice 1 接线层离线**：离线不发/不等、开关关闭不发/入站丢弃且报告 `enabled:false`、v2 标志恒 0（不发 v2 数据）；**仍待**：旧端实机（真实旧构建无端口/无报包）、真实 LDN 中旧端混房 |
| T2 | 旧端 + 新端，v1 任务 | 新端按 legacy 放行；旧端无感；`OK`+advisory | 等价覆盖：legacy peer + v1 F（含 WID2/save3/icon8 不算 v2）→ `OK`、`reasons=[ADVISORY]`、逐项 ADVISORY、不调用 lookup；摘要 `verdict=OK advisory=...` | 真实旧端对局；接线层不向旧端发 v2 |
| T3 | 旧端 + 新端，任务需要 v2（>0xffff/WID3/新存档） | `BLOCK(NO_HANDSHAKE/FORMAT_UNSUPPORTED)`；不向旧端发 v2 数据 | 等价覆盖：legacy + `content_v2`/`wid_min=3`/`save_min=4`/`icon_min=16` 任一 → `BLOCK` + `NO_HANDSHAKE`、逐项 NO_HANDSHAKE、不调用 lookup | 实际发送路径的硬门（不得先发 v2 再降级）；真实旧端混房 |
| T4 | 新端 + 新端，v1 任务 | `OK`；无握手也允许旧组合 | 等价覆盖：HELLO v1 + 匹配 keyed 项 → `OK` 无 reasons；unkeyed/unknown v1 数字依赖（`version_or_hash=0`）→ `OK`+`ADVISORY`（lookup 找到同 id 或找不到均放行）；legacy 路径见 T2 | 真实双新端；双端 HELLO 实机送达 |
| T5 | 新端 + 新端，双方支持 v2，任务需要 v2 | `OK`，启用 v2；`WID3` 只在握手后出现 | 等价覆盖：HELLO v2（flags+content_fmt=2，wid=3/save=4/icon=16）+ F v2 → `OK` 无 reasons；2 peer 聚合同；HELLO/QUERY/ANSWER 字节流端到端（v2 flag、QUERY 依赖解码、ANSWER 缓存）；T5 单/多 peer | 实际 B2 格式 v2 载荷/WID3/存档 v4（未实现）；“只在握手后出现”由 B2/接线保证 |
| T6 | 新端 + 新端，只有单端支持 v2 | `BLOCK(FORMAT_UNSUPPORTED)`；任务不可出发；其它任务可玩 | 等价覆盖：peer v1 HELLO + F v2 → `BLOCK`+`FORMAT_UNSUPPORTED`、逐项 FORMAT_UNSUPPORTED、不调用 lookup、摘要 `format_unsupported=...`；矛盾 HELLO（flag 与 content_fmt 不一致）同样拒绝 v2；wid/save/icon 低于最小值的逐字段 gate；其它任务（换 D/F）不受影响 | 真实双端；B2 启用前的实际门禁接线 |
| T7 | 单端缺地图提供者（地图 78 / 自定义场景；Akumi 三种眠鸟） | `BLOCK(MISSING)` 并列出 map key/id；其它任务正常 | 等价覆盖：keyed 必需 map 在 peer lookup 无提供项 → `BLOCK`+`MISSING`、摘要 `missing=map:akumi/map/sleeping-bird`、peer_id 0；同一 peer 提供另一地图时换 D → `OK`；端到端 QUERY/ANSWER 缓存路径；缺失项与 optional/cosmetic 混合同测 | 真实 map 78/自定义场景与 Akumi 三种眠鸟实机；地图提供者声明来源（开放问题③） |
| T8 | 同号异物（蛮颚龙 1.1 vs gu-levels 0.9.21 道具 3180–3187） | `BLOCK(SAME_ID_DIFF_CONTENT)`；指出双方 key/ID | 等价覆盖：同 key 同 id 哈希不同 → `SAME_ID_DIFF_CONTENT`；同 id 不同 key（anjanath-lab vs gu-levels 3180）→ `SAME_ID_DIFF_CONTENT`；unkeyed 同 id 哈希不同 → `SAME_ID_DIFF_CONTENT`；test 逐项回显 `id`/`peer_id`/`peer_version_or_hash` 与本地 key；摘要 `same_id_diff_content=reward:...`；端到端 ANSWER 字节 | 真实 3180–3187 夹具/双实例（Akumi）；`content_hash` 定义与身份层映射（B1.2b） |
| T9 | 映射版本不同但所需项 key↔id↔内容一致 | `OK`（逐项比较）；报告标出 digest 差异 | 等价覆盖：key 相同/哈希相同、`mapping_version` 与 digest 不同 → `OK`（`local_mapping_known` 时 reasons=`[ADVISORY]`，不 BLOCK）；同 key 跨数字 id（3510↔3180）→ `OK`、`peer_id` 回显；同 key 不同 id 且哈希不同 → `SAME_ID_DIFF_CONTENT`；版本相同 digest 不同 → ADVISORY | B1.2b 真实 `mapping.json`/`mapping_version`/digest 已可生成；**Slice 1** `handshake.peers[]` 已输出各 peer 的 `mapping_version`/`mapping_digest`（可对比差异）；**仍待**：逐项比较/ADVISORY 判定接线与真实双端映射差异实机 |
| T10 | 仅表现不同（Effekseer 刀光 vs 原生刀光；HUD/音效） | `OK` 或 `DEGRADE(COSMETIC)`；不拦（CDD） | 等价覆盖：cosmetic 项缺失 → `DEGRADE`+`COSMETIC`；cosmetic 内容哈希不同 → `DEGRADE`+`COSMETIC`；cosmetic 行为版本不同 → `DEGRADE`+`BEHAVIOR_MISMATCH`；cosmetic 匹配 → `OK`；optional 内容/行为不匹配 → `DEGRADE`（保留真实 reason）；required 同情况 → `BLOCK`；摘要/聚合 | 真实 Effekseer vs 原生刀光、HUD/音效差异与 effects owner（B1.2b/U32）；mod 声明 cosmetic 的来源 |
| T11 | 双方均关闭 `LagCompensation` | 命中/结算相关任务 `DEGRADE`/advisory；非阻断 | 等价覆盖：`local_lag_comp=false`+`hit_settlement=true`+HELLO LAG_COMP=off → `DEGRADE`+`ADVISORY`（逐项仍 `NONE`）；peer on/未声明、local on、非命中任务 → 无效果；同时有缺失必需项 → 仍 `BLOCK`（`MISSING`+`ADVISORY`）；LAG TLV 编解码/畸形拒绝 | 本机设置读取与任务类型判定接线；对端实际 `LagCompensation` 上报；真实命中/结算回归（slamacraft/CDD） |
| T12 | 离线单人 | 不发包、不等待；本地 U32 就绪/状态照常 | 等价覆盖：0 peer → `OK`/0 reasons/0 peers（含 F v2）；禁用状态无 peer；核心无时钟/无 socket/无发送路径 | 游戏线程接线：`ldn_net_up()`/hub 成员为空时确实不发不等；U32 就绪/状态路径不受影响（未接入，天然不影响） |
| T13 | 3–4 人局、中途加入、peer 离房/换区/重聚、重开任务 | 每人独立 `ANSWER`、聚合正确；缓存失效/重查；无残留 | 等价覆盖：3 peers（OK/DEGRADE/OK → DEGRADE；OK/BLOCK/DEGRADE → BLOCK）、4 peers 评估聚合；peer leave 移除 peer+失效缓存+迟到 ANSWER stale；重复 HELLO 保缓存、变更 HELLO 失效、requery/clear/新 request_id、ANSWER 缓存 TTL 5 s、pending TTL 5 s、满表淘汰（peer 4/pending 4/answer 8）；3 peer 状态机缓存与聚合；同 request 覆盖；实例变更/迁移 ip | 真实 3–4 人局、中途加入流程、换区/重聚/任务重开、真实成员离开事件；`to_ip`/广播路由（QUERY 未带 to_ip，传输层过滤） |
| T14 | 双实例 Windows 原生 LDN；以及 Ryu/room crossplay（UDP 路径） | `HELLO/QUERY/ANSWER` 可送达；F_AUX 不可用时仍工作 | **未覆盖**（离线核心无 socket/传输；不能替代） | **Slice 1 已接线** UDP 47360 HELLO 广播（`vsock_host_open_udp/sendto` + `vsock_deliver` 端口拦截）、vsock/ldn 复用、报告；**Slice 2b/2c** 已接线 QUERY/ANSWER 单播/广播与 `FN_START`/`0x8c02a4`/XTH 中途加入拦截（§5.5），并在同日 Linux 双实例初版（旧拦截点）观察到 `OK` 出发与缺件 `BLOCK`（会话记录，未入库），随后改到 `FN_START` 的新二进制**未再实机**；**仍待**：Windows 双实例原生 LDN、Ryu/room crossplay 实际 UDP 投递、F_AUX 回退、逐项 UX；`run191` 仅单实例 LDN；T14 **未通过** |
| T15 | 畸形包/超长/未知版本/伪造来源/高频重放/本机广播回送 | 丢弃或限速；不崩溃、不计 BLOCK；自过滤生效 | 等价覆盖：HELLO/QUERY/ANSWER 逐项畸形（magic/version/type/保留位/保留字/长度不匹配/截断/尾随/TLV 截断或越界/已知 TLV 非法/重复/未知 TLV 跳过/坏 key/超上限/超 1024 B）→ 拒绝或 malformed 丢弃；伪造来源（`hello.ip != from_ip`）→ spoofed；自 ip/自 instance → self；令牌桶 16 burst/8 per s（含 124/125/249/250 ms 边界、畸形包扣 token、限速先于解析）；重复 HELLO 刷新；未知版本/类型不 BLOCK、不改缓存；无堆/无全局（valgrind 0 errors/0 leaks） | **Slice 1 接线层离线**：经 `rm_hs_host_receive` 真入口覆盖零长/短包/坏 magic/版本/未知 type/保留位/保留字/长度不符/截断/超 1024 B/未知 TLV 跳过/自 ip 回送/自 instance/伪造来源/限速（16 burst、124/125 ms、畸形扣 token、self 不扣）/禁用/离线/QUERY 忽略/报告 stats/限速日志；**仍待**：真实 UDP 广播回送、跨机伪造/重放压力与真实日志观测 |
| T16 | 关闭握手开关 / 回滚 | 退化为 legacy；v2 全部不可用；旧组合不受影响 | 等价覆盖：`rm_hs_enabled_from_env`（仅 `"0"` 关闭）；`eval` `enabled=false` + HELLO → legacy（v1 `OK`+ADVISORY、v2 `BLOCK`+NO_HANDSHAKE、不调用 lookup）；state `enabled=false` → 全部包 `DROP_DISABLED`（不解析/不扣 token/不建 peer）；离线 0 peer `OK` | **Slice 1 接线层已接**：`getenv("MHGU_RM_HANDSHAKE")` + `rm_hs_enabled_from_env`（仅精确 `"0"`；启动时读取一次）；关闭→不开 47360 套接字、不发 HELLO、入站按 disabled 丢弃、报告 `enabled:false`+空 peers；**仍待**：真实游戏回滚演练（关握手→v2 不可用→旧组合正常）、B2 格式 v2 自身独立开关（未实现）、ini/运行时切换 |

**离线测试命令与结果**：`make test-handshake` → 严格 `clang -std=c99 -O2 -g -Wall -Wextra -Werror`（只链接 `runtime/mod_handshake.c`）→ `handshake: 1388 checks, 0 failures` / `OK`；valgrind `--leak-check=full`：`1,388 checks`（W2 明细日志后）、`0 errors from 0 contexts`、`0 bytes in 0 blocks`（1 alloc/1 free 为 libc/valgrind 自身）；`git diff --check` 通过。`make test-handshake-host` → 严格 `clang -std=c99 -O2 -g -Wall -Wextra -Werror`（`tests/test_handshake_host.c` + `runtime/mod_handshake_host.c` + `runtime/mod_handshake_deps.c` + `runtime/mod_handshake.c`）→ `handshake-host: 613 checks, 0 failures`（W2 明细日志后），valgrind `--leak-check=full` 0 errors / 0 bytes lost；`make test-handshake-deps` → 严格 `clang -std=c99 -O2 -g -Wall -Wextra -Werror`（`tests/test_handshake_deps.c` + `runtime/mod_handshake_deps.c` + `runtime/mod_handshake.c`）→ `handshake-deps: 739 checks, 0 failures`，valgrind `--leak-check=full` 0 errors / 0 bytes lost；`test-runtime-mod` 3280 checks（+33，含 `test_compat_report_handshake` 与 `test_handshake_providers_and_gate`；leak 2836/0、0/0）；`make ci` 通过；详见 [B4-min 核心证据](evidence/2026-12-31-abi-v18-b4min-core.md)、[B4-min 接线 Slice 1 证据](evidence/2026-12-31-abi-v18-b4min-wiring.md)、[B4-min 依赖纯模块 Slice 2a 证据](evidence/2026-12-31-abi-v18-b4min-deps.md)、[B4-min 门禁 Slice 2b/2c 证据](evidence/2026-12-31-abi-v18-b4min-gate.md) 与 [STATUS](RUNTIME-MODS-STATUS.md)。

### 7.1 接线 Slice 1 离线覆盖（`tests/test_handshake_host.c`，Slice 1 时点 472 checks；`test-runtime-mod` 报告用例；表中 QUERY/ANSWER 项已由 §7.2 补齐）

> 假 ops（`net_up`/`own_ip`/单调毫秒/发送捕获/日志捕获/身份快照/lag）驱动纯宿主层；`test_compat_report_handshake` 通过 `rm_hs_host_report_bind()` 把假宿主接入真实 `runtime_mod_report.inc` 导出路径并校验 `compatibility.json`（JSON 合法、对象/`null`/禁用、重复导出逐字节一致）。**仍不是**真实 LDN/UDP/双实例验证。

| T | 本 Slice 已覆盖（离线/假传输） | 仍待（真实/未实现） |
| --- | --- | --- |
| T1 | 离线不发；开关关闭不发、入站不解析；报告 `enabled:false`；HELLO flags bit0=0、格式 1/2/3/8（不含 v2） | 旧端实机混房；真实 LDN 无对端场景 |
| T2/T3 | 本 Slice 不发任何 v2 标志/载荷（`supports_v2=false`、`content_fmt=1`）；开关关闭 HELLO 不发出；QUERY/ANSWER 未实现（收到 QUERY 只记 `query_rx`，不回） | 旧端对局、QUERY/ANSWER 判定与“不向旧端发 v2”的实际发送路径 |
| T4/T5/T6 | HELLO 真实编码/广播（2 s 保活、变化立即重发）、接收/解析/建立 peer、报告 peers（含格式/ABI/映射/lag/age）；QUERY/ANSWER 未接线 | 双新端实机、v2 载荷/WID3/存档 v4、格式门实际接线 |
| T7/T8/T9/T10/T11 | 映射 version/digest 进入 HELLO（不可用→0/全零；B1.2b 快照）；peer 映射/格式/lag 进入报告；lag TLV on/off/unknown 与变化重发 | 任务依赖 D/F 解析、判定/门禁/UX、真实内容/表现/lag 回归 |
| T12 | 离线（`ldn_net_up` 假/本机 ip 0）不发、不等、清 peer、入站丢弃；开关关闭无发包；在线 0 peer 仍发 HELLO 以发现对端 | 真实游戏离线/单人 tick 实测；U32 路径实机回归（未改 U32） |
| T13 | peer 表：2 peer 报告排序、重复 HELLO、变更 HELLO、同 ip 换实例、同实例迁 ip、满 4 淘汰最旧、TTL 5 s 过期、离网清空 | 真实 3–4 人局/中途加入/换区重聚/重开任务；QUERY/ANSWER 缓存与 pending |
| T14 | **未覆盖**（仅 Adapter 代码 + 假发送；无真实 socket/双实例） | 全部：Windows 双实例原生 LDN、Ryu/room crossplay UDP 送达、F_AUX 回退、实机双端 HELLO 互见 |
| T15 | 真入口 `rm_hs_host_receive`：零长/短包/坏 magic/版本/未知 type/保留位/保留字/长度不符/截断/超 1024 B/未知 TLV 跳过/自 ip 回送/自 instance/伪造来源/限速（16 burst、124/125 ms、畸形扣 token、self 不扣）/禁用/离线/QUERY 忽略；报告 stats；限速日志 | 真实 UDP 广播回送/跨机伪造/重放压力；真实收包线程与日志观测 |
| T16 | `MHGU_RM_HANDSHAKE` 仅精确 `"0"` 关闭（NULL/""/"1"/"00"/" 0"/"off"/"false" 均启用）；关闭→无发送/无 socket/入站 disabled 丢弃/报告 `enabled:false`；禁用状态不扣 token | 真实游戏内回滚演练；B2 格式 v2 独立开关；ini/运行时切换（`MHGU_RM_HANDSHAKE_LOG` 明细日志由 §7.3 覆盖） |
| 报告 | `test_compat_report_handshake`：未绑定→`handshake:null`、启用+1 peer→精确对象+JSON 合法+重复导出字节一致、解绑→`null`、禁用→`enabled:false`+空 peers；`runtime_mods_identity_snapshot` 空映射/不可用/关闭后 | 真实游戏内 F1 导出、真实 peer 报告、脱敏策略（当前含明文虚拟 IP+实例） |

### 7.2 接线 Slice 2b/2c 离线覆盖（`tests/test_handshake_host.c` 551 checks（+79，后续 W2 明细日志 +62 → 613）；`test-runtime-mod` 3280 checks（+33）；`tests/test_handshake_gate.c` 326 checks）

> 宿主层为假 ops / 内存回环总线（`n_bcast`/`n_ucast` 直接 `rm_hs_host_receive` 到对端）；`test-handshake-gate` 把真实 `runtime/hle/handshake_gate.c` 编进测试（`G2H` 重定向到 malloc 的假 guest 窗口、桩 `hle_register`/`fnhook_set_outer`/`fnhook_call_original`/`guest_call`/`ldn_*`/`handshake_gate_begin/poll/cancel`/`overlay_notice_for`，`guest_call(FN_START)` 重入已安装的钩子），无 OS/网络/游戏。**离线通过 ≠ 实机通过**：`FN_START` 主拦截、`0x5b7b94` 恢复、`0x8c02a4` 兜底已由 `test-handshake-gate` 做**模型级**覆盖（返回 0 不写游戏对象、恢复置 `READY|DEPART`、兜底还原选择器/区域/输入锁），但真实 `FN_ENTER`、`0x5b7b94` 的 `request=4` 与区域 update 只在实机里串起来；XTH 中途加入覆盖 `quest_party_gate.h` 的同步决策和 `phase=8` 轮询，入场请求、停止与显示状态使用桩，见证据 §6。

| T | Slice 2b/2c 已覆盖（离线/假传输） | 仍待（真实/未实现） |
| --- | --- | --- |
| T2/T3 | 对端不回：750 ms 重试一次（`query_tx +1`）、1500 ms 超时未答对端按 legacy 评估（v1 `OK`+`advisory`、`timed_out=true`）；关闭开关（`MHGU_RM_HANDSHAKE=0`）：v1 立即 `OK`+advisory、0 包，v2 立即 `BLOCK`+`no_handshake` | 真实旧端/超时实机；重试与超时的实机时序 |
| T4/T9 | 双端 HELLO 后 depart gate 端到端：匹配 keyed quest+map（不同数字 id、不同映射 digest）→ `OK`；报告输出 `last_gate` 对象 | 真实双新端实机（改到 `FN_START` 后未再实机） |
| T5/T6 | 本机 v2 需求自检（`content_v2` 而本机 HELLO 为 v1）→ 立即 `BLOCK`、`self_blocked=true`、`format_unsupported`、不发 QUERY；对端 v1 + F v2 → `BLOCK` | B2 v2 载荷/WID3/存档 v4（未实现） |
| T7/T8/T10/T11 | 经真 QUERY/ANSWER 路径：缺必需 map → `BLOCK(MISSING)`；同号异物 → `BLOCK(SAME_ID_DIFF_CONTENT)`；cosmetic 缺失 → `DEGRADE(COSMETIC)`；双方 LagComp off + `hit_settlement` → `DEGRADE`+`advisory`；加入端 `NEED_RESOLVED` 回填后自检缺件 → `BLOCK` | 真实 mod 组合（map 78 / 同号异物 / Effekseer / LagComp）实机 |
| T12 | 离线/0 参与者：`gate_begin` 立即 `OK`、`peer_count=0`、0 次单播；`handshake_gate.c` 在 `!ldn_net_up()` 或 `ldn_players<=0` 直接透传 | 真实游戏离线/单人 tick 实测（未实机） |
| T13 | 3 peer 聚合（B 有 map、C 无 map → `BLOCK`、`peers=2`）；每个目标独立 ANSWER、全答完即完成；`hs_handle_answer` 只接受目标表内且未答过的来源 | 真实 3–4 人局、中途加入实机、换区/重聚/重开 |
| T14 | **未覆盖**（仅适配层代码 + 假单播；无真实 socket/双实例/游戏） | 全部（见 §7 与 §5.5） |
| T16 | 关闭开关的 `gate_begin`：立即 legacy、0 包；`last_gate` 照常输出 | 真实游戏内回滚演练（改到 `FN_START` 后未再实机） |
| 提供者/任务声明 | `test_handshake_providers_and_gate`：`runtime_mods_handshake_providers()`（map/quest claim + behavior provides + keyed 映射）、`runtime_mods_handshake_quest_online()`、用真实 `HOST` 回调驱动 depart gate → `BLOCK`、`compatibility.json` 的 `last_gate` | 真实 mod 的 `online` 声明/提供者快照在实机出发/中途加入中的判定 |
| 游戏侧钩子（`test-handshake-gate`，326 checks；模型级） | 3 个 outer hook 安装（`0x5bf934` / `0x5b7b94` / `0x8c02a4`）；`FN_START` 透传（离线/任务内/0 对端/无 ordered/`begin` 失败/非法 `r0` 回退 `*G_SELECTOR`）；`PENDING` 返回 0 + 选择器/区域/main 逐字节不变 + 重复确认不二次查询；tick PENDING/BLOCK/IDLE；`PENDING→OK` 恢复（`FN_SEL_UPDATE` 重入 `FN_START`、`0xd65` 置 `READY|DEPART`、再调原 `0x5b7b94`、`0x8c02a4` 直接放行不二次查询）；同步 OK/DEGRADE（提示 `Mod Handshake Warning` 5 s）/OK 但原函数返回 0（清批准）/BLOCK（提示 7 s、不调原函数）；`0x8c02a4` 兜底（BLOCK 还原 `request 4→3`、清 `DEPART|READY`、区域 `mode/next`、`ready` 分支、`main+0x199`；PENDING 清位；tick OK 重新置 `DEPART`；tick DEGRADE/BLOCK/IDLE）；恢复中止（改选任务/进任务/非法选择器/原函数拒绝）；换任务重查 | 真实 `FN_ENTER`/重编译 `0x5b7b94`/区域 update 的串联；`phase=8` 之后的真实资源准备与入场；实机 `BLOCK` 后可移动、`OK` 恢复进图、XTH `mode=midjoin`、`MHGU_RM_HANDSHAKE=0` 回滚 |

### 7.3 W2 明细日志离线覆盖（`tests/test_handshake_host.c` 613 checks；`tests/test_handshake.c` 1388 checks）

- 开关解析：`rm_hs_detail_log_from_env` 仅精确 `"1"` 为真（NULL/""/"0"/"01"/" 1"/"true"/"on" 均假）；`RmHsHostConfig` 零初始化默认关。
- 默认关：tick/收 HELLO/收坏包不产生任何 `detail:` 行；原有 5 s 限速日志不变。
- 开启：HELLO tx `first`/`periodic`、rx `duplicate=0/1`/`updated=0/1`、self 回送不记 `reason=self`、malformed/offline 丢弃、门禁 begin/pending/tx=query/rx=query answer/rx=answer accepted/gate final、retry（750 ms）/timeout（1500 ms）/cancel、发送失败 `ok=0 reason=send` 各产生预期明细行；普通日志行保持原口径。
- 仍待：真实游戏/真实网络日志观测与实机验证（T14 等，未做）；日志是否默认脱敏仍是开放问题⑧（明细日志本身只含虚拟地址/随机实例/哈希/长度）。

### 7.4 Windows x64 双实例实机补验（2027-01-02，W4/W5/W13-V6，部分通过）

> 隔离构建（`mhguxx-relink.exe` SHA-256 `8D3930FF…E50D3`、`mhgugame.dll` SHA-256 `A4D2E8A0…9FF5E`，基于 master `a233ccde`）在 Windows x64 正版 GU 1.4.0 上以本机原生 LDN 双实例（host 端口 `39500`，guest 端口 `39501`、加入 `127.0.0.1:39500`）运行；日志节选、报告摘要与本地归档清单见[证据](evidence/2027-01-02-windows-v18-w4-w5-v6-gate.md)。

- **T7-A（对端缺必需地图）**：`gate begin ... deps=2` → `tx=query req=1` → `rx=answer ... verdict=BLOCK reasons=missing,advisory` → `gate done ... missing=map:hs-map/map/arena advisory`；toast `Quest Blocked (Mod Handshake) [<peer>] missing map hs-map/map/arena ...`；`BLOCK` 后 `STICK_DOWN` 移动成功，双端 `sdlquit` 正常退出 code 0（含 `handshake: stopped`、`lifecycle stage: shutdown`）。
- **T7-B（发起端本机缺图自检 + 换任务）**：`gate self-block ... verdict=BLOCK ... missing=map:hs-map/map/arena`、`req=0`（未向对端发 QUERY）；同会话取消 10101、承接 10102 出发 → `gate done ... verdict=OK peers=1 advisory=quest:10102` 并进入任务加载。**注意**：该轮 toast 显示 `[local] lacks required v2 format support...` 与日志 `reasons=missing` 不一致（见 §7.4 末条）。
- **T8（对端同号异物）**：`gate done ... verdict=BLOCK ... same_id_diff_content=map:hs-map/map/arena advisory`；toast `same id diff content map hs-map/map/arena (local=#78, peer=#78)`。
- **T10（仅表现不同）**：双方 `hs-quest-degrade,hs-map` → `verdict=DEGRADE ... cosmetic=behavior:hs-quest-degrade/behavior/fx`；toast `Mod Handshake Warning ... may continue`，继续进入 10101 任务加载。
- **T6（本机缺 v2 格式）**：`gate self-block ... verdict=BLOCK ... format_unsupported=quest:hs-quest-v2/quest/q11401,map:hs-map/map/arena`、`req=0`；`BLOCK` 后可移动；取消 10101 改接 10102 出发 `verdict=OK ... advisory=quest:10102` 并进入任务加载。
- **T16（`MHGU_RM_HANDSHAKE=0` 回滚）**：host `handshake: disabled (MHGU_RM_HANDSHAKE=0); no HELLO sent`、入站 HELLO `drop ... reason=disabled`、报告 `enabled=false, peers=[], hello_tx=0, hello_rx=0`；guest 报告 `enabled=true, peers=[], hello_tx=96, hello_rx=0`；两端无 QUERY；host 10101 出发 `gate disabled ... verdict=OK ... advisory=...` 并进入任务（host 报告 `last_gate.peers=1` 与顶层 `peers:[]` 并存，已记录）。
- **W1 `RMHS_MODE_JOIN`（任务看板，不匹配）**：host `hs-quest,hs-map` 已承接 10101、guest `hs-quest` 从看板确认加入 → guest `gate self-block ... verdict=BLOCK ... missing=map:hs-map/map/arena`、`req=0`；toast `Quest Join Blocked (Mod Handshake)` + 面板“加入任务失败。”，停留看板，返回 hub 后可导出 `last_gate={mode:"join", verdict:"BLOCK", ...}`。
- **重复查询观察**：真实 UI `FN_START` 在 OK/DEGRADE 场次出现 `req=1`、`req=2` 两次相同 verdict 的 `gate begin/query/answer/final`（约 0–300 ms 间隔）；T7-B、T6 和看板不匹配的本机自检拦截为 `req=0`，T7-A 与 T8 的对端拦截则收到 `req=1` 的应答。
- **发现的文案问题**：T7-B 与看板不匹配加入日志/报告均为 `reasons=missing`，但 toast 显示 `lacks required v2 format support. Use a v1-compatible quest/loadout.`。源码 `runtime/mod_handshake_host.c` 的 `hs_collect_gate_issues()` 在 `self_blocked` 分支无条件写入 `RMHS_REASON_FORMAT_UNSUPPORTED`（`category=0`，无 key/id），未保留实际 self-block reason；已开 [#159](https://github.com/MHRelink/MHGUXX-Relink/issues/159) 跟踪。
- **仍未覆盖**：XTH `mode=midjoin`（`phase=8`）、Ryu/room crossplay（UDP 路径）与 F_AUX 回退、真实旧端 `1.1-preview` 混房、看板匹配（OK/DEGRADE）放行、发起端同号异物自检、3–4 人局/换区/重聚；T14 的 Ryu/room crossplay 子项与真实旧端混房仍待。T1–T13/T15 的离线口径见上表，本节的实机通过不改变 B4-min 其余门禁结论。

## 8. 分工、验证依赖与未决

- **2027-01-02 Windows x64 实机进展（部分通过）**：Windows 双实例原生 LDN、T6/T7/T8/T10/T16 与 `RMHS_MODE_JOIN` 不匹配拦截已由 W13/V6 认领实测（日志节选、报告摘要和归档清单见[证据](evidence/2027-01-02-windows-v18-w4-w5-v6-gate.md)，摘要见 §7.4）；XTH `mode=midjoin`、Ryu/room crossplay、旧端混房、看板匹配放行及 3–4 人局仍未做。
- **自动化（实现时）**：假 LDN 传输的 `HELLO/QUERY/ANSWER` 状态机、超时/缓存/聚合、格式门、未知 TLV/版本、限速；`compatibility.json` handshake 节、日志/开关；CI 夹具不依赖真实网络。
- **实机/联机分工（原计划；W13/V6 已测子项见 §7.4）**：slamacraft — Windows 双实例（旧/新混房、单端停用、跨武器观察、换区重聚、退房清理、客机上报与两端 HP 核对；GS 4100；可借 #76 队员快照、#78 TX/RX 统计定位）；Akumi-xu — Windows 隔离混装与四组联机用例（旧端混房、单端缺地图、同号异物、仅表现不同）、三种眠鸟地图 78、司银龙两形态、RP5 Android ARM64；CDD0321 — Windows 普通版 vs 启用版、旧插件、Effekseer vs 原生刀光不阻断、特效 owner 回收；维护者 — 协议/宿主实现、测试夹具、文档与矩阵。
### 8.1 当前实现状态（2026-12-31，B4-min 核心 + 接线 Slice 1 + 依赖/判定纯模块 Slice 2a + 接线 Slice 2b/2c 门禁）

> 本节保留 2026-12-31 的验收基线。后续 Windows 部分实测见 §7.4，未覆盖项不能按通过计算。

- **已交付（核心离线 + Slice 1 接线离线/无头 + Slice 2a 依赖纯模块离线 + Slice 2b/2c 门禁离线/主机测试；均未实机）**：
  - **核心**：`runtime/mod_handshake.h` + `runtime/mod_handshake.c`（纯 C99 协议库：冻结 wire format、HELLO/QUERY/ANSWER 编解码、`rm_hs_eval*` 判定与聚合、摘要、`rm_hs_deps_digest`、peer/pending/ANSWER 缓存、限速、自过滤/伪造过滤、开关解析）；`tests/test_handshake.c`（1380 checks）与 `make test-handshake`（接入 `make ci`）。
  - **接线 Slice 1（HELLO 传输/开关/报告）**：`runtime/mod_handshake_host.h/.c`（纯宿主层，回调注入，C99，无 OS/网络/heap）、`runtime/net/handshake.c`（适配层：`MHGU_RM_HANDSHAKE`、LDN 状态、`plat_now_ns`、B1.2b 身份快照、`config_live_lag_compensation`、虚拟 UDP 47360 套接字、端口拦截、递归锁、日志）、`vsock.c` 端口拦截、`main.c`/`hle/input.c`/`nvn/vulkan/device.c` 初始化/tick/关闭接线、`runtime_mods_identity_snapshot()`（`runtime_mod.h` + `runtime_mod_identity.inc`）、`runtime_mod_report.inc` 的 `handshake` 对象（未初始化/关闭后仍 `null`）；`tests/test_handshake_host.c`（472 checks，`make test-handshake-host` 接入 `make ci`）与 `test-runtime-mod` 的 `test_compat_report_handshake`（+77 checks）。
  - **依赖/判定纯模块 Slice 2a**：`runtime/mod_handshake_deps.h/.c`（纯 C99：`content_meta` 顶层可选 `"online"` JSON 解析、提供者快照查找、`D`/`F` 构建器、`hit_settlement` 辅助、ANSWER 校验、answer-derived 判定与本机自检）；`tests/test_handshake_deps.c`（739 checks，`make test-handshake-deps` 接入 `make ci`，valgrind 0/0）。**未接线**到运行时宿主/网络/游戏 hook/F1/UX，未改 `mhgu.lua`。
  - **接线 Slice 2b/2c（QUERY/ANSWER 门禁 + 出发/中途加入拦截 + `last_gate`）**：`runtime/mod_handshake_host.{h,c}` 门禁状态机（§5.5）、`runtime/net/handshake.c` 单播/提供者/任务声明/参与者回调与 `handshake_gate_begin/poll/cancel`、`runtime_mods_handshake_providers/quest_online`（`runtime_mod_identity.inc` + `runtime_mod.h`）、`ldn.c`（`ldn_players` 允许 `names==NULL`；B-entry 隔离门放行 UDP 47360）、`runtime/hle/handshake_gate.c`（`FN_START 0x5bf934` 主拦截→取消走 `0x986a14`，`0x5b7b94` 帧钩子置 `READY|DEPART` 恢复，`0x8c02a4` 兜底并 `depart_cancel_restore`）、`runtime/hle/quest_party_join.h`（中途加入 `phase=8`）、`runtime/hle/input.c`（`handshake_gate_tick`）、`runtime/main.c`（`handshake_gate_init`）、`Makefile`（host 测试链接 `mod_handshake_deps.c`；`test-handshake-gate` 加入 `make ci`）；`tests/test_handshake_host.c` **551 checks**（`test_gate_and_query_answer`，+79）、`test-runtime-mod` **3280 checks**（`test_handshake_providers_and_gate`，+33）与 `tests/test_handshake_gate.c` **326 checks / 0 failures**（`test-handshake-gate`，`handshake_gate.c` 无头模型测试：`FN_START` 透传/挂起/`BLOCK` 不写游戏对象、`FN_SEL_UPDATE` 恢复置 `READY|DEPART`、`0x8c02a4` 兜底与 `depart_cancel_restore`、恢复中止、换任务重查）；`make ci`、valgrind（host 0/0；gate 148/0 0 errors 0 bytes；leak 2836/0、0/0）、`make -j` 主程序链接通过。**仅离线**：`FN_START` 改后的新二进制未再实机；逐项 UX/F1、`RMHS_MODE_JOIN`、ANSWER 跨次缓存复用未做。`phase=8` 的门禁处理已由模型覆盖，真实入场仍待验证。**未改 ABI/导出**（v18 1016 B / 69 导出）。
  - **W1 加入门禁（2027-01-01，`RMHS_MODE_JOIN` 接线，仅离线）**：`runtime/hle/handshake_gate.c` 新增 `FN_BOARD_JOIN (0x980808)` 外层钩子 `board_join_gate`（在 `req->state==0` 调用 `f_5bf558` 前读取 `FN_BOARD_ENTRY 0x5bd8c0` 的 `quest_id`/`poster_slot`，经 `ldn_slot_ip()` 解析发布者 IP，未知回退 `0`，以原生轮询实现非阻塞 `RMHS_MODE_JOIN` 门禁：`PENDING` 返回 `0`、`BLOCK` 提示并返回 `3` 退回看板、`OK`/`DEGRADE` 透传原函数）；`tests/test_handshake_gate.c` 扩至 **355 checks / 0 failures**（+29）、valgrind 0/0。
  - 证据 [2026-12-31-abi-v18-b4min-core.md](evidence/2026-12-31-abi-v18-b4min-core.md)、[2026-12-31-abi-v18-b4min-wiring.md](evidence/2026-12-31-abi-v18-b4min-wiring.md)、[2026-12-31-abi-v18-b4min-deps.md](evidence/2026-12-31-abi-v18-b4min-deps.md)、[2026-12-31-abi-v18-b4min-gate.md](evidence/2026-12-31-abi-v18-b4min-gate.md)、[2027-01-01-abi-v18-b4min-join-gate.md](evidence/2027-01-01-abi-v18-b4min-join-gate.md)；口径 §3.3/§4.1/§4.4/§5.3/§5.4/§5.5/§5.6。
- **未实现/仍待（不宣称完成）**：
  1. **QUERY/ANSWER 与门禁/UX 的剩余项**：逐项失败对话框/F1 门禁面板、ANSWER 跨次缓存复用（换区/重聚/重开显式清缓存靠新 `request_id` + 核心 TTL）、`mhgu.lua` 自动生成 `online`/`logical_key`（未改）、`provides[]` 仅 behavior；`FN_START` 与 `FN_BOARD_JOIN` 均未实机（`BLOCK` 后可移动/退回看板、`OK` 恢复进图/加入、XTH `mode=midjoin`、`MHGU_RM_HANDSHAKE=0` 实机回滚均未验证）；
  2. **传输后续**：F_AUX 可选路径、47360 配置化/端口冲突策略、真实 `vsock/ldn` 双实例投递验证（B-entry 隔离期 47360 已在 Slice 2b/2c 放行）；
  3. **开关/回滚**：`MHGU_RM_HANDSHAKE=0` 已接线（启动读取一次，仅精确 `"0"`），但真实游戏内回滚演练与 ini/运行时切换未做；
  4. **报告**：`handshake` 已输出宿主对象（enabled/protocol/instance/peers/stats）与 `last_gate`（quest/mode/verdict/peers/timed_out/summary；仅做过门禁后出现），但 `mapping` 本地摘要仍未实现（不伪造），逐项 `missing[]/conflicts[]` 未单列（只在 `last_gate.summary` 内）；`peers[].ip` 当前为明文虚拟 IPv4（脱敏策略未定）；
  5. **身份依赖**：B1.2b 身份映射已落地，HELLO 携带其 version/digest 快照（映射不可用→0/全零）；跨端映射对比/ADVISORY 判定接线属 QUERY/ANSWER 阶段；
  6. **实机/联机**：T14（Windows 双实例原生 LDN、Ryu/room crossplay UDP、F_AUX 回退）与 T1–T13/T15/T16 的真实对局验证全部未做；真实游戏内 `handshake` 报告导出/日志/回滚未实机；
  7. **B2 格式 v2**：`WID3`/新 `mAttr`/存档 v4/`WPN10`/u16 图标槽均未实现；核心只做能力门，本 Slice 恒 `content_fmt=1`、flags bit0=0、不发 v2 数据。
- **门禁判定**：§1 五条门禁中，第 1 条已具备“协议/字段/判定算法 + 传输承载（UDP 47360）+ HELLO/QUERY/ANSWER 收发 + 出发/加入/中途加入拦截 + 逐项失败明细提示与 F1 状态面板（2027-01-01 W2 离线补上）+ 开关/明细日志/报告”（`RMHS_MODE_JOIN` 已由 2027-01-01 W1 离线补上，`MHGU_RM_HANDSHAKE_LOG` 已由 W2 补上，见 §5.6），但 `FN_START`/`FN_BOARD_JOIN`/F1 面板均未实机；第 2 条（T14 双实例网络验证）**未做**；第 3 条（旧端不接收 v2 数据的实际发送路径）因 B2 v2 未启用、无 v2 载荷，仅有“不发 v2 标志/数据”的离线保证，真实旧端混房未验证；第 4 条（开关与回滚）已接线 `MHGU_RM_HANDSHAKE=0` 并离线测试（关闭时门禁不发包、立即 legacy 评估），真实回滚演练未做；第 5 条依赖 B1.2b 身份映射（已落地，HELLO 已携带快照）。**B4-min 门禁未达成，B2 格式 v2 仍不得启用。**

- **开放问题**：① B4-min 是否只落 UDP（F_AUX 延后）及 47360 端口是否需要避让/可配置；Lua `rm.net_ldn_open` 也能绑 47360，需声明保留端口/冲突策略；② 握手放宿主核心还是内置 RM 模块、是否复用 `rm.net_ldn_*` 句柄；③ 任务依赖的声明来源（guest 任务行推导 vs `content_meta` 的 `online` 字段 vs manifest `[online]`/可选导出，谁填 `behaviors/equipment/rewards`）；④ “同一内容”的 `version_or_hash` 定义（定义 JSON 摘要 vs 含资源哈希；与身份文档 `content_hash` 统一）；⑤ 判定是各端自算还是宿主汇总、加入端在只知道 `quest_id` 时的查询轮次；⑥ 旧端“不支持”与“暂时没回”在超时内不可区分时的 UX；⑦ 是否允许旧端混房时降级使用 v1 装备/任务（哪些内容可降级由 mod 声明）；`providers[]`/`mod_version` 的来源（`[mod] version` 是否必填、与 content hash 的关系）；⑧ 对端 IP 是否写入导出报告/默认脱敏；⑨ 关闭开关的精确语义（仅停发包 vs 同时禁 v2）；⑩ 跨平台（Android/OHOS）对 LDN 虚拟网络 UDP 的覆盖与端口占用测试。

## 9. 明确不在 B1.1 范围

B1.1 不实现本协议的任何部分：没有握手报文/端口/缓存/开关/UI/报告字段，不修改 `modlist`/`roomkind`/`ldn`/`vsock`/`rm.net_ldn_*`/`rm_native_quest_party_v1`/`rm_native_net_ldn_status_v1`，不宣称联机验证。B1.1 只交付 v18 表、能力查询、生命周期/就绪、环境查询与文档；B4-min 的设计以本文为准，实现前需按 §1 门禁评审并补 wire-format 细节。

**B4-min 状态（2026-12-31，接线 Slice 1 + Slice 2b/2c 后）**：本节描述的是 B1.1 的边界；B4-min 的**纯协议库/离线判定/状态机/离线测试**已作为后续独立交付落地（`runtime/mod_handshake.{h,c}`、`tests/test_handshake.c`、`make test-handshake`；见 §3.3/§4.1/§5.3/§7/§8.1 与 [核心证据](evidence/2026-12-31-abi-v18-b4min-core.md)）；**接线 Slice 1** 已落地 HELLO 的 LDN 虚拟 UDP 47360 收发、`MHGU_RM_HANDSHAKE=0` 开关、游戏线程 tick、B1.2b 身份/格式/lag 快照、`compatibility.json.handshake` 对象与 `tests/test_handshake_host.c`（见 §5.4/§7.1 与 [接线证据](evidence/2026-12-31-abi-v18-b4min-wiring.md)）；**接线 Slice 2b/2c** 已落地 QUERY/ANSWER 门禁状态机、`FN_START`/`0x8c02a4`/XTH 中途加入拦截、`last_gate` 报告与单行提示（见 §5.5/§7.2 与 [门禁证据](evidence/2026-12-31-abi-v18-b4min-gate.md)），但仅离线，`FN_START` 改后未再实机。B1.1 本身仍未包含握手。B4-min 的 **逐项失败 UX/F1 面板、`RMHS_MODE_JOIN` 接线、T14 双实例网络验证、F_AUX** 与 B2 格式 v2 仍不在已交付范围（`MHGU_RM_HANDSHAKE_LOG` 已由 2027-01-01 W2 明细日志补上，见 §5.6）；B4-min 门禁未达成。

## 10. 参考

- [B1 RFC](RUNTIME-MODS-ABI-V18-RFC.md)（§7 握手门禁摘要、§9 验证矩阵、§11 开放问题）
- [身份规则](RUNTIME-MODS-ABI-V18-IDENTITY.md)（逻辑键/映射版本/digest/诊断报告，握手的依赖字段来源）
- [API 参考](RUNTIME-MODS-API.md)（M5-6 LDN：`rm.net_ldn_*`、状态/队员查询；LDN 数据报语义与限制）
- 源码：`runtime/net/ldn.c`（F_AUX、`ldn_send_aux`、modlist 0xEC）、`runtime/net/vsock.c`（`vsock_host_open_udp/sendto/recvfrom`、47318/47319 保留端口）、`runtime/net/modlist.h`、`runtime/net/roomkind.h`、`runtime/net/hitsync.c`（Hello 1 s/TTL 3.5 s、crossplay UDP 47318）、`runtime/net/ldn_mod.h`、`runtime/mod_quest_party.h`、`runtime/mod_ldn_status.h`
- [注册表上限评估](evidence/2026-12-30-registry-limits.md)、[加载器依赖/诊断](evidence/2026-12-30-loader-deps-diagnostics.md)（U31 阻塞点）
- [B4-min 核心交付证据](evidence/2026-12-31-abi-v18-b4min-core.md)（wire format/判定/状态机/测试/限制）；源码 `runtime/mod_handshake.h`、`runtime/mod_handshake.c`、`tests/test_handshake.c`
- [B4-min 接线 Slice 1 证据](evidence/2026-12-31-abi-v18-b4min-wiring.md)（HELLO UDP 47360 传输/开关/报告/测试/限制）；源码 `runtime/mod_handshake_host.h/.c`、`runtime/net/handshake.c`、`runtime/net/vsock.c`（47360 拦截）、`runtime/runtime_mod_report.inc`、`runtime/runtime_mod_identity.inc`、`tests/test_handshake_host.c`
- [B4-min 依赖/判定纯模块 Slice 2a 证据](evidence/2026-12-31-abi-v18-b4min-deps.md)（`online` 声明解析/提供者查找/D 与 F 构建/answer-derived 判定/自检）；源码 `runtime/mod_handshake_deps.h/.c`、`tests/test_handshake_deps.c`
- [B4-min 接线 Slice 2b/2c 证据](evidence/2026-12-31-abi-v18-b4min-gate.md)（QUERY/ANSWER 门禁状态机/提供者与任务声明/`FN_START` 出发拦截与 `0x5b7b94` 恢复/`0x8c02a4` 兜底/XTH 中途加入 `phase=8`/`last_gate`/离线上限与未实机项）；源码 `runtime/mod_handshake_host.h/.c`、`runtime/net/handshake.c`、`runtime/runtime_mod_identity.inc`、`runtime/hle/handshake_gate.c`、`runtime/hle/quest_party_join.h`、`runtime/hle/input.c`、`runtime/main.c`、`tests/test_handshake_host.c`、`tests/test_runtime_mod.c`
- issue [#85](https://github.com/MHRelink/MHGUXX-Relink/issues/85)
