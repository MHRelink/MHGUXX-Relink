# MHGUXX-Relink OHOS 三项 GPU 加速接入 — 交付报告

日期：2026-12-26 ｜ 分支：`port/ohos`（fork `fengs2021/MHGUXX-Relink`，基线 `fbe6965a`，未提交）
装机包：`hap-build/mhguxx-relink-ohos-final.hap`（md5 `f4346f5d499d63a093bbbdd04d0968d3`），已 `hdc install -r` 到 SGT-AL10。

## 一、交付内容

### A. XEngine 空域超分（替代 FSR，OHOS 全路由）
- `runtime/nvn/vulkan/xeg_upscale.c/.h`（新增）：dlopen `libxengine.so`，`HMS_XEG_CreateSpatialUpscale / CmdRenderSpatialUpscale / DestroySpatialUpscale`，接在 `fsr.c hud_start`（送显前的最后一帧图上）。
- **OHOS 路由**（xeg_upscale.c:124-138）：`[Upscaler] Method` 的 fsr3 / sgsr2 / fsr / 未设置全部路由到 XEG；`off` 显式关闭。PC/Android 编译为 stub（`xeg_sr_mode()` 恒 FSR），语义零变化。
- 真机证据（01:43:38 session）：`[xeg-sr] active 2346x1320 -> 2346x1320 sharpness=0.80`、`[fsr] FSR 3.1 is replaced by the XEngine spatial upscale`。附带收益：Maleoon 935 上 FSR3 原本创建上下文失败（`ffx_vk.cpp:967 error 0x8000000d`），XEG 接管后该问题不再出现。

### B. XEngine 自适应 VRS（着色率附件全链路）
- `runtime/platform/ohos_xengine_vrs.c`：kit 门控 + 句柄创建 + dispatch（`HMS_XEG_CmdDispatchAdaptiveVRS`）。
- `device.c`：GPU 支持 `attachmentFragmentShadingRate` 时启用 `VK_KHR_fragment_shading_rate`（只开 attachment 特性，游戏管线零影响），暴露 `g_vk.fsr_rate_att / fsr_rate_texel`（Maleoon 935 实测 texel 32x32）。
- `exec.c`：主 pass（全尺寸、单采样、带深度）声明 rate attachment（`VkFragmentShadingRateAttachmentInfoKHR` + CreateInfo2 分支，缓存键含 rate）；rate image（R8_UINT，VMA，GENERAL 布局进出现场不变量）由 pass begin 前的 kit dispatch 填充。
- 真机证据：`[xeg-vrs] enabled: tile=16 sensitivity=0.50` → `rate attachment: texel 32x32 (min 8x8)` → `rate image 74x42 for pass 2346x1320`。全程无 SIGSEGV。

### C. Graphics Accelerate 超帧（Vulkan 内插 + 双 present）
- `runtime/nvn/vulkan/framegen.c/.h`（新增）：dlopen `libframegeneration.so`，持久 context（INTERPOLATION + BASIC ME + 按 `nvn_depth_mode()` 选 CvvZ）。
- 每帧流程：`vk_framegen_present` 捕获 timeline 值 → 游戏主提交显示真实帧 → `vk_framegen_second_present` 用第二张 swapchain 图：等 acquire+timeline → kit Dispatch（真彩+场景深度+相机矩阵，输出自建 image）→ blit 到窗口图 → present。
- 输入：`fsr.c` 新导出 `vk_fsr_framegen_depth / vk_fsr_framegen_camera`（场景深度图 + view*proj 及逆，列主序）；交给 kit 的 view 全部为本文件自有创建（不共享缓存）。
- **闪烁修复（vi.c pacing）**：`vk_framegen_pacing()==1` 时引擎限帧写入 ½ 目标（30 渲染）而 DisplaySoloist hint 保持全速（60 显示）——30 渲染 + 30 生成 = 60，两 present 恰好一个 vsync 一个。这是第一版（未减速直接双 present 打满 mailbox）闪烁的根因修复。
- 真机证据（修复前的包）：`context created and activated`、`depth input bound (… 2346x1320 fmt 129)`、`first dispatch accepted`——kit 全链路在真机上跑通、无崩溃。**pacing 修复后的观感未验证**（手机锁屏，见「未验证」）。
- 降级：dlopen 失败 / Activate 拒绝 / dispatch 连续 5 次失败 / acquire-present 失败 → `fgp_disable`（回收半建资源），永远先显示真实帧。`MHGU_FRAMEGEN=0` / `MHGU_FRAMEGEN_PRESENT=0` 可分别关闭 dispatch 与生成帧显示。

