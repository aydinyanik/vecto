#pragma once
#include "include/core/SkRefCnt.h"
#include <cstdint>
class SkShader;
namespace vecto::core { enum class SdfBlendColorSpace : std::uint8_t; enum class SdfBlendOverlap : std::uint8_t; }
namespace vecto::renderer::detail {
// The SDF Blend final pass. `state` holds the three nearest signed distances
// (raster pixels) and color1..3 those objects' premultiplied interior colors.
// The two nearest form the modifier's compact smooth union; all three blend
// colors with distance weights in the chosen Color Interpolation space.
struct SdfBlendCompositeInputs final {
  sk_sp<SkShader> state, color1, color2, color3;
  sk_sp<SkShader> distance, strength, color_blend; // Parameter maps; distance in pixels.
};
[[nodiscard]] sk_sp<SkShader> sdf_blend_composite_shader(core::SdfBlendColorSpace, core::SdfBlendOverlap,
    const SdfBlendCompositeInputs&);
}
