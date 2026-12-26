# OHOS (HarmonyOS NEXT, x86_64, musl) build for the PC/2in1 form factor (the HarmonyOS IDE's 2in1 emulator, and
# Intel/AMD HarmonyOS PCs): the runtime becomes libmhgucore.so, which the HAP's NAPI module (ohos/mhgu-hap) loads.
# Used as `make PLATFORM=ohos-x86_64` from the Makefile's platform chain. Same shape as ohos.mk; only the target
# triple, the sysroot and the prebuilt dependency tree differ.
#
# Same shape as android/android.mk, with two differences:
# - the platform layer is runtime/platform/linux.c (the host layer) plus runtime/platform/ohos.c (the few things an
#   app package changes: the files folder the ArkTS shell hands over, env.txt, hilog instead of a message box);
# - every dependency is prebuilt for OHOS and found by path (ohos/scripts/deps.env has the audited list): SDL3 built
#   with -DSDL_OHOSVIDEO=ON/-DSDL_OHOSAUDIO=ON (SDL_OHOS_SetWindow and the OHAudio driver are what the port calls),
#   shaderc's OHOS build, zlib, FFmpeg. The wrong SDL3 (no OHOS driver) links but the core then fails to load on the
#   device; docs/DEPS-AUDIT.md records how to tell them apart.

SDK      ?= /root/ohos-hms/sdk-hms-4052b12129c566db2033/26.0.0/native
SYSROOT  := $(SDK)/sysroot
SYS_LIB  := $(SYSROOT)/usr/lib/x86_64-linux-ohos
TARGET   := --target=x86_64-linux-ohos --sysroot=$(SYSROOT)

CC       := $(SDK)/llvm/bin/clang $(TARGET) -fPIC
CXX      := $(SDK)/llvm/bin/clang++ $(TARGET) -fPIC -std=c++17
            # (the runtime's ImGui-built files have their own rules without -std: without C++17 here std::clamp is missing)
READELF  := $(SDK)/llvm/bin/llvm-readelf
            # 16 KB pages (the kernel's page size on newer devices): every library's segments aligned for them
PAGE16   := -Wl,-z,max-page-size=16384

EXE      := $(B)/lib/libmhgucore.so
GAMELIB  := $(B)/lib/libmhgugame.so
UPDATER  :=
# The sources use both spellings: MHGU_OHOS (most) and __OHOS__ (the port's own guards, linux.c/main.c).
# Define both, so a guard written either way is honoured.
OSFLAGS  := -DMHGU_OHOS=1 -D__OHOS__=1
GENFLAGS := $(GENFLAGS) -fPIC
            # Vulkan: OHOS calls libvulkan.so directly with the real prototypes (like the Linux build), not through the
# VK_NO_PROTOTYPES function-pointer table (runtime/nvn/vulkan/vk_globals.c), which is Android's custom-driver route:
# with that table the globals are exported by the core and another copy wins at load time, so resolve_all wrote into
# a library that did not own them and the first call jumped into .bss.
# Vulkan: OHOS calls libvulkan.so directly with real prototypes (like the Linux build), NOT the Android
# VK_NO_PROTOTYPES function-pointer table. That table exports globals from the core and a second copy wins at load
# time, so resolve_all writes into a library that does not own them and the first call jumps into .bss (SIGSEGV).
# Consequently ImGui's backend must NOT see VK_NO_PROTOTYPES either: then g_FunctionsLoaded defaults to true and
# ImGui_ImplVulkan_Init does not demand LoadFunctions(). Keep all three empty so every unit agrees.
VK_DEFS      :=
IMGUI_VK     :=
IMGUI_VK_INC :=
                # The host layer: linux.c is the implementation, ohos.c the app-package half (the Makefile picks platform/ohos.c).
RT_SRC   += runtime/platform/linux.c runtime/platform/ohos_window.c runtime/platform/ohos_input.c \
            runtime/platform/ohos_pad.c runtime/platform/ohos_gamepad.c runtime/platform/ohos_compat.c runtime/platform/ohos_ime.c \
            runtime/platform/ohos_sched.c runtime/platform/ohos_perf.c \
            runtime/platform/ohos_xengine.c runtime/platform/ohos_xengine_vrs.c

# ---- dependencies (prebuilt; ohos/scripts/deps.env is the audited source of truth) -------------------
SDL3        := prebuilt
SHADERC     := prebuilt
ZSTD        := prebuilt
SDL3_DIR    := /root/build/mhgu-x64/sdl3/build
SDL_INC     := /root/build/relink/deps/src/SDL3-3.4.18/include
SHADERC_DIR := /root/build/mhgu-x64/shaderc/build
SHADERC_INC := /root/build/relink/deps/src/shaderc-2026.4/libshaderc/include
FFMPEG      := system
               # (AV_LIBS points at the prebuilt static libs; the Makefile's own ffmpeg download/build stays off)
