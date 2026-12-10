#pragma once
#include "vecto/core/color.hpp"
#include "include/core/SkColor.h"
#include "include/core/SkImageInfo.h"
#include <cstddef>
class SkShader;
class SkPaint;
class SkImage;
class SkPixmap;

namespace vecto::renderer {
[[nodiscard]] sk_sp<SkShader> working_color_shader(core::Color color);
void set_working_color(SkPaint& paint, core::Color color);
// Uploads `pixels` as F16 (the F16 contract; F32 data loses precision).
[[nodiscard]] sk_sp<SkImage> working_raster_image(const SkPixmap& pixels);
// Color-shaping tables (curves, adjustment LUTs): F32 data stays F32 under Full
// precision (callers caching the result key it on full_precision_active()).
[[nodiscard]] sk_sp<SkImage> precise_raster_image(const SkPixmap& pixels);
[[nodiscard]] inline SkColor4f working_color(core::Color color) noexcept {
  const auto c = core::color_in_space(color, core::ColorSpace::linear_srgb);
  return {static_cast<float>(c.red), static_cast<float>(c.green),
          static_cast<float>(c.blue), static_cast<float>(c.alpha)};
}
[[nodiscard]] inline SkColor4f sk_color(core::Color color) noexcept {
  return working_color(color);
}
// The F16 CPU pixel contract: buffers, uploads and readbacks sized 8 bytes per pixel.
[[nodiscard]] inline SkImageInfo working_info(int width, int height) {
  // Untagged: Vecto owns input and OCIO presentation; Skia must not convert twice.
  return SkImageInfo::Make(width, height, kRGBA_F16_SkColorType, kPremul_SkAlphaType);
}
namespace detail {
// RGBA F32 for the offscreen work drawn on this thread: set per scene and per item by
// draw_evaluated_scene from the effective Compositing Precision, and only where the
// drawing context renders and blends F32 (otherwise F16).
inline thread_local bool full_precision_surfaces{};
}  // namespace detail
[[nodiscard]] inline bool full_precision_active() noexcept { return detail::full_precision_surfaces; }
// GPU working surfaces: F32 under Full precision, else F16. Never size CPU buffers with it.
[[nodiscard]] inline SkImageInfo working_surface_info(int width, int height) {
  return SkImageInfo::Make(width, height,
      detail::full_precision_surfaces ? kRGBA_F32_SkColorType : kRGBA_F16_SkColorType, kPremul_SkAlphaType);
}
[[nodiscard]] inline std::size_t working_surface_bytes_per_pixel() noexcept {
  return detail::full_precision_surfaces ? 16U : 8U;
}
class FullPrecisionScope final {
 public:
  explicit FullPrecisionScope(bool full) noexcept : previous_(detail::full_precision_surfaces) {
    detail::full_precision_surfaces = full;
  }
  ~FullPrecisionScope() { detail::full_precision_surfaces = previous_; }
  FullPrecisionScope(const FullPrecisionScope&) = delete;
  FullPrecisionScope& operator=(const FullPrecisionScope&) = delete;
 private:
  bool previous_;
};
}  // namespace vecto::renderer
