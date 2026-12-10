#pragma once
#include "vecto/core/color.hpp"
#include <array>
#include <memory>
#include <vector>

// Color tables of the Separations Preview: ICC conversions sampled once per output
// condition, so plates and their display never call the ICC engine per pixel.
namespace vecto::application::separation_detail {

// Encoded RGB of `profile` into output CMYK (33^3 grid, trilinear).
class RgbTable final {
 public:
  RgbTable(core::ColorProfile profile, const core::CmykConverter* output);
  [[nodiscard]] std::array<float, 4> operator()(float r, float g, float b) const noexcept;

 private:
  std::vector<std::array<float, 4>> values_;
};

// Output CMYK into linear sRGB (17^4 grid, quadrilinear).
class CmykDisplayTable final {
 public:
  explicit CmykDisplayTable(const core::CmykConverter* output);
  [[nodiscard]] std::array<float, 3> operator()(const std::array<float, 4>& cmyk) const noexcept;

 private:
  std::vector<std::array<float, 3>> values_;
};

// Shared, bounded caches keyed by the converter's identity (null: uncalibrated).
[[nodiscard]] std::shared_ptr<const RgbTable> rgb_table(core::ColorProfile profile,
                                                        const core::CmykConverter* output);
[[nodiscard]] std::shared_ptr<const CmykDisplayTable> cmyk_display_table(const core::CmykConverter* output);

}  // namespace vecto::application::separation_detail
