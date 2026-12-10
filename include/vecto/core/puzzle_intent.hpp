#pragma once

#include "vecto/core/document_primitives.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {

// Puzzle cuts its evaluated children into jigsaw pieces (docs/features/generators.md,
// "Puzzle"). Distances are generator-local units; fractions are 0..1.

enum class PuzzleOutline : std::uint8_t { content, bounding_box, custom };
enum class PuzzleLayout : std::uint8_t { grid, flow, irregular, cut_lines };
enum class PuzzleBorderCuts : std::uint8_t { aligned, independent };
enum class PuzzleTabStyle : std::uint8_t { classic, custom, none };
enum class PuzzleOutput : std::uint8_t { pieces, cut_lines, both };

// Saved names: never rename or reuse (backward compatibility).
inline constexpr std::array<std::string_view, 3> kPuzzleOutlineNames{
    "content", "bounding-box", "custom"};
inline constexpr std::array<std::string_view, 4> kPuzzleLayoutNames{
    "grid", "flow", "irregular", "cut-lines"};
inline constexpr std::array<std::string_view, 2> kPuzzleBorderCutsNames{
    "aligned", "independent"};
inline constexpr std::array<std::string_view, 3> kPuzzleTabStyleNames{
    "classic", "custom", "none"};
inline constexpr std::array<std::string_view, 3> kPuzzleOutputNames{
    "pieces", "cut-lines", "both"};

template <class Enum, std::size_t Count>
[[nodiscard]] constexpr std::string_view puzzle_choice_name(
    Enum value, const std::array<std::string_view, Count>& names) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < Count ? names[index] : std::string_view{};
}

template <class Enum, std::size_t Count>
[[nodiscard]] constexpr std::optional<Enum> parse_puzzle_choice(
    std::string_view name, const std::array<std::string_view, Count>& names) noexcept {
  for (std::size_t index = 0; index < Count; ++index) {
    if (names[index] == name) {
      return static_cast<Enum>(index);
    }
  }
  return std::nullopt;
}

inline constexpr std::uint32_t kPuzzleMaximumDivisions = 100;
inline constexpr std::uint32_t kPuzzleMaximumPieceCount = 10'000;
inline constexpr double kPuzzleMaximumDistance = 1'000'000.0;

struct PuzzleIntent final {
  PuzzleOutline outline{PuzzleOutline::content};
  // Structural references; nested referenced subtrees are excluded from the cut content.
  std::optional<Uuid> outline_shape;  // Custom outline: closed evaluated geometry
  std::optional<Uuid> cut_lines;      // Cut Lines layout: open and closed curves
  std::optional<Uuid> tab_profile;    // Custom tabs: open path, first to last point

  PuzzleLayout layout{PuzzleLayout::grid};
  std::uint32_t columns{6};
  std::uint32_t rows{4};
  std::uint32_t piece_count{24};  // Irregular
  double flow_strength{1.0};      // Flow: 0 = straight grid, 1 = fully relaxed
  double jitter{0.1};             // fraction of a cell
  std::uint32_t seed{1};

  bool inset_border{};
  double border_width{40.0};
  PuzzleBorderCuts border_cuts{PuzzleBorderCuts::aligned};
  std::uint32_t border_pieces{16};  // Independent

  PuzzleTabStyle tab_style{PuzzleTabStyle::classic};
  double tab_size{0.3};       // knob width / edge length
  double tab_neck{0.55};      // neck width / knob width
  double tab_height{0.9};     // protrusion / knob width
  double tab_position{0.5};   // along the edge
  double tab_variation{0.2};  // per-edge randomization of size, position, height
  double minimum_edge{12.0};  // shorter shared edges stay plain

  double gap{};
  PuzzleOutput output{PuzzleOutput::pieces};

  friend bool operator==(const PuzzleIntent&, const PuzzleIntent&) = default;
};

[[nodiscard]] inline bool valid_puzzle_intent(const PuzzleIntent& value) {
  for (const auto& reference : {value.outline_shape, value.cut_lines, value.tab_profile}) {
    if (reference && !is_uuid_v7(reference->text())) {
      return false;
    }
  }
  const auto in_range = [](double number, double low, double high) {
    return std::isfinite(number) && number >= low && number <= high;
  };
  return puzzle_choice_name(value.outline, kPuzzleOutlineNames).size() &&
      puzzle_choice_name(value.layout, kPuzzleLayoutNames).size() &&
      puzzle_choice_name(value.border_cuts, kPuzzleBorderCutsNames).size() &&
      puzzle_choice_name(value.tab_style, kPuzzleTabStyleNames).size() &&
      puzzle_choice_name(value.output, kPuzzleOutputNames).size() &&
      value.columns >= 1 && value.columns <= kPuzzleMaximumDivisions &&
      value.rows >= 1 && value.rows <= kPuzzleMaximumDivisions &&
      value.piece_count >= 1 && value.piece_count <= kPuzzleMaximumPieceCount &&
      value.border_pieces >= 1 && value.border_pieces <= kPuzzleMaximumPieceCount &&
      in_range(value.flow_strength, 0.0, 1.0) &&
      in_range(value.jitter, 0.0, 1.0) &&
      in_range(value.border_width, 0.0, kPuzzleMaximumDistance) &&
      in_range(value.tab_size, 0.0, 1.0) &&
      in_range(value.tab_neck, 0.05, 1.0) &&
      in_range(value.tab_height, 0.0, 3.0) &&
      in_range(value.tab_position, 0.0, 1.0) &&
      in_range(value.tab_variation, 0.0, 1.0) &&
      in_range(value.minimum_edge, 0.0, kPuzzleMaximumDistance) &&
      in_range(value.gap, 0.0, kPuzzleMaximumDistance);
}

}  // namespace vecto::core
