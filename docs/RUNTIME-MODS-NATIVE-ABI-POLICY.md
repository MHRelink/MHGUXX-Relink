# Runtime Mods Native API：后续 ABI 兼容方案（v17 → v18+）

面向：准备把「凌光盾斧」迁到 Runtime Mods、并新增通用 Native API 的贡献者；以及后续所有改
`runtime/mod_native.h` 的提交。**目标：新增能力不破坏已有原生插件**（Anime Toon 10.x、Eden Browser 0.6.x、
现有 v13/v17 原生模组），也不让贡献者被迫做 Anime Toon 那种“手工分段拷贝”。

## 现状与教训（v17）

- `RmHostApi` 是函数指针表：`{uint32_t size, version; void *ctx; ...}`；当前 `RM_NATIVE_API_VERSION=17`、
  `sizeof(RmHostApi)=992`；v13 为 944 B。
- v15/v16/v17 是**在表中间插入**字段（`hit_context`、`shared_*`×4、`guest_call_fp`），导致外部模组必须精确匹配
  `version`/`size` 并手工分段拷贝（Anime Toon 10.x 只接受 13 或 17，用 `sizeof rm`/`sizeof rm+6*ptr` 判断）。
  这种“中间插入”以后**禁止**再发生。
- `rm_native_register_content_v1` 是独立导出，不改 v17/v13 表。按 `RmNativeRegisterContentFn` 类型动态解析，传本次 `rmod_init` 的 api 和只读 JSON 字节（[API §5.3.8](RUNTIME-MODS-API.md)）；入队后 init 失败不再重试旧 ABI。旧名 `rm_native_forge_content_v1` 仅作兼容别名，同样使用 Relink 注册。
- 已有防护：`tests/test_native_abi.c`（`make ci`）锁定 v17 size/6 个偏移；`tools/check_host_symbols.py` 锁定
  COFF 符号与导出（含 `hle_lookup_impl`/`hle_register`、`ldn_scan_snapshot` 等）；`ldn_scan_snapshot` 自带
  `version/entry_size/capacity`。

## 规则（硬约束）

1. **v17 布局冻结**：字段顺序、类型、偏移、语义不变；`size=992` 不变。`RmHostApi` 只能在其**末尾追加**字段，
   且只在新版本号下追加；永远不在中间插入/删除/重排/改签名。
2. **新增优先走独立导出函数，而不是改表**：能通过 EXE 导出（`GetProcAddress`）提供的能力，就不进 `RmHostApi`。
   导出函数用带 `size/version` 的结构做参数/返回（如 `ldn_scan_snapshot`），可独立演进；`hle_lookup_impl`/
   `hle_register`、`rm_ui_bind`、`room_*` 等已有导出保持名字/语义不变。
3. **必须进表的扩展：只追加，并升 `RM_NATIVE_API_VERSION`**（如 18）。新增字段放在 v17 全部字段之后；v17 前缀
   就是完整的 v17 表。
4. **版本协商**：宿主不再默认把最新表交给所有 mod。
   - mod 可声明支持的 ABI 范围：`mod.ini` 的 `native_abi_min = 17` / `native_abi_max = 18`（或导出
     `rmod_abi_min`/`rmod_abi_max`；优先级：导出 > manifest > 缺省）。缺省时按 **v17**（当前公开稳定版）提供。
   - 宿主按 `[min,max]` 选最高可用视图；声明 `native_abi_min=18` 的 mod 才拿 v18 表；旧 mod 继续拿 v17；
     只接受 v13 的旧 mod 回退 v13 视图。**回退安全条件**：只有失败的 `rmod_init` 没留下任何宿主可见状态（hooks / events /
     settings / panels / patches / insns / conflicts / guest_alloc 块）时才会重试旧视图；若已注册回调/分配状态后失败，
     宿主直接报错并提示声明 ABI 范围，不再重试，避免重复注册。推荐显式声明范围（成功时一次选定，无需回退）。
   - 宿主日志打印 `[rm] <id>: native ABI vN (size=...)`。
5. **兼容视图（宿主持有）**：
   - `v17 view`：v18 追加后的前 992 B 前缀（`version=17, size=992`）；之后每升一版，旧版本视图即对应前缀。
   - `v13 view`：显式结构/字段映射（去掉 v15–v17 的 6 个指针），保持 944 B；现有兼容逻辑见 Anime Toon
     `runtime.inc` 的 `bind_api()`，宿主侧做成同一套并加测试。
   - 新视图生成后必须过 `tests/test_native_abi.c` 扩展断言与 compat 测试。
6. **字段可用性宏**（给 mod 作者）：
   ```c
   #define RM_HOST_HAS_FIELD(api, field) \
       ((api)->version >= 17 && (api)->size >= offsetof(RmHostApi, field) + sizeof(((const RmHostApi *)0)->field))
   ```
   v13 并非 v17 的前缀，使用 v17 头文件时宏会拒绝 v13 视图。mod 先查 `version`/`size`/宏再调用；不要假设“当前最新”。
