#include "skia_paint_mix_coverage.hpp"
#include "skia_f16_sksl.hpp"
#include "vecto/core/brush_grain.hpp"
#include "vecto/core/half_float.hpp"
#include "include/core/SkM44.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace vecto::renderer::paint_mix {
namespace {

// core::PaintLayerStroke::render_once for one dab, pixel for pixel: the row span
// (the tip's box, or the unit ellipse), the round falloff table or the shaped
// distance, then the tip textures (paint_texture_value, brush_grain_deposition,
// brush_mask_blend and brush_contact_shading).
constexpr char kCoverage[] = R"(
  uniform shader tipDistance; uniform shader tipImage; uniform shader selection;
  uniform shader tex0; uniform shader tex1; uniform shader tex2; uniform shader tex3;
  uniform shader aux0; uniform shader aux1; uniform shader aux2; uniform shader aux3;
  uniform float2 center; uniform float4 axes; uniform float4 box; uniform float3 quadratic;
  uniform float4 dab;    // radius, hardness, flow, ceiling
  uniform float falloffSteps;
  uniform float4 modes;  // tip (0 round, 1 distance, 2 image), shaped, aliased, textured
  uniform float4 shape;  // isotropic scale, depth, soft, texels
  uniform float4 image;  // tip bounds x, y and texels per unit x, y
  uniform float3 tipSize;  // image width, height; distance texel origin
  uniform float ringed; uniform float rings[8];
  uniform float3 shading; uniform float pressure;
  uniform float4 leanShape;  // kBrushLeanPoint, kBrushLeanEdge, kBrushLeanBody, kBrushLeanReach
  uniform float leanFade;    // kBrushLeanFade
  uniform float heightEdge;  // kBrushHeightEdge
  uniform float2 selectionOrigin; uniform float2 selectionSize; uniform float selected;
  uniform float layerCount;
  // Per layer: s and t as (u slope, v slope, texel fraction, wrapped texel), the
  // level's size and value range, the same for crayon's aux texture, then
  // (kind, invert, deposition, blend), (opacity, brightness, contrast, strength)
  // and (deposition softness, aux present, image, Height blend).
  uniform float4 layerS[4]; uniform float4 layerT[4]; uniform float4 layerSize[4];
  uniform float4 auxS[4]; uniform float4 auxT[4]; uniform float4 auxSize[4];
  uniform float4 layerKind[4]; uniform float4 layerAmount[4]; uniform float4 layerExtra[4];

