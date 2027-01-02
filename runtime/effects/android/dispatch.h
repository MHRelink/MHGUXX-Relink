// Force-include before LLGI selects a desktop surface. Android keeps the
// host's C entry points and uses the same selected driver for Vulkan-Hpp.
#pragma once
// The Vulkan-Hpp dispatcher contains extra data members without NDEBUG.
// Every unit must use the same layout as the Release SDK.
#ifndef NDEBUG
#error "Build the Android backend and SDK with NDEBUG"
#endif
#define VK_NO_PROTOTYPES
#define VULKAN_HPP_DISPATCH_LOADER_DYNAMIC 1
#define VULKAN_HPP_ENABLE_DYNAMIC_LOADER_TOOL 0
#include "../../nvn/vulkan/vk_globals.h"
#include <vulkan/vulkan.hpp>

// These four Vulkan calls are private to the SDK/backend. Bind references,
// not copies: Vulkan-Hpp gets the active driver at Stage::init, not startup.
// No extra globals or driver lookups in a build without effects.
namespace LLGI {
inline const auto &vkFreeCommandBuffers = VULKAN_HPP_DEFAULT_DISPATCHER.vkFreeCommandBuffers;
}
namespace relink_efk {
inline const auto &vkDestroyCommandPool = VULKAN_HPP_DEFAULT_DISPATCHER.vkDestroyCommandPool;
inline const auto &vkDestroyRenderPass = VULKAN_HPP_DEFAULT_DISPATCHER.vkDestroyRenderPass;
inline const auto &vkDestroyQueryPool = VULKAN_HPP_DEFAULT_DISPATCHER.vkDestroyQueryPool;
}
