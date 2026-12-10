// Selection › Make Path (docs/features/painting-and-animation.md): the pixel
// selection's outline as an editable path. Its points and appearance animate like
// any path's.
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/primitive_paths.hpp"
#include "vecto/geometry/contour_fit.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, "Make Path: " + std::move(message)}; }
}  // namespace

ActionResult PaintLayerCommands::make_path_from_selection(const Uuid& layer, double tolerance) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("finish the active edit first");
  if (!std::isfinite(tolerance) || tolerance < .5 || tolerance > 10) return failure("Tolerance must be 0.5-10 pixels");
  const auto* mask = pixel_selection_for(layer);
  if (!mask) return failure("select pixels on the Paint Layer first");
  Document candidate = editor_.session_.document;
  const auto* source = candidate.raster.find_paint_layer(layer);
  const auto* board = candidate.owning_artboard(layer);
  if (!source || !board) return failure("the Paint Layer is unavailable");
  // The path shares the layer's placement, so layer pixel (i, j) is local (i, j) / density.
  const double scale = 1 / source->density;
  CanonicalPath polygons;
  const auto contours = mask->contours();
  for (const auto& ring : contours ? contours->paths : std::vector<std::vector<Point>>{}) {
    if (ring.size() < 4) continue;
    polygons.elements.push_back({PathVerb::move, {Point{ring.front().x * scale, ring.front().y * scale}}});
    for (std::size_t i = 1; i < ring.size(); ++i)
      polygons.elements.push_back({PathVerb::line, {Point{ring[i].x * scale, ring[i].y * scale}}});
    polygons.elements.push_back({PathVerb::close, {}});
  }
  if (polygons.elements.empty()) return failure("the selection has no outline at half coverage");
  const auto fitted = geometry::fit_closed_contours(polygons, tolerance * scale);
  const auto name = source->name + " Path";
  const auto transform = source->transform;
  const auto parent = candidate.parent_of(layer);
  const auto* siblings = parent ? candidate.children_of(*parent) : &board->children;
  const auto found = siblings ? std::ranges::find(*siblings, layer) : std::vector<Uuid>::const_iterator{};
  if (!siblings || found == siblings->end()) return failure("the hierarchy changed");
  const HierarchyTarget target{board->id, parent, std::size_t(found - siblings->begin()) + 1};
  auto shape = editable_path_from_canonical(fitted, make_uuid_v7(), name, {}, std::nullopt, {});
  const auto id = candidate.create_path(target, transform, std::move(shape.contours));
  if (id.empty() || !candidate.rename_node(id, name)) return failure("a path cannot be added here");
  if (!candidate.finite()) return failure("the result was rejected without mutation");
  return editor_.structural_action("Make Path from Selection", [&] {
    editor_.session_.document = std::move(candidate);
    editor_.session_.selection.ordered = {id};
    editor_.session_.selection.primary = id;
    return true;
  });
}

}  // namespace vecto::core