7. **废弃策略**：字段/导出只增不删；标 `deprecated` 的至少保留两个 ABI 版本；确需移除时只在大版本并用新入口
   （如 `rmod_init_v2`/新导出），旧入口继续工作或返回明确错误。
8. **回调结构**：`RmHookFn`/`RmEventFn`/`RmActionFn` 签名不变；需要传递新数据时通过 `RmCallHandle` 查询函数或
   `RmHostApi` 末尾新字段/导出，不改回调参数。
9. **UI/HUD**：`RmUiOps`、`rm_ui_bind` 现有布局冻结；新 HUD/控件用 **新导出**（`rm_ui_bind_v2` / 新 ops 结构
   带 size/version）或 `RmHostApi` 末尾追加 `ui_*` 字段；不改 `RmUiOps` 已有成员。
10. **COFF/符号面**（Eden Browser 等）：`found/nfound/scan_rows/S/g_ops/g_ui_ops/...` 名字与最小布局保持；
    查询走版本化快照（`ldn_scan_snapshot`，`version/entry_size/capacity`；旧 mod 在 `nfound>32` 回退原生列表已
    验证）；`S` 保持 432B 前缀（Ryu 扩展放追加区，已实现 64→128）；改布局前先跑
    `tools/check_host_symbols.py` 并通知作者。

## 对「凌光盾斧」迁移所需 4 项能力的落点建议

这些都应走 **v18 追加 / 新导出**，不改 v17 现有字段：

1. **Hook 调用来源查询**：新增 `call_origin(const RmHostApi*, RmCallHandle*, RmCallOrigin*)`（或导出
   `rm_native_call_origin`），返回调用点 `lr`/`pc`、调用者地址、是否嵌套/`call_next` 重入等；语义在 hook 进入时
   捕获（即 guest 调用该函数时的 LR；`AROUND` 二次进入保持不变），不要改 `RmHookFn` 签名。
2. **浮点参数/返回值读写**：当前 `call_arg/call_set_arg/call_result/call_set_result` 只覆盖整数寄存器/栈；
   AAPCS 浮点走 `s0–s15`/`d0–d7`。新增 `call_arg_f32/f64`、`call_set_arg_f32/f64`、`call_result_f32/f64`、
   `call_set_result_f32/f64`（单值读写；索引按该函数签名里的浮点参数序）；保留旧函数行为。
3. **>8 参数 `guest_call`**：新增 `guest_call_ex`（整数/浮点混合参数数组，长度可到 32+；按 AAPCS 打包
   r0–r3 + s0–s15 + 栈）；旧 `guest_call`/`guest_call_fp` 保持。
4. **多浮点返回值**：新增 `guest_call_fp_ex` 或 `guest_call_ex` 的输出数组（`r0/f0..fN/d0..dN`）；旧
   `guest_call_fp` 的单 `out_r0/out_f0/out_d0` 不动。
5. **虚表 Hook / HUD**：先逐项核实现有 `hook_add_addr` 对虚表槽（读 vtable 指针 + 槽偏移）是否可行；不足则加
   `hook_add_vtable`（追加/导出）；HUD 用新导出或 v18 末尾字段，不动 `RmUiOps` 旧成员。实现前先在 issue/PR 里列
   出精确签名与测试用例，避免边写边改 ABI。

### Native 浮点 Hook 独立导出 v1

```c
int rm_native_call_f32_get(const RmHostApi *, RmCallHandle *, RmF32 *);
int rm_native_call_f32_set(const RmHostApi *, RmCallHandle *, const RmF32 *);
int rm_native_call_f64_get(const RmHostApi *, RmCallHandle *, RmF64 *);
int rm_native_call_f64_set(const RmHostApi *, RmCallHandle *, const RmF64 *);
```

按名称从宿主动态解析。传入当前函数 Hook 的 api 和 call，结构填写 size、version=1、target、index。
成功返回 0，非法版本、短结构、无效阶段或索引返回 -1。指令 Hook 不在范围内。

- RM_FP_ARGUMENT 使用物理槽 s0–s15 或 d0–d7。两种视图重叠，混合签名由插件按 AAPCS-VFP 计算槽位。
  在 BEFORE、REPLACE 和 AROUND 调用 next 之前可读写。该接口不访问栈或软浮点参数。
- RM_FP_RESULT 使用索引 0。在 AFTER 和 next 后读写。REPLACE 或省略 next 的 AROUND 可直接写结果。
  next 的重复调用恢复首次返回的 d0（包含 s0 和 s1），不会再次执行原函数。修改结果应在最后一次 next 后进行。
- 测试见 tests/native_test_mod.c。覆盖负零位模式、浮点槽别名、阶段和边界、短路及重复 next。