  float texel(int i, bool aux, float2 c) {
    if (aux) {
      if (i == 0) return aux0.eval(c).a;
      if (i == 1) return aux1.eval(c).a;
      if (i == 2) return aux2.eval(c).a;
      return aux3.eval(c).a;
    }
    if (i == 0) return tex0.eval(c).a;
    if (i == 1) return tex1.eval(c).a;
    if (i == 2) return tex2.eval(c).a;
    return tex3.eval(c).a;
  }
  // PaintTextureSource::sample: bilinear, wrapping the power-of-two level.
  float sampleTexture(int i, bool aux, float4 S, float4 T, float4 size, float u, float v) {
    float fx = u * S.x + v * S.y + S.z, fy = u * T.x + v * T.y + T.z;
    float ix = floor(fx), iy = floor(fy);
    float tx = fx - ix, ty = fy - iy;
    float x0 = mod(ix + S.w, size.x) + .5, x1 = mod(ix + S.w + 1, size.x) + .5;
    float y0 = mod(iy + T.w, size.y) + .5, y1 = mod(iy + T.w + 1, size.y) + .5;
    float a = texel(i, aux, float2(x0, y0)), b = texel(i, aux, float2(x1, y0));
    float c = texel(i, aux, float2(x0, y1)), d = texel(i, aux, float2(x1, y1));
    float top = a + (b - a) * tx, bottom = c + (d - c) * tx;
    return size.z + (size.w - size.z) * (top + (bottom - top) * ty);
  }
  float smoothSpan(float low, float inverseSpan, float x) {
    float t = clamp((x - low) * inverseSpan, 0, 1);
    return t * t * (3 - 2 * t);
  }
  float grainValue(float value, float brightness, float contrast) {
    if (brightness == 0 && contrast == 0) return value;
    float k = contrast >= 0 ? 1 / max(1e-3, 1 - contrast) : 1 + contrast;
    return clamp((value - .5) * k + .5 + brightness, 0, 1);
  }
  float textureValue(int i, float4 S, float4 T, float4 size, float4 AS, float4 AT, float4 asize, float4 kind,
                     float4 amount, float4 extra, float u, float v, float edge) {
    float h = sampleTexture(i, false, S, T, size, u, v);
    float value = h;
    if (extra.z <= 0) {
      float fray = smoothSpan(.35, 1 / .55, edge), press = (.55 - pressure) * .25;
      if (kind.x == 1) {
        value = smoothSpan(.2 + .1 * fray + .5 * press, 1 / .12, h);
      } else if (kind.x == 2) {
        value = smoothSpan(.18 + .1 * fray, 1 / .24, h);
      } else if (kind.x == 6) {
        float drift = extra.y > 0 ? sampleTexture(i, true, AS, AT, asize, u, v) : 0;
        value = smoothSpan(.31 + .3 * smoothSpan(.5, 2, edge) + drift + press, 1 / .06, h);
      }
    }
    return grainValue(kind.y > 0 ? 1 - value : value, amount.y, amount.z);
  }
  float deposition(float height, float load, float side, float tilt, float softness) {
    float lift = 1 - clamp(.5 + .5 * side, 0, 1);
    float squared = lift * lift;
    float sharp = .1 + 6.4 * squared * squared * squared;
    float broad = 6.5 * squared * squared * squared + 3 * lift * (1 - lift) * (1 - lift);
    float profile = sharp + (broad - sharp) * clamp(softness, 0, 1);
    float contact = .3 + (profile - .3) * clamp(tilt, 0, 1);
    float threshold = 1 - clamp(load, 0, 1) * contact;
    if (softness <= 0) return clamp((height - threshold) * 128, 0, 1);
    float middle = threshold + 1.0 / 256;
    if (middle >= 1) return 0;
    if (middle <= 0) return 1;
    float width = min(1.0 / 128 + (.5 - 1.0 / 128) * clamp(softness, 0, 1), 2 * min(middle, 1 - middle));
    float t = clamp((height - middle) / width + .5, 0, 1);
    return t * t * (3 - 2 * t);
  }
  float maskBlend(float a, float b, float mode) {
    if (mode == 1) return 1 - (1 - a) * (1 - b);
    if (mode == 2) return a < .5 ? 2 * a * b : 1 - 2 * (1 - a) * (1 - b);
    if (mode == 3) return max(0, a - b);
    if (mode == 4) return min(a, b);
    if (mode == 5) return max(a, b);
    if (mode == 6) return b <= 0 ? (a >= 1 ? 1.0 : 0.0) : 1 - min(1, (1 - a) / b);
    if (mode == 7) return max(0, a + b - 1);
    if (mode == 8) return b >= 1 ? (a <= 0 ? 0.0 : 1.0) : min(1, a / (1 - b));
    if (mode == 9) return min(1, a + b);
    if (mode == 10) return abs(a - b);
    if (mode == 11) return a + b - 2 * a * b;
    if (mode == 12) return b < .5 ? 2 * a * b : 1 - 2 * (1 - a) * (1 - b);
    if (mode == 13) {
      if (b <= .5) return a - (1 - 2 * b) * a * (1 - a);
      float d = a <= .25 ? ((16 * a - 12) * a + 4) * a : sqrt(a);
      return a + (2 * b - 1) * (d - a);
    }
    if (mode == 14) return clamp(a + 2 * b - 1, 0, 1);
    if (mode == 15) return b <= 0 ? (a > 0 ? 1.0 : 0.0) : min(1, a / b);
    return a * b;
  }
  // brush_grain_height.
  float grainHeight(float coverage, float value, float amount) {
    float plain = coverage * value;
    float depth = 1 - value;
    if (amount <= 0 || coverage <= 0 || depth <= 0) return plain;
    float t = clamp((coverage - depth) / (2 * heightEdge) + .5, 0, 1);
    float risen = t * t * (3 - 2 * t);
    float relief = coverage + (risen - coverage) * min(depth / heightEdge, 1);
    return plain + (relief - plain) * min(amount, 1);
  }
  float contactShading(float coverage, float side, float amount) {
    float lift = 1 - clamp(.5 + .5 * side, 0, 1);
    float strength = clamp(amount, 0, 1);
    float threshold = .5 + strength * (.49 - 3.04 * lift * lift * lift * lift);
    return clamp((coverage - threshold) * (1 + 63 * strength) + .5, 0, 1);
  }
  // brush_lean_contact.
  float leanContact(float side, float amount) {
    float lean = clamp(amount, 0, 1);
    if (lean <= 0) return 1;
    float point = -mix(1 + leanShape.y, leanShape.x, lean);
    float firm = clamp((side - point) / (2 * leanShape.y) + .5, 0, 1);
    float reach = clamp(((side - point) / (1 - point) - leanShape.z) / (leanShape.w - leanShape.z), 0, 1);
    return firm * firm * (3 - 2 * firm) * (1 - leanFade * lean * reach * reach * (3 - 2 * reach));
  }
  float tipTexture(float u, float v) {
    float alpha = 1;
    bool deposited = false;
    float side = u * shading.y + v * shading.z;
    if (layerCount < .5) return leanContact(side, shading.x);
    float edge = min(1, sqrt(u * u + v * v));
    for (int i = 0; i < 4; i++) {
      if (float(i) >= layerCount) break;
      float value = textureValue(i, layerS[i], layerT[i], layerSize[i], auxS[i], auxT[i], auxSize[i], layerKind[i],
                                 layerAmount[i], layerExtra[i], u, v, edge);
      if (layerKind[i].z > 0) {
        value = deposition(value, layerAmount[i].w, side, shading.x, layerExtra[i].x);
        deposited = true;
      } else {
        value = 1 + (value - 1) * layerAmount[i].w;
      }
      alpha += (maskBlend(alpha, value, layerKind[i].w) - alpha) * layerAmount[i].x;
    }
    return deposited ? clamp(alpha, 0, 1) : contactShading(clamp(alpha, 0, 1), side, shading.x);
  }
  float ringCoverage(float rho, float pixels) {
    float clear = 1;
    for (int k = 0; k < 8; k++) clear *= 1 - rings[k] * clamp(.5 - (rho - float(k + 1) / 8) * pixels, 0, 1);
    return 1 - clear;
  }
  // Radial falloff with a one-pixel antialiased rim at the dab edge.
  float dabCoverage(float distance, float radius, float hardness) {
    if (distance >= 1) return 0;
    float rim = clamp(1 / max(radius, .5), 0, 1);
    float edge = clamp((1 - distance) / rim, 0, 1);
    float falloff = 1;
    if (distance > hardness && hardness < 1) {
      float t = (distance - hardness) / (1 - hardness);
      falloff = 1 - t * t * (3 - 2 * t);
    }
    return min(edge, falloff);
  }
  float distanceAt(float x, float y) {
    float2 d = tipDistance.eval(float2(x, y) + .5).rg;
    return d.r + d.g;
  }
  float imageAt(float x, float y) {
    return x < 0 || y < 0 || x >= tipSize.x || y >= tipSize.y ? 0 : tipImage.eval(float2(x, y) + .5).a;
  }
  float shapedCoverage(float u, float v) {
    float flow = dab.z;
    bool aliased = modes.z > 0;
    if (modes.x == 2) {
      float fx = (u - image.x) * image.z - .5, fy = (v - image.y) * image.w - .5;
      if (!(fx > -1 && fy > -1 && fx < tipSize.x && fy < tipSize.y)) return 0;
      float ix = floor(fx), iy = floor(fy);
      float tx = fx - ix, ty = fy - iy;
      float top = imageAt(ix, iy) + (imageAt(ix + 1, iy) - imageAt(ix, iy)) * tx;
      float bottom = imageAt(ix, iy + 1) + (imageAt(ix + 1, iy + 1) - imageAt(ix, iy + 1)) * tx;
      float value = top + (bottom - top) * ty;
      return aliased ? (value > .5 ? flow : 0) : value * flow;
    }
    float d, gu, gv;
    if (modes.x == 1) {
      float texels = shape.w, n = 128;
      float fx = (u + tipSize.z) * texels - .5, fy = (v + tipSize.z) * texels - .5;
      if (!(fx > -1 && fy > -1 && fx < n && fy < n)) return 0;
      float ix = clamp(floor(fx), 0, n - 2), iy = clamp(floor(fy), 0, n - 2);
      float tx = clamp(fx - ix, 0, 1), ty = clamp(fy - iy, 0, 1);
      float r00 = distanceAt(ix, iy), r01 = distanceAt(ix + 1, iy);
      float r10 = distanceAt(ix, iy + 1), r11 = distanceAt(ix + 1, iy + 1);
      float top = r00 + (r01 - r00) * tx, bottom = r10 + (r11 - r10) * tx;
      d = top + (bottom - top) * ty;
      gu = ((r01 - r00) * (1 - ty) + (r11 - r10) * ty) * texels;
      gv = (bottom - top) * texels;
    } else {
      float rho = sqrt(u * u + v * v);
      d = rho - 1;
      gu = rho > 1e-6 ? u / rho : 1;
      gv = rho > 1e-6 ? v / rho : 0;
    }
    float scale = shape.x;
    if (scale == 0) {
      float gx = gu * axes.x + gv * axes.y, gy = gu * axes.z + gv * axes.w;
      scale = 1 / max(sqrt(gx * gx + gy * gy), 1e-6);
    }
    if (aliased) return d * scale < -.25 ? flow : 0;
    if (ringed > 0) return ringCoverage(1 + d / shape.y, scale * shape.y) * flow;
    float edge = clamp(.5 - d * scale, 0, 1);
    float t = clamp(-d / shape.z, 0, 1);
    return min(edge, t * t * (3 - 2 * t)) * flow;
  }
  float4 main(float2 p) {
    float2 d = p - center;
    float u = axes.x * d.x + axes.z * d.y, v = axes.y * d.x + axes.w * d.y;
    float distance = (quadratic.x * d.x + 2 * quadratic.y * d.y) * d.x + quadratic.z * d.y * d.y;
    if (modes.x > 0) {
      if (u < box.x || u > box.z || v < box.y || v > box.w) return float4(0);
    } else if (distance > 1) {
      return float4(0);
    }
    float flow = dab.z;
    bool aliased = modes.z > 0;
    float coverage;
    if (modes.y > 0) {
      coverage = shapedCoverage(u, v);
    } else {
      // The CPU's falloff table: falloffSteps steps of squared distance.
      float rho = sqrt(floor(clamp(distance, 0, 1) * falloffSteps + .5) / falloffSteps);
      coverage = aliased ? (rho < 1 - .25 / max(dab.x, .5) ? flow : 0)
          : (ringed > 0 ? ringCoverage(rho, dab.x) : dabCoverage(rho, dab.x, dab.y)) * flow;
    }
    if (modes.w > 0 && coverage > 0) {
      float grain = tipTexture(u, v);
      float height = 0;
      for (int i = 0; i < 4; i++) {
        if (float(i) < layerCount) height = max(height, layerExtra[i].w);
      }
      coverage = aliased ? (grain >= .5 ? coverage : 0)
          : height > 0 ? grainHeight(min(coverage, 1), grain, height) : coverage * grain;
    }
    float next = coverage;
    if (dab.w > 0) next = max(0, min(next, coverage * dab.w));
    if (next < 1e-6) return float4(0);
    float inside = 1;
    if (selected > 0) {
      float2 q = p + selectionOrigin;
      inside = q.x < 0 || q.y < 0 || q.x >= selectionSize.x || q.y >= selectionSize.y ? 0 : selection.eval(q).a;
    }
    return nearest(float4(next, next * inside, 0, 0));
  }
)";

