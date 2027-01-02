# Runtime Mods shader stages

A loaded Runtime Mod can supply Vulkan GLSL for the game's vertex, fragment and compute stages. It works with the existing Lua, WASM and native kinds. The shader source is independent of the mod entry language and platform architecture.

## Find a stage

1. Run the Vulkan backend with `MHGU_SAVE_GLSL=1`. The game writes its translated GLSL under `build/glsl/` in the run directory. Filenames such as `0123456789abcdef.frag.fs.glsl` use a shader ID derived from the game's shader binary. The original address-based files are also available for debugger users.
2. At the scene of interest, send `dump` with `MHGU_CONTROL`. The pass log gives the vertex and fragment IDs as `shader-id VERTEX/FRAGMENT`. A pass can contain more than one program. The log reports its last draw. Inspect the generated source for attributes, varyings, outputs and bound resources.
3. Choose the stage and one mode. Example layout:

```text
runtime_mods/scene-color/
  mod.ini
  main.lua
  shaders/
    0123456789abcdef.frag.after.glsl
```

Replace the example ID with the ID from your run. A shader ID follows the bytecode, so a different GU shader build can require different files. Several draws and fixed-function state variants can share an ID.

## Add or replace logic

The file defines `void relink_shader()`. Relink makes the stock code available as `relink_stock_main()` and preserves access to its declarations. Write GLSL functions and expressions using the compiled stage's interface.

```glsl
// For a fragment stage that exports a float vec4 at location 0.
void relink_shader() {
    c0.rgb = mix(c0.rgb, vec3(c0.g, c0.b, c0.r), 0.2);
}
```

| Mode suffix | Entry point behavior |
| --- | --- |
| `.vert.after.glsl`, `.frag.after.glsl`, `.comp.after.glsl` | Runs the original stage first, then calls `relink_shader()`. Fragment discard terminates the invocation. |
| `.vert.replace.glsl`, `.frag.replace.glsl`, `.comp.replace.glsl` | Runs `relink_shader()` as the stage entry. It can call `relink_stock_main()` itself. Set the outputs used by the pass, including position or alpha where applicable. |

Do not repeat `#version` or add another `main`. The edited entry runs before Relink's HDR output wrapper. Preserve the stock varying and output contract and use the stock descriptors. A compute replacement works with the game's dispatched workgroup and existing resources. A vertex replacement that changes motion uses Relink's camera motion fallback for FSR capture.

You can sample a cubemap that the selected shader already receives. Providing a new texture binding, allocating a render target, and scheduling a separate pass are outside this stage API. See the binding layout in `runtime/nvn/maxwell/shader.h`.

## Optional Vulkan scene filter

Put both `shaders/scene.half.glsl` and `shaders/scene.mix.glsl` in a loaded Runtime Mod. Each file defines
`vec4 relink_filter(ivec2 pixel)` without a version, descriptor declarations or main. The last complete pair wins.
Incomplete pairs do not override another mod. This is a separate filter slot and does not replace any game stage.

| Stage | inputImage | sceneDepth | Output |
| --- | --- | --- | --- |
| normal (optional) | Scene color | Full resolution | Separate half-size RGBA16F target |
| half | Scene color | Full resolution | Half width and height, rounded up, RGBA16F |
| mix | Half output | Full resolution | Full resolution RGB, premultiplied blending over original color |
| post (optional) | Snapshot after mix | Full resolution | Full resolution RGB, premultiplied blending over lit color |

An optional `shaders/scene.normal.glsl` beside the pair runs first. Like the half pass, it
receives coordinates in the half-size image. Both half and mix can read its output via
`sceneNormals` at set 0 binding 3, including the ray-query variant. The normal pass itself
cannot read this binding. The owning mod defines the channels. Diffuse GI writes a signed
view-space unit vector and a confidence value, sampled at full-resolution pixel
`min(2 * pixel + 1, textureSize(sceneDepth, 0) - 1)`. Legacy pairs skip the extra pass entirely.

The mix shader can also reference `sceneColor` to request a read-only full-resolution snapshot of
the original scene at set 0 binding 2. This adds one GPU image copy for a base-level scene.
Do not declare the sampler yourself. Return alpha 1 for replacement RGB, or 0 with zero RGB to leave
a pixel untouched. Both paths preserve the game's alpha.

