# OHOS libSDL3.a — 验证过的构建（2026-12-26，md5 2d18b98e32bdfb08246d32d4bb5e8032）

**这份 libSDL3.a 是手柄能用的版本，重编 SDL 时必须保持这些配置，否则手柄会坏两次（都真踩过）：**

## 坑 1：`SDL_VIRTUAL_JOYSTICK` 必须开
- SDL 的 CMakeLists 里 `dep_option(SDL_VIRTUAL_JOYSTICK ... ON SDL_HIDAPI OFF)` 挂在 HIDAPI 上；
  传 `-DSDL_HIDAPI=OFF` 会**连带关闭虚拟手柄驱动** → GameControllerKit 事件全部
  `attach id=0 SDL not built with virtual-joystick support`，手柄整体无效。
- 本仓库的 SDL 源（工作区 `MHGU-XX-OHOS/ohos/sdl3-ohos-overlay/SDL3-3.4.18/CMakeLists.txt`，重建脚本
  会拷到 `/root/build/relink/deps/src/SDL3-3.4.18`）已把该 dep 改挂 `SDL_JOYSTICK`，即使 HIDAPI=OFF
  虚拟驱动也保留。
- 构建成功的判据（cfg.log）：`Joystick drivers: hidapi virtual`（或至少含 `virtual`）。

## 坑 2：扳机轴必须写全量程（-32768..32767）
- SDL 把游戏手柄的扳机轴按全量程映射到 0..32767：松开写 0 会被读成 ~16383，高于 8000 按下阈值，
  游戏认为 ZL/ZR 永远按着 →「第一次按下有效，之后全被吞」。
- 修复在 `runtime/platform/ohos_pad.c core_gamepad()`（扳机轴 v*2-32768），已本地复现+验证。

## 重建命令（= MHGU-XX-OHOS 验证过的 sdl_clean.sh + 关掉本机没有的后端）
```bash
SDK=/root/ohos-hms/sdk-hms-4052b12129c566db2033/26.0.0/native
S=/root/build/relink/deps/src/SDL3-3.4.18   # 由工作区 scripts/rebuild-ohos-deps.sh 从 overlay 组装
B=/root/build/mhgu-ohos/sdl3-ohos
export PATH=$SDK/llvm/bin:$PATH
cmake -S $S -B $B -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=$SDK/build/cmake/ohos.toolchain.cmake -DOHOS_ARCH=arm64-v8a \
  -DSDL_UNIX_CONSOLE_BUILD=ON -DSDL_OHOSVIDEO=ON -DSDL_DUMMYVIDEO=OFF -DSDL_VULKAN=ON \
  -DSDL_VIDEO=ON -DSDL_AUDIO=ON -DSDL_OHOSAUDIO=ON -DSDL_DUMMYAUDIO=OFF \
  -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
  -DSDL_WAYLAND=OFF -DSDL_X11=OFF -DSDL_PULSEAUDIO=OFF -DSDL_JACK=OFF -DSDL_PIPEWIRE=OFF \
  -DSDL_DBUS=OFF -DSDL_IBUS=OFF -DSDL_ALSA=OFF -DSDL_OSS=OFF -DSDL_CAMERA=OFF \
  -DSDL_LIBUSB=OFF -DSDL_UDEV=OFF \
  -DCMAKE_CXX_FLAGS='-Wno-error' -DCMAKE_C_FLAGS='-Wno-error' -DCMAKE_BUILD_TYPE=Release
cmake --build $B --parallel 12
find $B -name libSDL3.a   # → 拷到本目录与 /root/build/mhgu-ohos/sdl3-ohos/
```
（`SDL_WAYLAND/PULSEAUDIO...=OFF` 是必须的：当前构建机没有 wayland/pulse 头文件。）

## 免重编
本目录的 `libSDL3.a` 就是验证过的产物：手柄（含扳机）真机正常。ohos/ohos.mk 的
`SDL3_DIR=/root/build/mhgu-ohos/sdl3-ohos` 指向运行副本——把本文件复制过去即可恢复，不必重编：
```bash
cp ohos/sdl3-ohos-prebuilt/libSDL3.a /root/build/mhgu-ohos/sdl3-ohos/libSDL3.a
```
`build-cfg.log` 是当时的 cmake 配置证据（`Joystick drivers: hidapi virtual`）。

## 一键重建（推荐）
overlay 源已收编进本仓库 `ohos/sdl3-ohos-overlay/`，重建直接跑（自动校验虚拟手柄驱动、自动同步本目录备份）：
```bash
bash ohos/scripts/rebuild-sdl.sh
```
