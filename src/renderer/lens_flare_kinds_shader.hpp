#pragma once

#include "vecto/core/evaluated_lens_flare.hpp"
#include "include/core/SkM44.h"

#include <string_view>

namespace vecto::renderer::detail {
// The LF-2a element kinds of the Lens Flare shader (skia_lens_flare.cpp): SkSL
// functions inserted before main() and the branch inserted into its instance loop.
// Only the extended shader variants carry them.
[[nodiscard]] std::string_view lens_flare_kind_functions() noexcept;
[[nodiscard]] std::string_view lens_flare_kind_branch() noexcept;
// Packs a Ring, Star or Caustic instance into its uniform slots; other kinds are left
// as skia_lens_flare.cpp packed them.
void pack_lens_flare_kind(const core::LensFlareInstance&, SkV4& form, SkV4& ring, SkV4& axis, SkV4& extra) noexcept;
} // namespace vecto::renderer::detail