## 落地顺序（建议 PR 拆分）

1. **先落 ABI 基础设施（独立 PR）**：v17 冻结文档 + `mod.ini native_abi_min/max`/导出声明 + 宿主 v17/v13 视图 +
   协商/回退 + 日志；扩展 `tests/test_native_abi.c`（v13/v17 视图 size/偏移/字段映射）与一个 native 夹具测试
   （声明 v17 / v18 各一）+ `tools/check_host_symbols.py` 导出守卫；此时 v18 可以只追加 1 个字段或先空表占位，
   验证旧 Anime Toon 仍走 v17。**合并前**：`make ci`、valgrind、Windows CI。
2. **再逐项加能力**（每项一个小 PR）：`call_origin` → 浮点 call 读写 → `guest_call_ex`（>8 参数）→ 多浮点返回 →
   虚表/HUD；每项带 native 无头夹具 + 文档 + `mod_native.h` 注释；旧函数回归测试。
3. **通知外部作者**：Anime Toon 10.x（v13/v17 精确 size）、Eden Browser 0.6.x（COFF/导出）、其它原生插件；
   发布说明写清 `native_abi_min/max` 用法与 v18 新字段表；宿主保持 v17 默认视图，旧 DLL 无需重编。
4. **每版检查清单**（写进 CONTRIBUTING/README）：
   - [ ] 不插入/不重排 `RmHostApi`；只追加或导出；`RM_NATIVE_API_VERSION` 递增
   - [ ] 更新 `tests/test_native_abi.c`（新偏移/大小）与旧视图断言；compat/协商测试通过
   - [ ] `tools/check_host_symbols.py`（COFF/导出）通过；`make ci`、valgrind、SDK、Windows CI 通过
   - [ ] 文档/头文件/导出清单/发布说明同步；外部模组作者可提前拿到测试 build

## 已落地的基础设施（2026-12-24，提交紧随本政策）

- `runtime/mod_native.h`：新增 `RM_NATIVE_ABI_MIN 13` / `RM_NATIVE_ABI_MAX` / `RM_HOST_HAS_FIELD(api, field)` 宏与
  `rmod_abi_min/rmod_abi_max` 导出约定说明（v17 布局未变，`tests/test_native_abi.c` 仍通过）。
- `runtime/runtime_mod.c`：
  - 宿主持有 **v17 视图（992B）** 与 **v13 视图（944B，按字段语义分段复制，带 offset static assert）**；
  - ABI 声明来源：导出 `uint32_t rmod_abi_min(void)`/`rmod_abi_max(void)`（优先）或 `mod.ini` 的 `native_abi_min/max`；
    两者都没有 = 未声明 → 依次尝试 **v17 → v13**；只有失败的 v17 尝试没有新增宿主状态时才回退 v13（否则报
    `init failed after registering host state; not retrying older ABI`，防重复注册/重复 guest_alloc；日志记录实际视图）；
  - 声明范围与宿主无交集（如只支持 v18）→ 明确报错 `no compatible native ABI: mod needs v18..v18, host supports v13 and v17`；
  - 日志：`[rm] <id>: native ABI v17 (size=992)` / `(size=944 declared)`；`close_native` 释放所选视图。
- 实机验证（run78/79，Linux 原生 `.so` 夹具 `tests/native_abi_mod.c`）：
  - 声明 13..13（导出 / manifest 各一）→ `native ABI v13 (size=944 declared)`，加载成功；
  - 声明 17..17 → `v17 (size=992 declared)`；未声明 → `v17 (size=992)`；
  - 未声明但只接受 v13 的旧式 mod → 先试 v17 失败，回退 `v13 (size=944)` 加载成功；
  - 只支持 v18 → 拒绝并给明确错误；`Runtime Mods: 5 loaded, 1 failed`。
  - `make ci`（native-abi 守卫、749 checks 双后端）与 valgrind（669/0）通过。
- 说明：v18 表尚未存在；本次先把「旧视图 + 声明/协商/回退 + 错误」基础设施落地，后续贡献者 PR 可按上文规则
  **末尾追加 v18 字段**（v17 视图即前 992B 前缀），无需再改旧视图；`tests/test_native_abi.c` 需同步补充 v18 偏移断言。

## 独立导出 rm_native_guest_call_ex v1

```c
int rm_native_guest_call_ex(const RmHostApi *api, RmGuestCall *call);
```

从宿主动态解析为 RmGuestCallExFn。仅在游戏线程的 native 回调中使用当前 api。
调用方将结构清零，设置 size、version=1、addr、argc 和 args，所有 reserved 保持 0。
args 按函数声明顺序传入 0–32 个 RM_GUEST_U32、RM_GUEST_F32 或 RM_GUEST_F64。
指针必须是 guest 地址。仅支持有原型、非可变参数的 AAPCS-VFP 标量签名。结构体、64 位整数和软浮点不在范围内。

