#pragma once

#include "vecto/geometry/generate.hpp"

namespace vecto::geometry {
// Closed inputs are unioned in generator-local space. Only complete square cells
// inside the filled region participate, preserving holes and stair-step silhouettes.
// Disconnected regions receive independent solvable mazes. Empty input uses the
// authored rectangle only when the caller has no source children.
// Input Cells preserves straight-sided tiles and their shared-edge adjacency.
[[nodiscard]] GenerateResult evaluate_maze(std::span<const core::CanonicalPath> inputs,
    const core::MazeIntent& intent, std::size_t segment_budget = 100000,
    bool rectangle_fallback = true, std::span<const core::CanonicalPath> cutters = {},
    bool retain_solution = false);
}  // namespace vecto::geometry
