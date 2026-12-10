#pragma once

#include "vecto/core/document_primitives.hpp"
#include <optional>
#include <vector>

namespace vecto::core {
class Document;

// Half-open scene-frame intervals. Missing boundaries mean an unbounded side.
// Views of node.visibility keys, or the timeline-clipped display of unkeyed intent.
struct VisibilityRegion {
  std::optional<double> start, end;
  bool visible{true};
};
struct VisibilityRegionEdit {
  std::optional<double> start, end, offset, duration;
  bool open_start{}, open_end{};
  bool link_keys{};  // Retime companion keys within the original strip, including its end.
};
struct VisibilityRegionChange {
  Uuid owner;
  VisibilityRegionEdit edit;
  double frame{};  // Identifies this owner's source region independently of other rows.
};

[[nodiscard]] Visibility visibility_at(const Document&, const Uuid&, double frame);
[[nodiscard]] bool effective_visibility_at(const Document&, const Uuid&, double frame);
[[nodiscard]] bool visibility_regions_editable(const Document&, const Uuid&);
// Analytic regions for Hold tracks (or the static base of a disabled track).
// Unkeyed visible objects use the owning timeline as display/edit bounds only;
// querying these bounds never authors keys or changes sampled base visibility.
// Repeated tracks must be displayed using visibility_at at the viewport resolution.
[[nodiscard]] std::vector<VisibilityRegion> visibility_regions(const Document&, const Uuid&);
[[nodiscard]] VisibilityRegion visibility_region_at(const Document&, const Uuid&, double frame);
}  // namespace vecto::core