整数使用 r0–r3，浮点使用 s0–s15 / d0–d7，支持双精度对齐和单精度回填。
剩余参数按顺序放到临时 guest 栈上，双精度占对齐的两个字。要求调用方 SP 向下 32 KiB 的临时区已映射。
宿主使用 CPU 副本并恢复被参数覆盖的栈字，函数本身的游戏内存写入仍然生效。
成功返回 0 并填写 r0，参数、目标或栈无效返回 -1 且不调用目标。旧 guest_call 和 guest_call_fp 仍限制为 8 个整数字。

## 独立导出 rm_native_guest_call_fp_ex v1

```c
int rm_native_guest_call_fp_ex(const RmHostApi *, RmGuestCall *, RmGuestFpResult *);
```

沿用 rm_native_guest_call_ex 的输入和调用约束。调用方设置第三个参数的 size、version=1、
kind=RM_GUEST_F32 或 RM_GUEST_F64，count=1 至 4，按实际标量或同构浮点聚合返回类型选取。
成功时从同一次调用返回 r0 和 s0 起连续 count 个 float 或 d0 起连续 count 个 double。
仅写请求的元素。无效输出描述返回 -1，不执行目标。该接口不推断类型，不处理隐藏结构返回指针或混合类型结构。

## Optional rm_native_guest_callback_add v1

Resolve RmGuestCallbackAddFn at runtime. Supply the owning native API, a
{size, version, original, fn, user} descriptor and a guest address output.
Register from init or the owning callback on the game thread. On success (0)
the returned address is callable from guest ARM. The callback borrows a
snapshot of r0..r3, SP, LR and its entry. RM_GUEST_RETURN publishes only r0.
RM_GUEST_ORIGINAL invokes the prevalidated recompiled original with the live
CPU, bypassing the hook chain. Use call_next for ordinary AROUND chaining.
An unset original, invalid return mode or expired slot yields zero.
Quiesce guest callers before unloading. Slots are detached on failed init and
shutdown and not reused (4096 per process). No v17 layout change.

## 立即可用（不改 v17 的过渡做法）

在 v18 基础设施落地前，本次 4 项能力也可先做 **纯导出 + 版本化结构**（不动 `RmHostApi`）：
`rm_native_call_origin`、`rm_native_call_f32_get/set`、`rm_native_guest_call_ex` 等由 EXE 导出，mod 用
`GetProcAddress` 解析（宿主已有 `--export-all-symbols`）；这样 v17 完全不动，Anime Toon/Eden/旧 mod 零风险，
后续再把稳定签名收进 v18 表。推荐作为「凌光盾斧」迁移的首个 PR 形态。

## 回退安全决定（回应 PR #5 的问题）

- 不新增强制拒绝码：显式声明 `rmod_abi_min/max` 是首选（成功时一次选中正确视图，根本不触发回退）。
- 未声明旧 mod 的 v17→v13 回退保留，但增加**注册状态守卫**：`rmod_init` 失败后若新增了 hooks/events/settings/panels/
  patches/insns/conflicts/guest_alloc（`native_registration_count` 变化），宿主**不重试 v13**，返回明确错误并让现有
  `rollback_mod` 清理；只有“干净失败”才重试。这样既不破坏只支持 v13 的旧 mod，也不会重复注册/重复分配。
- 约定：失败的 `rmod_init` 应尽量无副作用；若可能已有副作用，请显式声明 ABI 范围。
- 测试：`tests/native_abi_mod.c` 新增 `-DREGISTER_BEFORE_FAIL` 夹具（mode 113：未声明、在 v17 上先注册 event 再失败），
  `test_native_views` 断言加载失败且无回调触发；PR #5 的 13/17/117/118 等用例全部保留。

## 独立导出 rm_native_call_origin（版本 1）

```c
int rm_native_call_origin(const RmHostApi *api, RmCallHandle *call, RmCallOrigin *out);
```

插件通过 GetProcAddress 或 dlsym 获取 RmCallOriginFn。旧宿主缺少导出时禁用依赖来源的功能。
在当前 native Hook 回调内传入原始 api 和 call，并初始化 out->size = sizeof *out 及
out->version = RM_CALL_ORIGIN_VERSION。成功返回 0。短结构、未知版本、空参数和非当前调用返回 -1，
不修改输出。不得缓存句柄供后续回调使用。

- entry_pc 为目标函数入口地址，指令 Hook 中为指令地址。entry_lr 是进入时的原始 guest r14。
  它可能是 0、带 Thumb 位或由跳板写入，不能保证是源代码调用点，不能固定减 4 推导调用位置。
- depth 为当前受管 Hook 栈深度，最外层为 0。flags 的 RM_ORIGIN_IN_CALL_NEXT 表示进入时已有
  外层 call_next 正在执行。同一调用的 BEFORE、AROUND、AFTER 共享入口快照，call_next 不会更新它。