An optional `shaders/scene.post.glsl` runs on the lit scene before game post-processing and UI.
It reuses the snapshot allocation with another image copy and reads it as `inputImage` at binding 0.
It has no `sceneColor` binding. Use `sceneDepth` at binding 1 for the original scene depth.
In post only, `scene.p` contains `scene_26` through `scene_29` (mode, distance, strength, range)
and `scene.r.x` contains the main camera's eye-to-target distance in world units. Validate that
distance for cameras using a unit direction. The post stage is skipped unless mode and strength
are positive. Failure to set up this stage leaves mix intact.

All samplers are nearest-filtered `sampler2D` except the post stage's linearly filtered `inputImage`.
Coordinates are integer texels of the destination image.
Use `textureSize` and clamp texel reads, including the final row and column on odd dimensions.
The mix and post results use `result.rgb + destination.rgb * (1 - result.a)`. Destination alpha is preserved.
Write all pixels. Do not use discard, additional descriptors or custom input/output blocks.

The host supplies `scene.projection` (inverse horizontal and vertical focal lengths from the main projection,
near, far) and five `vec4` settings snapshots, `scene.p`, `scene.q`, `scene.r`, `scene.s` and `scene.t`. Register settings on the filter owner
using config keys `scene_0` to `scene_19`, in that order. The remaining two vectors are `scene.up` and
`scene.sun`. Their xyz components are world up and a light direction, in view coordinates (+Y down, +Z forward).
Normalize the light direction before use. `scene_21` rotates it about world Y in degrees. `scene_20` maps
to `scene.up.w` and `scene_22` to `scene.sun.w`. The optional `scene_25` checkbox selects a second
comparison by overriding `scene.sun.w` with 2 while checked. The complete push constant range is 128 bytes. Float and integer values are passed directly.
Booleans become 0 or 1, choices become zero-based indices and missing keys are zero.
Only mods with a normal pass get two additional phase-specific slots. In the normal pass only,
`scene.t.w` receives `scene_23` instead of `scene_19`. In the mix pass only, `scene.r.x` receives
`scene_24` instead of `scene_8`. The half pass always keeps the original mapping.
An optional boolean setting with key `scene_enabled` bypasses all passes when false. Changes take effect on
the next host frame. No native ABI extension is required. Lua actions may call `rm.reset_settings()`
to restore the calling mod's registered defaults across pages. This leaves other mods alone and uses
the ordinary Save and Discard behavior.

A half shader with a `#ifdef RELINK_RAY_QUERY` block can reserve the boolean `scene_7` to
opt into Vulkan ray queries. Always provide a working path without the define. On supported
Vulkan 1.2 devices the host supplies a GLSL 460 variant with `GL_EXT_ray_query` and
`sceneAS` at set 0 binding 2. The acceleration structure contains only a 384 by 240
grid reconstructed from this frame's depth, in view space with positive Z forward.
Each enabled frame builds both structures on the GPU before the half pass. Disabled frames
skip those builds and the ray shader. Previously allocated buffers stay cached for re-enabling.
On initialization failure all passes receive a zero in that slot and continue with
screen-space rendering. Set `MHGU_VK_NO_RAY_QUERY=1` before launch to test that path.

Example of a depth preview toggled with `scene_0` in a Lua mod

```lua
rm.setting_bool{ id='scene_0', label='Show depth', default=true }
```

```glsl
// scene.half.glsl
vec4 relink_filter(ivec2 p) {
    float z = texelFetch(sceneDepth, 2*p, 0).r;
    return vec4(vec3(1.0 - pow(z, 64.0)), 1.0);
}
```

```glsl
// scene.mix.glsl
vec4 relink_filter(ivec2 p) {
    return texelFetch(inputImage, p/2, 0) * scene.p.x;
}
```

The filter runs at most once per present on an eligible single-sample scene with a recent main camera,
before the game's post-processing and HUD. It skips multisampled or incompatible attachments.
A transition to a colour-only post target also finishes a qualifying opaque scene without translucent
draws. This handles the Hub when no transparent geometry is visible. Set `MHGU_SCENE_FILTER_TRACE=1`
to log the applied frame number and whether the opaque-only path ran.
Failure to compile or allocate a required stage disables the filter for this run. Check `[shader-mod]` in the log.
Use the `gpuprof` control command for GPU measurements. Restart after changing shader files.

## Loading and recovery

- Shader files are read from successfully initialized Runtime Mods in resolved mod load order at launch. Restart to reload changes. If multiple mods target the same stage, the later mod wins. Within a single mod `replace` takes precedence over `after`.
- The renderer attempts the modified source for every matched stage variant. If compilation or the descriptor binding check fails it logs the rule and uses the stock stage. Translation metadata, layout semantics, and resource ownership stay with the game.
- The cached translated program source stays reusable between mods. The shader compiler caches compiled code using its final source, so the edited and stock shaders use different cache entries. Existing address-based development overrides retain priority for fragment shaders on the draws they match.
- To troubleshoot an effect, compare the same scene with the rule on and off, look for `[shader-mod] … applied`, and verify all draw variants that share the ID. Test resolution, alpha-tested materials, HDR and the particular graphics backends you intend to support.

