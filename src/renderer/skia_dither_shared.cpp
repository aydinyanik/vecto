#include "skia_dither_shared.hpp"
#include <cmath>
#include <cstdio>
#include <numbers>

namespace vecto::renderer::detail {
sk_sp<SkRuntimeEffect> compile_dither(const char* body) {
  SkString source;
  source.appendf("const int paletteCapacity = %d;\n", core::palette_capacity);
  source.append(R"(
    uniform shader inputImage;
    uniform int colorMode;
    uniform int levels;
    uniform int paletteSize;
    uniform float3 colors[paletteCapacity];
    uniform float colorAlpha[paletteCapacity];
    float3 encode(float3 c) {
      c = clamp(c, 0.0, 1.0);
      return mix(c * 12.92, 1.055 * pow(c, float3(1.0/2.4)) - 0.055,
                 step(float3(0.0031308), c));
    }
    float3 decode(float3 c) {
      c = clamp(c, 0.0, 1.0);
      return mix(c / 12.92, pow((c + 0.055) / 1.055, float3(2.4)),
                 step(float3(0.04045), c));
    }
    float3 tone(half4 s) {
      float3 c = encode(float3(s.rgb) / max(float(s.a), 0.000001));
      return colorMode == 2 ? float3(dot(c, float3(0.2126, 0.7152, 0.0722))) : c;
    }
    float3 quantize(float3 c) {
      if (colorMode != 1) {
        float n = colorMode == 2 ? 1.0 : float(levels - 1);
        return floor(clamp(c, 0.0, 1.0) * n + 0.5) / n;
      }
      float distance = 1e20;
      float3 result = colors[0];
      for (int i = 0; i < paletteCapacity; ++i) {
        if (i >= paletteSize) break;
        float d = dot(c - colors[i], c - colors[i]);
        if (d < distance) { distance = d; result = colors[i]; }
      }
      return result;
    }
    float3 ordered(float3 c, float threshold, float amount) {
      if (colorMode != 1) {
        float n = colorMode == 2 ? 1.0 : float(levels - 1);
        return quantize(c + (0.5 - threshold) * amount / n);
      }
      float3 nearest = quantize(c);
      if (amount <= 0.0) return nearest;
      float best = 1e20;
      float3 result = nearest;
      for (int i = 0; i < paletteCapacity; ++i) {
        if (i >= paletteSize) break;
        float3 v = colors[i] - nearest;
        float t = clamp(dot(c - nearest, v) / max(dot(v,v), 0.000001), 0.0, 1.0);
        float3 delta = c - (nearest + t * v);
        float d = dot(delta, delta);
        if (d < best) {
          best = d;
          result = t > mix(0.5, threshold, amount) ? colors[i] : nearest;
        }
      }
      return result;
    }
    half4 outputColor(float3 q, float coverage) {
      float alpha = 1.0;
      if (colorMode == 1) {
        float best = 1e20;
        for (int i = 0; i < paletteCapacity; ++i) {
          if (i >= paletteSize) break;
          float d = dot(q-colors[i],q-colors[i]);
          if (d < best) { best = d; alpha = colorAlpha[i]; }
        }
      }
      alpha *= coverage;
      return half4(half3(decode(q)*alpha),half(alpha));
    }
  )");
  source.append(body);
  auto compiled = SkRuntimeEffect::MakeForShader(source);
  if (!compiled.effect)
    std::fprintf(stderr, "Dither shader compilation failed: %s\n", compiled.errorText.c_str());
  return std::move(compiled.effect);
}

void bind_dither_colors(SkRuntimeEffectBuilder& builder, const core::EvaluatedEffect& effect) {
  builder.uniform("colorMode") = effect.type == core::EffectType::color_palette
      ? 1 : static_cast<int>(effect.dither.color_mode);
  builder.uniform("levels") = effect.dither.levels;
  builder.uniform("paletteSize") = effect.palette.count;
  std::array<float, core::palette_capacity * 3> colors{};
  std::array<float, core::palette_capacity> alphas{};
  const auto source = core::palette_colors(effect.palette);
  for (std::size_t i = 0; i < source.size(); ++i) {
    const auto c = core::color_in_space(source[i], core::ColorSpace::srgb);
    colors[i*3] = static_cast<float>(std::clamp(c.red, 0.0, 1.0));
    colors[i*3+1] = static_cast<float>(std::clamp(c.green, 0.0, 1.0));
    colors[i*3+2] = static_cast<float>(std::clamp(c.blue, 0.0, 1.0));
    alphas[i] = static_cast<float>(c.alpha);
  }
  builder.uniform("colors").set(colors.data(), static_cast<int>(colors.size()));
  builder.uniform("colorAlpha").set(alphas.data(), static_cast<int>(alphas.size()));
}

DitherMapping dither_mapping(const core::EvaluatedEffect& effect, core::Rect bounds,
    double raster, core::AffineTransform world) {
  const auto& d = effect.dither;
  if (d.space == core::DitherSpace::layer) world = effect.dither_layer_mapping.value_or(core::AffineTransform{});
  if (std::abs(world.a*world.d-world.b*world.c) < 1e-12) world = {};
  const bool patterned = d.method == core::DitherMethod::bayer || d.method == core::DitherMethod::custom_pattern;
  const double offset_x = patterned ? d.offset_x : 0, offset_y = patterned ? d.offset_y : 0;
  const double angle = d.method == core::DitherMethod::custom_pattern
      ? -d.rotation * std::numbers::pi / 180.0 : 0.0;
  const double s = std::sin(angle), c = std::cos(angle);
  const double scale = std::max(d.scale, 1.0 / raster);
  const double a = (c*world.a-s*world.b)/scale/raster;
  const double b = (s*world.a+c*world.b)/scale/raster;
  const double x = (c*world.c-s*world.d)/scale/raster;
  const double y = (s*world.c+c*world.d)/scale/raster;
  const double tx = ((c*world.a-s*world.b)*bounds.x + (c*world.c-s*world.d)*bounds.y
      + c*(world.tx-offset_x)-s*(world.ty-offset_y))/scale;
  const double ty = ((s*world.a+c*world.b)*bounds.x + (s*world.c+c*world.d)*bounds.y
      + s*(world.tx-offset_x)+c*(world.ty-offset_y))/scale;
  const double det = a*y-b*x;
  const double ia = y/det, ib = -b/det, ic = -x/det, id = a/det;
  return {{float(a),float(b),float(x),float(y)}, {float(tx),float(ty)},
          {float(ia),float(ib),float(ic),float(id)},
          {float(-ia*tx-ic*ty),float(-ib*tx-id*ty)}};
}
}