- make test-runtime-mod 的 origin 动态库夹具验证嵌套、不同 LR、原函数覆盖 LR、重复 next、
  空值、版本与长度拒绝。Windows 另用 tools/check_host_symbols.py 验证导出。

### Optional depth-tested scene geometry (v1)

Resolve `rm_native_scene_submit_v1` dynamically as `RmSceneSubmitFnV1`
from `runtime/mod_native.h`. No change to the v17 table, manifest or loader.
Submit from the active native mod on the game thread, before the scene is
rendered. Use an existing effect or skip the enhancement on older hosts
without the symbol, or when submission returns a negative value.

- Each batch is a triangle list. The mod supplies the projection. Use
  homogeneous clip coordinates (positive Y up, visible depth 0 through W),
  before dividing by W. Both clip and UV values must be finite. Pack straight
  alpha colors as `0xRRGGBBAA`. Colors and UVs interpolate across triangles.
- Zero flags use normal source-over RGB. `RM_SCENE_ADDITIVE_V1` adds RGB
  weighted by opacity. `RM_SCENE_RADIAL_V1` multiplies opacity by
  `max(0, 1 - dot(uv, uv))²`, useful for a quad with UV corners at ±1.
  The radial flag can be combined with additive blending. Depth is tested
  without writing depth, stencil or destination alpha. Batches are drawn in submission order.
- The host copies the vertices before returning 0. This means queued, not
  guaranteed visible. No callbacks, mod pointers, GPU handles or shaders
  cross the render boundary. A mod may submit 16 batches and 6,144 vertices
  per frame. The shared limits are 64 batches and 24,576 vertices. Invalid,
  late and over-budget batches are rejected in full.
- Vulkan consumes the queue once, at the end of a qualifying scene pass
  before post-processing. Detection is conservative and specific to this
  renderer. A full-resolution color/depth pair needs 16 depth-writing RGB
  draws and a depth-tested blended draw without depth writes. A pass with
  just a motion mask does not qualify. The queue expires at present, even
  during loading or when no suitable pass was found. Do not use this for
  HUDs, gameplay decisions, or effects that must render on every camera.
  Re-submit visible geometry each frame.

Additive effects can opt in to an approximate fade at opaque surfaces.
Start with an ordinary additive batch, with or without a texture or radial
falloff. The extension uses the existing submission function and v1 version.

```c
RmSceneDepthFadeV1 soft = {batch, 0.002f};
soft.batch.size = sizeof soft;
soft.batch.flags |= RM_SCENE_DEPTH_FADE_V1;
int rc = submit(api, &soft.batch);
if (rc < 0) rc = submit(api, &batch);  // e.g. an older host
```

- `depth_span` is a finite positive distance of at most 1 in projected
  depth (Z / W). For a world-space thickness, project both ends of the
  interval at the emitter and subtract the nearer depth from the farther.
  A surface in front of the original geometry still hides it. No scene
  depth or renderer resource is exposed to the mod.
- Vulkan distributes the light over eight depth-tested instances extending
  away from the viewer. This approximates a smooth falloff, with possible
  visible steps. Use small, short-lived batches to limit overdraw. The
  original vertex and batch counts still apply to the queue.
- A feedback or MSAA resolve can interrupt a draw on the same targets.
  A queue consisting entirely of these effects may follow that split
  before post-processing. A mixed queue keeps the original injection
  point and submission order. The snapshot still expires at present.

Textured additive depth fades may also request a soft silhouette. Add
`RM_SCENE_SOFT_EDGE_V1` to the flags of the same `RmSceneDepthFadeV1`.
The host rejects the edge flag without all three of `RM_SCENE_TEXTURED_V1`,
`RM_SCENE_ADDITIVE_V1` and `RM_SCENE_DEPTH_FADE_V1`. On rejection, first
retry without the edge bit, then try the plain batch if necessary. Cache
a downgrade only after the smaller request succeeds. Queue pressure can
also cause a negative result.

For a queue consisting entirely of opted-in draws, Vulkan can finish a
single-sample scene and load its color in a color-only pass. A fixed host
shader samples the existing depth image. It computes continuous depth fade
and attenuates the visible side of a discontinuity. Twelve depth gathers
supply 36 neighboring samples. A distance-dependent limit on the visible
side also covers diagonal steps and narrow occluders. The inner taps stay
close to the center at high resolutions while the outer taps spread out.
A hidden center stays hidden. The extra pass and depth reads have a cost,
so limit the area covered. MSAA, mixed queues and unsupported views use
the existing instanced fade. Acceptance does not promise a
particular rendering path. Neither the mod nor a user shader sees scene
depth.

