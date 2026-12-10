#pragma once

#include "vecto/core/document_value_types.hpp"
#include "vecto/core/pattern_intent.hpp"
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace vecto::core {

struct EvaluatedScene;

// Disposable evaluated tile of one Pattern; never serialized. The authored
// children stay ordinary scene items at their canonical positions; renderers
// repeat these immutable per-child layers instead of drawing those items.
struct EvaluatedPatternTile final {
  Uuid owner;
  PatternIntent settings;
  PatternLatticeBasis basis;
  // Pattern-local to world. The cell is [-W/2, W/2) x [-H/2, H/2) in local units.
  AffineTransform pattern_to_world;
  // Closed world polygon covered by the Pattern's own output; empty when Hidden.
  std::vector<Point> region;
  // Pattern-local union of the members' visual bounds (paint, stroke and FX outsets).
  Rect content_bounds{};
  // One complete world-space scene per direct child, bottom first: overlapping
  // copies stack by authored order, independent of the cell they come from.
  std::vector<std::shared_ptr<const EvaluatedScene>> layers;
};

// Integer lattice translations (pattern-local) whose copy of `content` overlaps `area`.
template <class Visit>
void for_each_pattern_translation(const PatternLatticeBasis& basis, Rect content, Rect area, Visit&& visit) {
  if (content.width <= 0 || content.height <= 0 || area.width <= 0 || area.height <= 0) return;
  // Indices along one axis whose shifted content interval meets the area interval.
  const auto range = [](double content_lo, double content_hi, double lo, double hi, double step) {
    return std::pair{static_cast<long>(std::floor((lo - content_hi) / step)),
                     static_cast<long>(std::ceil((hi - content_lo) / step))};
  };
  const auto test = [&](long i, long j) {
    const Point t{double(i) * basis.a.x + double(j) * basis.b.x, double(i) * basis.a.y + double(j) * basis.b.y};
    if (content.x + t.x < area.x + area.width && area.x < content.x + content.width + t.x &&
        content.y + t.y < area.y + area.height && area.y < content.y + content.height + t.y) visit(t);
  };
  // Grid and Brick shift rows (a.y == 0); Half-drop shifts columns (b.x == 0).
  if (basis.a.y == 0) {
    const auto [j0, j1] = range(content.y, content.y + content.height, area.y, area.y + area.height, basis.b.y);
    for (long j = j0; j <= j1; ++j) {
      const double shift = double(j) * basis.b.x;
      const auto [i0, i1] = range(content.x + shift, content.x + content.width + shift, area.x, area.x + area.width, basis.a.x);
      for (long i = i0; i <= i1; ++i) test(i, j);
    }
  } else {
    const auto [i0, i1] = range(content.x, content.x + content.width, area.x, area.x + area.width, basis.a.x);
    for (long i = i0; i <= i1; ++i) {
      const double shift = double(i) * basis.a.y;
      const auto [j0, j1] = range(content.y + shift, content.y + content.height + shift, area.y, area.y + area.height, basis.b.y);
      for (long j = j0; j <= j1; ++j) test(i, j);
    }
  }
}

} // namespace vecto::core
