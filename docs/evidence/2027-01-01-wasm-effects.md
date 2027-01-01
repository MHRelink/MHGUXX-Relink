# WASM 特效播放 V1 验证记录

2027-01-01，基于 `1604e8b9`，Windows x64 / MSYS2 UCRT64，WAMR 解释器。验证范围为无游戏宿主和离屏 Vulkan，未启动游戏。接口用法见 [WASM-EFFECTS.md](../WASM-EFFECTS.md)。

## 仓库内可复测项目

- `make test-runtime-mod RM_WASM=1` 编译 [WASM 测试模组](../../tests/wasm_effects_mod.c) 和 [宿主测试](../../tests/test_wasm_effects.cpp)。真实 WAMR 和真实播放队列，模拟渲染端完成加载、预热、追加提交及回收。两个实例共用本地端口 0 与槽 0，校验回执、拒绝提前播放、重复序号、内存增长、零步长、非法相机、错误签名、无效偏移、目录越界、错误命令、实例已满、全朝向、暂停、恢复、收尾、停止、相机接替和陷阱撤回。
- `RM_WASM=1` 搭配 Lua 5.4 和 LuaJIT 各通过 3,371 项宿主检查，另有上面的播放队列断言。`make test-runtime-mod RM_WASM=0` 搭配 Lua 5.4 通过 2,940 项检查。该 Windows 环境的本地代码页不能运行已有中文目录用例，测试程序额外链接了仅指定 UTF-8 活动代码页的本地清单。未修改正式程序清单或跳过中文用例。
- `make test-effects` 覆盖既有 F8/F21/F22 播放队列、Native 客户端、所有者撤回和 SDK 验证。用上游固定的 EffekseerForCpp 1.80.8 ZIP 校验源码树并在本机构建 Vulkan 静态库，运行 `make EFFEKSEER=1 effects-objects test-effects`。31 项 SDK 检查中 30 项通过，Windows 不允许创建符号链接，跳过 1 项符号链接测试。
- `make test-native-abi test-rmod-sdk` 验证 Native 表布局和 SDK 工具。接入文档中的 C 片段用 `clang --target=wasm32 -std=c11 -O2 -ffreestanding -Wall -Wextra -Werror` 编译。

## 额外本地检查

分别链接了 `EFFEKSEER=0` 和 `EFFEKSEER=1` 的 Windows 宿主 EXE，使用系统 SDL3、本地 FFmpeg 9.0.2 和同一份内置 GU 表，未构建游戏 DLL 或云组件。`tools/check_host_symbols.py` 在两个构建上均通过 23/23 个 COFF 符号和 73/73 个导出检查。18 个特效导出仅在启用版存在。另查 PE 导出表，未暴露新增的内部服务或清理函数。

在相同的两个 WASM 文件上，分别链接未加接口的上游宿主和本分支不带渲染器的宿主。各分发 120 次 `host.frame`，两个模块均正常加载，回执和客户端计数保持 0，没有缺失导入。

另用本地无窗口测试程序将 `runtime_mods_frame`、WAMR 与正式 `runtime/effects/effekseer.cpp` 链接，在 NVIDIA RTX 3050 Ti Laptop GPU 上创建 640×360 单采样 RGBA8 / D32 目标。每帧清为黑色，执行 `scene_effects_record`，提交后等待队列并读回 RGB。仅以非零像素检测可见输出。测试资源为已验证的本地无折射闪光和两张 PNG。Native 客户端直接使用 F21，未加载实际武器模组。下表是本次实测记录，仓库测试不要求安装这些本地资源或 Vulkan 设备。

| 用例 | 帧数 | 同时存在的客户端峰值 | 第 10 帧收到的 WASM 播放回执 | 有非零 RGB 的帧数 | 结束后库状态 / 所有者数 / 所有者状态数 |
| --- | ---: | ---: | ---: | ---: | --- |
| 单 WASM | 60 | 1 | 1 | 19 | 0 / 0 / 0 |
| 两个 WASM | 60 | 2 | 2 | 19 | 0 / 0 / 0 |
| Native 建库，两个 WASM 追加 | 60 | 3 | 2 | 21 | 0 / 0 / 0 |
| WASM 建库，另一 WASM 与 Native 加入 | 60 | 3 | 2 | 21 | 0 / 0 / 0 |
| 两个 WASM 在播放期间退出 | 15 | 2 | 2 | 5 | 0 / 0 / 0 |

所有用例在第 11 帧首次出现非零像素。Native 建库时，两个 WASM 组在第 4、5 帧分别提交成功。先检查 F22 忙状态后，第二组不再经历一次多余的资源复制和 8 帧退避。回执仅确认命令已接受，不保证当帧有可见粒子。

未验证实际游戏的相机和动作钩子时序、AOT、手机 GPU、4× MSAA、折射或联机表现。离屏程序按帧等待队列，结果不用于估计帧率。本次不提供游戏资源、测试二进制或特效素材。