sk_sp<SkRuntimeEffect> compile(const char* name, std::initializer_list<const char*> parts) {
  std::string source;
  for (const char* part : parts) source += part;
  auto compiled = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  if (!compiled.effect) std::fprintf(stderr, "Paint mixing %s: %s\n", name, compiled.errorText.c_str());
  return std::move(compiled.effect);
}

const sk_sp<SkRuntimeEffect>& coverage_program() {
  static const auto effect = compile("coverage", {kNearestF16Sksl, kCoverage});
  return effect;
}

sk_sp<SkImage> upload(GrDirectContext* context, int width, int height, SkColorType type, const void* pixels, std::size_t row_bytes) {
  if (width <= 0 || height <= 0 || std::max(width, height) > context->maxTextureSize()) return nullptr;
  const auto info = SkImageInfo::Make(width, height, type, kPremul_SkAlphaType);
  const auto raster = SkImages::RasterFromPixmapCopy(SkPixmap(info, pixels, row_bytes));
  return raster ? SkImages::TextureFromImage(context, raster) : nullptr;
}

sk_sp<SkShader> raw(const sk_sp<SkImage>& image) {
  return image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions());
}

int mask_blend_code(core::BrushMaskBlend blend) noexcept { return int(blend); }
static_assert(int(core::BrushMaskBlend::divide) == 15 && int(core::BrushMaskBlend::screen) == 1);
static_assert(int(core::BrushTexture::chalk) == 1 && int(core::BrushTexture::charcoal) == 2 &&
              int(core::BrushTexture::crayon) == 6);

