#pragma once
// Cryptomatte images on the GPU: a layer's ranks stay resident as textures, and each matte or
// ID-color image is one draw of them through its lookup table into a mipmapped target. A new
// matte (a pick, a hover preview, a keyed matte list) uploads only its small table.

#include "include/core/SkRefCnt.h"

class SkCanvas;
class SkImage;

namespace vecto::core { class CryptomatteImage; }

namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {

// The image's pixels rendered on the canvas's GPU context; null without one (callers then
// draw its CPU pixels) or when a texture cannot be allocated.
[[nodiscard]] sk_sp<SkImage> cryptomatte_texture(SkCanvas& canvas, const core::CryptomatteImage& image,
                                                 SceneDrawMetrics& metrics);

}  // namespace detail
}  // namespace vecto::renderer
