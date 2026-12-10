#pragma once

#include "vecto/core/document_primitives.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

// A modifier's Input tab: which parts of its input it operates on, chosen by
// selection-set name (docs/features/fields-effectors.md, Object Input).
enum class InputOperation : std::uint8_t { add, subtract, intersect, exclude };
// What happens to the parts the rows do not select.
enum class InputUnselected : std::uint8_t { keep, remove };
// How a per-contour modifier reads a point set.
enum class InputContourMatch : std::uint8_t { any_point, all_points };

struct InputRow final {
  Uuid id{make_uuid_v7()};
  InputOperation operation{InputOperation::add};
  // Case-insensitive name patterns with * and ?; an empty Objects pattern matches every owner.
  std::string set_pattern;
  std::string object_pattern{"*"};
  bool invert{};
  bool enabled{true};
  friend bool operator==(const InputRow&, const InputRow&) = default;
};

struct ModifierInput final {
  std::vector<InputRow> rows;
  InputUnselected unselected{InputUnselected::keep};
  InputContourMatch contour_match{InputContourMatch::any_point};
  friend bool operator==(const ModifierInput&, const ModifierInput&) = default;
};

inline constexpr std::size_t kMaxInputRows = 64;
inline constexpr std::size_t kMaxInputPatternLength = 256;
inline constexpr std::string_view kInputUnselected = "input.unselected";
inline constexpr std::string_view kInputContourMatch = "input.contour_match";
inline constexpr std::string_view kInputRowPrefix = "input.row.";

// Animated row members: input.row.<row id>.<member>.
inline std::string input_row_property(const Uuid& row, std::string_view member) {
  return std::string(kInputRowPrefix) + row.text() + "." + std::string(member);
}

// True when an enabled row restricts the input.
[[nodiscard]] inline bool modifier_input_active(const ModifierInput& input) noexcept {
  for (const auto& row : input.rows)
    if (row.enabled) return true;
  return false;
}

// Stored and keyed names of the Input choices (text values that hold until the next key).
inline constexpr std::array<std::string_view, 4> kInputOperationNames{"add", "subtract", "intersect", "exclude"};
inline constexpr std::array<std::string_view, 2> kInputUnselectedNames{"keep", "remove"};
inline constexpr std::array<std::string_view, 2> kInputContourMatchNames{"any-point", "all-points"};
template <class Enum, std::size_t N>
[[nodiscard]] constexpr std::string_view input_choice_name(Enum value, const std::array<std::string_view, N>& names) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < N ? names[index] : names[0];
}
template <class Enum, std::size_t N>
[[nodiscard]] constexpr std::optional<Enum> parse_input_choice(std::string_view value,
                                                             const std::array<std::string_view, N>& names) noexcept {
  for (std::size_t index = 0; index < N; ++index)
    if (names[index] == value) return static_cast<Enum>(index);
  return std::nullopt;
}
inline std::string_view input_operation_name(InputOperation value) noexcept { return input_choice_name(value, kInputOperationNames); }
inline std::optional<InputOperation> parse_input_operation(std::string_view value) noexcept {
  return parse_input_choice<InputOperation>(value, kInputOperationNames);
}
inline std::string_view input_unselected_name(InputUnselected value) noexcept { return input_choice_name(value, kInputUnselectedNames); }
inline std::optional<InputUnselected> parse_input_unselected(std::string_view value) noexcept {
  return parse_input_choice<InputUnselected>(value, kInputUnselectedNames);
}
inline std::string_view input_contour_match_name(InputContourMatch value) noexcept {
  return input_choice_name(value, kInputContourMatchNames);
}
inline std::optional<InputContourMatch> parse_input_contour_match(std::string_view value) noexcept {
  return parse_input_choice<InputContourMatch>(value, kInputContourMatchNames);
}

// Case-insensitive (ASCII) match after trimming both sides; * matches any run and ?
// one character (a whole UTF-8 sequence).
[[nodiscard]] bool name_pattern_matches(std::string_view pattern, std::string_view name) noexcept;

[[nodiscard]] bool valid_modifier_input(const ModifierInput& input) noexcept;

}  // namespace vecto::core
