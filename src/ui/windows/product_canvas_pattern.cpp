#include "product_canvas.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

namespace vecto::ui::windows {

// The selected Pattern (or the Pattern enclosing the selection) shows its tile
// cell solid and the neighbouring lattice cells dashed.
void ProductCanvas::append_pattern_overlay(renderer::CanvasOverlay& overlay) const {
  const auto& doc = editor_.session.displayed_document();
  const core::GroupIntent* pattern{};
  for (auto cursor = editor_.session.selection().primary; cursor && !pattern; cursor = doc.parent_of(*cursor))
    if (const auto* group = doc.find_group(*cursor); group && group->pattern) pattern = group;
  if (!pattern || !canvas_visible(doc, pattern->id)) return;
  const auto world = doc.world_matrix(pattern->id);
  if (!world) return;
  const auto& p = *pattern->pattern;
  const auto basis = core::pattern_lattice_basis(p);
  const auto cell = [&](core::Point t) {
    const double x = t.x - p.width * .5, y = t.y - p.height * .5;
    std::vector<core::Point> points;
    for (const auto q : {core::Point{x, y}, core::Point{x + p.width, y}, core::Point{x + p.width, y + p.height},
                         core::Point{x, y + p.height}, core::Point{x, y}})
      points.push_back(core::transform_point(*world, q));
    overlay.pattern_cells.push_back(std::move(points));
  };
  cell({});
  for (int j = -1; j <= 1; ++j)
    for (int i = -1; i <= 1; ++i)
      if (i || j) cell({i * basis.a.x + j * basis.b.x, i * basis.a.y + j * basis.b.y});
}

}  // namespace vecto::ui::windows
