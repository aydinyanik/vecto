#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

namespace vecto::core {

enum class NeighborhoodSize { three, five, seven, nine };
enum class NeighborhoodCombine {
  weighted_sum, average, minimum, maximum, median, range, difference,
  absolute_difference, product
};
enum class NeighborhoodNormalize { automatic, none, custom };

template<class T> inline constexpr auto neighborhood_enum_names = std::array<std::string_view, 0>{};
template<> inline constexpr auto neighborhood_enum_names<NeighborhoodSize> =
    std::array<std::string_view, 4>{"3x3", "5x5", "7x7", "9x9"};
template<> inline constexpr auto neighborhood_enum_names<NeighborhoodCombine> =
    std::array<std::string_view, 9>{"weighted_sum", "average", "minimum", "maximum",
        "median", "range", "difference", "absolute_difference", "product"};
template<> inline constexpr auto neighborhood_enum_names<NeighborhoodNormalize> =
    std::array<std::string_view, 3>{"auto", "none", "custom"};

template<class T> constexpr std::string_view neighborhood_enum_name(T value) {
  const auto index = static_cast<std::size_t>(value);
  return index < neighborhood_enum_names<T>.size() ? neighborhood_enum_names<T>[index] : "";
}
template<class T> constexpr std::optional<T> parse_neighborhood_enum(std::string_view value) {
  for (std::size_t i = 0; i < neighborhood_enum_names<T>.size(); ++i)
    if (neighborhood_enum_names<T>[i] == value) return static_cast<T>(i);
  return std::nullopt;
}

// Fixed, centered coordinates survive size/mode changes and retain their tracks.
// Cells outside the selected window are dormant, not removed or renumbered.
inline constexpr std::size_t kNeighborhoodCells = 81;
inline constexpr std::size_t kNeighborhoodCenter = 40;
constexpr std::size_t neighborhood_cell(int x, int y) {
  return static_cast<std::size_t>((y + 4) * 9 + x + 4);
}
constexpr int neighborhood_width(NeighborhoodSize size) { return 3 + 2 * static_cast<int>(size); }
constexpr bool neighborhood_cell_visible(NeighborhoodSize size, std::size_t cell) {
  // std::abs is not constexpr before C++23 on every standard library.
  const int radius = neighborhood_width(size) / 2;
  const int x = static_cast<int>(cell % 9) - 4;
  const int y = static_cast<int>(cell / 9) - 4;
  return (x < 0 ? -x : x) <= radius && (y < 0 ? -y : y) <= radius;
}
constexpr auto neighborhood_sharpen_weights() {
  std::array<double, kNeighborhoodCells> weights{};
  weights[40] = 5; weights[31] = weights[39] = weights[41] = weights[49] = -1;
  return weights;
}
constexpr auto neighborhood_enabled_cells() {
  std::array<bool, kNeighborhoodCells> enabled{};
  enabled.fill(true);
  return enabled;
}
struct NeighborhoodSettings final {
#define NEIGHBORHOOD_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "neighborhood_fields.inc"
#undef NEIGHBORHOOD_FIELD
  std::array<double, kNeighborhoodCells> weights{neighborhood_sharpen_weights()};
  std::array<bool, kNeighborhoodCells> enabled{neighborhood_enabled_cells()};
  friend bool operator==(const NeighborhoodSettings&, const NeighborhoodSettings&) = default;
};
struct NeighborhoodPatch final {
#define NEIGHBORHOOD_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "neighborhood_fields.inc"
#undef NEIGHBORHOOD_FIELD
  std::array<std::optional<double>, kNeighborhoodCells> weights;
  std::array<std::optional<bool>, kNeighborhoodCells> enabled;
  friend bool operator==(const NeighborhoodPatch&, const NeighborhoodPatch&) = default;
};
inline void apply_neighborhood_patch(NeighborhoodSettings& value, const NeighborhoodPatch& patch) {
#define NEIGHBORHOOD_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "neighborhood_fields.inc"
#undef NEIGHBORHOOD_FIELD
  for (std::size_t i = 0; i < kNeighborhoodCells; ++i) {
    if (patch.weights[i]) value.weights[i] = *patch.weights[i];
    if (patch.enabled[i]) value.enabled[i] = *patch.enabled[i];
  }
}
inline NeighborhoodPatch neighborhood_patch(const NeighborhoodSettings& value) {
  NeighborhoodPatch result;
#define NEIGHBORHOOD_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) result.MEMBER = value.MEMBER;
#include "neighborhood_fields.inc"
#undef NEIGHBORHOOD_FIELD
  for (std::size_t i = 0; i < kNeighborhoodCells; ++i) {
    result.weights[i] = value.weights[i]; result.enabled[i] = value.enabled[i];
  }
  return result;
}
template<class T> bool valid_neighborhood_field(T value, double low, double high) {
  if constexpr (std::is_enum_v<T>) return !neighborhood_enum_name(value).empty();
  else if constexpr (std::is_same_v<T, bool>) return true;
  else return std::isfinite(double(value)) && double(value) >= low && double(value) <= high;
}
inline bool valid_neighborhood(const NeighborhoodSettings& value) {
#define NEIGHBORHOOD_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) \
  if (!valid_neighborhood_field(value.MEMBER, LOW, HIGH)) return false;
#include "neighborhood_fields.inc"
#undef NEIGHBORHOOD_FIELD
  return std::ranges::all_of(value.weights, [](double v) { return std::isfinite(v) && std::abs(v) <= 10000.; });
}
inline std::string neighborhood_cell_field(std::size_t index, bool enabled = false) {
  return std::string(enabled ? "neighborhood.enabled." : "neighborhood.weights.") + std::to_string(index);
}
template<class Settings, class Visitor>
bool visit_neighborhood_cell(Settings& settings, std::string_view field, Visitor&& visit) {
  const bool enabled = field.starts_with("neighborhood.enabled.");
  if (!enabled && !field.starts_with("neighborhood.weights.")) return false;
  field.remove_prefix(21);
  std::size_t index{};
  const auto [end, error] = std::from_chars(field.data(), field.data() + field.size(), index);
  if (error != std::errc{} || end != field.data() + field.size() || index >= kNeighborhoodCells ||
      field != std::to_string(index)) return false;
  if (enabled) return visit(settings.enabled[index], 0., 1.);
  return visit(settings.weights[index], -10000., 10000.);
}

struct NeighborhoodPreset final {
  std::string_view name;
  std::string_view category;
  std::array<double, 9> weights;
  NeighborhoodCombine combine{NeighborhoodCombine::weighted_sum};
  double result_offset{};
  NeighborhoodNormalize normalize{NeighborhoodNormalize::automatic};
  double divisor{1.};
  double offset{};
};
inline constexpr std::array<NeighborhoodPreset, 19> kNeighborhoodPresets{{
  {"Identity", "Basic", {0,0,0, 0,1,0, 0,0,0}},
  {"Soft Blur", "Basic", {1,1,1, 1,1,1, 1,1,1}, NeighborhoodCombine::average},
  {"Smooth Blur", "Basic", {1,2,1, 2,4,2, 1,2,1}},
  {"Sharpen", "Detail", {0,-1,0, -1,5,-1, 0,-1,0}},
  {"Hard Sharpen", "Detail", {-1,-1,-1, -1,9,-1, -1,-1,-1}},
  {"Fine Detail", "Detail", {0,-1,0, -1,4,-1, 0,-1,0}},
  {"High Pass", "Detail", {-1,-1,-1, -1,8,-1, -1,-1,-1}, NeighborhoodCombine::weighted_sum,
      0., NeighborhoodNormalize::custom, 9., .5},
  {"Local Contrast", "Detail", {1,1,1, 1,1,1, 1,1,1}, NeighborhoodCombine::range},
  {"Edge Detect", "Edges", {-1,-1,-1, -1,8,-1, -1,-1,-1}},
  {"Horizontal Edges", "Edges", {-1,-2,-1, 0,0,0, 1,2,1}},
  {"Vertical Edges", "Edges", {-1,0,1, -2,0,2, -1,0,1}},
  {"Diagonal Edges", "Edges", {-2,-1,0, -1,0,1, 0,1,2}},
  {"Directional Difference", "Edges", {0,0,0, 0,1,-1, 0,0,0}, NeighborhoodCombine::absolute_difference},
  {"Emboss", "Stylize", {-2,-1,0, -1,1,1, 0,1,2}, NeighborhoodCombine::weighted_sum, .5},
  {"Fine Emboss", "Stylize", {-1,-1,0, -1,1,1, 0,1,1}, NeighborhoodCombine::weighted_sum, .5},
  {"Pixel Shift", "Stylize", {0,0,0, 0,0,1, 0,0,0}},
  {"Dark Grow", "Neighborhood", {1,1,1, 1,1,1, 1,1,1}, NeighborhoodCombine::minimum},
  {"Bright Grow", "Neighborhood", {1,1,1, 1,1,1, 1,1,1}, NeighborhoodCombine::maximum},
  {"Speckle Cleaner", "Neighborhood", {1,1,1, 1,1,1, 1,1,1}, NeighborhoodCombine::median}
}};
inline NeighborhoodSettings neighborhood_preset(std::size_t index) {
  NeighborhoodSettings result;
  if (index >= kNeighborhoodPresets.size()) return result;
  const auto& preset = kNeighborhoodPresets[index];
  result.weights.fill(0); result.enabled.fill(false);
  result.combine = preset.combine; result.result_offset = preset.result_offset;
  result.normalize = preset.normalize; result.divisor = preset.divisor; result.offset = preset.offset;
  for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
    const auto cell = neighborhood_cell(x, y);
    result.weights[cell] = preset.weights[static_cast<std::size_t>((y + 1) * 3 + x + 1)];
    result.enabled[cell] = preset.combine == NeighborhoodCombine::weighted_sum || result.weights[cell] != 0;
  }
  return result;
}
}  // namespace vecto::core
