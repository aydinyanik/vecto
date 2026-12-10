#include "skia_selection_matte.hpp"

#include "output_context.hpp"
#include "skia_matte_solver.hpp"
#include "skia_offscreen_gpu.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/refine_matte.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"

#include <cstring>
#include <memory>
#include <mutex>

namespace vecto::renderer {
namespace {

constexpr std::size_t kMaximumPixels = 32U * 1024 * 1024;
constexpr int kMaximumExtent = 16384;

// Straight sRGB bytes to premultiplied linear working color.
constexpr auto decode_source = R"(
  uniform shader colors;
  float linear(float c) { return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4); }
  half4 main(float2 p) {
    float4 c = float4(colors.eval(p));
    return half4(half3(linear(c.r), linear(c.g), linear(c.b)) * half(c.a), half(c.a));
  }
)";
// Trimap bytes (alpha) to solver flags: r foreground, g background.
constexpr auto trimap_source = R"(
  uniform shader trimap;
  half4 main(float2 p) {
    float t = float(trimap.eval(p).a);
    return half4(t > 0.75 ? 1.0 : 0.0, t < 0.25 ? 1.0 : 0.0, 0, 1);
  }
)";
// Readback images are opaque, so no alpha conversion touches them: `color`
// selects the straight sRGB decontaminated color, else the solved alpha in every
// channel. Edge colors take the subject's color nearby (pulled from clearly
// selected pixels), fully at half coverage and below, so the old background
// showing through hair turns into hair. Unmixing against an estimated
// background instead turns any error in that estimate into saturated color
// (a yellow wall estimate leaves pale-blue tiles bright blue).
constexpr auto output_source = R"(
  uniform shader inputImage; uniform shader solved; uniform shader subject; uniform int color;
  float encode(float c) { c = clamp(c, 0.0, 1.0); return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1.0 / 2.4) - 0.055; }
  half4 main(float2 p) {
    float m = clamp(float(solved.eval(p).a), 0.0, 1.0);
    if (color == 0) return half4(half3(half(m)), 1);
    float4 o = float4(inputImage.eval(p));
    float3 c = o.a > 0.00001 ? max(o.rgb / o.a, float3(0)) : float3(0);
    float4 f = float4(subject.eval(p));
    if (f.a > 0.000001) c = mix(c, f.rgb / f.a, clamp(2.0 * (1.0 - m), 0.0, 1.0));
    return half4(half(encode(c.r)), half(encode(c.g)), half(encode(c.b)), 1);
  }
)";

sk_sp<SkImage> raster_image(const SkImageInfo& info, std::span<const std::uint8_t> bytes) {
  return SkImages::RasterFromPixmapCopy(SkPixmap(info, bytes.data(), info.minRowBytes()));
}

core::RefineEdgeMatteResult solve(OffscreenGpu& gpu, const core::RefineEdgeMatteRequest& request, std::stop_token stop) {
  core::RefineEdgeMatteResult result;
  const int w = request.width, h = request.height;
  const auto count = std::size_t(w) * std::size_t(h);
  if (w <= 0 || h <= 0 || request.rgba.size() != count * 4 || request.trimap.size() != count) {
    result.error = "Refine Edge received a malformed region";
    return result;
  }
  if (count > kMaximumPixels || w > kMaximumExtent || h > kMaximumExtent) {
    result.error = "Refine Edge works on regions up to 32 million pixels; select a smaller area";
    return result;
  }
  std::lock_guard lock(gpu.mutex);
  if (stop.stop_requested()) return result;
  auto& context = gpu.context;
  if (!context) context = make_output_context(8U * 1024 * 1024, gpu.memory ? &*gpu.memory : nullptr);
  if (!context) {
    result.error = "Refine Edge needs the GPU, which is unavailable";
    return result;
  }
  const RenderCacheScope scope(gpu.caches);
  static const auto decode_runtime = detail::matte::compile(decode_source);
  static const auto trimap_runtime = detail::matte::compile(trimap_source);
  static const auto output_runtime = detail::matte::compile(output_source);
  auto surface = SkSurfaces::RenderTarget(context.get(), skgpu::Budgeted::kYes, working_info(1, 1));
  if (!decode_runtime || !trimap_runtime || !output_runtime || !surface) {
    result.error = "Refine Edge GPU surface unavailable";
    return result;
  }
  SceneDrawMetrics metrics;
  const auto colors = raster_image(SkImageInfo::Make(w, h, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType), request.rgba);
  const auto flags = raster_image(SkImageInfo::MakeA8(w, h), request.trimap);
  SkRuntimeShaderBuilder decode(decode_runtime);
  decode.child("colors") = detail::matte::texels(colors);
  const auto input = detail::matte::render(*surface, w, h, decode.makeShader(), metrics);
  SkRuntimeShaderBuilder trimap(trimap_runtime);
  trimap.child("trimap") = detail::matte::texels(flags);
  const auto levels = detail::matte::pyramid(*surface, input, detail::matte::render(*surface, w, h, trimap.makeShader(), metrics),
                                             metrics);
  const auto smoothness = SkShaders::Color(SkColor4f{float(core::RefineMatteSettings{}.smoothness), 0, 0, 1}, nullptr);
  const auto solved = levels.empty() ? nullptr : detail::matte::solve(*surface, levels, smoothness,
      detail::matte::iterations(core::EvaluationQuality::final), metrics);
  const auto subject = solved && request.foreground
      ? detail::matte::foreground_estimate(*surface, levels, input, solved, metrics) : nullptr;
  if (!solved || (request.foreground && !subject) || metrics.effect_surface_failures) {
    result.error = "Refine Edge could not allocate GPU memory for this region";
    return result;
  }
  // Bounded readbacks on the private context: the selection is CPU data.
  const auto info = SkImageInfo::Make(w, h, kRGBA_8888_SkColorType, kPremul_SkAlphaType);
  const auto read = [&](bool color, std::vector<std::uint8_t>& rgba) {
    SkRuntimeShaderBuilder output(output_runtime);
    output.child("inputImage") = detail::matte::texels(input);
    output.child("solved") = detail::matte::texels(solved);
    output.child("subject") = subject ? detail::matte::texels(subject) : SkShaders::Color(SK_ColorTRANSPARENT);
    output.uniform("color") = color ? 1 : 0;
    const auto image = detail::matte::render(*surface, w, h, output.makeShader(), metrics);
    rgba.resize(count * 4);
    return image && !stop.stop_requested() && image->readPixels(context.get(), info, rgba.data(), info.minRowBytes(), 0, 0);
  };
  std::vector<std::uint8_t> rgba;
  if (!read(false, rgba)) {
    if (!stop.stop_requested()) result.error = "Refine Edge GPU readback failed";
    return result;
  }
  result.alpha.resize(count);
  for (std::size_t i = 0; i < count; ++i) result.alpha[i] = rgba[i * 4];
  if (request.foreground && !read(true, result.foreground)) {
    result.foreground.clear();
    if (!stop.stop_requested()) result.error = "Refine Edge GPU readback failed";
  }
  return result;
}

}  // namespace

core::RefineEdgeMatteSolver refine_edge_matte_solver() {
  static const auto gpu = std::make_shared<OffscreenGpu>();
  return [](const core::RefineEdgeMatteRequest& request, std::stop_token stop) { return solve(*gpu, request, stop); };
}

}  // namespace vecto::renderer
