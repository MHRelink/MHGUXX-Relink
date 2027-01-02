# WASM 模组使用 Effekseer（实验 V1）

[Runtime Mods API](RUNTIME-MODS-API.md) · [WASM 头文件](../sdk/runtime-mod/wasm/rmod_wasm_effects.h) · [渲染后端](EFFEKSEER.md) · [验证记录](evidence/2027-01-01-wasm-effects.md)

同一份 `.wasm` 可以保留已有画法。只有模组选择接入且运行中的宿主提供播放服务时，宿主才读取模组的资源。播放、模拟和渲染使用现有的 F8、F21 和 F22。模组只提交发射器和实例操作。

## 最小接入

1. 在模组的 `effects/0/` 放入预先验证的 `flash.efkefc` 和它实际引用的 `point.png`。用自己的文件名修改下面的清单。
2. 在已有的 `rmod_init` 中用 `rm_event_add(RM_STR("host.frame"), 0, RM_STR("on_frame"))` 注册一个回调。已有该回调的模组直接复用。
3. 在 `on_frame` 结束前调用一次 `publish_fx`。传入当前相机和本帧新事件的世界坐标，空闲帧也要调用。原画法在这个回调返回、宿主写回回执之后再检查 `use_fallback`。如果绘制点更早，整次事件使用原画法，别再提交同一事件。

```c
#include "rmod_wasm.h"
#include "rmod_wasm_effects.h"

static RmFxPortV1 fx;
static const RmFxFileV1 assets[] = {{0, "flash.efkefc"}, {0, "point.png"}};
RM_FX_EXPORT_V1(fx, assets)

static uint32_t pending;
static int use_fallback = 1;

void publish_fx(const RmFxViewV1 *camera, const float *new_flash_xyz, uint32_t seed) {
    use_fallback = 1;
    pending = 0;
    if (fx.reply.state <= 0) return;
    fx.has_view = camera != 0;
    if (camera) fx.view = *camera;
    unsigned play = new_flash_xyz && (fx.reply.ready_ports & 1u) && !(fx.reply.active_slots & 1u);
    if (play) {
        fx.commands[0] = (RmFxCommandV1){
            .op = RM_FX_PLAY, .slot = 0, .index = 0, .seed = seed,
            .x = new_flash_xyz[0], .y = new_flash_xyz[1], .z = new_flash_xyz[2],
            .scale = 1, .gain = 1, .speed = 1
        };
    }
    pending = rm_fx_submit_v1(&fx, play);
}

RM_EXPORT("rmod_fx_complete_v1") void fx_complete(uint32_t seq) {
    if (pending == seq && rm_fx_accepted_v1(&fx, seq, 0)) use_fallback = 0;
}

int draw_original_flash(void) { return use_fallback; }
```

`rm_fx_submit_v1` 只将批次标为待处理，返回序号，失败返回 0。宿主在本次 `host.frame` 事件函数成功返回后处理批次，在同一事件分发中写回，并对非空批次调用可选的 `rmod_fx_complete_v1`。回执表示播放请求已被接受。资源的发射延迟、遮挡、场景通道和可用的 GPU 预算仍会影响可见结果。只为本次已接受的事件关闭备用画法。

## 资源和时钟

宿主在 `rmod_init` 成功并应用 `config.ini` 后，依次查询可选的 `rmod_fx_port_v1` 和 `rmod_camera_v1`。需要按画质选择资源时，在 `rmod_init` 注册设置，在导出函数里读取已保存的值。返回 0 可放弃本次加载。修改资源档位后需重新加载模组。旧宿主可能在应用设置前查询导出，默认档位应能安全使用。

