# Lua 世界空间特效 V1

在命中、状态切换或其他游戏回调里请求一次特效。宿主管理资源、镜头、时钟和实例回收。只要播放一次时，脚本不用注册 `host.frame`，也不用写相机矩阵。接口不更改命中、动作或基础伤害。

## 最小示例

将[示例目录](../sdk/runtime-mod/examples/lua-hit-fx)复制到 `runtime_mods`，放入自己的资源。下面的两个贴图名称仅为示例，需与根文件依赖及脚本中的列表一致。没有贴图的资源可以省略第二个参数。

```text
lua-hit-fx/
  mod.ini
  main.lua
  effects/
    flash.efkefc
    point_NoMip.png
    rays_NoMip.png
```

```lua
local fx = rm.fx
if not fx or fx.version ~= 1 or not fx.available() then return end
local flash, why = fx.load("effects/flash.efkefc", {"point_NoMip.png", "rays_NoMip.png"})
if not flash then
    rm.log("warn", why)
    return
end

rm.hook("game.hit.settle", rm.AFTER, 0, function(call)
    local h = rm.hit_context(call)
    if not h or not h.positive or not h.is_local or h.aggregate or not h.world_pos then return end
    if fx.ready(flash) then fx.play(flash, h.world_pos) end
end)
```

该例只响应已结算且有世界坐标的本地单次正伤害。不要把缺失坐标替换为原点，或在稍后补播错过的命中。场景深度、怪物模型、原生血花和素材自身的尺寸都会影响可见性。

## 先登记资源，再请求播放

| 调用 | 返回值与用法 |
| --- | --- |
| `fx.available()` | 宿主是否提供可选播放服务。普通构建返回 `false`。更早的宿主可能没有 `rm.fx` |
| `fx.load(path[, textures])` | 仅在 `main.lua` 初始化期间调用。成功返回本模组的资源编号，从 1 开始。读取失败返回 `nil, reason` |
| `fx.ready(key)` | 返回 `true` 或 `false, reason`。注册成功后仍需等待渲染线程载入和预热。资源组也可能被拒绝 |
| `fx.play(key, {x,y,z}[, options])` | 成功返回本模组专用的正整数实例句柄，失败返回 `nil, reason`。成功表示宿主已接受请求，不保证这一帧可见 |
| `fx.alive(handle)` | 底层仍能查到实例时返回 `true`。自然结束、失效或其他模组的句柄返回 `false` |

加载、就绪和实例存活是不同状态。`ready` 不预留名额。遇到 `not ready`、`busy`、`declined` 时跳过本次可选效果即可。`stale` 或 `invalid` 提示句柄或参数需要检查。不要每帧重读资源。不要把资源编号或句柄写入存档，也不要在模组间传递它们。

### 播放参数

```lua
local handle, why = fx.play(key, {x, y, z}, {
    scale = 1, yaw = 0, speed = 1, gain = 1, seed = 42,
    inputs = {0, 1, 0, 0}, tint = {0.4, 1, 0.9}
})
```

- 位置使用游戏世界坐标，各分量绝对值小于 1,000,000。`yaw` 为弧度，默认 0，绝对值小于 100,000。`scale`、`gain`、`speed` 默认均为 1，范围分别为 `(0,256]`、`[0,1]` 和 `[0,8]`。
- 可选 `seed` 是 0 到 4294967295 的整数，默认 0。`inputs` 为四个动态输入，分量绝对值最多 100,000。`tint` 为三个 0 到 1 的 RGB 系数。传入有限数值，数组从 1 开始。未知选项会被拒绝。

### 已有实例

以下操作成功返回 `true`，失败返回 `nil, reason`，只接受本模组的实例句柄。

| 调用 | 作用 |
| --- | --- |
| `fx.move(h, {x,y,z}[, yaw])` | 移动发射器，保留缩放、强度和速度。省略角度时保留原角度 |
| `fx.inputs(h, {a,b,c,d})` | 更新四个动态输入 |
| `fx.trigger(h, index)` | 触发资源里的编号 0 到 3 |
| `fx.pause(h)`、`fx.resume(h)` | 暂停或继续单个实例 |
| `fx.tail(h)`、`fx.stop(h)` | 停止根节点发射并保留尾迹，或请求结束整个实例。回收由渲染线程完成 |

## 资源与共用规则

- 只加载可信、已离线验证的资源。解析与渲染运行在宿主进程中。支持 EFKE 容器内的 SKFE 1810 和 PNG，脚本接口不提供任意字节、着色器、材质文件或音频上传。后端能力和构建条件见 [Effekseer 说明](EFFEKSEER.md)。
- 根文件在模组的 `effects/` 下，后缀为 `.efkefc`。贴图使用相对该根文件所在目录的连续文件名列表，保留依赖子目录。去掉 `effects/` 的根路径及各贴图相对名称分别不超过 159 字节。仅用 ASCII 字母、数字、`_`、`-`、`.` 和 `/`。禁用空路径段、以点开头的段、`..`、绝对路径、盘符和反斜杠。不要使用符号链接。
- 每文件最多 4 MiB。Lua 和 WASM 待提交的文件合计最多 16 MiB。整个共享资源库最多 256 个文件、16 MiB、8 组、8 个客户端、8 个同时播放的实例。每次 `load` 登记一组，同一素材在不同模组中仍可能占用多个组。
- Lua 登记成功后宿主自动订阅[主场景相机](SCENE-CAMERA.md)，不要求脚本再调用 `camera_watch`。脚本在 `host.frame` 之后共用一份时钟。从空库开始时，已有主相机才允许 Lua 建库。已由 Native 建库时沿用其视角和时钟。已有 [WASM](WASM-EFFECTS.md) 提供有效视角时也只推进一次。缺少可用视角时不能靠上一场的镜头启动特效。
- 回调错误导致模组被停用、初始化回滚或退出时，宿主回收该模组的资源和实例。脚本不会接管其他模组的实例或释放 Native 提供者创建的资源库。