To use a texture, resolve both exports. Register a single immutable atlas
with `rm_native_scene_atlas_v1` (`RmSceneAtlasFnV1`) on an active game frame
before the first textured submission. A successful registration returns 0
and copies the pixels immediately. Reuse that atlas across frames. A second
registration by the same mod fails. If a scene is closed or the renderer is
not ready, try a later frame or use a fallback. No texture ID is shared
between mods. The host retires atlases when the runtime mod host shuts down,
after the renderer has finished with any borrowed frame.

- Supply tightly packed, row-major RGBA8 UNORM, straight alpha. Dimensions are
  1–2,048 on each axis. The byte count must equal width × height × 4. The
  session limit is 16 images and 16,777,216 pixels combined.
- `RM_SCENE_TEXTURED_V1` multiplies the interpolated vertex color by the sampled
  RGBA. UV (0, 0) selects the first row and column. Sampling is linear with
  clamp-to-edge, no mipmaps or automatic sRGB conversion. Use half-texel
  insets or padding between tiles. Additive blending is optional. Combining
  textured and radial flags or drawing without a registered atlas fails.

Examples with already resolved function pointers, on an active game frame:

~~~c
int submit_triangle(const RmHostApi *api, RmSceneSubmitFnV1 submit) {
    if (!submit) return -1;
    RmSceneVertexV1 v[] = {
        {{-.1f, -.1f, .5f, 1}, {0, 0}, 0x00ffffffu},
        {{ .1f, -.1f, .5f, 1}, {0, 0}, 0x00ffffffu},
        {{   0,  .1f, .5f, 1}, {0, 0}, 0xffffff00u}
    };
    RmSceneBatchV1 b = {sizeof b, RM_SCENE_VERSION_V1, 0, 3, v};
    return submit(api, &b);
}

int register_atlas(const RmHostApi *api, RmSceneAtlasFnV1 upload) {
    if (!upload) return -1;
    const uint8_t pixels[] = {255, 255, 255, 255, 255, 255, 255, 0};
    RmSceneAtlasV1 a = {sizeof a, RM_SCENE_VERSION_V1, 2, 1, sizeof pixels, pixels};
    return upload(api, &a);
}
// After register_atlas succeeds, use RM_SCENE_TEXTURED_V1 in the batch
// flags and UVs between (0.25, 0.5) and (0.75, 0.5) for this two-pixel fade.
~~~

### Optional native HUD

Resolve `rm_native_hud_add(api, &spec, &handle)` using RmHudAddFn. Pass
{sizeof(RmHudSpec), RM_HUD_VERSION, draw, user}. Returns 0 on success.
The callback receives a borrowed RmHudFrame for this overlay frame only.
Use its drawing functions instead of window widgets. Coordinates are absolute
display pixels, UVs normalized and colors 0xRRGGBBAA. Texture handles come
from ui_texture_file/raw. Keep textures alive through the last draw.
The HUD has no ImGui window, background or input capture. Remove it with
ui_panel_remove. The versioned callback leaves existing panel layouts intact.

## PR #9 最新分支补充：active native HLE 回调中的 typed guest call（2026-12-24）

- `native_guest_invoke` 现在允许在**已加载 native mod 的 game-thread HLE 回调**（`g_native_running == NULL` 时）调用
  `rm_native_guest_call_ex` / `rm_native_guest_call_fp_ex`：仅当 `api` 与某个 active native mod 的 `native_api` 精确匹配时放行；
  在 RM 回调分发过程中仍要求 `g_native_running->native_api == api`，不会用别的 mod 表替代。
- 多浮点返回 `rm_native_guest_call_fp_ex`（kind F32/F64、count 1..4）与 typed guest call 一同提供；旧 `guest_call`/
  `guest_call_fp` 不变；不改 v17。

### Optional native ARM detour

Resolve `int rm_native_call_arm(const RmHostApi *, RmCallHandle *, const RmArmEntry *)`
at runtime. Version 1 takes an aligned ARM entry in a live guest allocation.
Call only from the current native function AROUND callback. The interpreter
uses the live CPU, including VFP registers, stack and LR, with r0..r3 from
the current arguments. It restores PC/LR/SP and forwards r0 as the result.
Guest code must obey AAPCS and keep its allocation alive. As for any AROUND
callback, invoke call_next explicitly to continue or on failure (-1).
This does not change any host table. The headless fixture checks return,
stack, LR, invalid handles, alignment, version, size, overflow and freed blocks.

Hook context and native attribution are per-thread. Nested synchronous guest
calls descend from the executing guest CPU to avoid aliasing an outer scratch
stack. This does not make shared mod state or Lua runtimes thread-safe.


## 独立导出 `rm_native_content_query_v1`（P2.1，版本 1）

`runtime/mod_native_content.h`；native 模组经 `dlsym(RTLD_DEFAULT, "rm_native_content_query_v1")` / `GetProcAddress` 取得，无需 `RmHostApi`：

