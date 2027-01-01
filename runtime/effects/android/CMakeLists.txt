# Build just the static SDK archives. Relink owns the device, window and loader.
cmake_minimum_required(VERSION 3.22)
project(relink_effects_android LANGUAGES C CXX)

if(NOT ANDROID OR NOT ANDROID_ABI MATCHES "^(arm64-v8a|x86_64)$")
    message(FATAL_ERROR "Use the Android NDK toolchain for arm64-v8a or x86_64")
endif()
if(NOT EXISTS "${EFK_SDK}/src/Effekseer/Effekseer.h" OR NOT EXISTS "${EFK_VULKAN_HEADERS}/vulkan/vulkan.hpp")
    message(FATAL_ERROR "Set EFK_SDK to EffekseerForCpp 1.80.8 and EFK_VULKAN_HEADERS to Vulkan-Headers/include")
endif()

set(BUILD_VULKAN ON CACHE BOOL "" FORCE)
foreach(flag BUILD_VULKAN_COMPILER BUILD_GL BUILD_EXAMPLES BUILD_SHARED_LIBS USE_OPENAL BUILD_TESTING)
    set(${flag} OFF CACHE BOOL "" FORCE)
endforeach()
# No runtime shader compiler. The SDK only needs the Vulkan C and C++ headers.
set(USE_EXTERNAL_GLSLANG ON CACHE BOOL "" FORCE)
set(Vulkan_INCLUDE_DIR "${EFK_VULKAN_HEADERS}" CACHE PATH "" FORCE)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
# The host link hides the archives with --exclude-libs,ALL. Forcing hidden
# visibility here can also hide weak libc++ functions in unrelated host units.
add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-includealgorithm>" -Wno-error=unknown-pragmas)
add_subdirectory("${EFK_SDK}" sdk EXCLUDE_FROM_ALL)

# LLGI's UNIX platform creates XCB windows and its own Vulkan instance.
# Leave the generic LLGI.Platform.cpp base class (GraphicsVulkan needs its RTTI).
get_target_property(files LLGI SOURCES)
list(FILTER files EXCLUDE REGEX "/(Linux|PC)/|/LLGI[.]PlatformVulkan[.]cpp$")
set_property(TARGET LLGI PROPERTY SOURCES "${files}")
foreach(target LLGI EffekseerRendererVulkan)
    target_include_directories(${target} BEFORE PRIVATE "${EFK_VULKAN_HEADERS}")
    target_compile_options(${target} PRIVATE "-include${CMAKE_CURRENT_SOURCE_DIR}/dispatch.h")
endforeach()
