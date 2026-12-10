#pragma once

#include "vecto/core/evaluated_lens_flare.hpp"
#include "include/core/SkM44.h"

#include <array>
#include <cstddef>
#include <span>
#include <string_view>
#include <utility>

namespace vecto::renderer::detail {
inline constexpr int kLensFlareBatch = 48;

// The LF-7 shader variant ("featured") of the Lens Flare shader (skia_lens_flare.cpp,
// lens_flare_kinds_shader.cpp): the earlier sources carry $LF7_*$ markers that every
// earlier variant replaces with nothing, so their sources and pixels never change; a
// batch holding an instance with an LF-7 value (core::lens_flare_instance_featured)
// draws with the markers replaced by lens_flare_feature_code(). Its extra uniforms:
//   rayA  = (inner radius, inner softness, ray softness, rainbow)
//   rayB  = (cone direction, cone half spread (pi: none), cone softness, thickness jitter)
//   rampA = (ramp at the start, complexity), rampB = (ramp in the middle, ramp on),
//   rampC = (ramp at the end, -)
// and per kind in otherwise unused slots: streak ring = (offset, chromatic split, glow
// width, asymmetry), axis = (break up, piece size, piece spread, seed), extra.x = stick
// to lens; ring ring.x = arc softness, rayA = (streaks, count, length, rainbow), rayB.x =
// seed; ghost geo.w = fill gradient; glow form.w = angle.
// A fan (kind 9) packs form = (taper, -, -, -).
struct LensFlareFeatureArrays final {
  std::array<SkV4, kLensFlareBatch> ray_a{}, ray_b{}, ramp_a{}, ramp_b{}, ramp_c{};
};
using LensFlareShaderCode = std::pair<std::string_view, std::string_view>;
// Every LF-7 marker with its code in the featured variant.
[[nodiscard]] std::span<const LensFlareShaderCode> lens_flare_feature_code() noexcept;
// The Lens Sweep warp, shared with the Textured pass so a ghost's Texture bends with its rim.
[[nodiscard]] std::string_view lens_flare_ghost_lens_space_code() noexcept;
// The featured variant's kind branch (in place of lens_flare_kind_branch()), with the
// Chroma Fan; and its extra kind functions after lens_flare_kind_functions().
[[nodiscard]] std::string_view lens_flare_feature_branch() noexcept;
[[nodiscard]] std::string_view lens_flare_feature_functions() noexcept;
// Packs the instance's LF-7 values into slot `slot`. Every earlier variant ignores what
// this writes, so it runs for every instance.
void pack_lens_flare_features(const core::LensFlareInstance&, std::size_t slot, SkV4& geo, SkV4& form, SkV4& ring,
                              SkV4& axis, SkV4& extra, LensFlareFeatureArrays&) noexcept;
} // namespace vecto::renderer::detail