// One texture coordinate (s or t) of a level as the shader steps it: slopes in
// texels per unit-disc unit, and the constant split into a fraction and a
// wrapped whole texel, so the per-pixel part stays small in single precision.
SkV4 axis(const std::array<double, 3>& c, double texels_per_unit, int size) {
  const double offset = c[2] * texels_per_unit - .5;
  const double whole = std::floor(offset);
  const double wrapped = whole - std::floor(whole / size) * size;
  return {float(c[0] * texels_per_unit), float(c[1] * texels_per_unit), float(offset - whole), float(wrapped)};
}

}  // namespace

template <class Make>
sk_sp<SkImage> CoverageImages::find(const std::shared_ptr<const void>& owner, int level, Make make) {
  const Key key{owner.get(), level};
  if (auto found = entries_.find(key); found != entries_.end()) {
    if (found->second.owner.lock() == owner) {
      found->second.used = ++clock_;
      return found->second.image;
    }
    entries_.erase(found);
  }
  // Bounded: copies of freed objects go first, then the least recently used.
  constexpr std::size_t kLimit = 96;
  if (entries_.size() >= kLimit) {
    std::erase_if(entries_, [](const auto& entry) { return entry.second.owner.expired(); });
    while (entries_.size() >= kLimit)
      entries_.erase(std::min_element(entries_.begin(), entries_.end(),
                                      [](const auto& a, const auto& b) { return a.second.used < b.second.used; }));
  }
  auto image = make();
  if (image) entries_.emplace(key, Entry{owner, image, ++clock_});
  return image;
}

