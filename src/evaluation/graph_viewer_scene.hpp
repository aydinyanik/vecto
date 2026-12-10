#pragma once
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/document_algorithms.hpp"

namespace vecto::core {
// Disposable preview paint in graph owner-local space. Source geometry is shared,
// never replaced with the preview's neutral appearance or point markers.
inline EvaluatedScene graph_viewer_scene(const GraphValue& value, const Uuid& owner) {
  EvaluatedScene scene;
  scene.paint_identity = std::make_shared<const std::uint8_t>(0);
  scene.artboard_color = {0, 0, 0, 0};
  const auto add = [&](std::shared_ptr<const CanonicalPath> path, AffineTransform matrix, Color color, bool filled) {
    DrawItem item; item.owner = owner; item.path = std::move(path); item.world_matrix = matrix;
    item.local_bounds = item.path->bounds; item.transformed_bounds = transformed_bounds(item.local_bounds, matrix);
    item.visual_bounds = padded(item.transformed_bounds, .000001);
    EvaluatedAppearanceEntry paint; paint.entry = owner; paint.color = color;
    paint.kind = filled ? AppearanceEntryKind::fill : AppearanceEntryKind::stroke;
    item.appearance_program.push_back(std::move(paint)); item.appearance_resolved = true;
    scene.artboard_bounds = scene.items.empty() ? item.visual_bounds : united(scene.artboard_bounds, item.visual_bounds);
    scene.items.push_back(std::move(item));
  };
  if (const auto* geometry = std::get_if<GraphGeometryPtr>(&value); geometry && *geometry) {
    for (const auto& member : (*geometry)->members) if (member.path && !member.path->elements.empty())
      add(member.path, member.local_matrix, {207, 211, 216, 255}, member.filled_region);
  } else if (const auto* color = std::get_if<Color>(&value)) {
    auto path = std::make_shared<CanonicalPath>(); path->bounds = {0, 0, 100, 100};
    path->elements = {{PathVerb::move, {{{0, 0}}}}, {PathVerb::line, {{{100, 0}}}},
        {PathVerb::line, {{{100, 100}}}}, {PathVerb::line, {{{0, 100}}}}, {PathVerb::close, {}}};
    add(std::move(path), {}, *color, true);
  }
  if (scene.items.empty()) return scene;
  const double unit = std::max({1., scene.artboard_bounds.width, scene.artboard_bounds.height});
  for (auto& item : scene.items) {
    if (path_has_only_points(*item.path)) {
      auto markers = std::make_shared<CanonicalPath>(); const double r = unit * .008;
      for (const auto& element : item.path->elements) {
        const auto p = transform_point(item.world_matrix, element.points[0]);
        markers->elements.insert(markers->elements.end(), {{PathVerb::move, {{{p.x, p.y - r}}}},
            {PathVerb::line, {{{p.x + r, p.y}}}}, {PathVerb::line, {{{p.x, p.y + r}}}},
            {PathVerb::line, {{{p.x - r, p.y}}}}, {PathVerb::close, {}}});
      }
      markers->bounds = padded(item.transformed_bounds, r);
      item.path = std::move(markers); item.world_matrix = {};
      item.local_bounds = item.transformed_bounds = item.path->bounds;
      item.appearance_program.front().kind = AppearanceEntryKind::fill;
    }
    item.appearance_program.front().stroke_width = unit * .006;
    item.visual_bounds = padded(item.transformed_bounds, unit * .02);
  }
  scene.artboard_bounds = padded(scene.artboard_bounds, unit * .04);
  scene.artboard_width = scene.artboard_bounds.width; scene.artboard_height = scene.artboard_bounds.height;
  scene.artboard_transform.position = {scene.artboard_bounds.x, scene.artboard_bounds.y};
  return scene;
}
} // namespace vecto::core
