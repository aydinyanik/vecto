#pragma once

#include "vecto/core/document_primitives.hpp"
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {

enum class GridSplitPattern : std::uint8_t { uniform, nested };
enum class GridSplitOutput : std::uint8_t { clipped, whole_cells };
enum class GridSplitFit : std::uint8_t { fully_inside, center_inside, bounding_box };
inline constexpr std::uint32_t kMaximumGridDepth = 8;

inline std::string_view grid_split_pattern_name(GridSplitPattern pattern) noexcept {
  switch (pattern) {
    case GridSplitPattern::uniform: return "uniform";
    case GridSplitPattern::nested: return "nested";
  }
  return {};
}

inline std::optional<GridSplitPattern> parse_grid_split_pattern(std::string_view name) noexcept {
  if (name == "uniform") return GridSplitPattern::uniform;
  if (name == "nested") return GridSplitPattern::nested;
  return std::nullopt;
}

inline std::string_view grid_split_output_name(GridSplitOutput output) noexcept {
  switch (output) {
    case GridSplitOutput::clipped: return "clipped";
    case GridSplitOutput::whole_cells: return "whole-cells";
  }
  return {};
}

inline std::optional<GridSplitOutput> parse_grid_split_output(std::string_view name) noexcept {
  if (name == "clipped") return GridSplitOutput::clipped;
  if (name == "whole-cells") return GridSplitOutput::whole_cells;
  return std::nullopt;
}

inline std::string_view grid_split_fit_name(GridSplitFit fit) noexcept {
  switch (fit) {
    case GridSplitFit::fully_inside: return "fully-inside";
    case GridSplitFit::center_inside: return "center-inside";
    case GridSplitFit::bounding_box: return "bounding-box";
  }
  return {};
}

inline std::optional<GridSplitFit> parse_grid_split_fit(std::string_view name) noexcept {
  if (name == "fully-inside") return GridSplitFit::fully_inside;
  if (name == "center-inside") return GridSplitFit::center_inside;
  if (name == "bounding-box") return GridSplitFit::bounding_box;
  return std::nullopt;
}

struct GridSplitIntent {
  GridSplitPattern grid_pattern{GridSplitPattern::uniform};
  GridSplitOutput grid_output{GridSplitOutput::clipped};
  GridSplitFit grid_fit{GridSplitFit::fully_inside};
  std::uint32_t grid_depth{3};
  double grid_min_cell_size{8.0};
  double grid_detail{0.65};
  double grid_split_bias{0.5};
  double grid_split_progress{1.0};
  std::uint32_t columns{4};
  std::uint32_t rows{4};
  double grid_width{320.0};
  double grid_height{240.0};
  std::uint32_t seed{1};
  Point random_offset{};
  double random_scale{};
  double random_scale_bias{};
  double random_rotation{};

  friend bool operator==(const GridSplitIntent&, const GridSplitIntent&) = default;
};

// Separated/transformed pieces retain their own outlines; an intact mosaic uses
// one shared border network per source appearance.
inline bool grid_shared_borders(const GridSplitIntent& intent) noexcept {
  return intent.grid_pattern == GridSplitPattern::nested &&
      intent.random_offset == Point{} && intent.random_scale == 0.0 &&
      intent.random_rotation == 0.0;
}

}  // namespace vecto::core
