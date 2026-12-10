#include "focus_blur_aperture.hpp"

#include "skia_render_caches.hpp"
#include "skia_scene_draw.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/GpuTypes.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"

#include <array>
#include <cstdio>
#include <utility>
#include <vector>

namespace vecto::renderer::detail {
namespace {

// The artwork's optical energy per channel.
constexpr const char* kLightProgram = R"(
  uniform shader artwork;
  half4 main(float2 p) {
    return half4(max(float3(artwork.eval(p).rgb), float3(0)), 1);
  }
)";

// Luminance and its first moments, the coordinates in [0, 1].
constexpr const char* kMomentsProgram = R"(
  uniform shader light;
  uniform float edge;
  half4 main(float2 p) {
    float luminance = dot(float4(light.eval(p)).rgb, float3(0.2126, 0.7152, 0.0722));
    return half4(luminance, luminance * p.x / edge, luminance * p.y / edge, 1);
  }
)";

// 2 x 2 mean of F32 texels, read explicitly: linear filtering of F32 is not universal.
constexpr const char* kMeanProgram = R"(
  uniform shader image;
  half4 main(float2 p) {
    float2 c = 2 * p;
    float4 sum = float4(image.eval(c + float2(-.5, -.5))) + float4(image.eval(c + float2(.5, -.5))) +
                 float4(image.eval(c + float2(-.5, .5))) + float4(image.eval(c + float2(.5, .5)));
    return half4(.25 * sum);
  }
)";

// Squared distance from the centroid where the artwork is lit, and how far its channels
// differ. A texel well below the mean does not move the fit, so a faint haze cannot shrink
// the bokeh.
constexpr const char* kFitProgram = R"(
  uniform shader light;
  uniform shader moments;
  uniform shader top;
  uniform float edge;
  half4 main(float2 p) {
    float4 total = float4(top.eval(float2(.5)));
    float3 c = float4(light.eval(p)).rgb;
    float difference = max(abs(c.r - c.g), abs(c.b - c.g));
    float luminance = float4(moments.eval(p)).r;
    if (!(total.r > 0) || luminance <= total.r / 64) return half4(0, difference, 0, 1);
    float2 offset = p - total.gb / total.r * edge;
    return half4(dot(offset, offset) + .5, difference, 0, 1);
  }
)";

// 2 x 2 maximum of the first two channels.
constexpr const char* kMaximumProgram = R"(
  uniform shader image;
  half4 main(float2 p) {
    float2 c = 2 * p;
    float2 a = max(float4(image.eval(c + float2(-.5, -.5))).rg, float4(image.eval(c + float2(.5, -.5))).rg);
    float2 b = max(float4(image.eval(c + float2(-.5, .5))).rg, float4(image.eval(c + float2(.5, .5))).rg);
    return half4(max(a, b), 0, 1);
  }
)";

const SkRuntimeEffect* program(const char* source) {
  auto compiled = SkRuntimeEffect::MakeForShader(SkString(source));
  if (!compiled.effect) {
    std::fprintf(stderr, "Focus Blur aperture shader: %s\n", compiled.errorText.c_str());
  }
  return compiled.effect.release();
}

const SkRuntimeEffect* light_program() {
  static const auto* effect = program(kLightProgram);
  return effect;
}
const SkRuntimeEffect* moments_program() {
  static const auto* effect = program(kMomentsProgram);
  return effect;
}
const SkRuntimeEffect* mean_program() {
  static const auto* effect = program(kMeanProgram);
  return effect;
}
const SkRuntimeEffect* fit_program() {
  static const auto* effect = program(kFitProgram);
  return effect;
}
const SkRuntimeEffect* maximum_program() {
  static const auto* effect = program(kMaximumProgram);
  return effect;
}

sk_sp<SkShader> raw(const sk_sp<SkImage>& image) {
  return image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kNearest));
}

sk_sp<SkSurface> data_surface(SkSurface& target, int width, int height, SceneDrawMetrics& metrics) {
  const auto info = SkImageInfo::Make(width, height, kRGBA_F32_SkColorType, kPremul_SkAlphaType);
  auto surface = SkSurfaces::RenderTarget(target.recordingContext(), skgpu::Budgeted::kYes, info, 0,
                                          kTopLeft_GrSurfaceOrigin, nullptr);
  if (surface) {
    ++metrics.effect_surface_allocations;
  }
  return surface;
}

