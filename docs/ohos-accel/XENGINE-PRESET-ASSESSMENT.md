# XEngine 能力评估与图形加速预设（OHOS）

日期：2026-12-26。基线 final5（三加速：XEG 空域超分 / XEG 自适应 VRS / 超帧默认关）。
本文回答两个问题：①XEngine 还有哪些能力、为什么做/不做；②普通用户侧现在怎么用（预设）。

## 一、预设设计（用户侧唯一入口）

设置 → 图形 → 「图形加速 / Acceleration preset」，一个下拉，三个选项：

| 预设 | 行为 |
|---|---|
| Off | 关闭全部加速：普通缩放渲染，无 XEG 超分、无 VRS |
| Balanced（默认） | XEG 空域 GPU 超分（替换 FSR 3.1 的 H' 填充）+ 自适应 VRS |
| Quality | XEG 空域 **AI** 超分（NeuralUpscale，建议 ≤1.5x，自动配 FSRQuality=Quality）+ 自适应 VRS；AI 不可用或被拒时自动回落 GPU 空域超分 |

实现映射（不新增专业开关）：

- `[Graphics] AccelPreset = Off | Balanced | Quality`（ini 键 `AccelPreset`，默认 Balanced）。
- config.c `config_load()`（约 1800-1811 行）：OHOS 上由预设推导 `g_config.fsr`
  （Off→0，其余→1，保持 xeg 骑的 FSR stand-in/redirect/present 链存在）；
  Quality 预设且用户未用 `MHGU_FSR_QUALITY` 覆盖时强制 `FSRQuality=Quality`（1.5x，NeuralUpscale 倍率上限）。
- `xeg_upscale.c xeg_sr_mode()`：预设 Off（或 `MHGU_UPSCALER=off`）→ `XEG_SR_OFF`；
  其余 → XEG（kit 缺失/GPU 不支持自动回落 FSR，与 final5 行为一致）。
- `xeg_upscale.c xeg_sr_run()`：先试 `xeg_ai_sr_run()`（Quality 预设），成功返回；否则落 GPU 空域超分。
- `ohos_xengine_vrs.c available()`：预设 Off → VRS 关（日志 `[xeg-vrs] absent (acceleration preset Off)`）。
- 进阶 env 全部保留（覆盖 ini）：`MHGU_UPSCALER`、`MHGU_XEG_VRS`、`MHGU_XEG_VRS_TILE`、
  `MHGU_XEG_VRS_SENSITIVITY`、`MHGU_FRAMEGEN`、`MHGU_FRAMEGEN_PRESENT`、`MHGU_ACCEL_PRESET`。

## 二、XEngine 能力逐项评估（做/不做的依据）

| 能力 | 设备支持（Maleoon 935, API 26） | 决策 | 理由 |
|---|---|---|---|
| 空域 GPU 超分 `XEG_spatial_upscale` | ✓（真机 8 扩展全在） | **已实现**（final5），Balanced 预设 | 输入图→输出图，正好替换 fsr.c 的 H' 填充；真机已验 |
| 自适应 VRS `XEG_adaptive_vrs` | ✓ | **已实现**（final5），Balanced/Quality 预设 | 按 codelab 修正后真机正常 |
| 空域 AI 超分 `XEG_neural_upscale` | ✓ | **本次实现**，Quality 预设 | API 与 spatial 同构（Create/CmdRender/Destroy + Enumerate），dlopen 即接；倍率 ≤1.5 用 FSRQuality=Quality 满足。真机效果未验证——已装机待跑 |
| 时域 AI 超分 `XEG_temporal_upscale` | ✓ | 不做 | 需 depth + motionVector + 抖动相机全链路，且输入上限 2048×1024，现渲染 2346×1320 超限 |
| RT 反射 / RT 阴影 AO / RTGI | ✓ | 不做 | 需 acceleration structure + ray query + 完整光追管线，游戏本体无此渲染路径，改造量不可控 |
| HPS radix sort / Maleoon API | ✓ | 不做 | 项目无 GPU 排序需求 |
| Subpass Shading `VK_HUAWEI_subpass_shading` | 文档提及 | 不做 | 游戏是单 pass 后处理结构，无 fragment-shading 复用点 |
| 控显分离（折叠屏） | API 26 折叠屏特性 | 不做 | SGT-AL10 非折叠屏，无对应扩展 |
| ABR / OpenGTX | GLES only | 不做 | 本项目 Vulkan-only |
| 超帧 Graphics Accelerate | ✓ | 已接，默认关 | 双 present 与游戏 240fps 限帧 + mailbox 冲突闪烁（final5 已记录），`MHGU_FRAMEGEN=1` 实验开启 |

## 三、文件与行号（本次改动）

- `runtime/config.h`：`accel_preset` 字段（~110 行）、`ACCEL_OFF/BALANCED/QUALITY` 枚举（~237 行）。
- `runtime/config.c`：默认值 `.accel_preset = ACCEL_BALANCED`（~80 行）；DEFAULT_INI `[Graphics] AccelPreset`
  注释+默认（~294 行）；`g_settings` 行（~1091 行，restart=true）；`ERR_ACCEL`（~1045 行）；
  OHOS 预设推导（config_load 内 ~1797-1811 行）。
- `runtime/nvn/vulkan/xeg_ai_upscale.c/.h`：新增，NeuralUpscale dlopen 镜像
  （sType=8/9、CreateNeuralUpscale/CmdRenderNeuralUpscale/DestroyNeuralUpscale、CmdRender 返回 VkResult 要判）。
- `runtime/nvn/vulkan/xeg_upscale.c`：include 预设路由（~135 行）、`xeg_sr_run` 先试 AI（~205 行）。
- `runtime/platform/ohos_xengine_vrs.c`：`available()` 读预设关 VRS（~120 行）。
- `runtime/settings_panel.cpp`：图形页预设下拉（~3095 行）、`SAME(accel_preset)`（~445 行）、reset case 1（~2362 行）。
- 7 张 locale 表：`Graphics acceleration / Acceleration preset / Invalid graphics acceleration preset.` 全语种补齐。

## 四、验证记录

- 四端编译绿：ohos arm64 / linux / linux NULL_GPU=1 / android（`make -j8 …`，EXIT=0）。
- `make test-settings` PASS（含 ini round trip、env override）。
- `python3 tests/test_settings_locale.py`：字体/表完整通过；仅剩 **改动前就存在**的
  `Power draw`（含其 help 长句，settings_panel.cpp:3013，[Performance] ShowPower，上一轮遗留未翻译）
  未翻译告警——与本轮无关，未顺手改（超出本轮范围）。
- NeuralUpscale 真机画质/性能：**未验证**（待装机跑 Quality 预设看 `[xeg-ai] active` 日志）。
