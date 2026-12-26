#!/bin/bash
# 重建 OHOS 版 libSDL3.a（自包含：源 overlay 就在本仓库 ohos/sdl3-ohos-overlay/）。
#
# 两个血泪坑（详见 ohos/sdl3-ohos-prebuilt/README.md）：
#   1. SDL_VIRTUAL_JOYSTICK 必须开——GameControllerKit 的手柄事件全靠它；关了手柄整体无效
#      （overlay 的 CMakeLists 已把 dep 从 SDL_HIDAPI 改挂 SDL_JOYSTICK，重建后 cfg.log 必须含
#      "Joystick drivers: ... virtual"，本脚本会自动校验，不含即失败）
#   2. 扳机轴全量程——修复在 runtime/platform/ohos_pad.c，不在 SDL；但 SDL 3.4.18 的虚拟手柄
#      映射是全量程这一点是扳机 bug 的根源，勿"顺手升级"SDL 版本除非重新验证扳机
#
# 用法: bash ohos/scripts/rebuild-sdl.sh
# 产物: /root/build/mhgu-ohos/sdl3-ohos/libSDL3.a（ohos.mk 链接的路径）
#       + 同步一份到 ohos/sdl3-ohos-prebuilt/libSDL3.a（仓库内的验证过备份）
set -eo pipefail
REPO=$(cd "$(dirname "$0")/../.." && pwd)
SDK=/root/ohos-hms/sdk-hms-4052b12129c566db2033/26.0.0/native
S=/root/build/relink/deps/src/SDL3-3.4.18
B=/root/build/mhgu-ohos/sdl3-ohos
PRISTINE=$REPO/obj/sdl3-3.4.18/src   # make PLATFORM=linux 后就有的 pristine 源树（src 层才是源码根）

export PATH=$SDK/llvm/bin:$PATH

# 1) 组装源树：本仓库 overlay 为底（带 OHOS 驱动 + VIRTUAL dep 修正），pristine 补缺（不覆盖 overlay）
rm -rf "$S"
cp -a "$REPO/ohos/sdl3-ohos-overlay/SDL3-3.4.18" "$S"
cp -rn "$PRISTINE/src/"*     "$S/src/"     2>/dev/null || true
cp -rn "$PRISTINE/include/"* "$S/include/" 2>/dev/null || true
cp -rn "$PRISTINE/cmake"     "$S/"         2>/dev/null || true
cp -n  "$PRISTINE/CMakeLists.txt" "$S/CMakeLists.txt.pristine" 2>/dev/null || true
test -f "$S/cmake/macros.cmake" || { echo "FATAL: pristine cmake/ 没补齐（先跑一次 make PLATFORM=linux）"; exit 1; }

# 2) 构建（flags = MHGU-XX-OHOS 验证过的 sdl_clean.sh + 关掉本机没有的后端）
mkdir -p "$B" && cd "$B"
cmake -S "$S" -B . -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=$SDK/build/cmake/ohos.toolchain.cmake -DOHOS_ARCH=arm64-v8a \
  -DSDL_UNIX_CONSOLE_BUILD=ON -DSDL_OHOSVIDEO=ON -DSDL_DUMMYVIDEO=OFF -DSDL_VULKAN=ON \
  -DSDL_VIDEO=ON -DSDL_AUDIO=ON -DSDL_OHOSAUDIO=ON -DSDL_DUMMYAUDIO=OFF \
  -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
  -DSDL_WAYLAND=OFF -DSDL_X11=OFF -DSDL_PULSEAUDIO=OFF -DSDL_JACK=OFF -DSDL_PIPEWIRE=OFF \
  -DSDL_DBUS=OFF -DSDL_IBUS=OFF -DSDL_ALSA=OFF -DSDL_OSS=OFF -DSDL_CAMERA=OFF \
  -DSDL_LIBUSB=OFF -DSDL_UDEV=OFF \
  -DCMAKE_CXX_FLAGS='-Wno-error' -DCMAKE_C_FLAGS='-Wno-error' -DCMAKE_BUILD_TYPE=Release \
  > cfg.log 2>&1
cmake --build . --parallel 12 > build.log 2>&1

# 3) 校验：虚拟手柄驱动必须在（否则手柄整体无效，final5 的教训）
grep -i 'Joystick drivers' cfg.log | tee /dev/stderr | grep -q 'virtual' || {
  echo "FATAL: 虚拟手柄驱动没开（见 cfg.log）——手柄会整体无效，禁止用这份库"; exit 1;
}
find . -name libSDL3.a -exec cp {} /root/build/mhgu-ohos/sdl3-ohos-libSDL3.a \;
mkdir -p /root/build/mhgu-ohos/sdl3-ohos
cp /root/build/mhgu-ohos/sdl3-ohos-libSDL3.a /root/build/mhgu-ohos/sdl3-ohos/libSDL3.a

# 4) 同步进仓库备份（含 cfg.log 证据）
cp /root/build/mhgu-ohos/sdl3-ohos/libSDL3.a "$REPO/ohos/sdl3-ohos-prebuilt/libSDL3.a"
cp cfg.log "$REPO/ohos/sdl3-ohos-prebuilt/build-cfg.log"
echo "[ok] libSDL3.a md5: $(md5sum /root/build/mhgu-ohos/sdl3-ohos/libSDL3.a | cut -d' ' -f1)"