sk_sp<SkImage> draw_data(SkSurface& target, int width, int height, sk_sp<SkShader> shader, SceneDrawMetrics& metrics) {
  auto surface = data_surface(target, width, height, metrics);
  if (!surface || !shader) {
    return nullptr;
  }
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  paint.setShader(std::move(shader));
  surface->getCanvas()->drawPaint(paint);
  ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}

// The whole 2 x 2 chain, full size first.
std::vector<sk_sp<SkImage>> reduce_chain(SkSurface& target, sk_sp<SkImage> image, const SkRuntimeEffect& effect,
                                         SceneDrawMetrics& metrics) {
  std::vector<sk_sp<SkImage>> chain;
  while (image) {
    chain.push_back(image);
    if (image->width() <= 1) {
      return chain;
    }
    SkRuntimeShaderBuilder builder(sk_ref_sp(&effect));
    builder.child("image") = raw(image);
    image = draw_data(target, image->width() / 2, image->height() / 2, builder.makeShader(), metrics);
  }
  return {};
}

sk_sp<SkImage> build_atlas(SkSurface& target, const sk_sp<SkImage>& capture, SceneDrawMetrics& metrics) {
  constexpr int kEdge = kFocusBlurApertureEdge;
  const float edge = kEdge;
  SkRuntimeShaderBuilder light(sk_ref_sp(light_program()));
  light.child("artwork") = raw(capture);
  const auto chain = reduce_chain(target, draw_data(target, kEdge, kEdge, light.makeShader(), metrics), *mean_program(), metrics);
  if (chain.empty()) {
    return nullptr;
  }
  SkRuntimeShaderBuilder moments(sk_ref_sp(moments_program()));
  moments.child("light") = raw(chain.front());
  moments.uniform("edge") = edge;
  const auto moment_chain =
      reduce_chain(target, draw_data(target, kEdge, kEdge, moments.makeShader(), metrics), *mean_program(), metrics);
  if (moment_chain.empty()) {
    return nullptr;
  }
  SkRuntimeShaderBuilder fit(sk_ref_sp(fit_program()));
  fit.child("light") = raw(chain.front());
  fit.child("moments") = raw(moment_chain.front());
  fit.child("top") = raw(moment_chain.back());
  fit.uniform("edge") = edge;
  const auto farthest =
      reduce_chain(target, draw_data(target, kEdge, kEdge, fit.makeShader(), metrics), *maximum_program(), metrics);
  if (farthest.empty()) {
    return nullptr;
  }
  auto surface = data_surface(target, kFocusBlurApertureWidth, kEdge, metrics);
  if (!surface) {
    return nullptr;
  }
  auto& canvas = *surface->getCanvas();
  canvas.clear(SK_ColorTRANSPARENT);
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  const auto place = [&](const sk_sp<SkImage>& image, float x, float y) {
    canvas.drawImage(image, x, y, SkSamplingOptions{}, &paint);
    ++metrics.draw_calls;
  };
  place(chain[0], 0, 0);
  int y = 0;
  for (std::size_t level = 1; level < chain.size(); ++level) {
    place(chain[level], edge, static_cast<float>(y));
    y += chain[level]->height();
  }
  // The row left free below the top level.
  place(farthest.back(), edge, static_cast<float>(y));
  place(moment_chain.back(), edge + 1, static_cast<float>(y));
  return surface->makeImageSnapshot();
}

struct ApertureAtlasCacheEntry final {
  std::uint32_t capture{};
  sk_sp<SkImage> atlas;
};
struct ApertureAtlasCache : std::vector<ApertureAtlasCacheEntry> {};

}  // namespace

sk_sp<SkImage> focus_blur_aperture_atlas(SkSurface& target, const sk_sp<SkImage>& capture, SceneDrawMetrics& metrics) {
  if (!capture || capture->width() != kFocusBlurApertureEdge || capture->height() != kFocusBlurApertureEdge ||
      !light_program() || !moments_program() || !mean_program() || !fit_program() || !maximum_program()) {
    return nullptr;
  }
  auto& cache = render_caches().get<ApertureAtlasCache>();
  for (const auto& entry : cache) {
    if (entry.capture == capture->uniqueID()) {
      return entry.atlas;
    }
  }
  auto atlas = build_atlas(target, capture, metrics);
  if (!atlas) {
    return nullptr;
  }
  // An animated artwork makes a new capture each frame: keep a few, like the kernels.
  constexpr std::size_t kEntries = 4;
  if (cache.size() >= kEntries) {
    cache.erase(cache.begin());
  }
  cache.push_back({capture->uniqueID(), atlas});
  return atlas;
}

}  // namespace vecto::renderer::detail
