#include "skia_brush_texture.hpp"
#include "skia_brush_grain_sksl.hpp"
#include "vecto/core/brush_grain.hpp"
#include <cstdio>

#include "include/core/SkBlender.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "include/effects/SkRuntimeEffect.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <list>
#include <mutex>
#include <string>

namespace vecto::renderer::detail {
namespace {
constexpr int kLayers = 8;
// The arithmetic mirrors src/geometry/brush_texture.cpp. Field and parameter
// tables arrive normalized to [0, 1] so no image path can clamp them.
constexpr char kSource[] = R"(
  uniform shader field;
  uniform shader params;
  uniform shader image0; uniform shader image1; uniform shader image2; uniform shader image3;
  uniform shader image4; uniform shader image5; uniform shader image6; uniform shader image7;
  uniform float3x3 toField;
  uniform float4 fieldRect;
  uniform float2 fieldSize;
  uniform float4 fieldRange;
  uniform float frames;
  uniform float2 parameterSize;
  uniform float tileRange;
  uniform float halfRange;
  uniform int layerCount;
  uniform float4 leanShape;  // kBrushLeanPoint, kBrushLeanEdge, kBrushLeanBody, kBrushLeanReach
  uniform float leanFade;    // kBrushLeanFade
  uniform float seed;
  uniform float4 layerA[8];
  uniform float4 layerB[8];
  uniform float4 layerC[8];
  uniform float layerMovement[8];
  uniform float layerDeposit[8];
  uniform float layerSoftness[8];

)";
constexpr char kSourceMain[] = R"(
  float image(int i, float2 p) {
    if (i == 0) return image0.eval(p).r;
    if (i == 1) return image1.eval(p).r;
    if (i == 2) return image2.eval(p).r;
    if (i == 3) return image3.eval(p).r;
    if (i == 4) return image4.eval(p).r;
    if (i == 5) return image5.eval(p).r;
    if (i == 6) return image6.eval(p).r;
    return image7.eval(p).r;
  }
  float blendMask(float a, float b, float mode) {
    if (mode < 0.5) return a * b;
    if (mode < 1.5) return 1.0 - (1.0 - a) * (1.0 - b);
    if (mode < 2.5) return a < 0.5 ? 2.0 * a * b : 1.0 - 2.0 * (1.0 - a) * (1.0 - b);
    if (mode < 3.5) return max(0.0, a - b);
    if (mode < 4.5) return min(a, b);
    if (mode < 5.5) return max(a, b);
    if (mode < 6.5) return b <= 0.0 ? (a >= 1.0 ? 1.0 : 0.0) : 1.0 - min(1.0, (1.0 - a) / b);
    if (mode < 7.5) return max(0.0, a + b - 1.0);
    if (mode < 8.5) return b >= 1.0 ? (a <= 0.0 ? 0.0 : 1.0) : min(1.0, a / (1.0 - b));
    if (mode < 9.5) return min(1.0, a + b);
    if (mode < 10.5) return abs(a - b);
    if (mode < 11.5) return a + b - 2.0 * a * b;
    if (mode < 12.5) return b < 0.5 ? 2.0 * a * b : 1.0 - 2.0 * (1.0 - a) * (1.0 - b);
    if (mode < 13.5) {
      if (b <= 0.5) return a - (1.0 - 2.0 * b) * a * (1.0 - a);
      float d = a <= 0.25 ? ((16.0 * a - 12.0) * a + 4.0) * a : sqrt(a);
      return a + (2.0 * b - 1.0) * (d - a);
    }
    if (mode < 14.5) return clamp(a + 2.0 * b - 1.0, 0.0, 1.0);
    return b <= 0.0 ? (a > 0.0 ? 1.0 : 0.0) : min(1.0, a / b);
  }
  float grain(float v, float brightness, float contrast) {
    if (brightness == 0.0 && contrast == 0.0) return v;
    float k = contrast >= 0.0 ? 1.0 / max(0.001, 1.0 - contrast) : 1.0 + contrast;
    return clamp((v - 0.5) * k + 0.5 + brightness, 0.0, 1.0);
  }
  float4 texel(float2 t) { return field.eval(clamp(t, float2(0.0), fieldSize - 1.0) + 0.5); }
  float4 parameter(float f, float row) {
    return params.eval(float2(f - parameterSize.x * floor(f / parameterSize.x) + 0.5,
        row * parameterSize.y + floor(f / parameterSize.x) + 0.5));
  }
  half4 main(float2 p) {
    float2 q = (toField * float3(p, 1.0)).xy;
    float2 t = (q - fieldRect.xy) / fieldRect.zw - 0.5;
    float2 i0 = floor(t);
    float2 fr = t - i0;
    float4 a = texel(i0), b = texel(i0 + float2(1.0, 0.0)), c = texel(i0 + float2(0.0, 1.0)), d = texel(i0 + float2(1.0, 1.0));
    float4 v = mix(mix(a, b, fr.x), mix(c, d, fr.x), fr.y);
    // Texels on different stroke branches use the nearest texel, not a blend.
    float spread = (max(max(a.x, b.x), max(c.x, d.x)) - min(min(a.x, b.x), min(c.x, d.x))) * fieldRange.y;
    if (spread > 4.0 * max(fieldRect.z, fieldRect.w)) v = fr.y < 0.5 ? (fr.x < 0.5 ? a : b) : (fr.x < 0.5 ? c : d);
    float along = fieldRange.x + v.x * fieldRange.y;
    float across = fieldRange.z + v.y * fieldRange.w;
    float frame = clamp(v.z * (frames - 1.0), 0.0, frames - 1.0);
    float f0 = floor(frame);
    float f1 = min(f0 + 1.0, frames - 1.0);
    float4 shading = mix(parameter(f0, float(2*layerCount)), parameter(f1, float(2*layerCount)), frame-f0);
    float side = 2.0 * dot(float2(along, across), shading.gb * 2.0 - 1.0);
    float lift = 1.0 - clamp(0.5 + 0.5 * side, 0.0, 1.0);
    float alpha = 1.0;
    bool deposited = false;
    for (int i = 0; i < 8; ++i) {
      if (i < layerCount) {
        // Row 2i: tile, cosine, sine; row 2i+1: strength. Alpha stays 1 so
        // premultiplication can never scale the data.
        float4 pr = mix(parameter(f0, float(2*i)), parameter(f1, float(2*i)), frame-f0);
        float4 extra = mix(parameter(f0, float(2*i+1)), parameter(f1, float(2*i+1)), frame-f0);
        float strength = extra.r;
        float edge = abs(across) / max(extra.g * halfRange, 0.001);
        float pressure = extra.b;
        float tile = max(0.01, pr.x * tileRange);
        float cosine = pr.y * 2.0 - 1.0, sine = pr.z * 2.0 - 1.0;
        float2 xy = layerB[i].x > 0.5 ? q : float2(along * layerMovement[i], across);
        float2 r = float2(xy.x * cosine + xy.y * sine, -xy.x * sine + xy.y * cosine) / tile + layerC[i].xy;
        float value = layerA[i].x < 0.5
            ? image(i, float2(r.x * layerB[i].z, r.y * layerB[i].y * layerB[i].w))
            : procedural(layerA[i].x - 1.0, r, seed + float(i) * 311.7, edge, pressure);
        if (layerA[i].w > 0.5) value = 1.0 - value;
        value = grain(value, layerC[i].z, layerC[i].w);
        if (layerDeposit[i] > 0.5) {
          float squared = lift * lift;
          float tilt = layerDeposit[i] > 1.5 ? clamp(shading.r, 0.0, 1.0) : 0.0;
          float sharp = 0.1 + 6.4 * squared * squared * squared;
          float broad = 6.5 * squared * squared * squared + 3.0 * lift * (1.0-lift) * (1.0-lift);
          float contact = mix(0.3, mix(sharp, broad, clamp(layerSoftness[i], 0.0, 1.0)), tilt);
          float threshold = 1.0 - clamp(strength, 0.0, 1.0) * contact;
          if (layerSoftness[i] <= 0.0) value = clamp((value-threshold) * 128.0, 0.0, 1.0);
          else {
            float center = threshold + 1.0/256.0;
            float width = min(mix(1.0/128.0, 0.5, clamp(layerSoftness[i], 0.0, 1.0)),
                              2.0 * min(center, 1.0-center));
            float t = clamp((value-center) / max(width, 0.000001) + 0.5, 0.0, 1.0);
            value = center >= 1.0 ? 0.0 : (center <= 0.0 ? 1.0 : t*t*(3.0-2.0*t));
          }
          deposited = deposited || layerDeposit[i] > 1.5;
        } else value = mix(1.0, value, strength);
        alpha = mix(alpha, blendMask(alpha, value, layerA[i].y), layerA[i].z);
      }
    }
    float strength = clamp(shading.r, 0.0, 1.0);
    float threshold = 0.5 + strength * (0.49 - 3.04 * lift * lift * lift * lift);
    if (layerCount == 0) {
      // brush_lean_contact: no grain in the tip, so the lean shapes the contact.
      if (strength > 0.0) {
        float point = -mix(1.0 + leanShape.y, leanShape.x, strength);
        float firm = clamp((side - point) / (2.0 * leanShape.y) + 0.5, 0.0, 1.0);
        float reach = clamp(((side - point) / (1.0 - point) - leanShape.z) / (leanShape.w - leanShape.z), 0.0, 1.0);
        alpha = firm*firm*(3.0-2.0*firm) * (1.0 - leanFade * strength * reach*reach*(3.0-2.0*reach));
      }
    } else if (!deposited) alpha = (alpha-threshold) * (1.0 + 63.0*strength) + 0.5;
    return half4(half(clamp(alpha, 0.0, 1.0)));
  }
)";

