#include "skia_sdf_blend_color.hpp"
#include "skia_blend_color_sksl.hpp"
#include "skia_pigment_sksl.hpp"
#include "vecto/core/sdf_blend_effect.hpp"
#include "include/core/SkShader.h"
#include "include/effects/SkRuntimeEffect.h"
#include <array>
#include <cstdio>
#include <string>

namespace vecto::renderer::detail {
namespace {
// Colors blend with softmax weights exp(-e / falloff), where e is the signed
// distance whose inside depth saturates smoothly at L = four falloffs: deep inside two overlapping objects
// they weigh the same, so the overlap mixes evenly. Softmax ratios do not depend
// on which object is nearest, so weights do not crease where it changes. A taper
// that is flat at the join reaches exactly zero six falloffs past the nearest
// object, so colors away from a join stay exact; that matters for Pigment, where
// a trace of a strong pigment visibly tints. The falloff width is
// Distance x Strength x Color Blend / 4. `mixColors` receives alpha weights.
constexpr char kComposite[] = R"(
  // Edge Depth: each inside depth eases into L (tanh); a hard clamp would leave a
  // visible ring where one object's depth reaches it. Full Overlap: inside depths
  // are scaled by L over the overlap's total thickness, so the gradient spans the
  // whole overlap whatever its size, and matches Edge Depth at the overlap edges.
  uniform int overlapMode;
  float3 depths(float3 d, float falloff) {
    float limit = 4 * falloff;
    float3 inside = min(d, 0);
    // -limit * tanh(-inside / limit), written with exp (no tanh in SkSL ES2).
    if (overlapMode == 0) return max(d, 0) - limit * (1 - 2 / (exp(-2 * inside / limit) + 1));
    float thickness = -(inside.x + inside.y + inside.z);
    return max(d, 0) + inside * (limit / sqrt(thickness * thickness + limit * limit));
  }
  float4 main(float2 p) {
    float4 s = state.eval(p);
    float k = max(float(distanceMap.eval(p).r), 0) * clamp(float(strengthMap.eval(p).r), 0, 1);
    float d = s.r;
    if (s.g < 50000 && k > 0 && s.g - s.r < k) {
      float f = 1 - (s.g - s.r) / k;
      d = s.r - k * f * f * f * (2 - f) * .25;
    }
    float coverage = clamp(.5 - d, 0, 1);
    if (coverage <= 0) return float4(0);
    float falloff = max(k * clamp(float(colorBlendMap.eval(p).r), 0, 1) * .25, .001);
    float4 c0 = color1.eval(p), c1 = color2.eval(p), c2 = color3.eval(p);
    float3 valid = float3(s.r < 50000 && c0.a > .0001 ? 1 : 0, s.g < 50000 && c1.a > .0001 ? 1 : 0,
                          s.b < 50000 && c2.a > .0001 ? 1 : 0);
    // Select, not mix(): 1e9 + (e - 1e9) would round e to steps of 64 in float32.
    float3 depth = depths(s.rgb * valid, falloff);
    float3 e = float3(valid.x > .5 ? depth.x : 1e9, valid.y > .5 ? depth.y : 1e9, valid.z > .5 ? depth.z : 1e9);
    float nearest = min(e.x, min(e.y, e.z));
    if (nearest >= 1e8) return float4(0);
    float3 x = min((e - nearest) / falloff, 6);
    float3 taper = 1 - x * x / 36;
    float3 w = exp(-x) * taper * taper;
    float3 alphas = w * float3(c0.a, c1.a, c2.a);
    float alpha = (alphas.x + alphas.y + alphas.z) / (w.x + w.y + w.z);
    return float4(mixColors(c0, c1, c2, alphas) * alpha, alpha) * coverage;
  }
)";
constexpr char kCartesian[] = R"(
  float3 coordinates(float4 c) { return c.a > .0001 ? blendToCoordinates(c.rgb / c.a) : float3(0); }
  float3 mixColors(float4 c0, float4 c1, float4 c2, float3 w) {
    float3 v = w.x * coordinates(c0) + w.y * coordinates(c1) + w.z * coordinates(c2);
    return blendFromCoordinates(v / (w.x + w.y + w.z));
  }
)";
// The hue angle moves at constant speed along the shortest arc, like the Blend
// tool: offsets from the chroma-weighted mean hue direction are averaged with
// chroma weights, so grays carry no hue. Lightness and chroma average separately.
// Chroma is averaged before the hue taper, so tapered colors still count there.
constexpr char kCylindrical[] = R"(
  float wrapAngle(float x) { return x - 6.2831853 * floor((x + 3.1415927) / 6.2831853); }
  float3 lch(float4 c) {
    float3 v = c.a > .0001 ? blendToCoordinates(c.rgb / c.a) : float3(0);
    float chroma = length(v.yz);
    return float3(v.x, chroma, chroma > 1e-6 ? atan(v.z, v.y) : 0);
  }
  float3 mixColors(float4 c0, float4 c1, float4 c2, float3 w) {
    float3 a = lch(c0), b = lch(c1), c = lch(c2);
    float total = w.x + w.y + w.z;
    float lightness = dot(w, float3(a.x, b.x, c.x)) / total;
    float3 hw = w * float3(a.y, b.y, c.y);
    float chroma = (hw.x + hw.y + hw.z) / total;
    float2 mean = hw.x * float2(cos(a.z), sin(a.z)) + hw.y * float2(cos(b.z), sin(b.z)) + hw.z * float2(cos(c.z), sin(c.z));
    float reference = length(mean) > 1e-7 ? atan(mean.y, mean.x)
        : hw.x >= hw.y && hw.x >= hw.z ? a.z : hw.y >= hw.z ? b.z : c.z;
    float3 offsets = float3(wrapAngle(a.z - reference), wrapAngle(b.z - reference), wrapAngle(c.z - reference));
    // A hue nearly opposite the mean would jump between +180 and -180 degrees as
    // the mean moves; fade its hue influence out beyond 165 degrees instead.
    hw *= 1 - smoothstep(2.8797933, 3.1415927, abs(offsets));
    float hue = reference + (hw.x + hw.y + hw.z > 1e-9 ? dot(hw, offsets) / (hw.x + hw.y + hw.z) : 0);
    return blendFromCoordinates(float3(lightness, chroma * cos(hue), chroma * sin(hue)));
  }
)";
// The paint layers' spectral Kubelka-Munk model (Spectral.js bases): each color's
// reflectance spectrum mixes in absorption/scattering space, with concentrations
// weighted by alpha and luminance (tint strength), then integrates back to RGB.
constexpr char kPigment[] = R"(
  void bases(float4 c, out float4 low, out float4 high) {
    pigmentBases(c.a > .0001 ? clamp(c.rgb / c.a, 0, 1) : float3(0), low, high);
  }
  float3 mixColors(float4 c0, float4 c1, float4 c2, float3 w) {
    float total = w.x + w.y + w.z;
    // A lone color keeps its exact value rather than its spectral round trip.
    if (w.y + w.z <= total * 1e-4) return c0.rgb / c0.a;
    if (w.x + w.z <= total * 1e-4) return c1.rgb / c1.a;
    if (w.x + w.y <= total * 1e-4) return c2.rgb / c2.a;
    float4 l0, h0, l1, h1, l2, h2;
    bases(c0, l0, h0); bases(c1, l1, h1); bases(c2, l2, h2);
    float3 luminance = float3(0);
    for (int i = 0; i < 38; ++i) {
      float4 a = pigmentBasesA[i], b = pigmentBasesB[i];
      luminance += pigmentRgbY[i].w * max(float3(dot(l0, a) + dot(h0, b), dot(l1, a) + dot(h1, b),
          dot(l2, a) + dot(h2, b)), minimumReflectance);
    }
    float3 concentration = w * luminance;
    concentration /= max(concentration.x + concentration.y + concentration.z, 1e-9);
    float3 rgb = float3(0);
    for (int i = 0; i < 38; ++i) {
      float4 a = pigmentBasesA[i], b = pigmentBasesB[i];
      float3 reflected = max(float3(dot(l0, a) + dot(h0, b), dot(l1, a) + dot(h1, b), dot(l2, a) + dot(h2, b)),
          minimumReflectance);
      float k = dot(concentration, (1 - reflected) * (1 - reflected) / (2 * reflected));
      rgb += pigmentRgbY[i].xyz / (1 + k + sqrt(k * (k + 2)));
    }
    return clamp(rgb, 0, 1);
  }
)";
constexpr char kUniforms[] =
    "uniform shader state; uniform shader color1; uniform shader color2; uniform shader color3;\n"
    "uniform shader distanceMap; uniform shader strengthMap; uniform shader colorBlendMap;\n";

