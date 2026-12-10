#pragma once
#include "skia_render_caches.hpp"
#include "vecto/core/blend_profiles.hpp"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"

namespace vecto::renderer::detail {
inline constexpr char kBlendProgressSkSL[] = R"(
  uniform float remapFill;
  uniform shader fillProgress;
  float blendFillProgress(float progress) {
    if (remapFill < 0.5) return progress;
    return fillProgress.eval(float2(clamp(progress, 0.0, 1.0) * 255.0 + 0.5, 0.5)).r;
  }
)";

inline sk_sp<SkShader> blend_progress_shader(
    const std::shared_ptr<const core::BlendProgressRamp>& ramp) {
  if (!ramp) {
    static const auto unused = SkShaders::Color(SK_ColorWHITE);
    return unused;
  }
  // Mesh SkSL requires constant uniform indices. A cached raw float texture
  // provides the same linear lookup with one sample and no GPU readback.
  struct Entry {
    std::shared_ptr<const core::BlendProgressRamp> ramp;
    sk_sp<SkShader> shader;
  };
  struct Cache { std::array<Entry, 64> entries; std::size_t next{}; };
  auto& [cache, next] = render_caches().get<Cache>();
  for (const auto& entry : cache)
    if (entry.ramp == ramp) return entry.shader;
  std::array<SkColor4f, 256> pixels;
  for (std::size_t i = 0; i < pixels.size(); ++i)
    pixels[i] = {ramp->values[i], 0.0F, 0.0F, 1.0F};
  const auto info = SkImageInfo::Make(256, 1, kRGBA_F32_SkColorType, kPremul_SkAlphaType);
  const auto image = SkImages::RasterFromData(info,
      SkData::MakeWithCopy(pixels.data(), sizeof(pixels)), info.minRowBytes());
  if (!image) return nullptr;
  auto shader = image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
      SkSamplingOptions(SkFilterMode::kLinear));
  if (shader) cache[next++ % cache.size()] = {ramp, shader};
  return shader;
}
} // namespace vecto::renderer::detail
