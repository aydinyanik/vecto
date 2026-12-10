#pragma once
#include "vecto/core/evaluator.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkRefCnt.h"

class SkCanvas;
namespace vecto::renderer {
struct SceneDrawMetrics;
}
namespace vecto::renderer::detail {
// Synthesizes item.video_retime's fractional frame at source resolution in the
// working color space. Returns null when synthesis is unavailable; callers then
// draw frame A (the nearest sample) instead.
[[nodiscard]] sk_sp<SkImage> retimed_image(SkCanvas&, const core::DrawItem&, float device_width, SceneDrawMetrics&);
// Viewport-only flow inspection over a retimed item (1 flow colors, 2 vectors,
// 3 occlusion). image_to_device maps source image pixels to the canvas device.
bool draw_retime_flow_debug(SkCanvas&, const core::DrawItem&, std::uint8_t mode, const SkMatrix& image_to_device,
    SceneDrawMetrics&);
void clear_retime_cache() noexcept;
} // namespace vecto::renderer::detail