const sk_sp<SkRuntimeEffect>& effect() {
  static const sk_sp<SkRuntimeEffect> runtime = [] {
    auto compiled = SkRuntimeEffect::MakeForShader(
        SkString((std::string(kSource) + kBrushGrainSksl + kSourceMain).c_str()));
    if (!compiled.effect) std::fprintf(stderr, "%s\n", compiled.errorText.c_str());
    return compiled.effect;
  }();
  return runtime;
}

sk_sp<SkImage> float_image(const std::vector<float>& data, int width, int height) {
  const auto info = SkImageInfo::Make(width, height, kRGBA_F32_SkColorType, kUnpremul_SkAlphaType);
  return SkImages::RasterFromPixmapCopy(SkPixmap(info, data.data(), std::size_t(width) * 16U));
}
}  // namespace

// Grain and tip images reach 2048² and every re-evaluation builds a new shader. A
// byte-bounded cache keyed by content keeps one SkImage per image, so Ganesh
// reuses its uploaded texture instead of copying and uploading per edit.
sk_sp<SkImage> brush_image(const core::BrushTextureImage& image) {
  constexpr std::size_t kBudget = 64U << 20U;
  struct Entry { std::uint64_t key; std::size_t bytes; sk_sp<SkImage> image; };
  static std::mutex mutex;
  static std::list<Entry> cache;  // most recently used first
  static std::size_t total{};
  const std::uint64_t key = image.pixels.hash() ^ (std::uint64_t(image.width) << 32U) ^ image.height;
  std::lock_guard lock(mutex);
  for (auto it = cache.begin(); it != cache.end(); ++it)
    if (it->key == key) { cache.splice(cache.begin(), cache, it); return cache.front().image; }
  const auto info = SkImageInfo::Make(int(image.width), int(image.height), kGray_8_SkColorType, kOpaque_SkAlphaType);
  auto pixels = SkImages::RasterFromPixmapCopy(SkPixmap(info, image.pixels.data(), image.width));
  if (!pixels) return nullptr;
  const std::size_t bytes = image.pixels.size();
  while (!cache.empty() && total + bytes > kBudget) { total -= cache.back().bytes; cache.pop_back(); }
  cache.push_front({key, bytes, pixels});
  total += bytes;
  return pixels;
}