```c
typedef struct RmNativeContentQueryV1 {
    uint32_t size;    // sizeof(RmNativeContentQueryV1)
    uint32_t version; // 1
    int (*meta_get)(const char *kind, uint32_t id, char *owner, uint32_t owner_cap, char *json, uint32_t json_cap);
    int (*meta_count)(const char *kind);
    int (*meta_at)(const char *kind, uint32_t index, uint32_t *id, char *owner, uint32_t owner_cap, char *json, uint32_t json_cap);
} RmNativeContentQueryV1;
```

- 只读查询全局内容目录（`RmClaim` 元数据）：`weapon_piece`/`style_id`/`icon_slot`/`model_id`/`item`/`equipment`/`trait`/`monster`/`quest`/`map`/`recipe`；
  `meta_get`/`meta_at` 返回写入字节数（找不到/非法 ≤0），字符串 UTF-8 NUL 结尾并按调用方缓冲截断（安全）；`meta_count` 未知 kind 返回 0。
- 数据由 Lua `mhgu`/native 在 `finalize`/claim 时写入，模组回滚/卸载/shutdown 自动释放；信任模型下 mods 互信，仅提供只读视图。
- 守卫：`tools/check_host_symbols.py` 导出清单更新为 **30 项**（新增 `rm_native_content_query_v1`、`rm_native_content_claim_v1`、`rm_native_content_meta_set_v1`；Windows CI 构建后校验）。
- 测试：`tests/native_content_mod.c`（native fixture，dlsym 查询 Lua 注册的 0x7f70 weapon_piece 元数据、owner/json/截断/缺失/未知 kind）
  + `tests/test_runtime_mod.c::test_native_content_query`；`make ci` **749 checks** 双后端、leak **669/0**。

### 写路径（同一独立导出，版本 1）

`runtime/mod_native_content.h` 另定义（需传 `mod` 的 `RmHostApi *`，用 `api->ctx` 识别归属模组）：

```c
typedef struct RmNativeContentClaimV1 {
    uint32_t size, version; // 1
    const char *kind;       // weapon_piece/icon_slot/style_id/model_id/item/equipment/trait/monster/quest/map/recipe
    uint32_t id;            // 显式 id，或 0 = 在该 kind 允许范围内分配最低空闲 id
    const char *json;       // 可选 metadata（NULL/空允许，<=8192B）
    uint32_t *out_id;       // 必填：输出占号/分配的 id
} RmNativeContentClaimV1;
int rm_native_content_claim_v1(const struct RmHostApi *api, const RmNativeContentClaimV1 *spec);
int rm_native_content_meta_set_v1(const struct RmHostApi *api, const char *kind, uint32_t id, const char *json);
```

- 占号/自动分配/冲突与 Lua `rm.content_claim/alloc` 共用 `RmClaim`；metadata 写入同一全局目录；初始化失败或卸载时自动释放
  （metadata 设置失败会回滚刚占的号）。测试 `tests/native_content_mod.c`：显式 0x7f71 + metadata、自动分配 trait、重复占号被拒、
  `meta_set` 更新、经 query 读回（`meta_count("weapon_piece")=2`、owner=`native-content`、`"updated":true`、trait 计数=1）；
  卸载后 `registry-native-free` 重新占 0x7f71 成功。
- 守卫：`tools/check_host_symbols.py` 导出清单更新为 **30 项**（新增 `rm_native_content_query_v1`、`rm_native_content_claim_v1`、
  `rm_native_content_meta_set_v1`；Windows CI 构建后校验）。


## 三端目录与共享键

- `rm_native_catalog_v1(api,&row)` 使用 [RmCatalogV1](../runtime/mod_native_content.h) 值结构（8296 字节），和 WASM `rm_catalog_v1`、Lua `rm.content_*` / `rm.instance_*` 共用内容占号、区间分配、元数据与实例。旧 `rm_native_content_*`、`rm_native_instance_v1` 保留不变。
- `rm_native_shared_key_v1(api,-1,NULL,0)` 刷新共享键列表并返回数量，再用从 0 开始的下标和 65 字节缓冲区读取键名。函数指针类型 `RmNativeSharedKeyV1` 在 [mod_native.h](../runtime/mod_native.h)。两项独立导出只接受当前执行模组的 API。

## 大型怪物与 PCM 独立导出

- `rm_native_register_monsters_v1` 和 `rm_native_register_monsters_v2` 共用启动内容批次与活动模组所有权检查。V2 保留只读 V1 帧前缀，增加只读视图和独立的控制输出。使用 [mod_native_content.h](../runtime/mod_native_content.h) 声明的函数指针。
- `rm_native_pcm_v1` 按命令结构大小校验，扩展命令按能力查询。使用 [mod_native_pcm.h](../runtime/mod_native_pcm.h)。三个导出均不改 v13/v17 表，缺失时模组应回退到支持的功能，或在入队之前报告缺少依赖。
- [控制器、回调生命周期与音效示例](RUNTIME-MODS-MONSTERS.md)使用的帧和命令布局受 `make test-native-abi` 保护。