# (the Makefile's bundled-FFmpeg rules: point FFMPEG_DIR at the prebuilt tree and make .built a no-op stamp, so the
# licenses rule's dependency on it is satisfied without ever running ffmpeg's configure)
FFMPEG_DIR  := $(abspath obj-ohos-x86_64/ffmpeg-9.0.2)
$(FFMPEG_DIR)/.built:
	mkdir -p $(FFMPEG_DIR)
	touch $@
FFMPEG_TAR  := $(FFMPEG_DIR)/.configured
FFMPEG_LIB  := /root/build/mhgu-x64/ffmpeg/build
FFMPEG_INC  := /root/build/relink/deps/src/ffmpeg
FFMPEG_GEN  := /root/build/mhgu-x64/ffmpeg/build   # (avconfig.h & co: the x86_64 configure output)
ZLIB_LIB    := /root/build/mhgu-x64/zlib/libz.a
ZSTD_LIB    := /root/build/mhgu-x64/zstd/libzstd.a
ZSTD_INC    := /root/build/mhgu-x64/zstd/src/lib
               # (SDL_DEPS/SHADERC_DEPS/ZSTD_DEPS stay empty: nothing is built here, so nothing needs a stamp)
SDL_DEPS     :=
SHADERC_DEPS :=
ZSTD_DEPS    :=
ZLIB_DEPS    :=
LIB_INC      := -I$(SDL_INC) -I$(SHADERC_INC) -I$(FFMPEG_GEN) -I$(FFMPEG_INC) -I$(ZSTD_INC)
LIB_STAMPS   :=
SDL_LIBS     := $(SDL3_DIR)/libSDL3.a
SHADERC_LIBS := $(SHADERC_DIR)/libshaderc/libshaderc_combined.a
ZSTD_LIBS    := $(ZSTD_LIB)
AV_DEPS      :=
FFMPEG_LIBS  :=
AV_LIBS      := -L$(FFMPEG_LIB) -lavformat -lavcodec -lavutil
                # (AV_DEPS is what the link rule puts on the command line: the Makefile sets it to the bundled FFMPEG_DIR libs)

# ---- link -------------------------------------------------------------------------------------------
# --no-undefined: musl's loader binds everything at load time, so a symbol the link leaves out is a dlopen failure on
# the device, not a call that happens to work for a while. --exclude-libs: shaderc (with glslang) and FFmpeg stay
# inside, so only the runtime's own functions are exported for libmhgugame.so.
OHOS_SYS_LIBS := -L$(SYS_LIB) -lvulkan -lnative_window -lohaudio -lohgame_controller.z -lohinputmethod \
                 -lnative_image -lpixelmap -limage_source -lrawfile.z -lhilog_ndk.z -lace_napi.z -lohvibrator.z
# (libqos.so and libnative_display_soloist.so are NOT linked: they are dlopen'ed at first use
#  (runtime/platform/ohos_sched.c), so an image without them - a 2in1 emulator, an older phone - still loads
#  the core. Linking them made both a load-time requirement of libmhgucore.so.)
RPATH         := -Wl,-rpath,'$$ORIGIN'

LDFLAGS  := -shared -fPIC -fuse-ld=lld -Wl,--no-undefined -Wl,-soname,libmhgucore.so -Wl,-z,norelro -Wl,-Bsymbolic \
            -Wl,--export-dynamic -Wl,--exclude-libs,ALL $(RPATH) \
            -Wl,--whole-archive $(FFMPEG_LIB)/libavformat.a $(FFMPEG_LIB)/libavcodec.a $(FFMPEG_LIB)/libavutil.a \
            -Wl,--no-whole-archive $(SHADERC_LIBS) $(ZLIB_LIB) $(ZSTD_LIBS) $(SDL_LIBS) $(OHOS_SYS_LIBS) -lz -ldl -lm -lpthread

GAMELIB_LDFLAGS := -shared -fPIC -fuse-ld=lld -Wl,-soname,libmhgugame.so -Wl,--no-undefined $(PAGE16) -L$(B)/lib -lmhgucore
UPD_LDFLAGS     :=

# (the PC `licenses` bundle wants FFmpeg.txt, which depends on the bundled FFmpeg's build stamp; the HAP ships no
                    #  license texts, so the target is empty here. THIRD_PARTY_NOTICES covers the source side.)
licenses: ;

# (master's movie.o gets its FFmpeg include only when the bundled FFmpeg builds: OHOS's prebuilt tree needs the same)
$(O)/rt/hle/movie.o: $(FFMPEG_DIR)/.built
$(O)/rt/hle/movie.o: RTFLAGS += -I$(FFMPEG_INC)
