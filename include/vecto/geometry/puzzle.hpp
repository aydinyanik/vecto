#pragma once

#include "vecto/core/puzzle_intent.hpp"
#include "vecto/geometry/generate.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>
#include <vector>

namespace vecto::geometry {

// Field target ids read through PuzzleLayoutInput::context. Jitter is read at every
// interior grid crossing, the tab values at every shared edge's midpoint and Gap at
// every piece center.
inline constexpr std::string_view kPuzzleJitter = "puzzle.jitter";
inline constexpr std::string_view kPuzzleTabSize = "puzzle.tab_size";
inline constexpr std::string_view kPuzzleTabHeight = "puzzle.tab_height";
inline constexpr std::string_view kPuzzleTabVariation = "puzzle.tab_variation";
inline constexpr std::string_view kPuzzleGap = "puzzle.gap";

// One cut piece: a closed outline in generator-local coordinates. `key` is stable
// for an unchanged layout topology (it does not depend on tab or gap settings), so
// Effector randomness and selection survive tab edits.
struct PuzzlePiece final {
  core::CanonicalPath outline;
  core::Point center{};  // area centroid of the uncut cell, the piece's pivot
  std::uint64_t key{};
  bool border{};  // part of the Inset Border ring
};

struct PuzzleLayoutResult final {
  std::vector<PuzzlePiece> pieces;
  // Shared piece borders (each once) plus the outline, for the Cut Lines output.
  core::CanonicalPath cut_lines;
  bool overflow{};
};

struct PuzzleLayoutInput final {
  // Closed region to cut (outline already resolved by the evaluator; holes allowed).
  core::CanonicalPath region;
  // Cut Lines layout: user curves, open or closed, generator-local.
  std::vector<core::CanonicalPath> cut_lines;
  // Custom tabs: open profile path; empty uses Classic.
  std::optional<core::CanonicalPath> tab_profile;
  // Optional spatial Field sampling for Jitter/Tab Size/Tab Height/Variation/Gap,
  // read at each crossing, edge midpoint or piece center. Null reads the base value.
  const GenerateEvaluationContext* context{};
  std::size_t segment_budget{1'000'000};
  // False skips Gap: the caller does not draw the pieces (Output Cut Lines).
  bool apply_gap{true};
  // Runs work(begin, end) over [0, count) on the caller's workers; empty runs serially.
  // Gap offsets (one Boolean per piece) are spread over it.
  std::function<void(std::size_t, const std::function<void(std::size_t, std::size_t)>&)> parallel;
};

[[nodiscard]] PuzzleLayoutResult make_puzzle_layout(
    const PuzzleLayoutInput& input, const core::PuzzleIntent& intent);

}  // namespace vecto::geometry
