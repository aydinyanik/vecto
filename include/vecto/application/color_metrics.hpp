#pragma once

#include "vecto/core/color.hpp"

namespace vecto::application {

// CIEDE2000 color difference between two colors (Lab D50, kL = kC = kH = 1).
[[nodiscard]] double delta_e_2000(core::Color a, core::Color b) noexcept;

// Total ink coverage in percent (C + M + Y + K) through the installed document
// CMYK conversion (see core::CmykConversionScope).
[[nodiscard]] double total_ink_coverage(core::Color color) noexcept;

// Press-gamut check through the installed CMYK conversion: the color survives a
// CMYK round trip within `tolerance` CIEDE2000. CMYK-authored colors always fit.
struct PrintFit final {
  bool printable{true};
  double delta_e{};          // Difference to the printable result.
  core::Color printable_color;  // Printable reproduction, tagged as CMYK ink.
};
[[nodiscard]] PrintFit print_fit(core::Color color, double tolerance = 2.0) noexcept;

// Common production blacks.
[[nodiscard]] constexpr core::Color pure_black_ink() noexcept { return core::cmyk_color(0, 0, 0, 1); }
[[nodiscard]] constexpr core::Color rich_black_ink() noexcept { return core::cmyk_color(.6, .4, .4, 1); }

}  // namespace vecto::application
