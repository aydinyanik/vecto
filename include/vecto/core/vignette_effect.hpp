#pragma once
#include "vecto/core/color.hpp"
#include <array>
#include <optional>
#include <string_view>

namespace vecto::core {
enum class VignetteSource { input_shape, input_bounds, external };
enum class VignetteDirection { inwards, outwards, centered };
inline constexpr std::array<std::string_view, 3> vignette_source_names{"input_shape", "input_bounds", "external"};
inline constexpr std::array<std::string_view, 3> vignette_source_labels{"Input Shape", "Input Bounds", "External Contour"};
inline constexpr std::array<std::string_view, 3> vignette_direction_names{"inwards", "outwards", "centered"};
inline constexpr std::array<std::string_view, 3> vignette_direction_labels{"Inwards", "Outwards", "Centered"};
std::string_view vignette_source_name(VignetteSource) noexcept;
std::string_view vignette_direction_name(VignetteDirection) noexcept;
std::optional<VignetteSource> parse_vignette_source(std::string_view) noexcept;
std::optional<VignetteDirection> parse_vignette_direction(std::string_view) noexcept;
struct VignetteSettings final {
  VignetteSource source{VignetteSource::input_shape};
  VignetteDirection direction{VignetteDirection::inwards};
  double radius{50}, offset{}, bias{}, roundness{}, inner_radius{.25};
  bool invert{};
  Color color{0.0, 0.0, 0.0, 1.0};
  friend bool operator==(const VignetteSettings&, const VignetteSettings&) = default;
};
struct VignettePatch final {
  std::optional<VignetteSource> source{};
  std::optional<VignetteDirection> direction{};
  std::optional<double> radius{}, offset{}, bias{}, roundness{}, inner_radius{};
  std::optional<bool> invert{};
  std::optional<Color> color{};
  friend bool operator==(const VignettePatch&, const VignettePatch&) = default;
};
struct VignetteParameter final {
  std::string_view property, label, tooltip;
  double VignetteSettings::* member;
  std::optional<double> VignettePatch::* patch;
  double minimum, maximum, neutral, display_scale, scrub_step;
  bool field;
};
inline constexpr std::array<VignetteParameter, 5> kVignetteParameters{{
  {"vignette.radius", "Feather Radius", "Adds softness to the broad, size-aware vignette falloff in owner-local units (world units on an FX Layer). Larger values spread the falloff farther. Supports spatial Fields.", &VignetteSettings::radius, &VignettePatch::radius, 0, 10000, 0, 1, 1, true},
  {"vignette.offset", "Offset", "Moves the contour in the selected direction, in owner-local units. Centered uses positive offsets outwards. Negative values reverse the shift. Supports spatial Fields.", &VignetteSettings::offset, &VignettePatch::offset, -10000, 10000, 0, 1, 1, true},
  {"vignette.bias", "Bias", "Shapes the smooth falloff: zero is Gaussian, positive concentrates darkening toward the outside, negative brings it inward. Supports spatial Fields.", &VignetteSettings::bias, &VignettePatch::bias, -1, 1, 0, 100, 1, true},
  {"vignette.roundness", "Roundness", "Rounds corners of the driving contour in owner-local units without changing the artwork. Smooth curves remain smooth.", &VignetteSettings::roundness, &VignettePatch::roundness, 0, 10000, 0, 1, 1, false},
  {"vignette.inner_radius", "Inner Radius", "Clear central region as a percentage of the contour radius. Darkening starts smoothly outside it; Bias preserves this boundary. Offset moves the falloff and Invert swaps its sides. Supports spatial Fields.", &VignetteSettings::inner_radius, &VignettePatch::inner_radius, 0, 1, 0, 100, 1, true},
}};
void apply_vignette_patch(VignetteSettings&, const VignettePatch&);
bool valid_vignette(const VignetteSettings&) noexcept;
} // namespace vecto::core
