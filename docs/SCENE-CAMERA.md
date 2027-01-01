# 场景主相机快照 V1

适合投影世界坐标、放置三维标记、让粒子朝向镜头。Lua、WASM 和 Native 读取同一份场景相机，独立于 Effekseer、FSR 开关和模组加载顺序。接口只读。不会修改视角、接管输入或提供玩家和相机地址。

## 在什么时候读

1. 模组初始化时声明需要相机。没有成功订阅的模组时，Runtime Mods 不请求采集，也不做逐帧解码。已有的 FSR 或场景绘制采集仍按各自规则运行。
2. 宿主在每次 `runtime_mods_frame` 分发控制器和事件前取一次已有主相机记录。场景切换、初始化、采集站点被占用、记录过期、矩阵无效时，跳过依赖镜头的工作。不能把上一次有效值当成当前视角。
3. 同一轮 `host.frame` 的消费者各自拿到副本。帧间的游戏回调可能看见上一轮快照。WASM 只在进入其 `host.frame` 回调前刷新缓冲区。宿主不保证快照与屏幕正在显示的图像严格同步。

记录须来自本次加载后的新采集，且其呈现计数等于宿主取样时的计数或前一计数。取样后的副本可供下一次取样前的游戏回调使用，跨过一个以上的呈现间隔即失效。主场景可能包含过场镜头。不要用相机有效性判定玩家是否在任务中。

## Lua

```lua
-- main.lua 顶层
if rm.camera_watch and rm.camera_watch() then
    rm.event("host.frame", function()
        local c = rm.camera()
        if not c then return end
        local x, y, z = c.eye[1], c.eye[2], c.eye[3]
        -- 在这里处理本帧的世界坐标。
    end)
end
```

`rm.camera_watch()` 成功返回 `true`，重复声明安全。`rm.camera()` 在暂时没有视角时返回 `nil`。未声明就读取，或在运行中才声明，返回 `nil, reason`。向量和矩阵按 1 起始的连续数组返回。

## WASM

编译时加 `-Iruntime -Isdk/runtime-mod/wasm`。包含 [rmod_wasm_camera.h](../sdk/runtime-mod/wasm/rmod_wasm_camera.h) 后，对一块独立的静态缓冲区使用一次宏。

```c
#include "rmod_wasm.h"
#include "rmod_wasm_camera.h"
static RmCameraV1 camera;
RM_CAMERA_EXPORT_V1(camera)

RM_EXPORT("on_frame") void on_frame(int kind) {
    if (kind != 1 || !camera.sequence) return;
    // camera.view, camera.proj, camera.eye ...
}

RM_EXPORT("rmod_init") int rmod_init(void) {
    return rm_event_add(RM_STR("host.frame"), 0, RM_STR("on_frame")) < 0;
}
```

无新增导入。旧宿主忽略可选导出，缓冲区保持零值。其他语言可实现 `rmod_camera_v1() -> i32`，在 `rmod_init` 成功后返回非零、8 字节对齐的线性内存偏移。先填 `size=200` 和 `version=1`，缓冲区在模组存活期间专用，不能与其他协议重叠。宿主跨 `memory.grow` 只保存偏移。签名、边界或头部错误会停用相机通道。

## Native

编译时加 `-Iruntime -Isdk/runtime-mod`。在 glibc 下于系统头文件之前定义 `_GNU_SOURCE`，按平台链接 `-ldl`。使用 [rmod_camera.h](../sdk/runtime-mod/rmod_camera.h) 查找可选接口。

```c
#include "rmod_camera.h"

static void frame(const RmHostApi *api, void *user, const char *name, double dt) {
    const RmCameraApiV1 *c = rmod_camera_v1(api);
    RmCameraV1 view = {.size = sizeof view, .version = 1};
    if (!c || c->read(api, &view) != 0) return;
    // 只在成功时使用 view。
}

RM_NATIVE_EXPORT int rmod_init(const RmHostApi *api) {
    const RmCameraApiV1 *c = rmod_camera_v1(api);
    if (!c || c->watch(api) != 0) return 0;
    int handle;
    return api->event_add(api, "host.frame", 0, frame, NULL, &handle);
}
```

既有 `rm_native_query_interface` 查询 `@host` 下的 `render.camera`，接口 ABI 为 1。`@` 不能出现在模组 ID 中。使用当前宿主回调传入的 `api`，每次回调重新查询。缺少接口返回 `NULL`。`watch` 仅在注册时可调用，成功返回 0。`read` 返回 0 表示成功、1 表示本帧缺失、−1 表示参数或上下文错误。头部填写错误时输出不保证清空。此接口不占用 `RmHostApi` 字段或新的宿主导出。

## 坐标和布局

[共享定义](../runtime/mod_camera.h) 共 200 字节，Native 与 wasm32 使用同一布局。

| 字节偏移 | 字段 | 含义 |
| --- | --- | --- |
| 0、4 | `size`、`version` | 两个 uint32，V1 为 200 和 1 |
| 8、16 | `sequence`、`present` | 两个 uint64，采集序号与采集时的呈现计数。序号 0 表示不可用 |
| 24、88 | `view`、`proj` | 各 16 个 float，行主序。投影取自添加 FSR 亚像素抖动之前 |
| 152、164、176 | `eye`、`forward`、`up` | 三组 3 个 float，世界空间眼点、观察方向和上方单位向量 |
| 188、192、196 | `near_z`、`far_z`、`fovy` | 三个 float，近远裁剪距离与垂直视场角（弧度） |

右手系、行向量，`clip = [x, y, z, 1] * view * proj`。丢弃 `clip.w <= 0` 的点。透视除法后可见范围是 `x,y ∈ [-1,1]`、`z ∈ [0,1]`。再按自己的视口和绘制接口转换为像素或 HUD 坐标。该快照不包含 HUD 缩放、黑边或深度缓冲。
