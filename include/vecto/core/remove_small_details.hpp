#pragma once
#include "vecto/core/document_primitives.hpp"
#include <array>
#include <optional>
#include <string_view>

namespace vecto::core {
enum class RemoveSmallDetailsMode { mask, color };
enum class RemoveSmallDetailsTarget { black, white, both };
enum class RemoveSmallDetailsSelection { all, picked };
inline constexpr std::array<std::string_view, 2> remove_small_details_mode_names{"mask", "color"};
inline constexpr std::array<std::string_view, 2> remove_small_details_mode_labels{"Mask", "Color"};
inline constexpr std::array<std::string_view, 3> remove_small_details_target_names{"black", "white", "both"};
inline constexpr std::array<std::string_view, 3> remove_small_details_target_labels{"Black", "White", "Both"};
inline constexpr std::array<std::string_view, 2> remove_small_details_selection_names{"all", "picked"};
inline constexpr std::array<std::string_view, 2> remove_small_details_selection_labels{"All Colors", "Picked Color"};
[[nodiscard]] std::string_view remove_small_details_mode_name(RemoveSmallDetailsMode) noexcept;
[[nodiscard]] std::optional<RemoveSmallDetailsMode> parse_remove_small_details_mode(std::string_view) noexcept;
[[nodiscard]] std::string_view remove_small_details_target_name(RemoveSmallDetailsTarget) noexcept;
[[nodiscard]] std::optional<RemoveSmallDetailsTarget> parse_remove_small_details_target(std::string_view) noexcept;
[[nodiscard]] std::string_view remove_small_details_selection_name(RemoveSmallDetailsSelection) noexcept;
[[nodiscard]] std::optional<RemoveSmallDetailsSelection> parse_remove_small_details_selection(std::string_view) noexcept;

struct RemoveSmallDetailsSettings final {
  RemoveSmallDetailsMode mode{RemoveSmallDetailsMode::mask};
  RemoveSmallDetailsTarget target{RemoveSmallDetailsTarget::black};
  RemoveSmallDetailsSelection selection{RemoveSmallDetailsSelection::all};
  double maximum_area{16};
  double threshold{.5};
  double color_tolerance{.08};
  Color target_color{0, 0, 0, 255};
  friend bool operator==(const RemoveSmallDetailsSettings&, const RemoveSmallDetailsSettings&) = default;
};
struct RemoveSmallDetailsPatch final {
  std::optional<RemoveSmallDetailsMode> mode;
  std::optional<RemoveSmallDetailsTarget> target;
  std::optional<RemoveSmallDetailsSelection> selection;
  std::optional<double> maximum_area, threshold, color_tolerance;
  std::optional<Color> target_color;
  friend bool operator==(const RemoveSmallDetailsPatch&, const RemoveSmallDetailsPatch&) = default;
};
struct RemoveSmallDetailsParameter final {
  std::string_view property, label, tooltip;
  double RemoveSmallDetailsSettings::* member;
  std::optional<double> RemoveSmallDetailsPatch::* patch;
  double minimum, maximum, display_scale, scrub_step;
};
inline constexpr std::array<RemoveSmallDetailsParameter, 3> kRemoveSmallDetailsParameters{{
  {"remove_small_details.maximum_area", "Maximum Area", "Remove islands up to this area in local square units. Zero bypasses cleanup; long thin folds survive by area.",
    &RemoveSmallDetailsSettings::maximum_area, &RemoveSmallDetailsPatch::maximum_area, 0, 1000000, 1, 1},
  {"remove_small_details.threshold", "Mask Threshold", "Linear luminance dividing black and white mask regions. Surviving pixels retain their input values.",
    &RemoveSmallDetailsSettings::threshold, &RemoveSmallDetailsPatch::threshold, 0, 1, 100, 1},
  {"remove_small_details.color_tolerance", "Color Tolerance", "Perceptual OKLab range for connected colors and picked-color matching. Larger values group more color variation.",
    &RemoveSmallDetailsSettings::color_tolerance, &RemoveSmallDetailsPatch::color_tolerance, 0, 1, 100, 1},
}};
[[nodiscard]] bool remove_small_details_parameter_applies(const RemoveSmallDetailsSettings&, std::string_view) noexcept;
void apply_remove_small_details_patch(RemoveSmallDetailsSettings&, const RemoveSmallDetailsPatch&);
[[nodiscard]] bool valid_remove_small_details(const RemoveSmallDetailsSettings&) noexcept;
} // namespace vecto::core