- 仅使用可信、经过离线验证的资源。解析和渲染在宿主进程内运行。清单和格式检查无法隔离不安全的特效内容。此版本接受 EFKE 容器内的 SKFE 1810 与 PNG 贴图，不开放任意字节上传、自定义材质、着色器或音频资源。
- 清单按端口从 0 连续分组，端口内恰好有一个 `.efkefc` 根文件。逻辑名最多 159 字节，用结尾为零的 ASCII 字母、数字、`_`、`-`、`.` 和 `/` 表示。路径相对 `<模组目录>/effects/<端口>/`，保留依赖子目录。禁止绝对路径、空段、以点开头的段、`..`、反斜杠和盘符。不要放置符号链接。
- 每文件最多 4 MiB。共享资源库最多 256 个文件、16 MiB、8 组，最多 8 个客户端和 8 个同时播放的实例。启动时所有待提交的 Lua 和 WASM 资源合计也限制为 16 MiB。宿主在初始化时读取一次，预热和分组追加时只使用宿主副本。相同资源在不同客户端仍可能分别占用组。
- 空库由第一个提供合法相机和资源的模组建立。已有 Native 提供者时，WASM 只提交自己的资源，不写共享相机、时钟或释放该库。已有 WASM 或 [Lua](LUA-EFFECTS.md) 提供者时，其他客户端同样只追加自己的组。每次追加一组，成功后对应 `ready_ports` 位才会置一。失败的位进入 `failed_ports`，不影响已可用的组。
- `needs_view` 表示该模组可以提供相机。建议每个能够提供相机的模组持续填入合法视图，宿主只采纳一份。原提供者离开或提交 `has_view=0` 时，其他 WASM 可以接手。有 Lua 特效注册时，宿主也可在事件分发后用游戏主相机补位。没有可用视图时，不应猜测相机位置。只想加入已有库时，保持 `has_view=0`。
- 相机使用与 Native 接口相同的右手坐标。`eye` 为世界位置，`forward/up` 是正交单位向量，`near_z/far_z` 为正且由近及远，`sy = cot(垂直视场角 / 2)`，`sx = sy / 宽高比`。`step` 是本次经过的模拟时间，以 60 Hz 帧为单位，范围 0 到 6，暂停填 0。不要直接累加渲染帧数。

## 实例操作与失败处理

每次最多 8 条命令。`slot` 为模组内的 0 到 7。`active_slots` 反映宿主观察到的存活实例，收尾和停止都可能等到渲染线程处理后才腾出位置。位置与相机共用坐标，`yaw` 用弧度，`scale` 在 (0,256]，`gain` 在 [0,1]，`speed` 在 [0,8]。

| `RM_FX_` 操作 | 参数和行为 |
| --- | --- |
| `PLAY` | `index` 指本模组资源端口，`seed` 指随机种子。可用 `RM_FX_WITH_INPUTS` 传 4 个动态输入，或用 `RM_FX_WITH_TINT` 传 [0,1] 线性 RGB，两个标志可组合。 |
| `MOVE`、`TRANSFORM` | 更新姿态。`MOVE` 清除全朝向。`TRANSFORM` 需要右手正交行向量 `axes[3][3]`，`yaw=0`，只在 `scale` 传一次缩放。 |
| `INPUTS`、`TRIGGER` | 更新四个动态输入或触发 `index` 为 0 到 3 的事件。除 `PLAY` 外，`flags` 填 0。 |
| `PAUSE`、`RESUME`、`TAIL`、`STOP` | 暂停、继续、停止发射并自然收尾、请求立即停止。 |

批次数量、操作、槽位、索引、标志、有效字段的有限性和视图先整批校验。结构非法时拒绝整批。通过后逐条执行，资源不可用、槽位占用、实例过期或引擎拒绝仅影响对应命令。检查 `reply.completed` 和 `reply.result[i]`。拒绝的命令不会在以后补播。模组禁用、回调陷阱或卸载时，宿主撤回该模组的实例和待提交资源。GPU 正在使用的资源沿用渲染端的延迟回收。

## 其他语言

导出 `rmod_fx_port_v1() -> i32` 返回生命周期覆盖整个实例的 4 字节对齐线性内存偏移。首次将 `size=1036`、`abi=1`、`files` 和 `file_count` 填好，其他字段清零。可选导出 `rmod_fx_complete_v1(i32) -> void`。结构采用小端 32 位整数和浮点数，偏移、字段顺序和枚举见头文件。宿主每次访问重新解析偏移。`sequence` 从 1 递增，到 `UINT32_MAX` 后回到 1。重复序号只读回原结果，跳号会关闭本实例的特效接口。不要改写 `reply`。没有新的 `rm` 导入，旧宿主可以忽略两个导出。
