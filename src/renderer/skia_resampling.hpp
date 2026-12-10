#pragma once
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/resampling.hpp"
#include "include/core/SkRefCnt.h"
#include "include/core/SkTileMode.h"
class SkImage;
class SkRuntimeEffect;
class SkShader;
namespace vecto::core { struct DrawItem; }
namespace vecto::renderer::detail {
// Lanczos-3 over a child `image` sampled nearest: 6x6 taps per pixel, normalized so flat
// areas stay exact. Its coordinates are the child's texel space.
[[nodiscard]] sk_sp<SkRuntimeEffect> lanczos_effect();
// `image` as a shader in its own texel space, resampled by `mode` with `tile` edges.
// Cubic and Lanczos kernels reconstruct; none of them prefilters for strong minification.
[[nodiscard]] sk_sp<SkShader> resampled_image_shader(const sk_sp<SkImage>& image, core::PaintResampling mode,
                                                     SkTileMode tile);
// Transform FX that enlarge their input (Scale above 100%, chained or Accumulate-repeated
// passes compounding) raise the item's shared effect raster `scale` by that magnification,
// so vector input renders at the density the enlargement needs instead of being upsampled.
// The raster stays within kCornerPinRasterBudget pixels over `bounds` and never drops below
// `scale` (the dimension cap applies after).
[[nodiscard]] double transform_raster_scale(const core::DrawItem& item, core::Rect bounds, double scale);
} // namespace vecto::renderer::detail
