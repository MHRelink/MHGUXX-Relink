# Runtime Mods ABI V18：内容身份规则与机器可读诊断（B1.2b 已实现）

- 状态：**B1.2b 身份映射已实现（2026-12-31，Linux 无头/CI；2027-01-01 补充 [Wine 单机验证](evidence/2027-01-01-wine-v2-u32.md)，原生平台与联机待验）**：逻辑键声明、`runtime_mods/.identity/mapping.json`、`mapping_version`/`digest`/`content_hash`、预留（`id`+`legacy_ids`）、逻辑键冲突（`RM_CONFLICT_IDENTITY`）与兼容性报告 `identity` 扩展；不改公共 ABI/API/导出（仍 v18 1016 B、v17 992 B、69 项导出）。**B4-min 接线 Slice 1（2026-12-31）** 已把映射版本/digest 前 16 字节经 `runtime_mods_identity_snapshot()` 接入 HELLO 与 `handshake.peers[]`（不可用→version 0 + 全零 digest；映射语义不变），并输出 `compatibility.json.handshake` 对象（未初始化/关闭后仍 `null`）；QUERY/ANSWER 判定/门禁/UX 与 T14 双实例未做，**B4-min 门禁未达成**。**仍未实现**：effects owner 计数/失败回滚（B1.2b/U32 follow-up）、QUERY/ANSWER 与门禁/UX、B2 格式 v2/U28b/U29、B4 完整握手；`legacy_ids` 迁移/孤儿清理/跨端合并/回滚工具均未做（见 §2.2/§7）。U28a（8 个 catalog-only kind host 侧 u32）与 B1.2 报告 schema 2 已先行合入；B1.1 已交付 v18 表、能力查询、生命周期/就绪、环境查询、manifest 能力协商。证据：[B1.2b 身份映射](evidence/2026-12-31-abi-v18-b12-identity.md)、[B1.2 报告](evidence/2026-12-31-abi-v18-b12-report.md)、[B4-min 核心](evidence/2026-12-31-abi-v18-b4min-core.md)、[B4-min 接线 Slice 1](evidence/2026-12-31-abi-v18-b4min-wiring.md)、[U28a](evidence/2026-12-31-u28a-content32.md)、[B1.1](evidence/2026-12-31-abi-v18-b1.md)。
- 依据：issue [#85](https://github.com/MHRelink/MHGUXX-Relink/issues/85) 评论（Akumi-xu、XiaoWoNiubBo、slamacraft、CDD0321，2026-12-31）与维护者 B1 设计回复；[B1 RFC](RUNTIME-MODS-ABI-V18-RFC.md)、[握手门禁](RUNTIME-MODS-ABI-V18-HANDSHAKE.md)、[注册表上限评估](evidence/2026-12-30-registry-limits.md)、[兼容性报告](RUNTIME-MODS-COMPAT.md)。
- 基线：`5cbe6218`（U28a 合并后 master；含 B1.1、B1.2 报告 schema 2、U28a）；B1.2b 在 `feat/abi-v18-b12-identity`。源码行号会漂移，以符号为准。

## 1. 现状与问题（已核对）

| 现有机制 | 事实 | 局限 |
| --- | --- | --- |
| 数字 ID / claim | `content_kind()` 定义 13 类范围；`RmClaim { owner, kind, id, json }` 的 `id` 为 `uint32_t`（U28a）；first-claim-wins；冲突报 `content id <kind> 0x.. already claimed by mod <id>` 并记 `RM_CONFLICT_CONTENT_CLAIM`；回滚/卸载/shutdown 释放 | 号由加载顺序/先到先得决定；停用后号可被抢占；同号异物（蛮颚龙 1.1 vs gu-levels 0.9.21 的 3180–3187）；重启不保留归属 |
| `content_meta` JSON | 占号后由属主写 ≤8192 B JSON；`id` 是模组本地串（如 `regtest:valor`、`trade:blade_forge`）；跨模组可读 | 同名不同模组可重名；无稳定逻辑键/映射版本/冲突判定 |
| 实例 | `RmInstance.content_id` 为 `uint32_t`（U28a）；运行时表，不落盘 | 不解决持久身份 |
| guest 存档/网络 | 真正落盘/上线的身份是 guest 数字 ID：装备 ID（`save/mod.rs:19-20` 的 `equipment/upgrade: u16`、WID2 `p+10`、`mAttr` bits 1..16）、风格 ID（`save/styles.rs:21-31` 的 u16 键、`mAttr` TAG bits 4..19）、道具 `item_id: u16`（`save/mod.rs:67`）、怪物/地图/任务各自宽度 | 换号后旧存档属于谁不可判；无法仅凭数字判断同号是否同内容；联机无法核对关键映射 |

**结论**：数字 ID 是运行时/guest 物理键，不能单独承担跨加载顺序、停用/重启用、存档与联机比对的**稳定身份**。B1.2b 在数值 ID 之上实现宿主侧的**逻辑键 + 归属 + 映射版本 + 预留 + 逻辑键冲突诊断**；它只改 host 的 claim/meta/报告语义，不改 guest 表、存档、网络、公共 ABI 或导出。

## 2. 已实现契约（B1.2b）

> 本节描述**实际已实现**的行为；与旧提案不同的地方以本节为准。所有长度按字节（ASCII/UTF-8 原样）；哈希为 SHA-256，输出 `"sha256:"` + 小写十六进制前 32 个字符（前 16 字节）。实现：`runtime/runtime_mod_identity.h`、`runtime/runtime_mod_identity.inc`、`runtime/runtime_mod.c`（claim/meta/init/shutdown 接入）、`runtime/runtime_mod_report.inc`（报告）；测试：`tests/test_runtime_mod.c::test_identity_mapping`。

### 2.1 键格式与声明

- **完整键**：`<owner>/<kind>/<local>`，例 `ident-a/item/scale`。
  - `owner` = 宿主持有的实际 `RmMod.id`（不信任 `content_meta` JSON 自述；当前 `RmMod.id` 缓冲 32 B）。映射文件加载时额外要求 `owner` 非空、≤48 B、字符集 `[A-Za-z0-9._-]`（与 mod id 规则一致，拒绝 `.`/`..`）。
  - `kind` = `content_kind()` 的**规范名**（`item`/`equipment`/`trait`/`monster`/`quest`/`map`/`recipe`/`custom`/`weapon_piece`/`icon_slot`/`style_id`/`model_id`/`weapon_type`）；旧别名（`weapon`、`item_id` 等）不是合法映射 kind。
  - `local` 匹配 `[A-Za-z0-9._:-]{1,64}`；完整键 ≤128 B（当前 owner/kind 上限下实际最长 48+1+12+1+64=126 B，仍显式检查）。ASCII 字节精确比较、区分大小写。
- **声明位置**：现有 `content_meta` JSON 的**顶层可选字段**（无新 API/ABI/导出；Lua `rm.content_meta(kind,id,json)`，native `rm_native_content_meta_set_v1` 同一路径）：
  - `"logical_key":"<local>"`（字符串）：声明逻辑键。**只有显式 `logical_key` 才进入映射**。
  - `"aliases":[strings]`（可选）：显式别名数组。
  - `"id"`：若为非数字字符串（不是纯十进制整数，可带 `+`/`-`），追加为一个别名；数字 JSON 值或数字字符串（如 `"id":123`、`"id":"123"`）**不是**别名。`mhgu.lua` 的 `"id":"<ns:path>"` 保持 unkeyed，除非它自己显式加 `logical_key`（B1.2b 未改 `mhgu.lua`/registry 去生成 `logical_key`）。
  - **别名规则**：显式 `aliases` 逐项必须为字符串且 1..128 B；`id` 别名同样 1..128 B；合并后去重、按字节序排序，最多 8 个（唯一数 >8 → 错误）。重复别名不报错（去重）。空字符串/超长/非字符串元素/非数组 → 错误。`aliases` 可以包含任意字节（除 NUL），映射/报告安全转义；空数组合法。
  - **`content_hash`** = `"sha256:"` + SHA-256(**调用时传入的 `content_meta` 原始 JSON 字节**) 的前 32 个十六进制字符。规范化/重新序列化不会发生；空白差异会改变摘要。
- **无 `logical_key`** → unkeyed/legacy（旧行为不变；即使 `"id"` 是字符串/数字、或有 `"aliases"` 字段也不创建键/映射）。若 meta 非 JSON 或根不是 JSON 对象（私有/任意文本）也按 unkeyed 处理（不报错）。重复 JSON 键/非法 JSON 按非 JSON 处理（unkeyed）。
- **有 `logical_key` 时的声明错误**（`rm_host_content_meta_set` 返回 −1，`c->json` 与映射均不更新；错误串前缀 `identity:`）：
  - 非字符串 `logical_key`（含 `null`/数字/数组）：`identity: logical_key must be a string`
  - `local` 不匹配正则（含空串/含 `/`/空格/65+ 字节）：`identity: logical_key must match [A-Za-z0-9._:-]{1,64}`
  - 完整键 >128 B：`identity: logical_key too long (full key must be <= 128 bytes)`
  - `aliases` 非数组或含非字符串：`identity: aliases must be an array of strings`
  - 显式别名长度非法：`identity: alias must be 1..128 bytes`；来自字符串 `id` 的别名非法：`identity: alias from string id must be 1..128 bytes`
  - 唯一别名 >8：`identity: too many aliases (max 8)`
- **绑定文件**：当 `logical_key` 合法时，`rm_host_content_meta_set` 先完成映射绑定/更新（或冲突拒绝），成功后才替换 claim 的 `c->json`；失败时旧 meta 保持原样。

### 2.2 映射文件、版本、digest 与严格校验

- **路径**：`<runtime_mods>/.identity/mapping.json`（`H->dir` 即运行时模组根目录；测试为 `obj/runtime-mod-test/mods/.identity/mapping.json`）。`.identity` 以 `.` 开头，不会被 mod 自动发现。**无 key 的 unkeyed 使用不会创建 `.identity` 或文件**；首次成功的 keyed 绑定才创建（`mkdir .identity` + tmp + rename）。
- **文件格式**（紧凑单行 JSON + 行尾 `\n`；固定字段顺序、无多余空格）：
  ```json
  {"schema":1,"mapping_version":7,"digest":"sha256:<32hex>","entries":[{"owner":"anjanath-lab","kind":"item","key":"anjanath-lab/item/scale","id":3510,"legacy_ids":[3180],"aliases":["anjanath-lab:scale"],"status":"active","content_hash":"sha256:<32hex>"}]}
  ```
  - 根字段顺序固定：`schema`, `mapping_version`, `digest`, `entries`；entry 字段顺序固定：`owner`, `kind`, `key`, `id`, `legacy_ids`, `aliases`, `status`, `content_hash`；字符串安全转义（`"`、`\`、控制字节；控制字节用 `\b`/`\f`/`\n`/`\r`/`\t`/`\u00xx`），其余字节原样。
  - `entries` 按 canonical kind 名（字节序）、`id` 升序排序；entry 内 `legacy_ids` 升序、`aliases` 字节序升序且唯一。`status` 存储值仅 `active`/`disabled`/`orphan`。
- **`digest`**：`"sha256:"` + SHA-256(**仅 entries 数组的规范紧凑字节**：以 `[` 开始、`]` 结束、entry 间无空格、固定字段/数组顺序、entries 已排序、数组已排序) 的前 32 hex。空 entries 的 digest 是 `"sha256:4f53cda18c2baa0c0354bb5f9a3ecbe5"`（即 `sha256("[]")` 前 16 字节）。文件尾换行、根其它字段**不**参与 digest。跨端比较以 `digest`/逐项为准，不假设版本号相等即映射相等。
- **版本**：`mapping_version` 为非负整数，单调递增；每次持久变更 +1（新建 entry、更新 aliases/content_hash）。`mapping_version` 溢出（`INT64_MAX`）→ 报错、不写入。**没有每 mod 版本**；也没有自动版本回滚（回滚由失败时内存/文件不提交保证）。
- **保存（原子 + 回滚）**：先按当前内存状态计算 digest 与完整文件字节；`mkdir .identity`；写 `.identity/mapping.json.tmp`（`wb`）；`fflush`/`ferror`/`fclose` 检查；`rename` 原子替换（Windows `MoveFileExA(MOVEFILE_REPLACE_EXISTING)`）。任何 mkdir/打开/写/替换失败：删除 tmp（若已创建）、**不修改旧 `mapping.json`**、恢复内存 entries/版本/digest 到变更前快照、返回 −1 并报 `identity: mapping save failed: <原因>`（`set_error` 同时写入日志 `[rm] identity: mapping save failed: ...`）。旧文件保持原字节。
- **加载**：`runtime_mods_init` 在扫描后、任何 mod 运行前调用 `identity_load()`。
  - 文件不存在（`ENOENT`）：映射可用、空 entries、`mapping_version=0`、digest 为 `[]` 摘要；**不创建文件/目录**；不打印日志。
  - 读取/解析/校验失败：**绝不覆盖或改写文件**；映射置为 **unavailable**（内存 entries 清空、version 0、digest `""`）；日志 `[rm] identity: mapping unavailable: <原因>`；后续 keyed meta 失败，unkeyed claims/meta 仍按旧行为工作；报告写 `implemented:false`、`mapping_version:0`、`digest:""`、entries 只含活动 unkeyed claims、conflicts 只含数字冲突。
  - 文件大小上限 2 MiB；JSON 深度 ≤24、节点 ≤131072（超出按解析失败/不可用处理）；entries 上限 65536。
  - **严格校验**（任一失败 → unavailable）：
    - 根必须为 JSON 对象，恰好字段 `schema`, `mapping_version`, `digest`, `entries`（缺/多/重复字段失败）；`schema == 1`；`mapping_version` 为非负整数；`entries` 为数组；
    - `digest` 必须为 `sha256:` + 32 位小写 hex，且等于按上述规范重算的 digest（加载会先按 canonical 排序 entries/aliases/legacy 再重算；文件里的数组顺序/空白不参与，但摘要必须匹配 canonical 形式）；
    - 每个 entry 是恰好 8 个字段的对象：`owner` 合法（见 §2.1）、`kind` 为规范 kind、`key` 为字符串且 ≤128 B、`key == owner + "/" + kind + "/" + local`（`local` 合法）、`id` 为整数且在 kind 范围内（`0x100..0xffffffff` 等，含 U28a catalog-only 与 guest 绑定类范围；`custom` 1..0xffffffff）、`legacy_ids` 为数组（≤8；每项为 kind 范围内整数、唯一、≠`id`）、`aliases` 为数组（≤8；每项 1..128 B 字符串、唯一）、`status` ∈ {`active`,`disabled`,`orphan`}、`content_hash` 为合法 `sha256:<32hex>` 格式（不校验与当前 meta 的关系）；
    - 唯一 `(kind,id)`；唯一完整 `key`；
    - **预留 ID 唯一**：同一 kind 下所有 entry 的 `id` 与 `legacy_ids` 互不冲突（primary 与 primary、primary 与 legacy、legacy 与 legacy 都不能重复），否则报 `content id <kind> 0x.. is reserved by more than one mapping entry`；
    - JSON 重复键/非法数字/非法转义/`\u0000`/原始控制字符均视为解析失败。
  - 加载成功日志：`[rm] identity: mapping v<N>: <E> entries (digest <digest>)`（空且 version 0 时不打印）。
- **`status` 语义（存储 vs 报告）**：文件里的 `status` 只由预置/加载/外部维护决定；B1.2b 新建 entry 固定 `"active"`，绑定已有 entry 时不改 `status`（预置的 `disabled`/`orphan` 保持）；**启动不会回写/重写文件**。报告按当前加载情况计算**有效状态**：存 `active` 的 entry：owner 已加载（活动 `RmMod`）→ `"active"`；owner 未加载且是已知但本次启动被禁用（`boot_enabled==0`）的 mod → `"disabled"`；否则（未知/未安装/失败）→ `"orphan"`。存储的 `disabled`/`orphan` 原样报告。`unresolved` 在 B1.2b 恒为 `[]`（不解析引用/不报告孤儿引用；清理工具属 B2）。
- **`legacy_ids`**：B1.2b **不自动创建/迁移**；只能由预置/手工/外部工具写入；加载后全部预留（见 §2.3）。新绑定不会把当前 `id` 或旧 `content_meta` 的号写进 `legacy_ids`。
- **生命周期**：映射文件与 entries 在 claim 释放、mod 卸载/失败回滚、host shutdown 后**保留**；无删除/清理 API；shutdown 仅释放内存副本。`.identity` 与文件不参与 mod 自动发现。
- **持久化边界**：映射只在本机运行目录；B1.2b 不做跨端合并/同步、不做多存档目录隔离、不做 per-mod 版本、不做映射备份文件/迁移工具（见 §7）。

### 2.3 预留、claim 与绑定顺序（已实现）

- 加载顺序：`identity_load()` → 各 mod 运行（claim/meta/register）。**所有映射 entry（无论 `active`/`disabled`/`orphan`）的 `id` 与 `legacy_ids` 都按其 kind 预留**；`kind` 永远参与命名空间（不同 kind 可同号）。
- **显式 claim** `rm_host_content_claim(mod, kind, id)`（以及 native `rm_native_content_claim_v1` 显式 ID 路径）：
  1. 参数/范围检查（原有）；
  2. 活动 claim 检查（原有 first-claim-wins；已被占 → `content id <kind> 0x.. already claimed by mod <owner>` + `RM_CONFLICT_CONTENT_CLAIM`）；
  3. 映射预留检查：若 `(kind,id)` 是某 entry 的 `id` 或 `legacy_ids` 且 `entry.owner != mod->id` → 拒绝（返回 0），错误 `content id <kind> 0x<id> is reserved by mapping[ legacy_ids] for owner <owner> (key <key>)`；记录 `RM_CONFLICT_CONTENT_CLAIM`，detail 含 reserved/mapping/owner/key（预留冲突在报告数字冲突里 `reserved:true` 并带 `key`，`owners` 为 `[预留 owner, 申请 mod]`）；**不修改映射**；
  4. `entry.owner == mod->id` → 允许显式 claim（无论 entry 状态与是否 legacy；之后若同 mod 重复 claim 同一 id，仍由第 2 步按旧行为报已占用）。
- **自动分配**：`rm_host_content_claim_auto`（native `id==0` 路径）与 `rm_host_content_alloc`（Lua `rm.content_alloc`）跳过全部活动 claim **以及全部映射预留 ID（`id`+`legacy_ids`，即使预留属于调用者自己）**。因此已映射/预置 ID 必须显式 claim；`mhgu` 自动号段不会自动拿到已映射的号。
- **绑定只在 `rm_host_content_meta_set`**（`c->owner != mod` 的 meta 仍按旧错误拒绝）。设 `(kind,id)` 为当前 claim 的 kind/id，`owner = mod->id`，`full_key = owner/kind/local`，`aliases`/`content_hash` 见 §2.1：
  - **有 `logical_key`**：
    - 先按 `(kind,id)` 查 entry `E_id`，再按完整 `key` 查 `E_key`。
    - `E_id` 存在且 `owner` 相同且 `key` 相同 → **同一 entry**：幂等；若 `aliases` 或 `content_hash` 有变化则更新它们并 `version++`/保存（失败回滚 + 错误；旧文件保留）；无变化不写文件、不升版本。`status` 不变。
    - `E_id` 存在（不同 owner，或同 owner 不同 key）→ **逻辑键冲突**（`RM_CONFLICT_IDENTITY`；`class:"identity"`）：错误前缀 `identity conflict:`；映射不变；`c->json` 不变；返回 −1。错误/报告 `key` 为**本次尝试绑定的 key**；`owners` 为去重后的 `[已有 owner, 申请 mod]`（同 owner 时仅 `[owner]`）。
    - `E_key` 存在且指向不同 `(kind,id)` → **逻辑键冲突**（同 owner 不同 id；`key` 为请求 key；`owners` 去重）；映射不变；返回 −1。
    - `(kind,id)` 是另一 entry 的 `legacy_ids`（同 kind；`E_id` 不存在）→ **预留/逻辑键冲突**（`RM_CONFLICT_IDENTITY`；错误含 `reserved by mapping legacy_ids of key ...`）；映射不变；返回 −1。
    - 否则 → **新建 entry**：`{owner, kind, key, id, legacy_ids:[], aliases, status:"active", content_hash}`；`version++`；保存；失败则回滚内存（entry/版本/digest）并报 `identity: mapping save failed: ...`，`c->json` 不变。
  - **无 `logical_key`**（unkeyed/legacy 路径，不创建键）：
    - `E_id` 不存在，或 `E_id.owner != mod->id`：旧 unkeyed 行为；不写映射；`c->json` 直接替换。
    - `E_id` 存在且 `owner == mod->id`（同 `(kind,id)` 已有映射，即使当前 `status` 为 `disabled`/`orphan`）：**保留 entry 的 key/id/status**；`content_hash` 总是按新 meta 原始字节更新；`aliases` 按新 meta 重新计算（同一规则：显式 `aliases` + 非数字字符串 `id`，去重/排序/≤8）并在合法时**替换**（因此无 `aliases`/无字符串 `id` 的合法 JSON 会把 aliases 更新为 `[]`）；若新 meta 非 JSON 或别名声明非法（旧 unkeyed meta 不报错）则保留旧 aliases，仅更新 `content_hash`。有变化 → `version++`/保存（失败回滚 + 错误，`c->json` 不变）；无变化不写。
    - “同 owner 在映射存在前写了 unkeyed meta”仍为 unkeyed；之后（同一启动或重启后）写 keyed meta 才创建/更新 entry。
  - **映射 unavailable**：keyed meta 失败 `identity: mapping unavailable: <原因>`（不记录 `RM_CONFLICT_IDENTITY`，不写文件、`c->json` 不变）；无 key meta 走旧路径。
  - **顺序/原子性**：绑定成功后才替换 `c->json`；冲突/校验/保存失败时旧 meta 保留。claim 本身不因 meta 失败自动释放（若 mod 因 `assert` 失败，rollback 释放 claim；映射仍按成功提交的 entry 持久化，除非本次绑定失败已回滚）。
- **加载顺序无关**：已映射 key 的 `id` 由映射决定；同 owner 显式 claim 映射 ID 才能绑定（或重启后同 mod 同一 ID）；不同 mod 不能占用他人预留号（显式 claim 直接拒绝，无顺序竞争）。**边界**：全新内容首次绑定若靠自动分配，仍随加载顺序/已有占用变化——跨存档/联机稳定需显式 ID 或预置映射；B1.2b 不承诺任意新内容自动得到同一数字 ID。
- **停用/重启用**：预留始终生效（任意 status）；禁用期间其它 mod 显式 claim → reserved 数字冲突，自动分配跳过；重启用恢复原 ID（显式 claim 后可重新绑定）。报告以有效状态显示 `disabled`/`orphan`；不自动改文件。
- **卸载/孤儿**：条目保留并继续预留；报告将 owner 未加载的存 `active` entry 显示为 `orphan`（未知/未安装/失败）或 `disabled`（已知但本次禁用）；无自动清理/无引用解析（`unresolved:[]`）；清理工具属 B2。

### 2.4 冲突诊断（已实现）

| 类别 | 触发 | 处理 | 诊断 |
| --- | --- | --- | --- |
| 数字冲突（普通） | 同 `(kind,id)` 第二个 claim | 保持 first-claim-wins；失败方注册/claim 失败 | 错误 `content id <kind> 0x.. already claimed by mod <owner>`；`RM_CONFLICT_CONTENT_CLAIM`；报告 `identity.conflicts[]` `{class:"numeric",kind,id,owners:[earliest,later]}`；顶层冲突行同旧格式 |
| 数字冲突（预留） | 显式 claim 命中他人映射 `id`/`legacy_ids` | 拒绝；映射不变；不按 first-claim 抢占 | 错误/详情含 `reserved`、`mapping`、`owner`、`key`；`RM_CONFLICT_CONTENT_CLAIM`；报告数字冲突 `owners:[mapping-owner, requester]`；顶层行 `{"kind":"content_claim","earlier":"<mapping-owner>","owner":"<requester>","type":"<kind>","id":N,"reserved":true,"key":"<key>"}` |
| 逻辑键冲突 | `(kind,id)` 已映射到不同 owner/key；`(owner,kind,key)` 已映射到不同 id；`(kind,id)` 是其它 entry 的 legacy id（同 owner 尝试新 key 时） | **不静默改号/不改映射**；拒绝本次绑定（`c->json` 不变）；返回 −1；mod 可失败回滚；映射字节不变 | `RM_CONFLICT_IDENTITY`（枚举值 7）；错误前缀 `identity conflict: ...`；报告 `identity.conflicts[]` `{class:"identity",kind,id,key,owners:[...]}`（`key` 为本次请求 key；`id` 为本次请求 id；`owners` 去重：已有映射/legacy owner 在前，申请 mod 在后，同 owner 时仅一项）；顶层冲突行 `{"kind":"identity","earlier":"<existing>","owner":"<acting>","type":"<kind>","id":N,"class":"identity","key":"<key>","owners":[...]}`；`runtime_mods_conflicts_count(RM_CONFLICT_IDENTITY)` 可数 |
| 非冲突 | 同 owner 同 key 同 id 重复声明（幂等）；同 owner 显式 claim 自己的预留号；meta 声明错误（非冲突，仅拒绝本次 meta） | 成功/忽略或普通错误 | 无/普通 `identity: ...` 错误 |

- 冲突判定优先级（keyed meta）：`E_id`（同 owner 不同 key 或不同 owner）→ `E_key` → `legacy_ids` 预留 → 新建。`E_id` 与 `E_key` 同时命中不同 entry 时按 `E_id` 报一条冲突。
- 顶层 `conflicts` 保留原有插入顺序（数字冲突与 identity 冲突按发生顺序），行内新增字段仅对 identity/预留冲突出现；旧行格式/字段不变。
- `RM_CONFLICT_IDENTITY` 加入 `runtime/runtime_mod.h` 冲突枚举（7），F1 冲突列表沿用 `detail` 文本。

### 2.5 与旧 v17/v13、哨兵、U28a 的兼容

- 旧模组/无 `logical_key` 的 meta 继续用数字 ID，无需映射；旧 `content_meta` JSON 不变；v17/v13 视图、Native ABI、导出数均不变。未声明 ABI 的 mod 仍 `{17,13}`。
- 旧固定号/哨兵保留：U28a 后 8 个 catalog-only 类 host 目录 ID 为 u32（`item`/`equipment`/`trait`/`monster`/`quest`/`map`/`recipe` `0x100..0xffffffff`、`custom` `1..0xffffffff`；`0xffff` 仍是合法显式/旧号，不重映射、不截断）；guest 绑定类范围仍为 u16/u8（`weapon_piece` `0x100..0xffff`、`style_id` `10..0xffff`、`weapon_type` `16..0xffff`、`icon_slot` `128..255`、`model_id` `0..0xffff`）。映射 entry 的 `id`/`legacy_ids` 必须落在对应 kind 当前范围内。
- 逻辑键/映射只是 host 侧目录/诊断；**不改变 guest 表、存档、WID2、网络**；`weapon_piece`/`style_id` 等 >0xffff 仍需 U28b/格式 v2（未实现）。`mhgu` 自动段仍 `0x7000..0xffff`（metadata）、`0x7f00..0xfffe`（weapons）；`mhgu` 写出的 metadata 无 `logical_key`，保持 unkeyed。
- B1.2b 未引入新 API、ABI 字段或导出；SDK/工具不强制 `logical_key`。

## 3. 宽度、格式 v2 与 U28/U29 边界（B2 准备；未变）

> B1.2b 不改变本节任何宽度/格式；`mapping.json` 只记录 host 目录 ID（u32 范围按 kind 校验），不改变 guest 宽度。

### 3.1 逐 kind 宽度表（Xiao 源码核对 + 本次复核）

| kind | 当前范围 | 落点/宽度（基线证据） | 归类 | 扩 u32 需要 |
| --- | --- | --- | --- | --- |
| `item` | 0x100..0xffffffff（host；原 0x100..0xffff） | catalog-only；native 行 2991..65534、65535 哨兵（`item/manifest.rs:161`）；侧档 `SavedCustomItem.item_id: u16`（`save/mod.rs:67`） | catalog-only → **U28a 已实现** | 仅 host；native 道具行仍受 2991..65534/65535 限制 |
| `equipment` | 0x100..0xffffffff（host；原 0x100..0xffff） | catalog-only；native 防具 1287..65535（`equipment/manifest.rs:2099-2101`）；套装/记录 u16 | catalog-only → **U28a 已实现** | 仅 host；native 防具行仍 u16 |
| `trait` | 0x100..0xffffffff（host；原 0x100..0xffff） | catalog-only（预设按名→模板，guest 无数字 ID） | catalog-only → **U28a 已实现** | 仅 host |
| `monster` | 0x100..0xffffffff（host；原 0x100..0xffff） | catalog-only；native 物种 packed u16：base 1..255、variant 0..15、small bit12（`bindings/src/monster/mod.rs:35-38`）；自定义资源 118 槽 | catalog-only → **U28a 已实现** | catalog 大值 ≠ guest 物种 ID；native 仍受 packed/118 槽限制 |
| `quest` | 0x100..0xffffffff（host；原 0x100..0xffff） | catalog-only；guest 自定义 `quest_id` **u32 ≥10,000,000**（`bindings/src/quest/mod.rs:13-17`、`quest/manifest.rs:3`）；`quest_flags` key u32 | catalog-only → **U28a 已实现** | 已是 u32；catalog `content_id` 与 guest `quest_id` 是两套命名空间，勿混用 |
| `map` | 0x100..0xffffffff（host；原 0x100..0xffff） | catalog-only；guest `MapId(u8)` 28..99 + 夜间 +100（`bindings/src/stage.rs:17-29`）= **72 槽**；`questData.ext` u8 | catalog-only → **U28a 已实现**；guest 72 槽**另开 issue** | 不能按 catalog 扩 guest map；不并入 V18 首发 |
| `recipe` | 0x100..0xffffffff（host；原 0x100..0xffff） | catalog-only（内嵌武器/防具行） | catalog-only → **U28a 已实现** | 仅 host |
| `custom` | 1..0xffffffff（host；原 1..0xffff） | catalog-only（非 GU 表） | catalog-only → **U28a 已实现** | 仅 host |
| `weapon_type` | 16..65535 | guest `WeaponId(u16)`，`FIRST_CUSTOM=16`（`bindings/src/weapon/mod.rs:39-42`）；风格/控制器 `weapon: u16`；`weapon_styles` key u16 | **不需格式 v2**（65,520 槽） | 若将来超 u16 才需 guest+存档改动 |
| `model_id` | 0..65535 | `Option<u16>`；不进存档/网络 | **不需格式 v2**（65,536 槽） | — |
| `weapon_piece` | 0x100..0xffff | guest `EquipmentId(u16)` / `FIRST_CUSTOM=256`（`bindings/src/weapon/mod.rs:81-87`）、wide 256..=65535（`equipment/wide/view.rs:173`）；存档 `OwnedWeapon.equipment/upgrade: u16`（`save/mod.rs:19-20`）、GuildCard/装备箱；WID2 `p+10` u16；`mAttr` bits 1..16 | **U28b 格式 v2** | 新 `mAttr` 编码/`WID3` + 存档新版本 + 双端同版本 + 握手门禁 |
| `style_id` | 10..65535 | guest `styles[].id: u16`；存档 `WeaponStyle.selected: Option<u16>`、arts/custom_arts/custom_sp/sp 键 u16（`save/styles.rs:19-31`）；`mAttr` TAG bits 4..19 u16（`weapon/profile.rs:17-18,55`） | **U28b 格式 v2** | 新 `mAttr`/`WID3` + 存档新版本 + 双端同版本 + 握手门禁 |
| `icon_slot` | 128..65535（65,408 槽；U29 起；旧宿主仍 128..255） | `FIRST_PRIVATE: u16=128`、`ICONS: BTreeMap<u16,_>`（`weapon/icon.rs`）；`Presentation.icon`/`Entry.icon` u16；`icons[].slot`/`weapon_type.icon`/native `icon_slot` u16；WPN9 `register_icon(u8)` 与 `Weapon.icon: u8` 保留（旧路径 128..255）；独立端点 `mhgu_register_icon_v2`（u16）；不进存档/网络 | **U29 已实现（2026-12-31，仅离线验证）** | 已全链 u16（host `content_kind` + `0x0004=1/1` + Lua `mhgu.lua` 按能力门控 + GU 注册/绘制/展示）；不新增 WPN10；无 ABI/导出/格式变化 |

**U28a vs U28b**：U28a（8 个 catalog-only 的 host 侧 u32）**已实现（PR #90；仅离线验证）**，不需要格式 v2/握手；U28b 只对 `weapon_piece`/`style_id` 有实际必要，等具体 >0xffff 案例再立项（**未实现**）。**能力信号**：`0x0006 content32.catalog` = `supported=1/version=1/flags=0`；`0x0003 content32` 继续 0/0 留给 U28b/格式 v2；`0x0004 icon16` = `1/1/0`（U29 起）；`0x0005 render.effects` 动态。

### 3.2 WID2 / `mAttr` / 存档：为什么 >0xffff 是格式 v2

- **`mAttr`（packet+1400，`weapon/profile.rs:14-20`）**：`TAG=0x4d70_0000`/`TAG_MASK=0xfff0_0000` → `style=(flags>>4)&0xffff`（`:55`）；`EQUIPMENT_TAG=0x9800_0000`/`EQUIPMENT_MASK=0xfe00_0000` → `id=(flags>>1) as u16`、`upgrade=(flags>>17) as u8`（`:60-61`）；低 4 位 `STOCK_FLAGS=0xf`。**style 与 weapon_piece 都只有 16 位**。
- **WID2（24 B）**：`mParam` union 位于装备记录 `+16`（`weapon/profile/native.rs:14,50-52`），`MAGIC` + `session u32` + `serial u16` + `id u16` + `rank u8` + `tag u8` + `jewels 3×u16` + `checksum u32`（`:148-166,180-185`），**6 个 u32 字已占满**。抬到 >0xffff 必须换编码 → 新 `WID3`/新 TAG 位域；旧端收到未知 `WID3` 时 `envelope/decode` 不识别、不会剥离该 24 B，GU 会按原生数据复制（无法安全解释），因此**握手门禁是硬前置**（见 [握手门禁](RUNTIME-MODS-ABI-V18-HANDSHAKE.md)）。
- **存档**：内容侧档 `save_0/relink-content-<slot>.json` 的 `version` 目前是 **2**（普通）或 **3**（存在工房战灰/质变参数 V3；`save/mod.rs:6-7,106-116,178-186`），备份后缀 `.v1.bak`/`.v2.bak`（API §5.3.8）。u32 会改 `weapon_styles` 键、`WeaponStyle` 各表键、`OwnedWeapon.equipment/upgrade`、`SavedCustomItem.item_id`、GuildCard/装备箱记录等 → 需要**新的内容存档版本**。注意：**不能简单叫“v2→v3”**——3 已被 V3 参数占用；B2 需新版本号（提案 **v4**）并协调备份后缀（避免覆盖既有 `.v2.bak`）与 `PARAMETERS_VERSION` 组合规则。旧版读未知版本应拒绝写并保留备份。
- **无效负载**：`v17`/`v13` 模组、旧客户端、未握手对端永远不接收 v2 数据；v2 内容在旧端不可见/不可用（不截断、不映射到旧号）。

### 3.3 U29 与 map 72 槽

- **U29 已实现（2026-12-31，仅离线验证）**：u16 图标槽 128..65535 只在定义 JSON 与注册期，**不落存档/网络**；保留旧 `register_icon(u8)`/WPN9 布局（`Weapon.icon` 仍 u8，`WeaponRegistryV9` 字节布局不变）。新增 u16 路径：host `content_kind("icon_slot")` → 128..65535 且 `0x0004 icon16` = 1/1/0；Lua `mhgu.lua` 按 `rm.capability(0x0004) >= 1` 决定上限（旧宿主仍 128..255）；GU Rust `icons[].slot`/`styles[].weapon_type.icon`/native `icon_slot`/`ICONS`/`draw`/`room_icon`/`member_weapon`/`equipment`/trade/guild/manual 展示全 u16（`Entry.icon`/`Presentation.icon` u16）；外部 guest 模块用独立单函数端点 **`mhgu_register_icon_v2`**（magic `ICN2`，`register(slot: u16, path)`；不新增 WPN10）。图标差异在握手中仍属可选/表现类（DEGRADE），不 BLOCK（握手 `icon_min` u8 未改）。
- `map` 72 槽是 guest `MapId(u8)` 上限，与 catalog ID 无关；另开 issue、不并入 V18；握手把地图提供者作为依赖项（logical key/ID/内容摘要）核对。

## 4. 机器可读诊断报告（B1.2 报告 + B1.2b `identity`，schema 2）

现有 `compatibility.json` v1（`"format":"mhguxx-rm-compat", "schema":1`）的既有字段、隐私约束与 schema 2 加法扩展见 [兼容性报告](RUNTIME-MODS-COMPAT.md)。**B1.2 报告部分（PR #89）** 把同一文件升到 **schema 2**（同一“显式导出”动作；只增字段，旧键名/顺序/语义不变；消费者按 markers 校验并容忍未知字段；schema 仅在破坏性变更时递增）。**B1.2b（2026-12-31）** 在 schema 2 内把 `identity` 扩展为完整的映射/逻辑键/冲突视图，并扩展顶层 `conflicts` 的 identity/预留行；不升 schema。

| 字段 | 内容 | 状态（2026-12-31） |
| --- | --- | --- |
| `host` | `api`（1）、`native_abi`（18）、`abi_min/max`（13/18）、`platform`、`game`（1.4.0）、`effects`（导出 `rm_native_effects_v1` 可用）、`capabilities[]`（0x0001..0x0006 同源查询；`0x0004` icon16 与 `0x0006` 现为 1/1/0，`0x0003` 仍 0/0） | **B1.2 已实现** |
| `modules[]` 扩展 | `declared_abi {min,max}`、`actual_abi`、`capabilities {required,optional,missing}`、`registration {batch,accepted,rejected,rc}`、`reason`（安全码）、`identity {claims}` | **B1.2 已实现**。未实现：`dependencies`、`error`、`registration.result.rolled_back`、`identity.mapped` |
| `hook_order` | 活动 `hook`/`insn`/`patch` 按 `seq` 排序 | **B1.2 已实现** |
| `identity` | `mapping_version`、`digest`、`implemented`、`entries`（映射 entries + 未被映射覆盖的活动 unkeyed claims）、`conflicts`（numeric + identity）、`unresolved: []` | **B1.2b 已实现**（见下） |
| `resources` | `effects_owners`（U32：`[{"owner":"<mod id>"|"null","count":N}]`，按 owner 排序、无归属在后；无 owner 时为 `[]`）、`guest_blocks`、`ldn_sockets: []`、`claims`、`instances`、`stage_hooks`、`content_batches` | **B1.2 静态子集**；`effects_owners` 自 U32 起为活动 F21 client owner 分组（Windows 启用版离线状态机验证）；`ldn_sockets` 仍待后续；`claims` 始终是活动 claim 数（映射 entries 可多于 claims） |
| `formats` | `{content:1, wid:2}`（静态当前值，非格式 v2 能力信号） | **B1.2 仅静态当前值**；save/icon/迁移/回滚摘要属 B2 |
| `handshake` | `null`（未初始化/关闭后）或 `{enabled, protocol:1, instance, peers[], stats[, last_gate]}`；`peers[]` 含各 HELLO 对端的 `mapping_version`/`mapping_digest`（32 hex）、`abi`、`formats`、`lag_comp`、`age_ms`；禁用时 `enabled:false`+空 peers；`last_gate{quest,mode,verdict,peers,timed_out,summary}` 仅做过门禁后出现（聚合摘要，无逐项数组） | **B4-min 接线 Slice 1 + Slice 2b/2c 已实现**（HELLO 传输/开关/报告 + QUERY/ANSWER 门禁/出发与中途加入拦截/`last_gate`；仅离线，`FN_START` 改后未再实机；无本地 `mapping` 摘要；T14 未做；B4-min 门禁未达成） |

`identity`（B1.2b 已实现）：
- `mapping_version`：加载的映射版本；映射不可用或空映射为 `0`。
- `digest`：映射 `digest`；映射不可用时 `""`；空映射为 `[]` 摘要（`sha256:4f53cda18c2baa0c0354bb5f9a3ecbe5`）。
- `implemented`：`true` 当且仅当映射已加载/可用（**文件不存在也算 `true`**，表示映射层已实现且当前为空）；加载/校验失败为 `false`（此时 `mapping_version:0`、`digest:""`、entries 仅活动 unkeyed claims、conflicts 仅数字冲突）。
- `entries`：排序（规范 kind 名 → `id` → `owner` → 映射行先于 unkeyed）：
  - 每个映射 entry（**含无活动 claim 的 entry**）：`{"owner","kind","id","key","status","aliases":[...],"legacy_ids":[...],"content_hash"}`；`status` 为**有效状态**（存 `active`：owner 已加载→`active`，已知本次禁用→`disabled`，否则→`orphan`；存 `disabled`/`orphan` 原样）。
  - 活动 unkeyed claim（`(kind,id)` 不是任何映射 entry 的 `id` 或 `legacy_ids`；被映射覆盖的 claim 不再重复列出）：`{"owner","kind","id","key":null,"status":"unkeyed"}`。
- `conflicts`：先 numeric（排序：kind→id→owners；`{"class":"numeric","kind","id","owners":[earlier,later]}`；预留冲突 owners 为 `[mapping-owner, requester]`），再 identity（排序：kind→id→key→owners；`{"class":"identity","kind","id","key","owners":[...]}`）；同一冲突同时保留在顶层 `conflicts`。
- `unresolved`：B1.2b 恒为 `[]`（`legacy_ids` 预留但尚无引用解析/孤儿清理）。

Schema 2 示例（节选，当前已实现输出；示意包含映射 entry、unkeyed claim、预留数字冲突与逻辑键冲突）：

```json
{
  "format": "mhguxx-rm-compat", "schema": 2,
  "host": {"api": 1, "native_abi": 18, "abi_min": 13, "abi_max": 18, "platform": "linux", "game": "1.4.0", "effects": false,
           "capabilities": [{"id": 1, "supported": 1, "version": 1, "flags": 0}, {"id": 3, "supported": 0, "version": 0, "flags": 0},
                            {"id": 6, "supported": 1, "version": 1, "flags": 0}]},
  "modules": [{
    "id": "ident-a", "version": "1.0.0", "kind": "lua", "state": "loaded", "batch": "none", "order": 1,
    "hooks_disabled": false, "declared_abi": null, "actual_abi": null,
    "capabilities": {"required": [], "optional": [], "missing": []},
    "registration": {"batch": "none", "accepted": 0, "rejected": 0, "rc": 0},
    "identity": {"claims": 1}
  }],
  "hook_order": [],
  "identity": {
    "mapping_version": 1, "digest": "sha256:…", "implemented": true,
    "entries": [
      {"owner": "ident-a", "kind": "item", "id": 3540, "key": "ident-a/item/scale", "status": "active",
       "aliases": ["ident-a:scale"], "legacy_ids": [], "content_hash": "sha256:…"},
      {"owner": "ident-b", "kind": "item", "id": 3541, "key": null, "status": "unkeyed"}
    ],
    "conflicts": [
      {"class": "numeric", "kind": "item", "id": 3542, "owners": ["ident-a", "ident-b"]},
      {"class": "identity", "kind": "item", "id": 3543, "key": "ident-b/item/other", "owners": ["ident-b"]}
    ],
    "unresolved": []
  },
  "resources": {"effects_owners": [], "guest_blocks": 0, "ldn_sockets": [], "claims": 2, "instances": 0, "stage_hooks": 0, "content_batches": 0},
  "formats": {"content": 1, "wid": 2}, "handshake": {
    "enabled": true, "protocol": 1, "instance": "0x1111111111111111",
    "peers": [{"ip": "10.0.0.242", "instance": "0x2222222222222222", "mapping_version": 1,
               "mapping_digest": "4f53cda18c2baa0c0354bb5f9a3ecbe5", "abi_actual": 18, "abi_min": 13, "abi_max": 18,
               "formats": {"content": 1, "wid": 2, "save": 3, "icon": 8}, "lag_comp": "on", "age_ms": 500}],
    "stats": {"hello_tx": 1, "hello_rx": 1, "drops": 0, "malformed": 0}
  }
}
```

顶层 `conflicts` 中对应行（保留旧行；identity/预留为新形态）：

```json
{"kind":"content_claim","earlier":"ident-a","owner":"ident-b","type":"item","id":3542,"reserved":true,"key":"ident-a/item/scale"}
{"kind":"identity","earlier":"ident-b","owner":"ident-b","type":"item","id":3543,"class":"identity","key":"ident-b/item/other","owners":["ident-b"]}
```

- **消费者**：`MHGUXX-Mod-Compatibility` 用 `modules`/`identity`/`hooks` 做跨版本/双加载顺序/主客端比对，并关联登记库规则（报告里的“同址注册/写冲突/登记库阻断”含义不同，见 COMPAT）；RM-Tools 用 `host/modules/hook_order/resources` 做诊断/展示/校验，不依赖未导出字段。**B1.2b 起 `identity` 的 `key`/`aliases`/`content_hash`/`digest`/`mapping_version`/`status`/`conflicts` 可用于跨端映射与内容一致性比对**；但 B1.2b 自身不做跨端合并/握手，`content_hash` 只覆盖 meta 原始字节（不含资源/定义文件/版本；见 §7）。**B4-min 接线 Slice 1** 起 `handshake.peers[]` 的 `mapping_version`/`mapping_digest` 可用于对比两端映射差异；但 QUERY/ANSWER 判定/门禁/UX 未实现，`handshake` 不含 `verdict/missing/conflicts`，不表示兼容判定。报告仍为本地显式导出、不上传；`identity` 的键/别名/摘要可分享，路径/日志/存档/字节不出现；**`handshake.peers[].ip` 目前是明文虚拟 IPv4、`instance` 为随机会话值**（非账号/非真实身份），公开分享前请复核；是否默认脱敏/省略仍是开放问题。
- **范围与状态**：**B1.2 报告部分（已实现）** = `host`/`modules` 扩展（不含 dependencies/error/rolled_back/mapped）/`hook_order`/`resources` 静态子集/`identity`/`formats` 静态当前值。**B1.2b（已实现）** = 逻辑键/映射/`mapping_version`/`digest`/`content_hash`/预留/`status`/identity 冲突/`identity` 完整视图/顶层 identity 行。**B4-min 接线 Slice 1（已实现）** = `handshake` 对象（未初始化/关闭后 `null`；禁用 `enabled:false`+空 peers；HELLO peer 行含映射/格式/ABI/lag/age；stats）。**未实现** = `identity.mapped`、`unresolved` 语义、effects owner 计数/回滚、QUERY/ANSWER 判定/门禁/UX（`handshake` 的 `mapping`/`quest`/`verdict`/`missing`/`conflicts`）、T14 双实例、B2 `formats`。schema 只在破坏性变更时递增；新增可选字段保持 2。

## 5. 验证/失败矩阵（当前实现状态）

| 场景 | 预期（B1.2b 实现） | 验证/依赖 |
| --- | --- | --- |
| 加载顺序 A→B / B→A（不同模组显式抢同号，蛮颚龙 1.1 vs gu-levels 0.9.21 的 3180–3187） | 两种顺序都给出确定诊断：未映射同号冲突 first-claim 失败方回滚、不残留半注册；若映射已预留，则非 owner 在任何顺序下都显式 claim 被拒绝（reserved 数字冲突），owner 显式 claim 成功；已映射 key 的 ID 确定，不随加载顺序变化 | **B1.2b 无头覆盖**：`test_identity_mapping`（预留/同 owner/auto 跳过/报告 reports）；真实双加载顺序实机/双实例未做（Akumi-xu） |
| 逻辑键冲突（同 id 不同 key；同 key 不同 id；legacy 预留；预置映射不同 owner/key） | 拒绝并回滚本次绑定（`c->json` 不变、映射字节不变）、不静默改号；报告 `identity.conflicts` 列出 key/owners/id；错误前缀 `identity conflict:`；`RM_CONFLICT_IDENTITY` 计数 | **B1.2b 无头覆盖**（H1/H2/H3/F1–F3）；跨端内容不一致由握手判定（B4-min 未实现） |
| 旧号保留与换号（3180–3187 → 3510–3517，旧号保留；蛮颚龙+秘传珠） | 预置 entry 的 `legacy_ids` 在加载/校验/预留/报告中生效；旧号/主号都不可被他人抢占；同 owner 可显式 claim；`unresolved` 尚不解析引用 | **B1.2b 仅预置/加载/预留/报告**：`legacy_ids` 不自动创建、不迁移、无旧号解析 API；换号/迁移工具/存档迁移属 B2（未实现） |
| 停用 → 重启用 / 停用期间他模组申请同号 | 停用/禁用期间预留仍生效（任意 status）；显式抢占报 reserved 冲突（数字）；自动分配跳过；重启用后同 owner 可显式 claim 并绑定；报告有效状态显示 `disabled`（已知禁用）或 `orphan`；不自动改文件 | **B1.2b 无头覆盖**（G：disabled-mod、ghost-mod、stored disabled/orphan 预留与报告；F：reserved/auto skip）；F1 停用/重启用流程与工具未实现（B1.2b 无 F1 入口） |
| 卸载 → 孤儿 → 引用/清理 | 条目保留并继续预留；owner 未加载的存 `active` entry 报告为 `orphan`；无自动清理；`unresolved` 恒 `[]`；清理工具/引用解析未实现 | **B1.2b 无头覆盖**（F1/F2/G 的 orphan 状态与预留）；**未实现**：孤儿清理、引用检查、`unresolved` 语义（B2） |
| 迁移/回滚（mapping + 存档） | 映射保存失败时原子回滚（旧文件保留、内存/版本恢复）；跨版本备份/迁移/存档回滚未实现 | **B1.2b 无头覆盖**（J1 创建失败、J2 更新失败回滚）；迁移/备份/回滚工具与 B2 存档未实现 |
| 宽度边界（0x10000、0xffff 哨兵、>0xffff catalog-only、guest 类 >0xffff） | U28a 已实现：catalog-only 8 类可接收 `0x10000..0xffffffff` 且不截断（`0xffff` 仍是合法显式/旧号）；guest 类仍拒绝 >0xffff（`icon_slot` 自 U29 起为 u16 128..65535，>0xffff 仍拒绝）；映射 entry 的 id/legacy 也按 kind 范围严格校验 | U28a 已由 Linux 无头验证；B1.2b 映射加载范围校验；U29 已由 Linux 无头验证（`icon_slot` 256/0xffff 合法、0x10000 拒绝）；U28b 待办 |
| 映射文件损坏/摘要不符/重复/越界/非法别名/越界 kind 等 | 映射 unavailable（文件不改写、日志 `[rm] identity: ...`）；unkeyed claim/meta 照常；keyed meta 失败 `identity: mapping unavailable: ...`；报告 `implemented:false`/`mapping_version:0`/`digest:""`/entries 仅 unkeyed/numeric 冲突 | **B1.2b 无头覆盖**（I1 损坏 JSON、I2 digest 不符、I3 重复 (kind,id)、I4 重复 key；非法声明 E）；其它校验项代码覆盖，未逐项单测 |
| 同号异物/单端缺地图/仅表现不同/旧端混房 | 握手给出 BLOCK/DEGRADE/OK；旧端不收到 v2 | **未实现**（B4-min 核心离线判定、Slice 1 HELLO 传输/开关/报告、Slice 2a `online` 依赖/answer-derived 纯模块已实现；门禁/UX 与 T14 待做；[握手门禁](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) §4.4） |
| 混合实机（三种眠鸟地图 78、司银龙两形态、太刀/盾斧/双刀/斩斧、RP5 Android ARM64） | 队列/柜台/出发/结算/回城/清理与内容归属正确 | 未实机（Akumi-xu；B2/B4 实机） |
| 特效 owner（A 取得 owner 后失败、B 继续播放、最后客户端退出排空） | 按 owner 撤回 A、B 不受影响；未完整回滚不换 ABI；报告 `resources.effects_owners` 可见 | **U32 已实现（2027-01-01，仅离线）**：`open()` 捕获当前 native mod 标签；失败 init/卸载按标签撤回；`native_registration_count()` 计入 owner 状态；报告按模组分组；`tests/test_effects.cpp`（真实 `mailbox.inc`）与 `test_runtime_mod.c`（假 ops）覆盖；**Windows `EFFEKSEER=1` 实机/真实 GPU 未跑** |

**阶段状态（2026-12-31）**：B1.1 已合入；B1.2 报告 schema 2、U28a 已合入；**B1.2b 身份映射已在本分支实现并由 `test_identity_mapping` 无头覆盖**（Linux；仅离线）；**B4-min 接线 Slice 1** 已把映射版本/digest 快照接入 HELLO 与 `compatibility.json.handshake` 对象（`runtime_mods_identity_snapshot`；无头覆盖 `test_compat_report_handshake` 与 `test-handshake-host`）；**B4-min Slice 2a** 已实现纯 C 依赖模型 `runtime/mod_handshake_deps.{h,c}`（`content_meta` 顶层可选 `"online"` 声明，独立于 `logical_key` 且不以原始 meta `content_hash` 判同号异物，见 [HANDSHAKE](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) §4.4 与 [Slice 2a 证据](evidence/2026-12-31-abi-v18-b4min-deps.md)）；**B4-min Slice 2b/2c** 已把映射条目（key/`legacy_ids`/`disabled`/`orphan`）与 `online` 声明接入 `runtime_mods_handshake_providers/quest_online` 与 QUERY/ANSWER 门禁（仅离线，改到 `FN_START` 后未再实机；见 [门禁证据](evidence/2026-12-31-abi-v18-b4min-gate.md)）。**未实现**：`legacy_ids` 自动创建/迁移、换号/存档迁移/备份回滚、孤儿清理/`unresolved` 引用解析、F1 映射/身份展示、跨端映射合并、effect owner 计数/回滚、逐项门禁 UX/F1、`RMHS_MODE_JOIN` 接线、T14 双实例，以及 U28b/U29/B2 格式/宽度的任何改动。真实游戏/Windows/Android/联机仍未实机（`FN_START` 改后未再实机）；**B4-min 门禁未达成，B2 格式 v2 仍禁用**。

## 6. 阶段记录（历史与 B1.2b 更新）

- **B1.1 明确不实现（历史）**：逻辑键 API/`mapping.json`/预留/冲突新类/报告 schema 2；不改 `RmClaim`/`RmInstance`/`content_kind` 宽度（U28a 由独立 PR 交付）；不实现 U28b/U29/`WID3`/存档新版本/迁移回滚/握手。
- **B1.2 报告部分（2026-12-31，PR #89）**：只做 `compatibility.json` schema 2 诊断输出（`host`/`modules` 扩展/`hook_order`/`identity` unkeyed/`resources` 静态子集/`formats` 静态值/`handshake:null`）；不改变数字 ID/first-claim-wins/mapping。（后续 **B4-min 接线 Slice 1** 把 `handshake` 从 `null` 扩展为运行时对象/未初始化 `null`，并接入映射版本/digest 快照；见上文与 [HANDSHAKE](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) §5.4。）
- **B4-min 接线 Slice 1（2026-12-31，`feat/abi-v18-b4min-wiring`）**：`runtime_mods_identity_snapshot()`（`sha256:<32hex>` 前 16 B；不可用→version 0+全零；不改变映射语义/文件）经 `runtime/net/handshake.c` 进入 HELLO 与 `compatibility.json.handshake.peers[].mapping_version/mapping_digest`；仅 Linux 无头/假传输；逐项门禁 UX、T14 双实例未做，B4-min 门禁未达成。
- **B4-min 接线 Slice 2b/2c（2026-12-31，`feat/abi-v18-b4min-gate`）**：`runtime_mods_handshake_providers()` 在 `identity_mu` 下把 B1.2b 映射条目的 `key`/`legacy_ids[]`/`status`（`disabled`/`orphan`）补进 `RmHsProvider` 快照（配合 claim 的活动状态与 `online` 声明），供 QUERY/ANSWER 门禁按 key 判定与自检；不改映射文件/版本/digest 语义；仅离线（改到 `FN_START` 后未再实机）；B4-min 门禁未达成。
- **U28a（2026-12-31，PR #90）**：8 个 catalog-only kind host 侧 u32；`RmClaim.id`/`RmInstance.content_id` → `uint32_t`；`0x0006 content32.catalog` = 1/1/0。
- **B1.2b（2026-12-31，本分支）**：实现 §2 全部契约 + §4 报告完整 `identity` + 顶层 identity/预留冲突行；新增 `runtime/runtime_mod_identity.h`/`runtime_mod_identity.inc`，接入 `runtime_mod.c`（claim/meta/init/shutdown）、`runtime_mod_report.inc`、`runtime_mod.h`（`RM_CONFLICT_IDENTITY = 7`）、`tests/test_runtime_mod.c`（`test_identity_mapping`）、`Makefile`（`runtime_mod.o` 依赖 + 测试/bench 链接 `updater/sha256.o`）。**不改** ABI/导出/API、`mhgu.lua`、guest/存档/网络、U28a 宽度。effects owner、B4-min、B2、F1 展示、迁移/清理工具仍待后续。

## 7. 开放问题（已定/仍未定）

1. **键命名空间与归属**：已定：`local` 正则 `[A-Za-z0-9._:-]{1,64}`；完整键 ≤128；owner 由宿主判定；同 owner 同 key 同 id 幂等；owner 改名/换 id 不自动迁移（新 owner 无法占用旧预留号；旧 entry 成 orphan/disabled 保留）。“mod 改名后如何迁移/是否提供 alias 工具”仍未定（B2 工具）。
2. **别名与引用**：已定：`aliases`（显式 + 非数字字符串 `id`）去重/排序/≤8；报告/映射导出 aliases。未定：`content_meta.id`/alias 是否可跨模组引用；跨模组引用（配方材料、奖励、风格→装备）用 key 还是数字 ID；未解析引用策略（硬失败/延迟解析/advisory）——B1.2b 不做引用解析（`unresolved:[]`）。
3. **映射位置与并发**：已定：`runtime_mods/.identity/mapping.json`（隐藏目录不参与 mod 发现；`.identity` 不创建于 unkeyed）；单进程写（tmp+rename）；加载失败不改写；不做多存档目录隔离/跨进程并发保护。未定：F1/工具的孤儿清理入口与权限（B2）。
4. **`mapping_version`/digest 算法**：已定：全局单版本；单调 +1；无 per-mod 版本；canonical entries 规范序列化（固定字段顺序、entries 按 kind,id、数组排序、无空格）的 SHA-256 前 16 字节；`content_hash` = 原始 `content_meta` 字节的 SHA-256 前 16 字节（不含资源/定义文件/mod 版本；`content_meta` 是当前唯一声明来源）。“是否把资源/定义文件纳入摘要”仍未定（B2/后续）。
5. **存档引用形式**：未定：只靠“存档 + mapping 成对备份”还是侧档/存档同时写逻辑键；B2 新内容存档版本号（提案 v4）与备份命名（避免覆盖 `.v2.bak`）；`PARAMETERS_VERSION=3` 组合规则。B1.2b 未触碰存档。
6. **U28a 能力信号（已定/已实现）**：`0x0006 content32.catalog` = 1/1/0；`0x0003` 保留 U28b；`rmod_check` 已把 `0x0006` 记为 v1；`rmod_check` 仍不静态校验 `content_id` 数值范围，也不静态校验 `logical_key`（运行时校验）。
7. **U28b 触发与设计**：未定/延后；`WID3`、`mAttr` 新编码、`style_id`/`weapon_piece` 同步、存档迁移/回滚与旧端拒写策略待 B2 设计。
8. **U29（已定/已实现，2026-12-31）**：独立单函数端点 `mhgu_register_icon_v2`（不新增 WPN10）；`0x0004 icon16` 自本次交付起为 1/1/0；WPN9 与旧 `register_icon(u8)` 不变。
9. **报告**：已定并实现：`identity` 逻辑键/映射版本/digest/content_hash/status/conflicts、顶层 identity 行与预留冲突行；`identity.mapped`（模块级映射摘要）仍未实现；`unresolved` 恒 `[]`；F1 是否直接展示身份/映射未做；`handshake` 已由 Slice 1 输出 HELLO/peer 映射快照（未初始化/关闭后 `null`），Slice 2b/2c 追加 `last_gate` 聚合摘要；`formats` 的 save/icon/迁移摘要仍待 B2；本地 `mapping` 摘要、逐项 `missing[]/conflicts[]` 与 peer IP 脱敏仍待后续。
10. **旧内容/旧档**：未定：未提供 key 的已发布内容如何补 key 而不改号（B1.2b 不自动派生 key）；`legacy_ids` 手工/工具预置；已存在 `.v2.bak` 的迁移链；多人共享存档/多机映射不同步的恢复流程（无跨端合并）。

## 8. 参考

- [B1 RFC](RUNTIME-MODS-ABI-V18-RFC.md)（§5 红线、§6 身份摘要、§9 验证矩阵、§11 开放问题）
- [握手门禁](RUNTIME-MODS-ABI-V18-HANDSHAKE.md)（按任务依赖判定；映射/格式字段的消费方）
- [兼容性报告](RUNTIME-MODS-COMPAT.md)（schema 2 `identity`/顶层 conflicts/消费者约定/限制）
- [Native ABI 政策](RUNTIME-MODS-NATIVE-ABI-POLICY.md)、[API 参考](RUNTIME-MODS-API.md)（§5.3.1/§5.3.3/§5.3.7/§5.3.8、§11.7/§11.9）、[路线图](RUNTIME-MODS-ROADMAP.md)、[状态](RUNTIME-MODS-STATUS.md)
- 证据：[B1.2b 身份映射](evidence/2026-12-31-abi-v18-b12-identity.md)、[B1.2 报告](evidence/2026-12-31-abi-v18-b12-report.md)、[U28a](evidence/2026-12-31-u28a-content32.md)、[B1.1](evidence/2026-12-31-abi-v18-b1.md)、[注册表上限评估](evidence/2026-12-30-registry-limits.md)
- 源码：`runtime/runtime_mod.c`（`content_kind`/`RmClaim`/`RmInstance`/`rm_host_content_claim`/`rm_host_content_alloc`/`rm_host_content_meta_set`/`runtime_mods_init`/`runtime_mods_shutdown`）、`runtime/runtime_mod_identity.h`、`runtime/runtime_mod_identity.inc`、`runtime/runtime_mod_report.inc`、`runtime/runtime_mod.h`、`runtime/runtime_mod_lua.c`、`runtime/mod_native_content.h`、`tests/test_runtime_mod.c::test_identity_mapping`、`updater/sha256.c`；agent 侧 `sdk/runtime-mod/lib/mhgu.lua`（未改）、`runtime/gu/src/weapon/profile.rs`、`runtime/gu/src/save/{mod,styles}.rs`、`runtime/gu/src/weapon/icon.rs`、`runtime/gu/src/equipment/wide/view.rs`、`runtime/gu/bindings/src/{weapon/mod,weapon/registry,stage,quest/mod,monster/mod}.rs`
- issue [#85](https://github.com/MHRelink/MHGUXX-Relink/issues/85)（Akumi 的蛮颚龙/秘传珠/3180→3510 迁移与三种眠鸟、slamacraft 的同号异物与旧端红线、Xiao 的宽度核对、CDD 的 owner/回滚）