sk_sp<SkShader> brush_texture_shader(const geometry::BrushTextureMask& mask) {
  const auto& runtime = effect();
  if (!runtime || (mask.layers.empty() && mask.shading.empty()) || mask.layers.size() > kLayers || mask.frames <= 0 ||
      mask.field_width <= 0 || mask.field_height <= 0) return nullptr;
  // Normalize field coordinates and tile sizes so every table value lies in [0, 1].
  std::array<float, 4> low{1e30f, 1e30f, 0, 0}, high{-1e30f, -1e30f, 0, 0};
  for (std::size_t i = 0; i < mask.field.size(); i += 4)
    for (std::size_t c = 0; c < 2; ++c) { low[c] = std::min(low[c], mask.field[i + c]); high[c] = std::max(high[c], mask.field[i + c]); }
  const float along = std::max(1e-6f, high[0] - low[0]), across = std::max(1e-6f, high[1] - low[1]);
  const float frames = float(std::max(1, mask.frames - 1));
  std::vector<float> field(mask.field.size());
  for (std::size_t i = 0; i < mask.field.size(); i += 4) {
    field[i] = (mask.field[i] - low[0]) / along;
    field[i + 1] = (mask.field[i + 1] - low[1]) / across;
    field[i + 2] = mask.field[i + 2] / frames;
    field[i + 3] = 1;
  }
  float tile_range = 1e-6f;
  for (std::size_t i = 0; i < mask.parameters.size(); i += 4) tile_range = std::max(tile_range, mask.parameters[i]);
  float half_range = 1e-6f;
  for (const float half : mask.half_widths) half_range = std::max(half_range, half);
  // Two rows per layer, every texel opaque: (tile, cosine, sine, 1) then (strength, half-width, pressure, 1).
  const std::size_t frame_count = std::size_t(mask.frames);
  const std::size_t columns = std::min<std::size_t>(2048, frame_count), rows = (frame_count+columns-1)/columns;
  const auto param_offset = [&](std::size_t row, std::size_t frame) { return ((row*rows+frame/columns)*columns+frame%columns)*4; };
  std::vector<float> params((mask.layers.size()*2+1)*rows*columns*4, 0.f);
  for (std::size_t l = 0; l < mask.layers.size(); ++l) for (std::size_t f = 0; f < frame_count; ++f) {
    const float* source = &mask.parameters[(l * frame_count + f) * 4];
    float* geometry = &params[param_offset(2*l, f)];
    float* strength = &params[param_offset(2*l+1, f)];
    geometry[0] = source[0] / tile_range; geometry[1] = source[1] * .5f + .5f; geometry[2] = source[2] * .5f + .5f; geometry[3] = 1;
    strength[0] = source[3]; strength[3] = 1;
    strength[1] = f < mask.half_widths.size() ? mask.half_widths[f] / half_range : 0.f;
    strength[2] = f < mask.pressures.size() ? mask.pressures[f] : .55f;
  }
  for (std::size_t f = 0; f < frame_count; ++f) {
    float* shading = &params[param_offset(mask.layers.size()*2, f)];
    const auto value = f < mask.shading.size() ? mask.shading[f] : std::array<float,3>{};
    shading[0]=value[0]; shading[1]=value[1]*.5F+.5F; shading[2]=value[2]*.5F+.5F; shading[3]=1;
  }
  const auto field_image = float_image(field, mask.field_width, mask.field_height);
  const auto params_image = float_image(params, int(columns), int((mask.layers.size()*2+1)*rows));
  if (!field_image || !params_image) return nullptr;
  SkRuntimeShaderBuilder builder(runtime);
  const SkSamplingOptions nearest(SkFilterMode::kNearest);
  builder.child("field") = field_image->makeShader(SkTileMode::kClamp, SkTileMode::kClamp, nearest);
  builder.child("params") = params_image->makeShader(SkTileMode::kClamp, SkTileMode::kClamp, nearest);
  std::array<float, kLayers * 4> layer_a{}, layer_b{}, layer_c{};
  std::array<float, kLayers> layer_movement{}, layer_deposit{}, layer_softness{};
  for (std::size_t i = 0; i < mask.layers.size(); ++i) {
    const auto& layer = mask.layers[i];
    const bool image = !layer.image.pixels.empty();
    layer_a[i * 4] = image ? 0.f : float(layer.procedural) + 1.f;
    layer_a[i * 4 + 1] = float(layer.blend);
    layer_a[i * 4 + 2] = float(layer.opacity);
    layer_a[i * 4 + 3] = layer.invert ? 1.f : 0.f;
    layer_b[i * 4] = layer.space == core::BrushMappingSpace::canvas ? 1.f : 0.f;
    layer_b[i * 4 + 1] = image && layer.lock_aspect ? float(layer.image.width) / float(layer.image.height) : 1.f;
    layer_b[i * 4 + 2] = float(layer.image.width);
    layer_b[i * 4 + 3] = float(layer.image.height);
    if (i * 2 + 1 < mask.offsets.size()) { layer_c[i * 4] = mask.offsets[i * 2]; layer_c[i * 4 + 1] = mask.offsets[i * 2 + 1]; }
    layer_c[i * 4 + 2] = float(layer.brightness);
    layer_c[i * 4 + 3] = float(layer.contrast);
    layer_movement[i] = layer.space == core::BrushMappingSpace::along_stroke ? float(std::clamp(layer.movement, 0., 1.)) : 1.f;
    layer_deposit[i] = layer.deposition ? (layer.space == core::BrushMappingSpace::tip ? 2.f : 1.f) : 0.f;
    layer_softness[i] = float(layer.deposition_softness);
    const std::string name = "image" + std::to_string(i);
    if (image) {
      const auto pixels = brush_image(layer.image);
      if (!pixels) return nullptr;
      builder.child(name.c_str()) = pixels->makeShader(SkTileMode::kRepeat, SkTileMode::kRepeat, SkSamplingOptions(SkFilterMode::kLinear));
    }
  }
  const auto& m = mask.to_field;
  const std::array<float, 9> to_field{float(m.a), float(m.b), 0, float(m.c), float(m.d), 0, float(m.tx), float(m.ty), 1};
  builder.uniform("toField").set(to_field.data(), 9);
  builder.uniform("fieldRect") = SkV4{float(mask.field_bounds.x), float(mask.field_bounds.y),
      float(mask.field_bounds.width / mask.field_width), float(mask.field_bounds.height / mask.field_height)};
  builder.uniform("fieldSize") = SkV2{float(mask.field_width), float(mask.field_height)};
  builder.uniform("fieldRange") = SkV4{low[0], along, low[1], across};
  builder.uniform("frames") = float(mask.frames);
  builder.uniform("parameterSize") = SkV2{float(columns), float(rows)};
  builder.uniform("tileRange") = tile_range;
  builder.uniform("halfRange") = half_range;
  builder.uniform("layerCount") = int(mask.layers.size());
  builder.uniform("leanShape") = SkV4{float(core::kBrushLeanPoint), float(core::kBrushLeanEdge),
                                      float(core::kBrushLeanBody), float(core::kBrushLeanReach)};
  builder.uniform("leanFade") = float(core::kBrushLeanFade);
  builder.uniform("seed") = float(std::fmod(mask.seed, 1024.)) * 17.13f;
  builder.uniform("layerA").set(layer_a.data(), int(layer_a.size()));
  builder.uniform("layerB").set(layer_b.data(), int(layer_b.size()));
  builder.uniform("layerC").set(layer_c.data(), int(layer_c.size()));
  builder.uniform("layerMovement").set(layer_movement.data(), int(layer_movement.size()));
  builder.uniform("layerDeposit").set(layer_deposit.data(), int(layer_deposit.size()));
  builder.uniform("layerSoftness").set(layer_softness.data(), int(layer_softness.size()));
  return builder.makeShader();
}

