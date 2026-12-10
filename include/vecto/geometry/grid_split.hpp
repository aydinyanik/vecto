#pragma once

#include "vecto/geometry/generate.hpp"
#include <functional>

namespace vecto::geometry {

inline constexpr std::size_t kMaximumNestedGridCells = 8192;

struct GridCell final {
  core::CanonicalPath path;
  std::uint64_t key{};
  std::uint32_t depth{};
};

struct GridCells final {
  std::vector<GridCell> cells;
  bool overflow{};
};

// Stable tree identities and reference-cell centers are independent of split
// bias/progress. Bounds and all Field sample coordinates are modifier-local.
// Optional fitting refines rejected boundary cells in the final (fully revealed)
// layout, within the same depth/size/budget limits, without feeding motion back
// into topology decisions. At the leaf budget, retain unsplit parents so the
// complete grid remains covered; overflow means the base grid itself cannot fit.
using GridCellRefinement = std::function<bool(const GridCell&)>;
[[nodiscard]] GridCells make_nested_grid_cells(
    const core::GenerateModifierIntent& intent,
    const GenerateEvaluationContext& context = {}, std::size_t max_cells = kMaximumNestedGridCells,
    const GridCellRefinement& refine_boundary = {});

// Prepare a closed source once for all cells. The backend stays inside the
// geometry adapter; cells and returned geometry are modifier-local canonical paths.
using GridCellClipper = std::function<core::CanonicalPath(const GridCell&)>;
[[nodiscard]] GridCellClipper prepare_grid_cell_clipper(const core::CanonicalPath& source,
    core::GridSplitOutput output, core::GridSplitFit fit);

}  // namespace vecto::geometry