## 与 run190/194 shader 接口的关系（2026-12-28，run195 整合）

同一构建里还有两套更早的 shader 扩展方式；它们与本文件（PR #45）**共存**，执行顺序已核对：
1. **先应用** run190 的 native `rm_native_render_v1` GLSL transform 回调，以及 run194 的 Lua/WASM `rm.shader_override` / `rm.shader_patch`（按 code 地址的整段替换/子串改写；`rm.shader_*` 可用 `MHGU_SAVE_GLSL=1` 的地址命名 dump）。
2. **再应用**本文件的 `shaders/<shader-id>.<vert|frag|comp>.<after|replace>.glsl`：`relink_stock_main()` 是**已经过第 1 步改写**的 stock 入口；`.after` 在其后调用 `relink_shader()`，`.replace` 以 `relink_shader()` 为入口（可自行调用 `relink_stock_main()`）。
3. 之后仍是 `MHGU_GLSL_OVERRIDE` debug 覆盖（fragment；优先于本文件 fragment stage，并跳过它）、HDR wrap、FSR capture（本文件 vertex 文件替换时跳过 capture；第 1 步对 stock VS 的改写仍会进入 capture）、最终编译。

选择建议：
- 需要**保留原声明/资源/varying 并带 stock 回退校验**的 stage 入口改造（推荐 Lua/WASM 优先用这个）：本文件的 `.after` / `.replace`。
- 按 **code 地址**做运行期快速 patch/override、不关心 shader bytecode hash：`rm.shader_patch` / `rm.shader_override`（run194）。它没有自动回退到 stock 的 binding 校验；写坏 GLSL 会编译失败。
- 需要**任意 GLSL 逻辑/计算**（按代码地址+FNV 哈希回调）：native `rm_native_render_v1`。
- 不要对同一 stage 同时写两套等价改动；若同时存在，按上面的顺序叠加（脚本先、文件后）。

`MHGU_SAVE_GLSL=1` 现在同时输出两类 dump（都在 `<cwd>/build/glsl/`）：
- `<code-addr>_<vs|fs|cs>.glsl`（地址命名；配合 `rm.shader_*` / native 回调的 `code_addr`）；
- `<shader-id>.<stage>.<variant>.glsl`（内容 id 命名；如 `39bb9565677735a6.frag.fs.glsl`；`dump` 的 pass 行里也有 `shader-id vs/fs`）。

验证（run195）：
- `make test-mod-shaders` 已接入 `make ci` / `.github/workflows/ci.yml` / `scripts/ci.sh`（此前只在 `test-runtime-mods` 聚合目标里，CI 不跑）。
- 真实游戏（Linux town）：对 `39bb9565677735a6.frag`（pass 012 最终全屏合成，`7b8df200_fs.glsl`）做 `.after` 红色乘色 → `[shader-mod] after-test 39bb... applied`，整屏红色调（中心平均 RGB 从 `(101,105,79)` 变为 `(100,26,19)`）；
  做 `.replace` 绿色乘色（`relink_stock_main(); c0.rgb *= vec3(0.4,1.0,0.4)`）→ `applied`，整屏绿色调（中心约 `(42,109,31)`）；
  同场叠加 Lua `rm.shader_patch(1, 0x7af34100, ...)` 时三者的 `applied` / `mod script patch` 日志均出现、无 shader 错误。
  证据：`evidence/p2/run195-pr45-merge.txt`、`run195-pr45-after.png`、`run195-pr45-replace.png`、`run195-pr45-merge.log.txt`。
- 注意：pass 012 是最终合成着色器，因此修改它也会影响 HUD/菜单颜色（截图中 HUD 同样变色）；这是所选 shader 的作用域。其他 pass 的 shader 请按 `dump` 的 `shader-id` 选择。

## Opaque scene boundary (Vulkan)

Put "#define RELINK_FILTER_OPAQUE 1" on the first line of scene.half.glsl
to run the whole filter before the first depth-tested RGB blend without
depth writes, after at least 16 opaque draws on the same attachments.
The game then blends water and particles over the lit scene. Without the
marker, the existing late pass is unchanged. The normal end-of-scene
fallback handles views with no translucent draws. Depth-writing materials
are still part of the opaque input. This is a draw-order heuristic.
The F1 scene switch is checked before splitting the pass or invalidating the
colour snapshot. Set `MHGU_SCENE_FILTER_TRACE=1` to log the split independently
of a successful filter draw.
Older hosts compile the shaders and ignore the marker.

