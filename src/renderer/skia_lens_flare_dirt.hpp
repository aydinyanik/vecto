#pragma once
#include "include/core/SkRefCnt.h"
class SkCanvas;
class SkImage;
class SkShader;
class SkSurface;
namespace vecto::core {
struct LensFlareDirtMask;
struct Rect;
}
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
// The Lens Flare's lens-surface mask as a shader in artboard units, pinned to
// `frame` (the lens) and mirrored outside it, so ghosts can sample offset
// patches. A Generated mask is drawn once by a runtime effect into a bounded A8
// texture sized from the frame's stage pixels and cached per GPU context; an Image
// mask covers the frame with the document image's luminance. `luminance` tells the
// caller which channel carries the mask (alpha for Generated, luminance for Image);
// `texel` is the size of one mask texel in artboard units.
struct LensFlareDirtShader final {
  sk_sp<SkShader> shader;
  bool luminance{};
  double texel{};
};
// `image` blurred by `sigma` (its own pixels) at 1/`downscale` of its size, on a
// surface compatible with `like`; null when no surface could be made. Lens Dirt
// uses it for the forward scattering of the flare's radiance and for the image
// diffused under lit dirt (Veil).
[[nodiscard]] sk_sp<SkImage> lens_flare_blurred(SkSurface& like, const sk_sp<SkImage>& image, float sigma,
    int downscale, SceneDrawMetrics&);
[[nodiscard]] LensFlareDirtShader lens_flare_dirt_shader(SkCanvas&, const core::LensFlareDirtMask&,
    const core::Rect& frame, double pixels_per_unit, SceneDrawMetrics&);
// An image as the mask, covering the frame by its luminance: a document image or the
// current capture of a live Dirt Image source.
[[nodiscard]] LensFlareDirtShader lens_flare_image_dirt_shader(const sk_sp<SkImage>&, const core::Rect& frame);
}
}
