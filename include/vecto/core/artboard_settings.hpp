#pragma once
#include "vecto/core/color.hpp"
#include "vecto/core/icc_profile_resource.hpp"
#include "vecto/core/length_unit.hpp"
#include <optional>
#include <cmath>

namespace vecto::core {
struct PageEdges final {
  double top{}, right{}, bottom{}, left{}; // document pixels
  friend bool operator==(const PageEdges&, const PageEdges&) = default;
};
struct ArtboardSettings final {
  LengthUnit unit{LengthUnit::pixels};
  double resolution_ppi{96.0};
  PageEdges bleed;
  PageEdges margins;
  // Raster (PNG/JPEG) delivery profile; nullopt follows the document editing profile.
  // Static output configuration like resolution and bleed, not animated intent.
  std::optional<ColorProfile> output_profile;
  // Custom ICC delivery destination (a document resource); when set, output_profile
  // is empty. A missing resource keeps its digest (unresolved; export fails). Also
  // static output configuration, never animated.
  IccProfileRef output_icc;
  friend bool operator==(const ArtboardSettings&, const ArtboardSettings&) = default;
};
[[nodiscard]] inline bool valid_artboard_settings(const ArtboardSettings& value,
                                                double width, double height) noexcept {
  const auto valid_edges = [](PageEdges edges) {
    for (double v : {edges.top, edges.right, edges.bottom, edges.left})
      if (!std::isfinite(v) || v < 0 || v > 1000000) return false;
    return true;
  };
  return !length_unit_symbol(value.unit).empty() && std::isfinite(width) && width > 0 &&
      std::isfinite(height) && height > 0 && std::isfinite(value.resolution_ppi) &&
      value.resolution_ppi >= 1 && value.resolution_ppi <= 2400 &&
      valid_edges(value.bleed) && valid_edges(value.margins) &&
      (!value.output_profile || parse_color_profile(color_profile_name(*value.output_profile))) &&
      (!value.output_icc || (!value.output_profile && valid_icc_reference(value.output_icc))) &&
      value.margins.left + value.margins.right < width &&
      value.margins.top + value.margins.bottom < height;
}
} // namespace vecto::core