### 启动器
- `Index.ets`：不再自动 `beginPlay()`——恢复偏好后停在启动器（状态行提示），`needPick=false`，「进入游戏」按钮金色可点。可重新选文件夹再进。

### 依赖重建（本机 `/root/build` 曾整体丢失，已重建并沉淀脚本）
- `scripts/rebuild-ohos-deps.sh`：SDL3(OHOS 驱动 overlay 源) / shaderc / zstd / zlib 全部从工作区既有源码重编，SDL3 需 `OHOS=ON` + `SDL_UNIX_CONSOLE_BUILD=ON`，链接 shim（`__errno`、`pthread_setcanceltype`）注入其静态库。FFmpeg 复用 obj-android 的 aarch64 产物（nm 验证无 Android 专属符号）。

## 二、验证矩阵
| 项 | 结果 |
|---|---|
| OHOS arm64 / Linux / Linux NULL_GPU / Android NDK r27 | 四端编译退出码全 0 |
| 真机三加速默认开启运行（01:43 session，683+ 行日志） | 无 SIGSEGV、无非零 exit、游戏进到开场剧情画面 |
| 独立审计（audit-accel 子代理，6 项） | 4 PASS + 2 RISK→已修复（见下）；无阻塞 FAIL |
| 双 present pacing 观感 | **未验证**（手机锁屏） |

审计修复已全部落实：
1. second submit `pWaitDstStageMask` → `ALL_COMMANDS`（覆盖 kit 的 compute ME pass）。
2. kit 输入 view 改为自有创建，不触碰共享 view 缓存。
3. 注释统一为默认开；`fgp_disable` 回收半建资源。

## 三、已知限制 / 未验证
1. **双 present 观感（30+30 mailbox）**：代码与节奏对齐逻辑就绪，但需解锁手机进游戏确认无闪烁、帧感提升。回退开关：`MHGU_FRAMEGEN=0`（连 dispatch 一起关）。
2. 菜单/事件镜头无主相机捕获 → dispatch 跳帧 → 该帧全速单 present（30↔60 在场景边界有轻微节奏变化，无队列错乱）。
3. 插值帧含 HUD（输入是含 HUD 的最终图），HUD 元素在生成帧上是重投影残影。
4. VRS 的 rate attachment 只挂在全尺寸单采样主 pass；MSAA pass 不受益（当前配置 MSAA 1x，无影响）。
5. 进程级一次性资源（vrs_rate image、framegen 上下文）退出时随进程回收，未做显式 teardown（device 退出路径是 `_exit`）。
6. 日志显示游戏内改过 `[Upscaler] FSR=Off` 的那次会话三加速不参与——FSR=Off 时 XEG/超帧整体让路（预期行为，想要超分请保持 FSR On）。

## 四、开关一览（2026-12-26 晚更新：用户侧改为预设）

普通用户只看一个选项：设置 → 图形 → **图形加速（AccelPreset）**，`Off / Balanced（默认）/ Quality`。
映射与实现细节见 `XENGINE-PRESET-ASSESSMENT.md`。进阶 env 保留（覆盖 ini）：

