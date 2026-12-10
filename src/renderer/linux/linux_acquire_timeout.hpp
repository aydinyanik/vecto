#pragma once

#include "linux_native_canvas.hpp"

#include <cstdint>

// VkPhysicalDevice, without <vulkan/vulkan.h>: its platform switches are set by the including file.
struct VkPhysicalDevice_T;

namespace vecto::renderer::linux_platform {

// How long vkAcquireNextImageKHR must be allowed to wait on this canvas, in nanoseconds.
//
// Without wp_linux_drm_syncobj, NVIDIA's Wayland WSI learns about free images from
// wl_buffer.release, and it does not process those during a zero-timeout acquire: every
// image stays held and the canvas freezes after its first frames. A short wait lets the
// driver read them. Only such a canvas gets it; on the other paths acquire never waits.
[[nodiscard]] std::uint64_t minimum_acquire_timeout(VkPhysicalDevice_T* physical, const LinuxNativeCanvas& canvas);

}  // namespace vecto::renderer::linux_platform
