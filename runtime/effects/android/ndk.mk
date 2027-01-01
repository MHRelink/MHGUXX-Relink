# The NDK supplies Vulkan C headers, but not the matching Vulkan-Hpp headers.
ifeq ($(wildcard $(EFK_VULKAN_HEADERS)/vulkan/vulkan.hpp),)
$(error Set EFK_VULKAN_HEADERS to Vulkan-Headers/include (see docs/EFFEKSEER.md))
endif
ifeq ($(filter arm64-v8a x86_64,$(ABI)),)
$(error EFFEKSEER=1 supports Android arm64-v8a and x86_64)
endif

EFK_NDK_DIR := $(EFK_OBJ)/ndk
EFK_LIB_DIR := $(EFK_NDK_DIR)/sdk
EFK_JOBS ?= 4
EFK_CXX := $(CXX) -fvisibility=hidden -fvisibility-inlines-hidden -isystem $(EFK_VULKAN_HEADERS)
$(EFK_OBJ)/effekseer.o: private EFK_CXX += -DNDEBUG
$(EFK_OBJ)/coverage.o $(EFK_OBJ)/setsfix.o: EFK_CXX += -include $(EFK_DIR)/android/dispatch.h

# Validate the unmodified SDK before running any of its CMake code. Never mix
# prebuilt host archives or a different ABI into an Android build.
.PHONY: efk-android-libs
efk-android-libs:
	$(PY) -B $(EFK_DIR)/prepare_sdk.py "$(EFK_SDK)" "$(EFK_OBJ)"
	MAKEFLAGS= "$(CMAKE_DIR)/bin/cmake" -S $(EFK_DIR)/android -B $(EFK_NDK_DIR) -G Ninja \
	    -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM="$(call win_path,$(CMAKE_DIR)/bin/ninja)" \
	    -DCMAKE_TOOLCHAIN_FILE="$(call win_path,$(NDK)/build/cmake/android.toolchain.cmake)" \
	    -DANDROID_ABI=$(ABI) -DANDROID_PLATFORM=android-$(API) -DANDROID_STL=c++_static \
	    -DEFK_SDK="$(call win_path,$(abspath $(EFK_SDK)))" \
	    -DEFK_VULKAN_HEADERS="$(call win_path,$(abspath $(EFK_VULKAN_HEADERS)))"
	MAKEFLAGS= "$(CMAKE_DIR)/bin/cmake" --build $(EFK_NDK_DIR) --parallel $(EFK_JOBS) --target EffekseerRendererVulkan
