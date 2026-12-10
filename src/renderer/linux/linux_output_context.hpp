#pragma once
#include "include/gpu/ganesh/GrDirectContext.h"
#include <cstdint>
#include <thread>
namespace vecto::core { class ResourceBudget; }
namespace skgpu { struct VulkanBackendContext; class VulkanMemoryAllocator; }
namespace vecto::renderer {
// Reuses the platform's Skia allocator for an explicitly owned Vulkan device.
// Caller keeps the backend device alive until the allocator and its context retire.
[[nodiscard]] sk_sp<skgpu::VulkanMemoryAllocator> make_vulkan_memory_allocator(const skgpu::VulkanBackendContext&);
[[nodiscard]] sk_sp<GrDirectContext> make_output_context(
    std::size_t preferred_small_heap_bytes = 8U * 1024U * 1024U,
    const core::ResourceBudget* budget = nullptr);
// The GPU device a Vecto-made context runs on, and the canvas context's (null
// before the canvas exists). Contexts on one device can sample each other's
// textures, so a worker context may hand the canvas its images.
[[nodiscard]] const void* gpu_device_of(const GrDirectContext& context);
[[nodiscard]] const void* canvas_gpu_device();
// Creates the process GPU device on a worker thread, so the first canvas does
// not wait for driver loading. Call once at startup, after the shader cache
// directory is set; keep the returned thread until exit (it joins on destruction).
[[nodiscard]] std::jthread prepare_canvas_gpu_device();
// Device memory this process holds through Vecto-made Skia contexts now, and the
// highest amount over the last one to two seconds.
struct VulkanAllocationLevel { std::uint64_t live{}, recent_peak{}; };
[[nodiscard]] VulkanAllocationLevel vulkan_allocation_level();
}
