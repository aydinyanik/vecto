#pragma once

#include "vecto/core/document.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace vecto::application {

// Lab (ICC-007) edits absolute CIELAB D50 values and tags results as Lab; the
// other models edit the document profile and tag results with its RGB encoding.
// CMYK (ICC-008) edits ink percentages in the document CMYK profile (through the
// installed converter) and tags results as CMYK.
enum class ColorModel : std::uint8_t { oklch, hwb, hsl, hsv, rgb, lab, cmyk };
inline constexpr std::array kColorModels{ColorModel::oklch, ColorModel::hwb, ColorModel::hsl,
                                         ColorModel::hsv, ColorModel::rgb, ColorModel::lab,
                                         ColorModel::cmyk};

struct ColorChannels final {
  std::array<double, 3> values{};  // CMYK: C, M, Y in percent.
  double alpha{1.0};
  double black{};                  // CMYK K in percent; unused by other models.
};

// RGB/H* coordinates use the document editing profile. OKLCH is absolute and
// unclipped, matching color-component animation; RGB results carry the profile's
// encoded tag. Any relative signed/HDR graphical range belongs to picker UI state.
[[nodiscard]] ColorChannels color_channels(core::Color color, ColorModel model,
    core::ColorProfile gamut = core::ColorProfile::srgb) noexcept;
[[nodiscard]] core::Color color_from_channels(ColorChannels channels, ColorModel model,
    core::ColorProfile gamut = core::ColorProfile::srgb) noexcept;
// Destination feedback only: authored colors are never clamped. `outside` means a
// negative component in the profile's primaries; `above_range` exceeds its SDR range.
enum class GamutFit : std::uint8_t { inside, above_range, outside };
[[nodiscard]] GamutFit color_gamut_fit(core::Color color, core::ColorProfile profile) noexcept;
[[nodiscard]] std::string color_model_css(core::Color color, ColorModel model);
[[nodiscard]] std::string color_rgba_string(core::Color color);
[[nodiscard]] std::optional<core::Color> parse_color_string(std::string_view text) noexcept;
[[nodiscard]] std::string_view color_model_name(ColorModel model) noexcept;
[[nodiscard]] core::Color with_sampled_rgb(core::Color original,
                                           core::Color sampled) noexcept;

}  // namespace vecto::application
