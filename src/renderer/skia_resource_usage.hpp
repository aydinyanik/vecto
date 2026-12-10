#pragma once
// GPU memory of every resource a Ganesh context holds, budgeted or not. The app creates its long-lived
// textures outside Ganesh's budget (working surfaces, resident video uploads, cached playback frames;
// each bounded by its own cache), so getResourceCacheUsage() alone no longer shows the context's VRAM.
#include <cstddef>

class GrDirectContext;

namespace vecto::renderer {
// Bytes of all resources the context owns (its own wrapped objects such as swapchain images excluded).
[[nodiscard]] std::size_t skia_resource_bytes(const GrDirectContext& context);
}  // namespace vecto::renderer
