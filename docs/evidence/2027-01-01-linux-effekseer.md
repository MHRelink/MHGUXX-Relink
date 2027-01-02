# Linux 可选 Effekseer 1.80.8 Vulkan 后端构建支持（仅离线构建与符号核对）

- 日期：2027-01-01
- 分支：`feat/linux-effekseer`
- 验证边界：**Linux 本地离线编译、链接、GLIBC 守卫与动态符号核对通过（未跑真实游戏 GPU 渲染）**。默认构建仍为 `EFFEKSEER=0`，不影响 Windows 构建或任何公共 ABI。

## 1. 改动范围

1. **`Makefile`**：放宽 `EFFEKSEER=1` 平台检查为 `windows` / `linux`（仍保持默认 `EFFEKSEER=0`，输出隔离在 `obj-efk/` 与 `build-efk/`）。
2. **`runtime/effects/api.h`、`runtime/mod_native_effects.h`**：为 17 个 `fxlab*` 与 `rm_native_effects_v1` 声明添加 `EFK_EXPORT`（非 Windows GCC/Clang 为 `__attribute__((visibility("default")))`，Windows 为空）。
3. **`runtime/effects/effekseer.mk`**：
   - Linux 下 `EFK_CXX` 默认跟随 `$(CXX)`（`clang++`），对 6 个 effects 目标文件加 `-fvisibility=hidden -DVK_USE_PLATFORM_XCB_KHR=`；
   - Linux 下 `effects-objects` 直接依赖 `$(EFK_UNITS)`，`LDFLAGS` 仅追加 `-Wl,--start-group $(EFK_LIBS) -Wl,--end-group`（复用了 Linux 既有的 `-Wl,--exclude-libs,ALL`、`-lvulkan` 与 `libstdc++`，不再使用 Windows 专属 `--exclude-symbols` / DXGI / D3D12 / winpthread）；
   - Windows 构建分支保持 100% 不变。
4. **`docs/EFFEKSEER.md`**：补充「Build on Linux」构建步骤与导出可见性说明。

## 2. 离线验证结果

- 官方 `EffekseerForCpp1.80.8.zip` SHA-256 精确匹配 `4206c2b3704fee9f84331e18c7f80d061f7989910b1fada82c7857b2b5efc035`。
- `prepare_sdk.py` 校验 1,406 文件 / 18,182,326 B 全匹配，5 个补丁单元成功落盘。
- `cmake --build` 编出 5 个 Linux Vulkan 静态库（118/118，0 错误）。
- `make -j$(nproc) EFFEKSEER=1 ... effects-objects`：6 个目标文件零警告编译通过。
- `make -j$(nproc) EFFEKSEER=1 ... build-efk/mhguxx-relink`：完整链接通过，且通过 `GLIBC_CHECK`（`GLIBC <= 2.39`、`GLIBCXX <= 3.4.32`）。
- 动态符号表核对（`nm -D --defined-only build-efk/mhguxx-relink`）：
  - 精确导出 **18** 个特效接口符号（`rm_native_effects_v1` + 17 个 `fxlab*`）；
  - `Effekseer` / `LLGI` / `scene_effects` 内部符号泄漏：**0**；
  - `ldd` 共享库依赖与默认构建完全一致（无新增动态依赖）。
- 默认 `EFFEKSEER=0` 回归：`make test-effects`、`make test-native-abi`、`make test-layering`、`make test-docs-links` 全通过。
