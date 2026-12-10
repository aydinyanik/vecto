#include "skia_blend_mode.hpp"

#include "include/core/SkBlender.h"
#include "include/core/SkPaint.h"
#include "include/effects/SkRuntimeEffect.h"

#include <array>
#include <cstddef>
#include <cstdio>
#include <optional>
#include <stdexcept>

namespace vecto::renderer::detail {
namespace {

// Modes whose result does not depend on the blend-mode space: coverage-only
// or intentionally linear (Add) operations.
std::optional<SkBlendMode> space_independent_mode(core::BlendMode mode) noexcept {
  using enum core::BlendMode;
  switch (mode) {
    case normal: case pass_through: return SkBlendMode::kSrcOver;
    case add: return SkBlendMode::kPlus;
    case erase: return SkBlendMode::kDstOut;
    default: return std::nullopt;
  }
}

std::optional<SkBlendMode> native_linear_mode(core::BlendMode mode) noexcept {
  using enum core::BlendMode;
  if (const auto independent = space_independent_mode(mode)) return independent;
  switch (mode) {
    case darken: return SkBlendMode::kDarken;
    case multiply: return SkBlendMode::kMultiply;
    case color_burn: return SkBlendMode::kColorBurn;
    case lighten: return SkBlendMode::kLighten;
    case screen: return SkBlendMode::kScreen;
    case color_dodge: return SkBlendMode::kColorDodge;
    case overlay: return SkBlendMode::kOverlay;
    case soft_light: return SkBlendMode::kSoftLight;
    case hard_light: return SkBlendMode::kHardLight;
    case difference: return SkBlendMode::kDifference;
    case exclusion: return SkBlendMode::kExclusion;
    // Hue, Saturation, Color and Luminosity stay on the managed shader: Skia's
    // native HSL blend runs on premultiplied half values with half-epsilon
    // denominators, which cancels badly for HDR and tiny-alpha inputs.
    default: return std::nullopt;
  }
}

sk_sp<SkRuntimeEffect> custom_effect() {
  static const sk_sp<SkRuntimeEffect> effect = [] {
    // Mode numbers are core::BlendMode ordinals. Perceptual space evaluates the
    // formula on straight channels encoded with the working linear-negative
    // extended sRGB transfer (core::working_to_srgb); coverage stays linear.
    // Zero-alpha source light is added after the formula instead of being lost.
    static constexpr char source[] = R"(
      uniform int mode;
      uniform int perceptual;
      float3 encode(float3 c) {
        float3 curve = 1.055 * pow(max(c, float3(0.0)), float3(1.0 / 2.4)) - 0.055;
        return mix(12.92 * c, curve, step(float3(0.0031308), c));
      }
      float3 decode(float3 c) {
        float3 curve = pow(max((c + 0.055) / 1.055, float3(0.0)), float3(2.4));
        return mix(c / 12.92, curve, step(float3(0.04045), c));
      }
      float luminance(float3 c) {
        return dot(c, float3(0.2126, 0.7152, 0.0722));
      }
      float lum(float3 c) { return dot(c, float3(0.30, 0.59, 0.11)); }
      float3 clipColor(float3 c) {
        float l = lum(c);
        float n = min(min(c.r, c.g), c.b);
        float x = max(max(c.r, c.g), c.b);
        if (n < 0.0 && abs(l - n) > 1e-6) c = l + (c - l) * l / (l - n);
        if (x > 1.0 && abs(x - l) > 1e-6) c = l + (c - l) * (1.0 - l) / (x - l);
        return c;
      }
      float3 setLum(float3 c, float l) { return clipColor(c + (l - lum(c))); }
      float sat(float3 c) {
        return max(max(c.r, c.g), c.b) - min(min(c.r, c.g), c.b);
      }
      float3 setSat(float3 c, float s) {
        float lo = min(min(c.r, c.g), c.b);
        float hi = max(max(c.r, c.g), c.b);
        return hi > lo ? (c - lo) * s / (hi - lo) : float3(0.0);
      }
      float burn(float d, float s) {
        if (abs(d - 1.0) <= 0.00001) return 1.0;  // White backdrop endpoint.
        return abs(s) <= 0.00001 ? 0.0 : 1.0 - min(1.0, (1.0 - d) / s);
      }
      float dodge(float d, float s) {
        if (abs(d) <= 0.00001) return 0.0;  // Black backdrop endpoint.
        return abs(s - 1.0) <= 0.00001 ? 1.0 : min(1.0, d / (1.0 - s));
      }
      float3 burn3(float3 d, float3 s) {
        return float3(burn(d.r,s.r), burn(d.g,s.g), burn(d.b,s.b));
      }
      float3 dodge3(float3 d, float3 s) {
        return float3(dodge(d.r,s.r), dodge(d.g,s.g), dodge(d.b,s.b));
      }
      float3 hardLight(float3 s, float3 d) {
        return mix(2.0*s*d, 1.0 - 2.0*(1.0-s)*(1.0-d), step(float3(0.5), s));
      }
      float3 softLight(float3 s, float3 d) {
        float3 lifted = mix(sqrt(max(d, float3(0.0))), ((16.0*d - 12.0)*d + 4.0)*d,
                            step(d, float3(0.25)));
        return mix(d - (1.0 - 2.0*s)*d*(1.0 - d), d + (2.0*s - 1.0)*(lifted - d),
                   step(float3(0.5), s));
      }
      half4 main(half4 source, half4 destination) {
        float sa = source.a;
        float da = destination.a;
        float3 s = sa > 0.0 ? float3(source.rgb) / sa : float3(0.0);
        float3 d = da > 0.0 ? float3(destination.rgb) / da : float3(0.0);
        if (perceptual != 0) {
          s = encode(s);
          d = encode(d);
        }
        float3 b = s;
        if (mode == 1) b = sqrt(max(float3(0.0), s * d));
        else if (mode == 2) b = min(s, d);
        else if (mode == 3) b = s * d;
        else if (mode == 4) b = burn3(d, s);
        else if (mode == 5) b = max(float3(0.0), s + d - 1.0);
        else if (mode == 6) b = luminance(s) < luminance(d) ? s : d;
        else if (mode == 7) b = max(s, d);
        else if (mode == 8) b = s + d - s * d;
        else if (mode == 9) b = dodge3(d, s);
        else if (mode == 11) b = luminance(s) > luminance(d) ? s : d;
        else if (mode == 12) b = hardLight(d, s);
        else if (mode == 13) b = softLight(s, d);
        else if (mode == 14) b = hardLight(s, d);
        else if (mode == 15) {
          b = mix(burn3(d, 2.0*s), dodge3(d, 2.0*(s-0.5)),
                  step(float3(0.5), s));
        } else if (mode == 16) b = clamp(d + 2.0*s - 1.0, 0.0, 1.0);
        else if (mode == 17) b = mix(min(d, 2.0*s), max(d, 2.0*s-1.0),
                                    step(float3(0.5), s));
        else if (mode == 18) b = step(float3(0.99999), s + d);
        else if (mode == 19) b = abs(d - s);
        else if (mode == 20) b = d + s - 2.0 * d * s;
        else if (mode == 21) b = max(float3(0.0), d - s);
        else if (mode == 22) b = float3(
          s.r <= 0.00001 ? 1.0 : min(1.0,d.r/s.r),
          s.g <= 0.00001 ? 1.0 : min(1.0,d.g/s.g),
          s.b <= 0.00001 ? 1.0 : min(1.0,d.b/s.b));
        else if (mode == 23) b = setLum(setSat(s, sat(d)), lum(d));
        else if (mode == 24) b = setLum(setSat(d, sat(s)), lum(d));
        else if (mode == 25) b = setLum(s, lum(d));
        else if (mode == 26) b = setLum(d, lum(s));
        else if (mode == 27) b = 0.5 * (s + d);
        else if (mode == 28) b = 1.0 - abs(1.0 - s - d);
        else if (mode == 29) b = float3(
          s.r >= 0.99999 ? 1.0 : min(1.0,d.r*d.r/(1.0-s.r)),
          s.g >= 0.99999 ? 1.0 : min(1.0,d.g*d.g/(1.0-s.g)),
          s.b >= 0.99999 ? 1.0 : min(1.0,d.b*d.b/(1.0-s.b)));
        else if (mode == 30) b = float3(
          d.r >= 0.99999 ? 1.0 : min(1.0,s.r*s.r/(1.0-d.r)),
          d.g >= 0.99999 ? 1.0 : min(1.0,s.g*s.g/(1.0-d.g)),
          d.b >= 0.99999 ? 1.0 : min(1.0,s.b*s.b/(1.0-d.b)));
        else if (mode == 31) b = clamp(0.5 - 2.0*(s-0.5)*(d-0.5), 0.0, 1.0);
        if (perceptual != 0) b = decode(b);
        float outAlpha = sa + da - sa*da;
        float3 outColor = float3(source.rgb)*(1.0-da) +
                          float3(destination.rgb)*(1.0-sa) + b*sa*da;
        // Light without coverage (zero alpha, nonzero RGB) adds in every mode, as in Normal.
        if (sa <= 0.0) outColor += float3(source.rgb)*da;
        return half4(outColor, outAlpha);
      }
    )";
    auto compiled = SkRuntimeEffect::MakeForBlender(SkString(source));
    if (!compiled.effect)
      std::fprintf(stderr, "Blend-mode shader compilation failed: %s\n",
                   compiled.errorText.c_str());
    return std::move(compiled.effect);
  }();
  return effect;
}

constexpr std::size_t kModeCount =
    static_cast<std::size_t>(core::BlendMode::pass_through) + 1;
using BlenderTable = std::array<sk_sp<SkBlender>, kModeCount>;

sk_sp<SkBlender> make_blender(core::BlendMode mode, core::BlendModeSpace space) {
  const auto native = space == core::BlendModeSpace::linear
      ? native_linear_mode(mode) : space_independent_mode(mode);
  if (native) return SkBlender::Mode(*native);
  const auto effect = custom_effect();
  if (!effect) return nullptr;
  SkRuntimeEffectBuilder builder(effect);
  builder.uniform("mode") = static_cast<int>(mode);
  builder.uniform("perceptual") = space == core::BlendModeSpace::perceptual ? 1 : 0;
  return builder.makeBlender();
}

// Immutable blenders shared by every draw and renderer thread.
const BlenderTable& blenders(core::BlendModeSpace space) {
  static const std::array<BlenderTable, 2> tables = [] {
    std::array<BlenderTable, 2> result;
    for (const auto table_space : core::kBlendModeSpaces)
      for (std::size_t mode = 0; mode < kModeCount; ++mode)
        result[static_cast<std::size_t>(table_space)][mode] =
            make_blender(static_cast<core::BlendMode>(mode), table_space);
    return result;
  }();
  return tables[space == core::BlendModeSpace::linear ? 1U : 0U];
}

}  // namespace

