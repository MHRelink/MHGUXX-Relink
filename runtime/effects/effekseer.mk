# Optional Vulkan backend (Windows x64 / Linux / Android). Keep the default build free of SDK inputs.
# Windows and Linux use prebuilt static archives; Android cross-compiles them per ABI (docs/EFFEKSEER.md).
ifeq ($(NULL_GPU),1)
$(error EFFEKSEER=1 needs the Vulkan renderer)
endif
ifeq ($(strip $(EFK_SDK)),)
$(error Set EFK_SDK to EffekseerForCpp 1.80.8)
endif
EFK_DIR := runtime/effects
EFK_OBJ := $(O)/effects
ifeq ($(PLATFORM),android)
include $(EFK_DIR)/android/ndk.mk
else
ifeq ($(strip $(EFK_BUILD)),)
$(error Set EFK_BUILD to the SDK's static Vulkan build directory)
endif
EFK_CXX ?= $(if $(filter linux,$(PLATFORM)),$(CXX),g++)
EFK_OS_CXXFLAGS := $(if $(filter linux,$(PLATFORM)),-fvisibility=hidden -DVK_USE_PLATFORM_XCB_KHR=,)
EFK_LIB_DIR := $(EFK_BUILD)
endif
EFK_SRC := $(EFK_SDK)/src
EFK_FIX := coverage gpufix soundfix mipfix setsfix
EFK_MAKE := $(EFK_DIR)/effekseer.mk
EFK_UNITS := $(addprefix $(EFK_OBJ)/,$(addsuffix .o,effekseer $(EFK_FIX)))
EFK_LIBS := $(addprefix $(EFK_LIB_DIR)/src/,EffekseerRendererVulkan/libEffekseerRendererVulkan.a \
    EffekseerRendererLLGI/libEffekseerRendererLLGI.a EffekseerRendererCommon/libEffekseerRendererCommon.a \
    Effekseer/libEffekseer.a 3rdParty/LLGI/src/libLLGI.a)
EFK_INCLUDES := EffekseerRendererVulkan EffekseerRendererLLGI EffekseerRendererCommon Effekseer 3rdParty/LLGI/src
EFK_HDRS := runtime/mod_native_effects.h $(wildcard $(EFK_DIR)/*.inc $(EFK_DIR)/*.h)
EFK_GENERATED := $(addprefix $(EFK_OBJ)/,$(addsuffix .cpp,$(EFK_FIX)))

# Check the unmodified sources, then stage patched translation units under O.
# The helper preserves timestamps when the generated content did not change.
.PHONY: efk-sdk
ifeq ($(PLATFORM),android)
efk-sdk: efk-android-libs
# Ninja may refresh an existing archive. A normal prerequisite makes make
# re-stat it in this invocation, even when it already existed at startup.
$(EFK_LIBS): efk-sdk
	@test -s $@
else
efk-sdk:
	$(PY) -B $(EFK_DIR)/prepare_sdk.py "$(EFK_SDK)" "$(EFK_OBJ)" --build-dir "$(EFK_BUILD)"
endif
$(EFK_GENERATED): efk-sdk
	@test -s $@
$(EFK_OBJ)/effekseer.o: $(EFK_DIR)/effekseer.cpp $(EFK_HDRS) $(EFK_MAKE) | efk-sdk
	$(EFK_CXX) -std=c++17 -O2 -Wall -Wextra -Wno-missing-field-initializers -Wno-deprecated-declarations \
		$(EFK_OS_CXXFLAGS) $(foreach sub,$(EFK_INCLUDES),-isystem $(EFK_SRC)/$(sub)) -c $< -o $@

$(EFK_OBJ)/coverage.o $(EFK_OBJ)/setsfix.o: EFK_FLAGS = -DENABLE_VULKAN -I$(EFK_SRC)/3rdParty/LLGI/src/Vulkan
$(EFK_OBJ)/setsfix.o: EFK_FLAGS += -DFX68_VK_RECYCLE_SETS=1
$(EFK_OBJ)/gpufix.o: EFK_FLAGS = -I$(EFK_SRC)/EffekseerRendererCommon/EffekseerRendererCommon \
    -I$(EFK_SRC)/EffekseerRendererCommon -I$(EFK_SRC)/Effekseer
$(EFK_OBJ)/soundfix.o: EFK_FLAGS = -I$(EFK_SRC)/Effekseer/Effekseer -I$(EFK_SRC)/Effekseer
$(EFK_OBJ)/mipfix.o: EFK_FLAGS = -DFX68_VK_UPLOAD_GENERATES_MIPS=1 \
    -I$(EFK_SRC)/EffekseerRendererLLGI/EffekseerRendererLLGI $(addprefix -I$(EFK_SRC)/,$(EFK_INCLUDES))
$(EFK_OBJ)/%.o: $(EFK_OBJ)/%.cpp $(EFK_MAKE) $(EFK_DIR)/sdk.patch $(EFK_DIR)/sdk.json $(EFK_DIR)/prepare_sdk.py
	$(EFK_CXX) -std=gnu++17 -include algorithm -DNDEBUG -O3 $(EFK_OS_CXXFLAGS) $(EFK_FLAGS) -c $< -o $@

EFK_RENDER := $(addprefix $(O)/rt/nvn/vulkan/,device.o exec.o)
$(EFK_RENDER): RTFLAGS += -DMHGU_SCENE_EFFECTS=1
$(EFK_RENDER): $(EFK_DIR)/scene_effects.h $(EFK_MAKE)

# Keep the five replacement objects ahead of the matching static archives.
$(EFK_UNITS): $(EFK_LIBS)
.PHONY: effects-objects
ifeq ($(PLATFORM),android)
$(EFK_UNITS): $(EFK_DIR)/android/dispatch.h $(EFK_DIR)/android/ndk.mk
# Keep even default-visible C++ RTTI in the replacement units private via
# android.mk's --exclude-libs,ALL. Force the replacements in ahead of the SDK.
EFK_OVERRIDES := $(EFK_OBJ)/libefk-overrides.a
$(EFK_OVERRIDES): $(filter-out $(EFK_OBJ)/effekseer.o,$(EFK_UNITS))
	$(LLVM)/llvm-ar rcs $@ $^
$(EFK_OBJ)/effekseer.o: $(EFK_OVERRIDES) runtime/nvn/vulkan/vk_driver.h runtime/nvn/vulkan/vk_globals.h
effects-objects: $(EFK_OBJ)/effekseer.o
$(EXE): $(EFK_OBJ)/effekseer.o
LDFLAGS += -Wl,--whole-archive $(EFK_OVERRIDES) -Wl,--no-whole-archive \
    -Wl,--start-group $(EFK_LIBS) -Wl,--end-group
else ifeq ($(PLATFORM),windows)
# The host exports all its C symbols for the game library. Exclude the internal
# callbacks and C++ implementation names, leaving only the playback surface.
$(EFK_OBJ)/private.rsp: $(EFK_UNITS) $(EFK_MAKE)
	nm -g --defined-only -j $(EFK_UNITS) $(EFK_LIBS) > $@.symbols
	LC_ALL=C awk '/^[A-Za-z_][A-Za-z0-9_.]*$$/ && !/^fxlab[0-9]+_/ && $$0 != "rm_native_effects_v1" && !seen[$$0]++ {print "--exclude-symbols=" $$0}' $@.symbols > $@
effects-objects: $(EFK_OBJ)/private.rsp
$(EXE): $(EFK_UNITS) | $(EFK_OBJ)/private.rsp
LDFLAGS += -Wl,@$(EFK_OBJ)/private.rsp -Wl,--start-group $(EFK_LIBS) -Wl,--end-group \
    -lvulkan-1 -ldxgi -ld3d12 -ldxguid -ld3dcompiler -lole32 -luuid -lwindowscodecs \
    -Wl,-Bstatic -lstdc++ -lwinpthread -Wl,-Bdynamic
else
# Linux ELF: -fvisibility=hidden on EFK_UNITS keeps internal C++/callback symbols
# out of -rdynamic (only EFK_EXPORT playback entry points are visible), and
# -Wl,--exclude-libs,ALL in LDFLAGS hides symbols from the five static archives.
effects-objects: $(EFK_UNITS)
$(EXE): $(EFK_UNITS)
LDFLAGS += -Wl,--start-group $(EFK_LIBS) -Wl,--end-group
endif