sk_sp<SkImage> CoverageImages::distance(GrDirectContext* context, const std::shared_ptr<const core::PaintTipShape>& tip) {
  return find(tip, -1, [&] {
    constexpr int n = core::PaintTipShape::kSize;
    if (tip->distance.size() != std::size_t(n) * n) return sk_sp<SkImage>();
    // Single precision as two halves: the value, then what the first half lost.
    std::vector<std::uint16_t> pairs(std::size_t(n) * n * 2);
    for (std::size_t i = 0; i < tip->distance.size(); ++i) {
      const float value = tip->distance[i];
      const auto high = core::float_to_half(value);
      pairs[i * 2] = high;
      pairs[i * 2 + 1] = core::float_to_half(value - core::half_to_float(high));
    }
    return upload(context, n, n, kR16G16_float_SkColorType, pairs.data(), std::size_t(n) * 4);
  });
}

sk_sp<SkImage> CoverageImages::tip_image(GrDirectContext* context, const std::shared_ptr<const core::PaintTipShape>& tip, int level) {
  return find(tip, -2 - level, [&] {
    const auto& l = tip->image[std::size_t(level)];
    return upload(context, l.width, l.height, kAlpha_8_SkColorType, l.texels.data(), std::size_t(l.width));
  });
}

sk_sp<SkImage> CoverageImages::texture(GrDirectContext* context, const std::shared_ptr<const core::PaintTextureSource>& source, int level) {
  return find(source, level, [&] {
    const auto& l = source->levels[std::size_t(level)];
    return upload(context, l.width, l.height, kA16_unorm_SkColorType, l.texels.data(), std::size_t(l.width) * 2);
  });
}

