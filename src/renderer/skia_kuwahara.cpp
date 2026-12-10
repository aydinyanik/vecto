#include "skia_kuwahara.hpp"
#include "skia_flow_analysis.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <string>

namespace vecto::renderer::detail {
namespace {
sk_sp<SkRuntimeEffect> compile(const std::string& source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  if (!result.effect) std::fprintf(stderr, "Kuwahara: %s\n", result.errorText.c_str());
  return std::move(result.effect);
}
sk_sp<SkShader> raw(const sk_sp<SkImage>& image, float scale = 1) {
  const auto matrix = SkMatrix::Scale(scale, scale);
  return image ? image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
      SkSamplingOptions(SkFilterMode::kLinear), &matrix) : nullptr;
}
sk_sp<SkImage> render(SkSurface& target, const sk_sp<SkShader>& shader, SceneDrawMetrics& metrics, int width, int height) {
  if (!shader) return nullptr;
  auto surface = target.makeSurface(working_surface_info(width, height));
  if (!surface) return nullptr;
  ++metrics.effect_surface_allocations;
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(shader);
  surface->getCanvas()->drawPaint(paint); ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}
bool mapped(const core::EvaluatedEffect& effect, std::string_view property) {
  return std::ranges::any_of(effect.parameter_maps, [property](const auto& map) { return map.property == property; });
}
constexpr auto smooth_source = R"(
  uniform shader tensorImage; uniform shader smoothing; uniform shader coarseTensor;
  uniform float2 axis; uniform int tapLimit; uniform int hasCoarse;
  float4 main(float2 p) {
    float sigma = max(0, smoothing.eval(p).r);
    float3 tensor = float3(tensorImage.eval(p).rgb);
    if (sigma >= 0.05) {
      float taps = min(float(tapLimit), ceil(3*sigma));
      float3 sum = float3(0); float total = 0;
      for (int i = -8; i <= 8; ++i) {
        if (abs(float(i)) > taps) continue;
        float offset = float(i) * 3*sigma / taps;
        float weight = exp(-0.5 * offset*offset / (sigma*sigma));
        sum += float3(tensorImage.eval(p + axis*offset).rgb) * weight;
        total += weight;
      }
      tensor = sum / total;
    }
    if (hasCoarse != 0) {
      float trace = tensor.x + tensor.y;
      float coherence = clamp(length(float2(tensor.x-tensor.y,2*tensor.z)) / max(trace,0.000001),0,1);
      // Coarse gradients span twice the distance: normalize their tensor by four.
      float weight = 0.75 * (1-coherence) / (1+64*trace);
      tensor = mix(tensor, float3(coarseTensor.eval(p).rgb)*0.25, weight);
    }
    return float4(tensor, 1);
  }
)";
// Sparse taps spaced wider than a pixel would skip the detail between them and
// replicate it on the tap lattice. Like mipmapping, each tap instead reads a
// box-filtered pyramid level whose texels span the tap spacing, blending the
// two nearest levels so animated radii change smoothly. Level 0 is the input.
constexpr auto prefilter_source = R"(
  uniform shader inputImage;
  uniform shader level1; uniform shader level2; uniform shader level3; uniform shader level4; uniform shader level5;
  uniform int levelCount;
  float4 pyramidLevel(int index, float2 p) {
    if (index == 1) return float4(level1.eval(p));
    if (index == 2) return float4(level2.eval(p));
    if (index == 3) return float4(level3.eval(p));
    if (index == 4) return float4(level4.eval(p));
    if (index == 5) return float4(level5.eval(p));
    return float4(inputImage.eval(p));
  }
  float prefilterLod(float spacing) { return clamp(log2(max(spacing, 1)), 0, float(levelCount - 1)); }
  float4 prefiltered(float2 p, float lod) {
    int index = int(floor(lod)); float blend = lod - float(index);
    float4 color = pyramidLevel(index, p);
    return blend > 0.001 ? mix(color, pyramidLevel(index + 1, p), blend) : color;
  }
)";
// Eight overlapping polynomial sectors over a Gaussian-weighted ellipse. The
// smoothed tensor's minor eigenvector follows edges; low-variance sector means
// smooth texture without averaging across those edges (Kyprianidis et al.).
constexpr auto filter_source = R"(
  uniform shader tensorImage;
  uniform shader radius; uniform shader anisotropy; uniform shader sharpness;
  uniform int tapLimit;
  float4 main(float2 p) {
    float4 original = float4(inputImage.eval(p));
    float r = max(0, radius.eval(p).r);
    float ow = lightWeight(original, 0.00001);
    if (r < 0.001 || ow <= 0.0) return original;
    float strength = clamp(anisotropy.eval(p).r, 0, 1);
    float3 t = float3(tensorImage.eval(p).rgb);
    float discriminant = length(float2(t.x - t.y, 2*t.z));
    float coherence = clamp(discriminant / max(t.x + t.y, 0.000001), 0, 1);
    float angle = discriminant > 0.000001 ? 0.5 * atan(2*t.z, t.x - t.y) : 0;
    float2 major = float2(-sin(angle), cos(angle));
    float2 minor = float2(-major.y, major.x);
    float stretch = 1 + strength*coherence;
    float taps = min(float(tapLimit), max(1, ceil(r)));
    // Area-preserving ellipse: r/taps is the geometric mean of its axis spacings.
    float lod = prefilterLod(r / taps);
    float3 colors[8]; float3 means[8]; float3 squares[8]; float weights[8];
    for (int k = 0; k < 8; ++k) {
      colors[k] = float3(0); means[k] = float3(0); squares[k] = float3(0); weights[k] = 0;
    }
    for (int y = -8; y <= 8; ++y) {
      if (abs(float(y)) > taps) continue;
      for (int x = -8; x <= 8; ++x) {
        if (abs(float(x)) > taps) continue;
        float2 d = float2(float(x), float(y)) / taps;
        float distance2 = dot(d,d);
        if (distance2 > 1) continue;
        float2 offset = r * (major*d.x*stretch + minor*d.y/stretch);
        float4 sampleColor = prefiltered(p + offset, lod);
        float sw = lightWeight(sampleColor, 0.00001);
        if (sw <= 0.0) continue;
        float3 rgb = sampleColor.rgb / sw;
        float3 bounded = rgb / (1 + abs(rgb));
        float kernel[8]; float normalization = 0; float2 sector = d;
        for (int k = 0; k < 8; ++k) {
          float polynomial = max(0, 0.5 + sector.x - 2*sector.y*sector.y);
          kernel[k] = polynomial*polynomial; normalization += kernel[k];
          sector = 0.70710678 * float2(sector.x + sector.y, sector.y - sector.x);
        }
        float radial = exp(-3.125*distance2) * sw / max(normalization,0.000001);
        for (int k = 0; k < 8; ++k) {
          float weight = kernel[k]*radial;
          colors[k] += rgb*weight; means[k] += bounded*weight;
          squares[k] += bounded*bounded*weight; weights[k] += weight;
        }
      }
    }
    float q = clamp(sharpness.eval(p).r,1,16);
    float3 color = float3(0); float total = 0;
    for (int k = 0; k < 8; ++k) {
      float w = max(weights[k],0.000001);
      float3 mean = means[k]/w;
      float3 variance = max(float3(0), squares[k]/w - mean*mean);
      float confidence = 1 / (1 + pow(255*dot(variance,float3(1)), 0.5*q));
      color += colors[k]/w * confidence; total += confidence;
    }
    return float4(color / max(total,1e-30) * ow, original.a);
  }
)";
// Classic Kuwahara chooses the mean of the least variable of four overlapping
// square quadrants. Axes belong to both neighboring quadrants, including center.
constexpr auto classic_source = R"(
  uniform shader radius; uniform int tapLimit;
  float4 main(float2 p) {
    float4 original = float4(inputImage.eval(p));
    float r = max(0,radius.eval(p).r);
    float ow = lightWeight(original, 0.00001);
    if (r < 0.001 || ow <= 0.0) return original;
    float taps = min(float(tapLimit),max(1,ceil(r)));
    float lod = prefilterLod(r/taps);
    float3 colors[4]; float3 means[4]; float3 squares[4]; float weights[4];
    for (int k = 0; k < 4; ++k) {
      colors[k] = float3(0); means[k] = float3(0); squares[k] = float3(0); weights[k] = 0;
    }
    for (int y = -8; y <= 8; ++y) {
      if (abs(float(y)) > taps) continue;
      for (int x = -8; x <= 8; ++x) {
        if (abs(float(x)) > taps) continue;
        float4 sampleColor = prefiltered(p + r*float2(float(x),float(y))/taps, lod);
        float sw = lightWeight(sampleColor, 0.00001);
        if (sw <= 0.0) continue;
        float3 rgb = sampleColor.rgb / sw;
        float3 bounded = rgb / (1+abs(rgb));
        for (int k = 0; k < 4; ++k) {
          if ((k == 0 || k == 2) ? x > 0 : x < 0) continue;
          if (k < 2 ? y > 0 : y < 0) continue;
          colors[k] += rgb*sw; means[k] += bounded*sw;
          squares[k] += bounded*bounded*sw; weights[k] += sw;
        }
      }
    }
    float best = 1e20; float3 color = original.rgb / ow;
    for (int k = 0; k < 4; ++k) {
      if (weights[k] <= 0.000001) continue;
      float3 mean = means[k]/weights[k];
      float variance = dot(max(float3(0),squares[k]/weights[k]-mean*mean),float3(1));
      if (variance < best) { best = variance; color = colors[k]/weights[k]; }
    }
    return float4(color*ow,original.a);
  }
)";
// Coarse-to-fine propagation favors broad, low-variance regions. Fine edges and
// their coherent orientations retain more source detail. Alpha is never propagated.
constexpr auto propagate_source = R"(
  uniform shader inputImage; uniform shader coarseImage; uniform shader tensorImage; uniform shader radius;
  float4 main(float2 p) {
    float4 fine = float4(inputImage.eval(p)), coarse = float4(coarseImage.eval(p));
    float r = max(0,radius.eval(p).r);
    float fw = lightWeight(fine, 0.00001), cw = lightWeight(coarse, 0.00001);
    if (r < 0.001 || fw <= 0.0 || cw <= 0.0) return fine;
    float3 mean = float3(0), squares = float3(0); float total = 0;
    for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
      float4 c = float4(inputImage.eval(p+float2(float(x),float(y))));
      float w = lightWeight(c, 0.00001);
      if (w <= 0.0) continue;
      float3 rgb = c.rgb/w; float3 bounded = rgb/(1+abs(rgb));
      mean += bounded*w; squares += bounded*bounded*w; total += w;
    }
    mean /= max(total,0.000001);
    float variance = dot(max(float3(0),squares/max(total,0.000001)-mean*mean),float3(1));
    float3 t = float3(tensorImage.eval(p).rgb);
    float coherence = clamp(length(float2(t.x-t.y,2*t.z))/max(t.x+t.y,0.000001),0,1);
    float weight = 0.8*(1-0.65*coherence)/(1+64*variance)*min(r,1);
    return float4(mix(fine.rgb/fw,coarse.rgb/cw,weight)*fw,fine.a);
  }
)";
// The widest pixel tap spacing any pixel can use: radii above the tap limit
// spread a fixed tap count, so only they need prefiltered levels.
double tap_spacing(const core::EvaluatedEffect& effect, double kernel_scale, int taps) {
  double radius = effect.kuwahara.radius;
  for (const auto& map : effect.parameter_maps) if (map.property == "kuwahara.radius")
    radius = std::max({radius, map.minimum, map.maximum, map.support_maximum});
  return radius * kernel_scale / taps;
}
bool bind_prefilter(SkSurface& target, SkRuntimeShaderBuilder& builder, const sk_sp<SkImage>& input,
    double spacing, SceneDrawMetrics& metrics) {
  builder.child("inputImage") = raw(input);
  constexpr std::array names{"level1", "level2", "level3", "level4", "level5"};
  auto level = input; int count = 1;
  for (std::size_t i = 0; i < names.size(); ++i) {
    if (level && double(1 << i) < spacing && std::min(level->width(), level->height()) > 1) {
      level = render(target, raw(level, 0.5f), metrics, (level->width()+1)/2, (level->height()+1)/2);
      if (!level) return false;
      ++count;
    } else level = nullptr;
    builder.child(names[i]) = level ? raw(level, float(2 << i)) : SkShaders::Color(SK_ColorTRANSPARENT);
  }
  builder.uniform("levelCount") = count;
  return true;
}
sk_sp<SkImage> structure_tensor(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, double map_scale, double kernel_scale, int taps, const sk_sp<SkImage>& input,
    const sk_sp<SkImage>& coarse, SceneDrawMetrics& metrics) {
  const auto tensor_runtime = image_structure_tensor_runtime();
  static const auto smooth_runtime = compile(smooth_source);
  if (!tensor_runtime || !smooth_runtime) return nullptr;
  SkRuntimeShaderBuilder tensor_builder(tensor_runtime);
  tensor_builder.child("inputImage") = raw(input);
  auto tensor = render(target, tensor_builder.makeShader(), metrics, input->width(), input->height());
  const auto smoothing = effect_parameter(effect, "kuwahara.smoothing", effect.kuwahara.smoothing, bounds, map_scale, kernel_scale);
  if (!tensor || !smoothing) return nullptr;
  for (int axis = 0; axis < 2; ++axis) {
    SkRuntimeShaderBuilder builder(smooth_runtime);
    builder.child("tensorImage") = raw(tensor); builder.child("smoothing") = smoothing;
    builder.child("coarseTensor") = coarse ? raw(coarse, 2) : raw(tensor);
    builder.uniform("hasCoarse") = coarse && axis == 1 ? 1 : 0;
    builder.uniform("axis") = SkV2{axis == 0 ? 1.f : 0.f, axis == 1 ? 1.f : 0.f};
    builder.uniform("tapLimit") = taps;
    tensor = render(target, builder.makeShader(), metrics, input->width(), input->height());
    if (!tensor) return nullptr;
  }
  return tensor;
}
sk_sp<SkShader> sector_filter(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds,
    double map_scale, double kernel_scale, int taps, const sk_sp<SkImage>& input, const sk_sp<SkImage>& tensor,
    SceneDrawMetrics& metrics) {
  static const auto filter_runtime = compile(std::string(kLightAlphaSksl) + prefilter_source + filter_source);
  if (!filter_runtime) return nullptr;
  SkRuntimeShaderBuilder builder(filter_runtime);
  if (!bind_prefilter(target, builder, input, tap_spacing(effect, kernel_scale, taps), metrics)) return nullptr;
  builder.child("tensorImage") = raw(tensor);
  builder.uniform("tapLimit") = taps;
  constexpr std::array names{"radius", "anisotropy", "sharpness"};
  for (std::size_t i = 0; i < names.size(); ++i) {
    const auto& field = core::kKuwaharaParameters[i];
    auto parameter = effect_parameter(effect, field.property, effect.kuwahara.*field.member, bounds, map_scale, i == 0 ? kernel_scale : 1);
    if (!parameter) return nullptr;
    builder.child(names[i]) = std::move(parameter);
  }
  return builder.makeShader();
}
sk_sp<SkShader> multiscale_filter(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds,
    double scale, int taps, const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  static const auto propagate_runtime = compile(std::string(kLightAlphaSksl) + propagate_source);
  if (!propagate_runtime) return nullptr;
  // At most three low-pass pyramid levels (two during interaction), sharing the
  // effect's bounded ROI. A level's kernel retains its pixel radius, while Field
  // coordinates follow its smaller raster scale: coarse levels cover wider strokes.
  std::array<sk_sp<SkImage>, 3> sources{input};
  const int limit = taps == 4 ? 2 : 3; int levels = 1;
  while (levels < limit && std::min(sources[levels-1]->width(), sources[levels-1]->height()) > 4) {
    const auto& previous = sources[levels-1];
    sources[levels] = render(target, raw(previous, 0.5f), metrics, (previous->width()+1)/2, (previous->height()+1)/2);
    if (!sources[levels]) return nullptr;
    ++levels;
  }
  sk_sp<SkImage> coarse_color, coarse_tensor;
  for (int level = levels-1; level >= 0; --level) {
    const auto& source = sources[level]; const double map_scale = scale / double(1 << level);
    auto tensor = structure_tensor(target, effect, bounds, map_scale, scale, taps, source, coarse_tensor, metrics);
    if (!tensor) return nullptr;
    auto filtered_input = source;
    if (coarse_color) {
      SkRuntimeShaderBuilder builder(propagate_runtime);
      builder.child("inputImage") = raw(source); builder.child("coarseImage") = raw(coarse_color, 2);
      builder.child("tensorImage") = raw(tensor);
      auto radius = effect_parameter(effect, "kuwahara.radius", effect.kuwahara.radius, bounds, map_scale, scale);
      if (!radius) return nullptr;
      builder.child("radius") = std::move(radius);
      filtered_input = render(target, builder.makeShader(), metrics, source->width(), source->height());
      if (!filtered_input) return nullptr;
    }
    auto shader = sector_filter(target, effect, bounds, map_scale, scale, taps, filtered_input, tensor, metrics);
    if (level == 0) return shader;
    coarse_color = render(target, shader, metrics, source->width(), source->height());
    if (!coarse_color) return nullptr;
    coarse_tensor = std::move(tensor);
  }
  return nullptr;
}
}
sk_sp<SkShader> kuwahara_shader(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& input,
    SceneDrawMetrics& metrics) {
  if (!input) return nullptr;
  if (effect.kuwahara.radius == 0 && !mapped(effect, "kuwahara.radius")) return raw(input);
  const int taps = quality == core::EvaluationQuality::interactive ? 4 :
      quality == core::EvaluationQuality::preview ? 6 : 8;
  switch (effect.kuwahara.mode) {
    case core::KuwaharaMode::classic: {
      static const auto runtime = compile(std::string(kLightAlphaSksl) + prefilter_source + classic_source);
      if (!runtime) return nullptr;
      SkRuntimeShaderBuilder builder(runtime);
      if (!bind_prefilter(target, builder, input, tap_spacing(effect, scale, taps), metrics)) return nullptr;
      auto radius = effect_parameter(effect, "kuwahara.radius", effect.kuwahara.radius, bounds, scale, scale);
      if (!radius) return nullptr;
      builder.child("radius") = std::move(radius); builder.uniform("tapLimit") = taps;
      return builder.makeShader();
    }
    case core::KuwaharaMode::anisotropic: {
      const auto tensor = structure_tensor(target, effect, bounds, scale, scale, taps, input, {}, metrics);
      return tensor ? sector_filter(target, effect, bounds, scale, scale, taps, input, tensor, metrics) : nullptr;
    }
    case core::KuwaharaMode::multi_scale:
      return multiscale_filter(target, effect, bounds, scale, taps, input, metrics);
  }
  return nullptr;
}
} // namespace vecto::renderer::detail
