#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <type_traits>
#include "vecto/core/document_primitives.hpp"

namespace vecto::core {
enum class MazeLayout : std::uint8_t { square_grid, input_cells };
inline std::string_view maze_layout_name(MazeLayout value) {
  switch (value) { case MazeLayout::square_grid: return "square-grid"; case MazeLayout::input_cells: return "input-cells"; }
  return {};
}
inline std::optional<MazeLayout> parse_maze_layout(std::string_view name) {
  if (name == "square-grid") return MazeLayout::square_grid;
  if (name == "input-cells") return MazeLayout::input_cells;
  return std::nullopt;
}
enum class MazeAlgorithm : std::uint8_t { recursive_backtracker, aldous_broder, kruskal, prim, wilson };
enum class MazeCutMode : std::uint8_t { subtract, keep_inside };
inline std::string_view maze_cut_mode_name(MazeCutMode value) {
  switch(value) {case MazeCutMode::subtract:return "subtract";case MazeCutMode::keep_inside:return "keep-inside";}
  return {};
}
inline std::optional<MazeCutMode> parse_maze_cut_mode(std::string_view name) {
  if(name=="subtract")return MazeCutMode::subtract;
  if(name=="keep-inside")return MazeCutMode::keep_inside;
  return std::nullopt;
}
inline constexpr std::array<std::string_view, 5> kMazeAlgorithms{
    "recursive-backtracker", "aldous-broder", "kruskal", "prim", "wilson"};
inline std::string_view maze_algorithm_name(MazeAlgorithm value) {
  const auto i = static_cast<std::size_t>(value);
  return i < kMazeAlgorithms.size() ? kMazeAlgorithms[i] : std::string_view{};
}
inline std::optional<MazeAlgorithm> parse_maze_algorithm(std::string_view name) {
  for (std::size_t i = 0; i < kMazeAlgorithms.size(); ++i)
    if (kMazeAlgorithms[i] == name) return static_cast<MazeAlgorithm>(i);
  return std::nullopt;
}
struct MazeIntent final {
  MazeLayout layout{MazeLayout::square_grid};
  MazeAlgorithm algorithm{MazeAlgorithm::recursive_backtracker};
  MazeCutMode cut_mode{MazeCutMode::subtract};
  std::optional<Uuid> cutters, solution_source;
  bool automatic_openings{true}, show_solution{};
  // Extents are a fallback only. Input shapes and manual opening coordinates
  // are evaluated in generator-local space; snapping never changes authored intent.
#define VECTO_MAZE_NUMBER(M, L, LOW, HIGH, D, I) std::conditional_t<I, std::uint32_t, double> M{D};
#include "vecto/core/maze_numbers.inc"
#undef VECTO_MAZE_NUMBER
  friend bool operator==(const MazeIntent&, const MazeIntent&) = default;
};
inline bool valid_maze_intent(const MazeIntent& value) {
  if (maze_algorithm_name(value.algorithm).empty() || maze_layout_name(value.layout).empty() || maze_cut_mode_name(value.cut_mode).empty()) return false;
#define VECTO_MAZE_NUMBER(M, L, LOW, HIGH, D, I) \
  if (!std::isfinite(double(value.M)) || double(value.M) < LOW || double(value.M) > HIGH) return false;
#include "vecto/core/maze_numbers.inc"
#undef VECTO_MAZE_NUMBER
  return true;
}
}  // namespace vecto::core