sk_sp<SkBlender> blend_mode_blender(core::BlendMode mode) {
  const auto index = static_cast<std::size_t>(mode);
  if (index >= kModeCount) throw std::invalid_argument("Unknown blend mode");
  auto blender = blenders(core::active_blend_mode_space())[index];
  if (!blender) throw std::runtime_error("Managed blend shader unavailable");
  return blender;
}

sk_sp<SkBlender> same_layer_blend_mode_blender(core::BlendMode mode) {
  using enum core::BlendMode;
  // Coverage-only and energy modes keep their layer meaning.
  if (mode == normal || mode == pass_through || mode == erase || mode == add)
    return blend_mode_blender(mode);
  static const sk_sp<SkRuntimeEffect> effect = [] {
    // A filter result and its input describe one layer, so their coverage is
    // correlated: the shared part takes the blend formula, any excess keeps its
    // own color, and alpha is the larger coverage. Fully opaque or uncovered
    // pixels are identical to the ordinary formula, which they reuse exactly.
    static constexpr char source[] = R"(
      uniform blender formula;
      half4 main(half4 source, half4 destination) {
        float sa = source.a;
        float da = destination.a;
        if (sa <= 0.0 || da <= 0.0 || sa >= 1.0 || da >= 1.0)
          return formula.eval(source, destination);
        float3 s = float3(source.rgb) / sa;
        float3 d = float3(destination.rgb) / da;
        float3 b = float3(formula.eval(half4(half3(s), 1.0), half4(half3(d), 1.0)).rgb);
        float shared = min(sa, da);
        float3 color = b * shared + s * (sa - shared) + d * (da - shared);
        return half4(half3(color), half(max(sa, da)));
      }
    )";
    auto compiled = SkRuntimeEffect::MakeForBlender(SkString(source));
    if (!compiled.effect)
      std::fprintf(stderr, "Same-layer blend shader compilation failed: %s\n",
                   compiled.errorText.c_str());
    return std::move(compiled.effect);
  }();
  if (!effect) throw std::runtime_error("Same-layer blend shader unavailable");
  static const std::array<BlenderTable, 2> tables = [] {
    std::array<BlenderTable, 2> result;
    for (const auto table_space : core::kBlendModeSpaces) {
      const auto& formulas = blenders(table_space);
      for (std::size_t index = 0; index < kModeCount; ++index) {
        if (!formulas[index]) continue;
        SkRuntimeEffectBuilder builder(effect);
        builder.child("formula") = formulas[index];
        result[static_cast<std::size_t>(table_space)][index] = builder.makeBlender();
      }
    }
    return result;
  }();
  const auto index = static_cast<std::size_t>(mode);
  if (index >= kModeCount) throw std::invalid_argument("Unknown blend mode");
  const auto space = core::active_blend_mode_space();
  auto blender = tables[space == core::BlendModeSpace::linear ? 1U : 0U][index];
  if (!blender) throw std::runtime_error("Same-layer blend shader unavailable");
  return blender;
}

void apply_blend_mode(SkPaint& paint, core::BlendMode mode) {
  if (mode == core::BlendMode::normal ||
      mode == core::BlendMode::pass_through) {
    paint.setBlender(nullptr);
  } else {
    paint.setBlender(blend_mode_blender(mode));
  }
}

}  // namespace vecto::renderer::detail