| 环境变量 | 默认 | 作用 |
|---|---|---|
| `[Graphics] AccelPreset`（ini） | Balanced | Off=全关；Balanced=XEG 空域超分+VRS；Quality=XEG AI 超分（≤1.5x）+VRS |
| `MHGU_ACCEL_PRESET` | 无 | 覆盖 ini 的预设 |
| `MHGU_UPSCALER` | OHOS 上全部路由 XEG | `off` 显式关闭超分 |
| `MHGU_XEG_VRS` | 开（`0` 关） | 自适应 VRS |
| `MHGU_XEG_VRS_TILE` / `_SENSITIVITY` | 16 / 0.50 | VRS 粒度与误差灵敏度 |
| `MHGU_FRAMEGEN` | 开（`0` 关） | 超帧 dispatch |
| `MHGU_FRAMEGEN_PRESENT` | 开（`0` 关） | 生成帧显示（双 present） |


## 五、追加修复（2026-12-26 早上）：启动器 401 + 存档挂错路径
现象：开机进游戏弹「设置启动参数失败: {"code":401}」，存档挂到相对路径 `save/save_0`，输入法面板异常。
根因：ini 的 Performance FPS 被改成 240 后，启动器 `reportFrameRate()` 把 240 上报给 `displaySync.setExpectedFrameRateRange`（屏幕最高 120）→ BusinessError 401 → `beginPlay` 后半段中断，`MHGU_SAVE_DIR / MHGU_GAME_DIR` 未设置。
修复（final2 包，md5 `fc8b57a8d7d1737c16e8ad9719b8996b`）：
- `Index.ets reportFrameRate()`：fps 夹到 120、displaySync 调用整体 try 住；
- `beginPlay()`：`MHGU_SAVE_DIR` 提前落地、`reportFrameRate()` 单独 try——启动器任何上报失败都不许丢会话参数；
- `vi.c`：DisplaySoloist hint 同样夹到 120。
复验：240 fps ini 下启动无 401，存档挂回 `Saves/save_0` 绝对路径，三加速照常（日志 06:50 session）。

## 六、最终收敛（final5，md5 f3c5a2a703e978460bc04c6b6bcf1d72）
- 对照官方 codelab（XEngineKit-Adaptive-VRS-Vulkan）修正 VRS：rate image 补 `VK_IMAGE_USAGE_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR`、LINEAR tiling、texel=16（=adaptiveTileSize）、pass 声明用 `FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL` 布局并做 GENERAL↔FSR 两次屏障、设备开 `pipelineFragmentShadingRate`。真机日志：rate image 147x83 (texel 16x16) for pass 2346x1320。
- 超帧两处真机 bug：①second present 先 acquire 再 dispatch，无相机帧吞掉 swapchain 图 → 1FPS + 3 秒一次 surface 重建（已改先 dispatch 后 acquire）；②dispatch 真跑起来后双 present 与游戏 240fps 限帧+mailbox 冲突 → 闪烁。尝试 vi.c 减半渲染帧率+cap 60Hz 后仍不稳。
- **最终决定**：超帧默认关（`MHGU_FRAMEGEN=1`+`MHGU_FRAMEGEN_PRESENT=1` 显式开启实验），XEG 超分与 VRS 默认开。final5 真机：三加速日志正常、无闪烁、~57 FPS（240fps ini 下加载画面 41FPS / 8.6W）。
- 已知未解：超帧的双 present 节奏与游戏引擎自身限帧器/swapchain mailbox 无法稳定对齐（闪烁）；需要接管 present 与限帧器才可能彻底解决，本阶段不冒险。

## 七、final6（2026-12-26 晚）：手柄修复 + 加速预设（md5 fb936c57be7a3f4478a48c4fbf88b2f2）
- 硬件手柄无效根因：OHOS 的 libSDL3.a 构建时 `-DSDL_HIDAPI=OFF` 连带把 `SDL_VIRTUAL_JOYSTICK` 关掉
  （CMakeLists dep_option 挂在 HIDAPI 上），GameControllerKit 的事件全部 `attach id=0 SDL not built with
  virtual-joystick support`，虚拟手柄从未建立。修复：dep 改挂 `SDL_JOYSTICK` 重建 SDL（"Joystick drivers: linux virtual"）。
