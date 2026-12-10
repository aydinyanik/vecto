#pragma once

#include "vecto/core/puzzle_intent.hpp"

#include <optional>
#include <string_view>

namespace vecto::core {

// Authored Puzzle parameters (docs/features/generators.md, "Puzzle"). Property ids are
// "puzzle.<member>". The tables drive the animation bindings, property catalog,
// editor validation and inspector presentation, so every consumer sees one list.

// X(member, label, minimum, maximum, integral)
#define VECTO_PUZZLE_NUMBERS(X)                                     \
  X(columns, "Columns", 1, 100, true)                               \
  X(rows, "Rows", 1, 100, true)                                     \
  X(piece_count, "Piece Count", 1, 10000, true)                     \
  X(flow_strength, "Flow Strength", 0, 1, false)                    \
  X(jitter, "Jitter", 0, 1, false)                                  \
  X(seed, "Seed", 0, 4294967295.0, true)                            \
  X(border_width, "Border Width", 0, 1000000, false)                \
  X(border_pieces, "Border Pieces", 1, 10000, true)                 \
  X(tab_size, "Tab Size", 0, 1, false)                              \
  X(tab_neck, "Neck", 0.05, 1, false)                               \
  X(tab_height, "Tab Height", 0, 3, false)                          \
  X(tab_position, "Position", 0, 1, false)                          \
  X(tab_variation, "Variation", 0, 1, false)                        \
  X(minimum_edge, "Minimum Edge", 0, 1000000, false)                \
  X(gap, "Gap", 0, 1000000, false)

// X(member, label, saved names)
#define VECTO_PUZZLE_CHOICES(X)                                     \
  X(outline, "Outline", kPuzzleOutlineNames)                        \
  X(layout, "Layout", kPuzzleLayoutNames)                           \
  X(border_cuts, "Border Cuts", kPuzzleBorderCutsNames)             \
  X(tab_style, "Tab Style", kPuzzleTabStyleNames)                   \
  X(output, "Output", kPuzzleOutputNames)

inline constexpr std::string_view kPuzzleInsetBorder = "puzzle.inset_border";
inline constexpr std::string_view kPuzzleOutlineShape = "puzzle.outline_shape";
inline constexpr std::string_view kPuzzleCutLines = "puzzle.cut_lines";
inline constexpr std::string_view kPuzzleTabProfile = "puzzle.tab_profile";

// Saved-name conversions used by the shared choice bindings.
[[nodiscard]] constexpr std::string_view puzzle_outline_name(PuzzleOutline value) noexcept {
  return puzzle_choice_name(value, kPuzzleOutlineNames);
}
[[nodiscard]] constexpr std::optional<PuzzleOutline> parse_puzzle_outline(std::string_view name) noexcept {
  return parse_puzzle_choice<PuzzleOutline>(name, kPuzzleOutlineNames);
}
[[nodiscard]] constexpr std::string_view puzzle_layout_name(PuzzleLayout value) noexcept {
  return puzzle_choice_name(value, kPuzzleLayoutNames);
}
[[nodiscard]] constexpr std::optional<PuzzleLayout> parse_puzzle_layout(std::string_view name) noexcept {
  return parse_puzzle_choice<PuzzleLayout>(name, kPuzzleLayoutNames);
}
[[nodiscard]] constexpr std::string_view puzzle_border_cuts_name(PuzzleBorderCuts value) noexcept {
  return puzzle_choice_name(value, kPuzzleBorderCutsNames);
}
[[nodiscard]] constexpr std::optional<PuzzleBorderCuts> parse_puzzle_border_cuts(std::string_view name) noexcept {
  return parse_puzzle_choice<PuzzleBorderCuts>(name, kPuzzleBorderCutsNames);
}
[[nodiscard]] constexpr std::string_view puzzle_tab_style_name(PuzzleTabStyle value) noexcept {
  return puzzle_choice_name(value, kPuzzleTabStyleNames);
}
[[nodiscard]] constexpr std::optional<PuzzleTabStyle> parse_puzzle_tab_style(std::string_view name) noexcept {
  return parse_puzzle_choice<PuzzleTabStyle>(name, kPuzzleTabStyleNames);
}
[[nodiscard]] constexpr std::string_view puzzle_output_name(PuzzleOutput value) noexcept {
  return puzzle_choice_name(value, kPuzzleOutputNames);
}
[[nodiscard]] constexpr std::optional<PuzzleOutput> parse_puzzle_output(std::string_view name) noexcept {
  return parse_puzzle_choice<PuzzleOutput>(name, kPuzzleOutputNames);
}

// Whether a Puzzle parameter takes part under `value`'s current modes. Inactive
// parameters stay authored and keyable; the inspector hides them.
[[nodiscard]] constexpr bool puzzle_property_active(const PuzzleIntent& value, std::string_view id) noexcept {
  const bool grid_like = value.layout == PuzzleLayout::grid || value.layout == PuzzleLayout::flow;
  const bool tabs = value.tab_style != PuzzleTabStyle::none;
  if (id == kPuzzleOutlineShape) return value.outline == PuzzleOutline::custom;
  if (id == "puzzle.columns" || id == "puzzle.rows" || id == "puzzle.jitter") return grid_like;
  if (id == "puzzle.flow_strength") return value.layout == PuzzleLayout::flow;
  if (id == "puzzle.piece_count") return value.layout == PuzzleLayout::irregular;
  if (id == kPuzzleCutLines) return value.layout == PuzzleLayout::cut_lines;
  if (id == "puzzle.border_width" || id == "puzzle.border_cuts") return value.inset_border;
  if (id == "puzzle.border_pieces")
    return value.inset_border && value.border_cuts == PuzzleBorderCuts::independent;
  if (id == kPuzzleTabProfile) return value.tab_style == PuzzleTabStyle::custom;
  if (id == "puzzle.tab_size" || id == "puzzle.tab_neck" || id == "puzzle.tab_height" ||
      id == "puzzle.tab_position" || id == "puzzle.tab_variation" || id == "puzzle.minimum_edge")
    return tabs && (id != "puzzle.tab_neck" || value.tab_style == PuzzleTabStyle::classic);
  return true;
}

}  // namespace vecto::core
