#include "vecto/core/paint_layer_stroke.hpp"
#include "vecto/core/evaluated_pattern.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {

// A dab inside a Pattern is drawn at every lattice translation that reaches the
// domain or its apron, clipped there. Copies sit at whole-pixel offsets, so the
// apron duplicates canonical pixels exactly and the tile repeats seamlessly.
void PaintLayerStroke::render(const PaintDab& dab, Target target) {
  if (!settings_.wrap) { render_once(dab, target); return; }
  const auto& wrap = *settings_.wrap;
  const auto& m = dab.axes;
  double tip = 1;
  if (dab.tip)
    for (const double bound : dab.tip->bounds) tip = std::max(tip, std::abs(bound));
  // Conservative footprint reach in layer pixels, including the antialiased rim.
  const double reach = (std::abs(m[0]) + std::abs(m[1]) + std::abs(m[2]) + std::abs(m[3])) * tip + 4;
  if (!std::isfinite(reach) || !std::isfinite(dab.x) || !std::isfinite(dab.y)) return;
  constexpr auto apron = kPaintWrapApron;
  clip_ = std::array{wrap.x0 - apron, wrap.y0 - apron, wrap.x0 + wrap.width - 1 + apron, wrap.y0 + wrap.height - 1 + apron};
  const Rect area{double(wrap.x0 - apron), double(wrap.y0 - apron), double(wrap.width + 2 * apron),
                  double(wrap.height + 2 * apron)};
  const PatternLatticeBasis basis{{double(wrap.width), double(wrap.shift_y)}, {double(wrap.shift_x), double(wrap.height)}};
  for_each_pattern_translation(basis, {dab.x - reach, dab.y - reach, 2 * reach, 2 * reach}, area, [&](Point t) {
    auto copy = dab;
    copy.x += t.x; copy.y += t.y;
    render_once(copy, target);
  });
  clip_.reset();
}

// Reads wrap into the canonical domain, one contiguous run per cell crossed.
void PaintLayerStroke::read_row(std::int64_t x0, std::int64_t y, std::int64_t count, float* out) const {
  if (!settings_.wrap) { read_row_once(x0, y, count, out); return; }
  const auto& wrap = *settings_.wrap;
  for (std::int64_t x = x0; x < x0 + count;) {
    const auto [dx, dy] = paint_wrap_offset(wrap, x, y);
    const auto run = std::min(x0 + count - x, wrap.x0 + wrap.width - (x + dx));
    read_row_once(x + dx, y + dy, run, out + std::size_t(x - x0) * 4);
    x += run;
  }
}

}  // namespace vecto::core
