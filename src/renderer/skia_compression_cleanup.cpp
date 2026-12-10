#include "skia_compression_cleanup.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/compression_analysis.hpp"
#include "vecto/core/evaluator.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <string>
#include <utility>

namespace vecto::renderer::detail {
namespace {
sk_sp<SkRuntimeEffect> compile(const std::string& source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  if (!result.effect) std::fprintf(stderr, "Compression Cleanup: %s\n", result.errorText.c_str());
  return std::move(result.effect);
}
// Decal edges read as transparent, so taps outside the source never pass the
// coverage test and the outer frame is never mistaken for a block edge.
sk_sp<SkShader> raw(const sk_sp<SkImage>& image) {
  return image ? image->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear))
               : nullptr;
}
sk_sp<SkImage> render(SkSurface& target, const sk_sp<SkImage>& like, const sk_sp<SkShader>& shader, SceneDrawMetrics& metrics) {
  if (!shader) return nullptr;
  auto surface = target.makeSurface(working_surface_info(like->width(), like->height()));
  if (!surface) return nullptr;
  ++metrics.effect_surface_allocations;
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(shader);
  surface->getCanvas()->drawPaint(paint); ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}
bool mapped(const core::EvaluatedEffect& effect, std::string_view property) {
  return std::ranges::any_of(effect.parameter_maps, [property](const auto& map) { return map.property == property; });
}
// Codecs quantize perceptually encoded YCbCr (BT.601, as JPEG), so every
// decision and correction happens there, premultiplied by coverage.
constexpr auto ycc_source = R"(
  float3 encodeTone(float3 v) {
    float3 a = abs(v);
    float3 e = mix(12.92 * a, 1.055 * pow(a, float3(1.0/2.4)) - 0.055, step(0.0031308, a));
    return sign(v) * e;
  }
  float3 decodeTone(float3 v) {
    float3 a = abs(v);
    float3 d = mix(a / 12.92, pow((a + 0.055) / 1.055, float3(2.4)), step(0.04045, a));
    return sign(v) * d;
  }
  float3 toYcc(float3 c) {
    float y = dot(c, float3(0.299, 0.587, 0.114));
    return float3(y, 0.564 * (c.b - y), 0.713 * (c.r - y));
  }
  float3 toRgb(float3 c) {
    return float3(c.x + 1.402 * c.z, c.x - 0.344136 * c.y - 0.714136 * c.z, c.x + 1.772 * c.y);
  }
)";
constexpr auto encode_source = R"(
  uniform shader inputImage;
  float4 main(float2 p) {
    float4 c = float4(inputImage.eval(p));
    // Alpha carries the light weight, so zero-alpha light is cleaned too.
    float w = lightWeight(c, 0.00001);
    return w > 0.0 ? float4(toYcc(encodeTone(c.rgb / w)) * w, w) : float4(0);
  }
)";
constexpr auto load_source = R"(
  uniform shader encoded;
  float4 load(float2 q) {
    float4 c = float4(encoded.eval(q));
    return c.a > 0.00001 ? float4(c.rgb / c.a, c.a) : float4(0);
  }
)";
// One axis of block-edge removal. Each pixel finds its nearest block edge in
// source pixels and reads four source pixels on each side of it. The step across
// the edge, minus the trend of the pixels beside it, is spread as a linear ramp
// over half a block on each side. Steps above Edge Threshold, or sides with
// texture (curvature), are real detail and stay.
constexpr auto deblock_source = R"(
  uniform shader threshold;
  uniform float2 origin; uniform float2 pitch; uniform float blockSize; uniform float2 axis;
  float4 main(float2 p) {
    float4 stored = float4(encoded.eval(p));
    float4 c = load(p);
    if (c.a <= 0.00001) return stored;
    float span = dot(pitch, axis);
    float s = dot(p - origin, axis) / span;
    float d = s - floor(s / blockSize + 0.5) * blockSize;
    float u = abs(d) / (0.5 * blockSize);
    if (u >= 1.0) return stored;
    float2 at = p - axis * (d * span), unit = axis * span;
    float4 p0 = load(at - 0.5 * unit), p1 = load(at - 1.5 * unit), p2 = load(at - 2.5 * unit), p3 = load(at - 3.5 * unit);
    float4 q0 = load(at + 0.5 * unit), q1 = load(at + 1.5 * unit), q2 = load(at + 2.5 * unit), q3 = load(at + 3.5 * unit);
    float coverage = min(min(min(p0.a, p1.a), min(p2.a, p3.a)), min(min(q0.a, q1.a), min(q2.a, q3.a)));
    if (coverage < 0.5) return stored;
    float t = max(threshold.eval(p).r, 0.0001);
    float3 delta = (q0.rgb - p0.rgb) - 0.5 * ((p0.rgb - p1.rgb) + (q1.rgb - q0.rgb));
    float3 activity = max(max(abs(p0.rgb - 2.0 * p1.rgb + p2.rgb), abs(p1.rgb - 2.0 * p2.rgb + p3.rgb)),
                          max(abs(q0.rgb - 2.0 * q1.rgb + q2.rgb), abs(q1.rgb - 2.0 * q2.rgb + q3.rgb)));
    float3 w = (1.0 - smoothstep(float3(t), float3(1.5 * t), abs(delta))) *
               (1.0 - smoothstep(float3(0.5 * t), float3(t), activity));
    return stored + float4((d < 0.0 ? 0.5 : -0.5) * (1.0 - u) * delta * w * c.a, 0.0);
  }
)";
// Dering averages similar neighbours (a sigma filter) where a strong edge is
// within four source pixels; Deband replaces a pixel by the mean of four
// rotated taps up to two blocks away while every tap is within six levels at 100%.
// The cleaned change is added to the full-precision source, so untouched
// pixels are returned exactly.
constexpr auto finish_source = R"(
  uniform shader source; uniform shader initial;
  uniform shader strength; uniform shader threshold; uniform shader dering; uniform shader deband;
  uniform float2 pitch; uniform float blockSize;
  float4 main(float2 p) {
    float4 o = float4(source.eval(p));
    float ow = lightWeight(o, 0.00001);
    if (ow <= 0.0) return o;
    float4 c = load(p);
    float t = max(threshold.eval(p).r, 0.0001);
    float3 v = c.rgb;
    float ring = clamp(dering.eval(p).r, 0.0, 1.0);
    if (ring > 0.0) {
      float lo = c.r, hi = c.r; float3 sum = float3(0); float total = 0.0;
      for (int j = -2; j <= 2; ++j) {
        for (int i = -2; i <= 2; ++i) {
          float4 n = load(p + float2(float(i), float(j)) * pitch);
          float present = step(0.5, n.a);
          lo = mix(lo, min(lo, n.r), present); hi = mix(hi, max(hi, n.r), present);
          float3 diff = abs(n.rgb - c.rgb);
          float w = present * (1.0 - smoothstep(0.25 * t, 0.5 * t, max(diff.r, max(diff.g, diff.b))));
          sum += n.rgb * w; total += w;
        }
      }
      for (int k = 0; k < 8; ++k) {
        float a = 0.78539816 * float(k);
        float4 n = load(p + 4.0 * float2(cos(a), sin(a)) * pitch);
        float present = step(0.5, n.a);
        lo = mix(lo, min(lo, n.r), present); hi = mix(hi, max(hi, n.r), present);
      }
      float nearEdge = smoothstep(t, 2.0 * t, hi - lo);
      if (total > 0.0) v = mix(v, sum / total, ring * nearEdge);
    }
    float band = clamp(deband.eval(p).r, 0.0, 1.0);
    if (band > 0.0) {
      float limit = band * 6.0 / 255.0;
      float a = 6.2831853 * fract(sin(dot(floor(p), float2(12.9898, 78.233))) * 43758.5453);
      for (int k = 1; k <= 3; ++k) {
        float2 dir = 2.0 * blockSize * float(k) / 3.0 * float2(cos(a), sin(a));
        float2 o1 = dir * pitch, o2 = float2(-dir.y, dir.x) * pitch;
        float4 n1 = load(p + o1), n2 = load(p - o1), n3 = load(p + o2), n4 = load(p - o2);
        float present = step(0.5, min(min(n1.a, n2.a), min(n3.a, n4.a)));
        float3 diff = max(max(abs(n1.rgb - v), abs(n2.rgb - v)), max(abs(n3.rgb - v), abs(n4.rgb - v)));
        float3 keep = 1.0 - (1.0 - step(float3(limit), diff)) * present;
        v = keep * v + (1.0 - keep) * 0.25 * (n1.rgb + n2.rgb + n3.rgb + n4.rgb);
        a += 1.3;
      }
    }
    float4 s = float4(initial.eval(p));
    float3 start = s.a > 0.00001 ? s.rgb / s.a : c.rgb;
    if (v == start) return o;
    float3 original = o.rgb / ow;
    float3 cleaned = decodeTone(toRgb(toYcc(encodeTone(original)) + (v - start)));
    float amount = clamp(strength.eval(p).r, 0.0, 1.0);
    return float4(mix(original, cleaned, amount) * ow, o.a);
  }
)";
} // namespace
CompressionGrid compression_grid(const core::DrawItem& item, core::Rect source_bounds) noexcept {
  CompressionGrid grid{source_bounds.x, source_bounds.y};
  const auto origin = item.image_pixels ? core::compression_block_origin(*item.image_pixels) : std::nullopt;
  if (!origin || source_bounds.empty()) return grid;
  grid.pitch_x = source_bounds.width / origin->width; grid.pitch_y = source_bounds.height / origin->height;
  grid.phase_x = origin->phase_x; grid.phase_y = origin->phase_y;
  return grid;
}
sk_sp<SkShader> compression_cleanup_shader(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, const CompressionGrid& grid, const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  if (!input) return nullptr;
  const auto& settings = effect.compression_cleanup;
  if (settings.strength <= 0 && !mapped(effect, "compression_cleanup.strength")) return raw(input);
  static const auto encode_runtime = compile(std::string(kLightAlphaSksl) + ycc_source + encode_source);
  static const auto deblock_runtime = compile(std::string(load_source) + deblock_source);
  static const auto finish_runtime = compile(std::string(kLightAlphaSksl) + ycc_source + load_source + finish_source);
  if (!encode_runtime || !deblock_runtime || !finish_runtime) return nullptr;
  const std::array pitch{float(grid.pitch_x * scale), float(grid.pitch_y * scale)};
  const std::array origin{
      float((grid.origin_x - bounds.x) * scale + (grid.phase_x + settings.offset_x) * pitch[0]),
      float((grid.origin_y - bounds.y) * scale + (grid.phase_y + settings.offset_y) * pitch[1])};
  const auto parameter = [&](std::string_view property, double base) {
    return effect_parameter(effect, property, base, bounds, scale);
  };
  const auto threshold = parameter("compression_cleanup.edge_threshold", settings.edge_threshold);
  if (!threshold) return nullptr;
  SkRuntimeShaderBuilder encode(encode_runtime);
  encode.child("inputImage") = raw(input);
  const auto initial = render(target, input, encode.makeShader(), metrics);
  if (!initial) return nullptr;
  // Horizontal then vertical, as a codec's in-loop deblocking filter.
  auto deblocked = initial;
  for (const std::array<float, 2> axis : {std::array{1.f, 0.f}, std::array{0.f, 1.f}}) {
    SkRuntimeShaderBuilder deblock(deblock_runtime);
    deblock.child("encoded") = raw(deblocked); deblock.child("threshold") = threshold;
    deblock.uniform("origin").set(origin.data(), 2); deblock.uniform("pitch").set(pitch.data(), 2);
    deblock.uniform("blockSize") = float(settings.block_size); deblock.uniform("axis").set(axis.data(), 2);
    deblocked = render(target, input, deblock.makeShader(), metrics);
    if (!deblocked) return nullptr;
  }
  SkRuntimeShaderBuilder finish(finish_runtime);
  finish.child("source") = raw(input); finish.child("initial") = raw(initial); finish.child("encoded") = raw(deblocked);
  finish.child("threshold") = threshold;
  constexpr std::array<std::pair<const char*, std::string_view>, 3> children{{
      {"strength", "compression_cleanup.strength"}, {"dering", "compression_cleanup.dering"},
      {"deband", "compression_cleanup.deband"}}};
  for (const auto& [name, property] : children) {
    const auto& spec = *std::ranges::find(core::kCompressionCleanupParameters, property,
        &core::CompressionCleanupParameter::property);
    auto child = parameter(property, settings.*spec.member);
    if (!child) return nullptr;
    finish.child(name) = std::move(child);
  }
  finish.uniform("pitch").set(pitch.data(), 2); finish.uniform("blockSize") = float(settings.block_size);
  return finish.makeShader();
}
} // namespace vecto::renderer::detail
