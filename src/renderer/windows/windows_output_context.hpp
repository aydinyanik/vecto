#pragma once
#include "include/gpu/ganesh/GrDirectContext.h"
#include "windows_output_allocator.hpp"
#include <thread>
namespace vecto::renderer {
// Construct and destroy on the output worker, never a Qt paint callback.
// Small pools reduce Draft retirement overhead without removing large-resource
// allocation or aliasing. Override is for diagnostic A/B runs, not UI intent.
[[nodiscard]] sk_sp<GrDirectContext> make_output_context(
    std::size_t preferred_small_heap_bytes = kOutputPreferredSmallHeapBytes,
    const core::ResourceBudget* budget = nullptr);
// Contexts sharing textures with the canvas is Linux/Vulkan only so far (TODO_WINDOWS.md).
[[nodiscard]] inline const void* gpu_device_of(const GrDirectContext&) { return nullptr; }
[[nodiscard]] inline const void* canvas_gpu_device() { return nullptr; }
// Prewarming the canvas device on a worker is Linux/Vulkan only so far (TODO_WINDOWS.md).
[[nodiscard]] inline std::jthread prepare_canvas_gpu_device() { return {}; }
}
