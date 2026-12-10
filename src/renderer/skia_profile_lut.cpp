#include "skia_profile_lut.hpp"
#include "skia_render_caches.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/field_layer_evaluation.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include <array>

namespace vecto::renderer::detail {
sk_sp<SkShader> profile_lut_shader(const std::vector<core::SplineProfilePoint>& points, double (*fallback)(double)) {
  struct Entry { std::vector<core::SplineProfilePoint> points; double (*fallback)(double){}; bool full{}; sk_sp<SkShader> shader; };
  struct Cache { std::array<Entry, 8> entries; std::size_t next{}; };
  auto& cache = render_caches().get<Cache>();
  const bool full = full_precision_active();
  for (const auto& entry : cache.entries)
    if (entry.shader && entry.full == full && entry.fallback == fallback && entry.points == points) return entry.shader;
  std::array<SkColor4f, 1024> pixels;
  for (std::size_t i = 0; i < pixels.size(); ++i) {
    const double x = double(i) / (pixels.size() - 1);
    pixels[i] = {float(core::evaluate_spline_profile(points, x).value_or(fallback(x))), 0, 0, 1};
  }
  const auto info = SkImageInfo::Make(1024, 1, kRGBA_F32_SkColorType, kPremul_SkAlphaType);
  const auto image = precise_raster_image(SkPixmap(info, pixels.data(), sizeof(pixels)));
  if (!image) return {};
  auto shader = image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kLinear));
  cache.entries[cache.next] = {points, fallback, full, shader}; cache.next = (cache.next + 1) % cache.entries.size();
  return shader;
}
} // namespace vecto::renderer::detail
