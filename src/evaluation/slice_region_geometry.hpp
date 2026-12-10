#pragma once
#include "vecto/core/evaluated_slice.hpp"
#include "vecto/core/pattern_grid.hpp"
#include "vecto/core/slice.hpp"
#include <optional>
#include <string>
namespace vecto::core {
std::vector<double> slice_grid_weights(const SliceSettings&, bool columns);
std::shared_ptr<const std::vector<SliceRegion>> make_slice_regions(const SliceSettings&,
    Rect frame, const std::optional<CanonicalPath>& source, std::optional<std::string>& warning,
    std::span<const PatternGridCell> cells = {}, std::span<const double> column_weights = {},
    std::span<const double> row_weights = {});
} // namespace vecto::core