using Programs = std::array<sk_sp<SkRuntimeEffect>, core::sdf_blend_color_space_names.size()>;
const Programs& programs() {
  static const Programs result = [] {
    Programs out;
    for (std::size_t i = 0; i < out.size(); ++i) {
      const auto space = static_cast<core::SdfBlendColorSpace>(i);
      std::string source = kUniforms;
      if (space == core::SdfBlendColorSpace::pigment) {
        source += kPigmentSksl;
        source += kPigment;
      } else {
        auto coordinates = static_cast<core::BlendColorSpace>(i);
        const bool cylindrical = coordinates == core::BlendColorSpace::oklch || coordinates == core::BlendColorSpace::lch;
        if (coordinates == core::BlendColorSpace::oklch) coordinates = core::BlendColorSpace::oklab;
        if (coordinates == core::BlendColorSpace::lch) coordinates = core::BlendColorSpace::lab;
        source += blend_color_sksl(coordinates) + (cylindrical ? kCylindrical : kCartesian);
      }
      source += kComposite;
      auto compiled = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
      if (!compiled.effect) std::fprintf(stderr, "SDF Blend color: %s\n", compiled.errorText.c_str());
      out[i] = std::move(compiled.effect);
    }
    return out;
  }();
  return result;
}
} // namespace

sk_sp<SkShader> sdf_blend_composite_shader(core::SdfBlendColorSpace space, core::SdfBlendOverlap overlap,
    const SdfBlendCompositeInputs& inputs) {
  const auto index = static_cast<std::size_t>(space);
  if (index >= programs().size() || !programs()[index]) return nullptr;
  SkRuntimeShaderBuilder builder(programs()[index]);
  builder.child("state") = inputs.state;
  builder.child("color1") = inputs.color1; builder.child("color2") = inputs.color2; builder.child("color3") = inputs.color3;
  builder.child("distanceMap") = inputs.distance; builder.child("strengthMap") = inputs.strength;
  builder.child("colorBlendMap") = inputs.color_blend;
  builder.uniform("overlapMode") = overlap == core::SdfBlendOverlap::full_overlap ? 1 : 0;
  if (space == core::SdfBlendColorSpace::pigment) {
    set_pigment_uniforms(builder);
  }
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
