#pragma once

#include "skia_blend_mode.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkBlender.h"
#include "include/core/SkShader.h"
#include "include/effects/SkRuntimeEffect.h"

namespace vecto::renderer::detail {

// Shared by constant-offset and spatial Field paths; all samples are premultiplied.
inline constexpr char kChromaticAberrationSkSL[] = R"(
  uniform int splitChannels;
  uniform int backgroundAware;
  uniform shader chromaticBackdrop;
  uniform blender firstChannelBlend;
  uniform blender secondChannelBlend;
  uniform int firstChannelAdd;
  uniform int secondChannelAdd;

  half4 isolated_channel(half4 color, int channel) {
    return half4(channel == 0 ? color.r : 0,
                 channel == 1 ? color.g : 0,
                 channel == 2 ? color.b : 0, color.a);
  }
  // Add recombines disjoint RGB channels of one source: light sums without the
  // SDR clamp of SkBlendMode::kPlus, and coverage is the union, not a sum.
  half4 add_channel(half4 source, half4 destination) {
    return half4(source.rgb + destination.rgb, max(source.a, destination.a));
  }
  half4 composite_channels(float2 p, half4 firstSample, half4 centerSample, half4 secondSample) {
    half coverage = max(firstSample.a, max(centerSample.a, secondSample.a));
    if (backgroundAware != 0) {
      if (coverage <= 0) return half4(0);
      half3 background = chromaticBackdrop.eval(p).rgb;
      // Blend color within the union, then apply coverage once. Missing channel
      // coverage comes from the unshifted backdrop, not an opaque black sample.
      firstSample = half4((firstSample.rgb + background * (coverage - firstSample.a)) / coverage, 1);
      centerSample = half4((centerSample.rgb + background * (coverage - centerSample.a)) / coverage, 1);
      secondSample = half4((secondSample.rgb + background * (coverage - secondSample.a)) / coverage, 1);
    }
    int first = splitChannels == 2 ? 1 : 0;
    int second = splitChannels == 0 ? 1 : 2;
    half4 base = isolated_channel(centerSample, 3 - first - second);
    half4 firstLayer = isolated_channel(firstSample, first);
    half4 middle = firstChannelAdd != 0 ? add_channel(firstLayer, base)
                                        : firstChannelBlend.eval(firstLayer, base);
    half4 secondLayer = isolated_channel(secondSample, second);
    half4 result = secondChannelAdd != 0 ? add_channel(secondLayer, middle)
                                         : secondChannelBlend.eval(secondLayer, middle);
    return backgroundAware != 0 ? result * coverage : result;
  }
)";

inline void bind_chromatic_aberration(SkRuntimeEffectBuilder& builder,
    const core::EvaluatedEffect& effect, const sk_sp<SkShader>& backdrop) {
  builder.uniform("splitChannels") = static_cast<int>(effect.chromatic_aberration_channels);
  builder.uniform("backgroundAware") = int(effect.chromatic_aberration_background_aware && bool(backdrop));
  builder.child("chromaticBackdrop") = backdrop ? backdrop : SkShaders::Color(SK_ColorTRANSPARENT);
  builder.child("firstChannelBlend") = blend_mode_blender(effect.chromatic_aberration_first_blend);
  builder.child("secondChannelBlend") = blend_mode_blender(effect.chromatic_aberration_second_blend);
  builder.uniform("firstChannelAdd") = int(effect.chromatic_aberration_first_blend == core::BlendMode::add);
  builder.uniform("secondChannelAdd") = int(effect.chromatic_aberration_second_blend == core::BlendMode::add);
}

}  // namespace vecto::renderer::detail