- 新链路 shim `runtime/platform/ohos_compat.c`：OHOS musl 无 `pthread_setcanceltype`、无 bionic `__errno`
  （SDL_systhread.o / ffmpeg file.o 引用），no-op/转 `__errno_location`。已验证 libmhgucore.so 无这两个 UND。
- 触屏按键自动隐藏：`ohos_gamepad.c` 的 `core_pad_active()`（事件后 8s 窗口）→ `overlay.cpp` 的
  `touch_hud_draw()` 门控；手柄一动触屏按键消失，8 秒无事件后恢复。

## 八、final8（2026-12-26 晚）：SDL 按老项目验证过的配置重建（md5 6cdd03d68428be5d1f80100d41f771c4）
- 复盘：12-26 01:08 的 `scripts/rebuild-ohos-deps.sh` 用 `-DSDL_HIDAPI=OFF` 重编 SDL，把
  `SDL_VIRTUAL_JOYSTICK`（dep 挂在 HIDAPI 上）连带关闭——final5 起「手柄无效」的真正根因。
  MHGU-XX-OHOS 老项目验证过的构建（`ohos/native-bridge/sdl_clean.sh`，无 HIDAPI 开关 →
  `Joystick drivers: hidapi virtual`）才是对的。
- final8 = 按 sdl_clean.sh + 追加 `-DSDL_WAYLAND/X11/PULSEAUDIO/JACK/PIPEWIRE/DBUS/IBUS/ALSA/OSS/CAMERA/LIBUSB/UDEV=OFF`
  （现 host 缺 wayland/pulse 头，老脚本当年能过是环境不同）重建 SDL 后出包。
- 游戏手柄代码本身与提交版一致（diff 过，无 diff）。仍保留 final7 的扳机探针（[gamepad-probe]），
  真机确认扳机后移除。

## 九、final11（2026-12-26 晚）：RT/LT 扳机「第一次能用之后就不行」根因修复（md5 b081273c99bb620241de34b3c8861eb7）
- 三层探针（Kit→SDL 虚拟轴→host 轮询）定位：Kit 上报完全正常，host 轮询读到 RT 卡在 16383——**SDL 把
  虚拟手柄的扳机轴按全量程（-32768..32767）映射到 0..32767**，旧代码松开写 0，读回来 = (0+32768)/2 ≈ 16383，
  高于 8000 的按下阈值 → 游戏认为 ZL/ZR 永远按着。第一次按下有「沿」所以有效，之后再按没有新沿 → 全部被吞。
  本地 Linux SDL 3.4.18 虚拟手柄可精确复现（写 0 读 16383，写 16383 读 24575）。
- 修复（runtime/platform/ohos_pad.c core_gamepad）：扳机轴改全量程语义，松开 -32768、按下 +32767
  （v*2-32768）。本地验证：press→32767 / release→0 / repress→32767 / rerelease→0，全部正确。
- 探针（[gamepad-probe] / [input-probe]）已全部移除。

## 十、final12（2026-12-26 晚）：手柄隐藏触屏但保留 Home + SDL 产物归档（md5 55932a234fe3fb38f874f6eef97ac27d）
- 手柄使用中（8s 窗口）：触屏控件全部隐藏，**只留 Home/menu（房子）键**可点可画（设置面板入口）。
  `touch.c` 新增 `touch_set_pad_active()`（host_input 在 OHOS 上每帧推送），命中测试只认 Home；
  `touch_hud.cpp` 画层同样只画 Home，锁怪准星挂件也一并隐藏。
- SDL 修复归档：`ohos/sdl3-ohos-prebuilt/`（验证过的 libSDL3.a md5 2d18b98e32bdfb08246d32d4bb5e8032
  + README 两个坑：VIRTUAL_JOYSTICK 依赖、扳机全量程 + 免重编恢复命令）；
  `scripts/rebuild-ohos-deps.sh` 已加 `-DSDL_VIRTUAL_JOYSTICK=ON` 双保险。
