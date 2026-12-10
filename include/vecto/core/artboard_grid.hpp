#pragma once
// The artboard grid: artboards always lie in a grid in their list (Object Manager)
// order, so they never overlap. The first artboard stays where it is; each column is as
// wide as its widest artboard and each row as tall as its tallest, with a fixed gap.
#include "vecto/core/document_value_types.hpp"

#include <cstdint>
#include <vector>

namespace vecto::core {

inline constexpr std::int32_t kDefaultArtboardColumns = 4;
inline constexpr std::int32_t kMaximumArtboardColumns = 64;
inline constexpr double kArtboardGridGap = 128.0;

struct ArtboardGridCell final {
  double width{};
  double height{};
};

// The top-left canvas position of each cell, in order, for `columns` per row starting at
// `origin`. Shared by the document layout and the canvas drag preview.
[[nodiscard]] std::vector<Point> artboard_grid_positions(const std::vector<ArtboardGridCell>& cells,
                                                         std::int32_t columns, Point origin);

}  // namespace vecto::core