const sk_sp<SkImage>& CoverageImages::blank(GrDirectContext* context, SkColorType type) {
  auto& image = blanks_[type];
  if (!image) {
    const std::array<std::uint8_t, 16> zero{};
    image = upload(context, 1, 1, type, zero.data(), 16);
  }
  return image;
}

sk_sp<SkImage> selection_image(GrDirectContext* context, const core::PixelMask& selection) {
  const auto bounds = selection.bounds();
  const auto coverage = selection.coverage();
  if (bounds.empty() || coverage.size() != std::size_t(bounds.width) * std::size_t(bounds.height)) return nullptr;
  return upload(context, bounds.width, bounds.height, kAlpha_8_SkColorType, coverage.data(), std::size_t(bounds.width));
}

sk_sp<SkShader> coverage_shader(GrDirectContext* context, CoverageImages& images, const core::PaintMixGpuShape& shape,
                                const std::array<std::int64_t, 4>& rect, const sk_sp<SkImage>& selection,
                                const core::PixelRect& selection_bounds) {
  const auto& effect = coverage_program();
  if (!effect || shape.textures.size() > core::kPaintMixGpuTextures) return nullptr;
  SkRuntimeShaderBuilder builder(effect);
  const auto& blank16 = images.blank(context, kA16_unorm_SkColorType);
  const auto& blank8 = images.blank(context, kAlpha_8_SkColorType);
  const auto& blank_pairs = images.blank(context, kR16G16_float_SkColorType);
  if (!blank16 || !blank8 || !blank_pairs) return nullptr;
  float tip_kind = 0;
  sk_sp<SkImage> distance = blank_pairs, tip_image = blank8;
  SkV3 tip_size{0, 0, shape.texel_origin};
  if (shape.tip && shape.image_level >= 0) {
    if (std::size_t(shape.image_level) >= shape.tip->image.size() ||
        !(tip_image = images.tip_image(context, shape.tip, shape.image_level)))
      return nullptr;
    tip_kind = 2;
    tip_size.x = float(tip_image->width());
    tip_size.y = float(tip_image->height());
  } else if (shape.tip) {
    if (!(distance = images.distance(context, shape.tip))) return nullptr;
    tip_kind = 1;
  }
  builder.child("tipDistance") = raw(distance);
  builder.child("tipImage") = raw(tip_image);
  builder.child("selection") = raw(selection ? selection : blank8);
  builder.uniform("center") = SkV2{float(shape.center[0] - double(rect[0])), float(shape.center[1] - double(rect[1]))};
  builder.uniform("axes") = SkV4{shape.inverse[0], shape.inverse[1], shape.inverse[2], shape.inverse[3]};
  builder.uniform("box") = SkV4{shape.box[0], shape.box[1], shape.box[2], shape.box[3]};
  builder.uniform("quadratic") = SkV3{shape.quadratic[0], shape.quadratic[1], shape.quadratic[2]};
  builder.uniform("dab") = SkV4{shape.radius, shape.hardness, shape.flow, shape.ceiling};
  builder.uniform("falloffSteps") = shape.falloff_steps;
  builder.uniform("modes") = SkV4{tip_kind, shape.shaped ? 1.F : 0.F, shape.aliased ? 1.F : 0.F, shape.textured ? 1.F : 0.F};
  builder.uniform("shape") = SkV4{shape.isotropic_scale, shape.depth, shape.soft, shape.texels};
  const auto& bounds = shape.tip ? shape.tip->bounds : std::array<double, 4>{};
  builder.uniform("image") = SkV4{float(bounds[0]), float(bounds[1]), shape.image_scale[0], shape.image_scale[1]};
  builder.uniform("tipSize") = tip_size;
  builder.uniform("ringed") = shape.rings ? 1.F : 0.F;
  builder.uniform("rings") = shape.rings ? *shape.rings : std::array<float, 8>{};
  builder.uniform("shading") = SkV3{shape.shading[0], shape.shading[1], shape.shading[2]};
  builder.uniform("pressure") = shape.pressure;
  builder.uniform("selectionOrigin") = SkV2{float(rect[0] - selection_bounds.x), float(rect[1] - selection_bounds.y)};
  builder.uniform("selectionSize") = SkV2{float(selection_bounds.width), float(selection_bounds.height)};
  builder.uniform("selected") = selection ? 1.F : 0.F;
  builder.uniform("layerCount") = float(shape.textures.size());
  builder.uniform("leanShape") = SkV4{float(core::kBrushLeanPoint), float(core::kBrushLeanEdge),
                                      float(core::kBrushLeanBody), float(core::kBrushLeanReach)};
  builder.uniform("leanFade") = float(core::kBrushLeanFade);
  builder.uniform("heightEdge") = float(core::kBrushHeightEdge);
  std::array<SkV4, 4> s{}, t{}, size{}, aux_s{}, aux_t{}, aux_size{}, kind{}, amount{}, extra{};
  static constexpr std::array<const char*, 4> kTextures{"tex0", "tex1", "tex2", "tex3"};
  static constexpr std::array<const char*, 4> kAux{"aux0", "aux1", "aux2", "aux3"};
  for (std::size_t i = 0; i < core::kPaintMixGpuTextures; ++i) {
    sk_sp<SkImage> image = blank16, aux_image = blank16;
    if (i < shape.textures.size()) {
      const auto& layer = shape.textures[i];
      if (!layer.source || layer.source->levels.empty()) return nullptr;
      const auto place = [&](const core::PaintTextureSource& source, sk_sp<SkImage>& out, SkV4& out_s, SkV4& out_t,
                             SkV4& out_size, const std::shared_ptr<const core::PaintTextureSource>& owner) {
        const int level = std::clamp(layer.level, 0, int(source.levels.size()) - 1);
        const auto& l = source.levels[std::size_t(level)];
        if (!(out = images.texture(context, owner, level))) return false;
        out_s = axis(layer.s, l.scale_x, l.width);
        out_t = axis(layer.t, l.scale_y, l.height);
        out_size = {float(l.width), float(l.height), source.low, source.high};
        return true;
      };
      if (!place(*layer.source, image, s[i], t[i], size[i], layer.source)) return nullptr;
      const bool has_aux = layer.aux && !layer.aux->levels.empty();
      if (has_aux && !place(*layer.aux, aux_image, aux_s[i], aux_t[i], aux_size[i], layer.aux)) return nullptr;
      kind[i] = {float(int(layer.kind)), layer.invert ? 1.F : 0.F, layer.deposition ? 1.F : 0.F, float(mask_blend_code(layer.blend))};
      amount[i] = {layer.opacity, layer.brightness, layer.contrast, layer.strength};
      extra[i] = {layer.deposition_softness, has_aux ? 1.F : 0.F, layer.image ? 1.F : 0.F, layer.height};
    }
    builder.child(kTextures[i]) = raw(image);
    builder.child(kAux[i]) = raw(aux_image);
  }
  builder.uniform("layerS") = s;
  builder.uniform("layerT") = t;
  builder.uniform("layerSize") = size;
  builder.uniform("auxS") = aux_s;
  builder.uniform("auxT") = aux_t;
  builder.uniform("auxSize") = aux_size;
  builder.uniform("layerKind") = kind;
  builder.uniform("layerAmount") = amount;
  builder.uniform("layerExtra") = extra;
  return builder.makeShader();
}

bool coverage_programs_valid() { return coverage_program() != nullptr; }

}  // namespace vecto::renderer::paint_mix