## 独立导出 `rm_native_instance_v1`（P2.1，版本 1）

`runtime/mod_native_content.h`；native 模组经 dlsym/GetProcAddress 获取 `RmNativeInstanceV1*`（无需 RmHostApi 读取；create/update/remove 传本模组 api）：

```c
typedef struct RmNativeInstanceV1 {
    uint32_t size, version; // 1
    int (*create)(const RmHostApi *api, const char *kind, uint32_t content_id, uint32_t level, const char *json, uint32_t *out_id);
    int (*get)(uint32_t id, char *kind, cap, uint32_t *content_id, uint32_t *level, char *owner, cap, char *json, cap);
    int (*count)(const char *kind);            // NULL/"" = all kinds
    int (*at)(uint32_t index, const char *kind, uint32_t *id, char *kind, cap, uint32_t *content_id, uint32_t *level,
              char *owner, cap, char *json, cap);
    int (*update)(const RmHostApi *api, uint32_t id, uint32_t level, const char *json);
    int (*remove)(const RmHostApi *api, uint32_t id);
} RmNativeInstanceV1;
```

- 与 Lua `rm.instance_*`/`mhgu.give` 共用宿主 `RmInstance` 表：引用已占号内容、自动递增 ID、跨模组可读/枚举、update/remove 仅属主、卸载自动释放；
  字符串 NUL 截断安全。测试 `tests/native_content_mod.c`：为 native 占号的 0x7f71 创建 level 2 实例、count/at/get、update 到 level 4 + meta 读回、
  remove + count=0；C 测试随后用 Lua `registry-inst-free` 确认 native 模组卸载后 `instance_list("weapon_piece")` 为空。
- 守卫：`tools/check_host_symbols.py` 导出清单更新为 **30 项**（新增 `rm_native_instance_v1`）。
- 验证：`make ci` **749 checks** 双后端、leak **669/0**。


## 独立导出 rm_native_query_interface / rm_native_guest_arena_stats v1（PR #22）

PR #22（Daozaa；维护者本地合并并重跑 Linux 测试/valgrind）新增两个**可选独立导出**，不改 v17/v13 `RmHostApi` 布局；头文件
`runtime/mod_native_resources.h`。`tools/check_host_symbols.py` 导出清单 **30 → 32 项**（追加 `rm_native_guest_arena_stats`、
`rm_native_query_interface`）。

- **`rm_native_query_interface(const RmInterfaceQuery *)`**：native provider 可导出
  `rmod_query_interface(const char *name, uint32_t abi)` 发布只读接口表（如 Hunter Wardrobe `wardrobe.selection`、Anime Toon
  `anime-toon.register`、Better Camera 表）。query 带 `size/version=1/mod_id/name/abi/min_size`；宿主仅在 provider 初始化成功、
  active 且回调未禁用时查询，校验返回 `abi` 与 `size`，返回借用的表；缺失/不匹配/shutdown/嵌套查询返回 `NULL`。使用者在游戏线程
  同步使用并在后续回调重新查询；provider 拥有表及函数语义；直接调表不创建 hook context；`rmod_init` 期间需要 provider 时声明
  manifest 依赖。
- **`rm_native_guest_arena_stats(RmGuestArenaStats *)`**：返回 RM arena 的 live/reusable 块数与字节、最大可复用块（含 64B 舍入；
  不含 HLE 堆空洞、其它 HLE 分配与 GPU 内存）；version≠1 或短 buffer 返回 -1 且不写输出。配套修复
  `rm_host_guest_alloc/free`：按地址序保存 span、best-fit、metadata 增长前先预留、释放时合并相邻 free span 并删除旧项。
  `rm_native_guest_arena_stats` 在锁内读快照。
- **测试**：`tests/test_runtime_mod.c::test_guest_arena_stats`（容量边界 split/coalesce/HLE gap/快照）、`test_native_query_interface`
  （`tests/native_p4_mod.c` 导出 `rmod_query_interface` provider；active/failed/disabled/参数校验/ABI/size）；`test-runtime-mod`
  **816 checks / 0 failures**（LuaJIT）；leak **736/0**（valgrind 0 errors/0 leaks）；`make ci` 双后端通过。
- **边界/未本地验证**：Windows 原生 GUI 实机（PR 作者用 Hunter Wardrobe 3.0.0-beta.6、Anime Toon 10.0.0-beta.6、Better Camera
  2.0.0-preview.2 在 quest 101 观察 interface/arena；本机无 Windows/外部模组二进制，未复现）；Windows host symbol guard 32 项由
  Windows CI 验证；Android/OHOS native 未验证（可选导出仅桌面 native 层）。文档按仓库合并政策并入
  `RUNTIME-MODS-API.md §9`，不保留单独 `NATIVE-MOD-RESOURCES.md`。