To retest the live switch, enter a scene with the opt-in filter and visible
alpha-blended geometry, then toggle the scene switch off and back on in F1.
The off interval should have no opaque split lines. While on, an opaque split
should have a matching early filter draw for the same frame and attachment pair.

## Optional scene environment v1

A filter owner can provide scene.environment.glsl. The host prepends its
helpers to half, mix and the optional scene.probes.glsl. Lua reports this
feature through rm.scene_environment_version(). No existing scene push
constant changes. The host defines RELINK_ENVIRONMENT, provides a linearly
filtered sceneProbes sampler at binding 4, and a std140 block env at binding
5. All fields are vec4, in the following order.

- right, down, forward hold world axes of view space in xyz, and the
  world's camera x, y, z coordinates in their respective w components.
- stage contains kind (0 unknown, 1 quest, 2 town), map or town, area,
  and quest night flag. Values are sampled with the GU camera.
- delta contains camera movement in 128-unit world cells and history validity.
- light contains scene_35 through scene_38. light.w becomes zero when
  the cache is unavailable. material.xyz carries scene_39 through scene_41.
- key contains the world-space key direction before normalization and scene_42.
- lens carries inverse focal lengths and the projected UV jitter offset.

The optional probe stage writes a 512 by 192 RGBA16F image using the
ordinary relink_filter entry point before normals. inputImage and sceneDepth
are opaque scene color and depth. sceneProbes reads the previous atlas
during this stage, and its new output during half and mix. Do not sample
history with invalid delta.w. The stage runs for composite, indirect light
and shadow views with a known location, active environment and nonzero
probe strength when the corresponding effect is in use.

An optional <id>.frag.env.glsl runs after the original fragment code.
Declare the same std140 layout explicitly at set 1 binding 24. Material
delta.xy is framebuffer size and material.w the left split boundary.
Inactive material draws get a zero block. Preserve stock alpha, guard the
effect on light.x and handle the split. Explicit stage edits take priority.

### Asynchronous map probes (Scene FX 10)

Environment interface version 2 keeps the same first nine vec4s. A filter
can opt in with an #ifdef RELINK_BAKED_PROBES guard in scene.environment.glsl.
Binding 6 is then a filtered sampler3D named sceneBaked in the probe, half
and mix stages. Material hooks continue to use the prefix only. The added
fields in env follow lens.

- baked.xyz is the world-space center of cell zero and baked.w is the
  isotropic spacing. The lattice spans 64 x 32 x 64 cells in world XYZ.
- bakeCtrl.x is the effective fade times scene_44. Do not read the texture
  or divide by the spacing when this value is zero. bakeCtrl.y fades in
  the rest of the volume after the first local computation.
- bakeCenter.xyz is the first preview's center in grid coordinates. The
  preview reaches 12 cells horizontally and 6 vertically in either direction.

Use (grid.xzy + 0.5) / 64 for indirect RGB and sky visibility. Add 0.5 to
the third texture coordinate for the blocked direction moment and validity.
Reject samples outside the lattice. Divide interpolated texels by nonzero
validity before remapping the moment's RGB from [0,1] to [-1,1]. This is
low-frequency, single-bounce terrain shading. The live atlas remains separate.

The worker follows the mounted main stage ARC and uses a versioned cache in
cache/light-reconstruction. It never runs Vulkan commands. Only the recording
thread uploads a completed snapshot, reusing a 1 MiB RGBA8 3D image. Changing
the location discards pending results. scene_43 enables baking and scene_44
controls the blend. Both require scene_35. For opted-in filters, scene_45
values 1 and 2 request debug scene.q.x values 8 and 9, with ray query, post
and NR skipped. Check the presence of rm.scene_bake_status before opting in
from Lua. Status codes are 0 idle, 1 working, 2 local ready, 3 baked, 4 hit,
5 memory only, -1 missing and -2 failed. rm.scene_bake_refresh requests a
fresh bake for the active area. Failed requests leave live lighting available.

Optional integration tests use a local, extracted copy of the game. Compile
tests/test_probe_bake.c with runtime/nvn/vulkan/probe_bake.c, include the
Vulkan source directory and link zlib. Run with ROMFS CACHE KIND MAP AREA NIGHT.
Run make test-probe-worker to check preview publication, cancellation,
refresh and shutdown using a controlled CPU job. This test needs no game data
and runs in an isolated build directory.