namespace {
// Mirrors core::brush_grain_buildup: the mask's alpha is contact, the marks' alpha
// is the coverage that fills it, and the marks keep their premultiplied color.
sk_sp<SkBlender> buildup_blender() {
  static const sk_sp<SkBlender> blender = [] {
    auto compiled = SkRuntimeEffect::MakeForBlender(SkString(R"(
      half4 main(half4 src, half4 dst) {
        half contact = src.a;
        half coverage = dst.a;
        if (contact <= 0 || coverage <= 0) return half4(0);
        if (contact >= 1) return dst;
        half bounded = min(coverage, 255.0 / 256.0);
        return dst * ((1 - pow(1 - bounded, contact)) / bounded);
      })"));
    if (!compiled.effect) std::fprintf(stderr, "%s\n", compiled.errorText.c_str());
    return compiled.effect ? compiled.effect->makeBlender(nullptr) : nullptr;
  }();
  return blender;
}
}  // namespace

void apply_brush_texture(SkCanvas& canvas, const sk_sp<SkShader>& mask, const SkRect& bounds, bool buildup) {
  if (!mask) return;
  SkPaint paint;
  paint.setShader(mask);
  const auto blender = buildup ? buildup_blender() : nullptr;
  if (blender) paint.setBlender(blender);
  else paint.setBlendMode(SkBlendMode::kDstIn);
  canvas.drawRect(bounds, paint);
}
}  // namespace vecto::renderer::detail