- linux/android 完整性：普通 linux、NULL_GPU、android 三端 make EXIT=0（此前 linux 报错是 obj 目录
  混入 NULL_GPU 产物所致，清产物重编即好；另修了 host_input.c joincode 测试命令在无双屏平台的潜在编译错误）。

## 十一、final13（2026-12-26 晚）：图形加速预设收尾（md5 eb0f507c20856fbc9ad11f3af2d4364a）
- OHOS 设置面板：FSR 开关与 6 个细项（Method/FSRQuality/Sharpness/ObjectMotion/Reactive/AnimSurf）全部隐藏，
  普通用户只看「图形加速」一个下拉（Off/Balanced/Quality）；进阶参数保留 ini 与 env 通道。
- 预设行为（config.c config_load，OHOS）：Off → fsr=0 + VRS 关 + 仅缩放；Balanced → XEG 空域超分 + VRS；
  Quality → XEG AI 超分（自动配 FSRQuality=Quality 即 1.5x，NeuralUpscale 倍率上限）+ VRS，AI 不可用回落 GPU 空域。
- 预设帮助文案 7 语言表 + Power draw 及其帮助补翻（此前遗留），`tests/test_settings_locale.py` **全绿（OK）**。
- 真机验证路径：设置 → 图形 → 图形加速切「质量」→ 重启游戏 → log.txt 应出现
  `[xeg-ai] active WxH -> WxH format=37 sharpness=...`（AI 生效）或 `[xeg-ai] absent (...)`（回落 GPU 空域并注明原因）。

## 十二、final16/17（2026-12-26 晚）：云存档两连修
- **点击 MHGU CLOUD 无反应（final16，md5 0fd66af42e84abf67772ee4d056d76ff）**：napi_init.cpp SetWakeup
  的 hook 注册不依赖 threadsafe function 创建成功——创建失败时 forwarder 空转 + shell 误以为推送成功而
  撤掉 200ms 兜底轮询 → 请求永远躺在队列里、全链路无报错。修复：创建失败就不挂 hook 并返回 false，
  shell 保留兜底轮询；drainCloud 补 hilog（取单 path、pushUrl 成功/失败含错误码）。
- **下载并覆盖闪退（final17，md5 90c7234869d0c8bc8c0bc09a89318418）**：CloudCore.ets/SecureStore.ets 共
  4 处 `util.TextEncoder.encodeInto(x)`（单参调用返回 {read,written} 对象）直接塞给
  `Base64.encodeToStringSync(Uint8Array)` / fs 写盘 → libark_jsruntime SIGSEGV（runtime 崩溃钩子：
  `SIGSEGV ... libark_jsruntime.so+0xafa150`）。全部改为 `encode(x)`（返回 Uint8Array）。
- AI 超分真机验证 ✅：`[xeg-ai] active 1564x880 -> 2346x1320 format=37`（Quality 预设 1.5x，NeuralUpscale 正常跑）。

## 十三、final20（2026-12-26 晚）：云存档全链路真机验证通过，探针移除（md5 2a04da6f6f6730b0c01d1aef532a42ba）
- 真机确认：MHGU CLOUD 打开 ✅ → 云列表 66 条 ✅ → 下载并覆盖（deflate zip 932507 B →
  系统 zlib 解压出 system 5,159,100 B）→ 已暂存 ✅ → 重启后 applyPending 先备份再替换三角色槽 ✅。
- 移除全部探针：[cloud-probe]（settings_panel.cpp）、CLOUDBP 面包屑（Cloud.ets / CloudArchive.ets）。
- 保留 drainCloud 的 hilog（path / pushUrl 成败）作为以后排障的常驻诊断点。
- 本阶段全部收口：加速预设（含 AI 超分真机验证）、手柄（含扳机）、触屏隐藏保留 Home、云存档、SDL 归档与重建脚本（216bd85d / e943492d / 本提交）。
