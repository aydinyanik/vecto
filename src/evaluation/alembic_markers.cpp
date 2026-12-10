#include "vecto/core/alembic_markers.hpp"
#include "vecto/core/document_algorithms.hpp"

namespace vecto::core {
std::vector<AlembicMarkerLine> alembic_selection_markers(const Document& doc, const Uuid& artboard,
    const CameraView& view, std::span<const Uuid> selection, const CanvasProjection& projection) {
  std::vector<AlembicMarkerLine> lines;
  const auto* board = doc.find_artboard(artboard);
  if (!board) return lines;
  const auto board_world = affine_from(board->transform);
  const auto line = [&](SpatialPoint a, SpatialPoint b, Color color) {
    const auto first = project_spatial_view_point(view, a), second = project_spatial_view_point(view, b);
    if (first && second) lines.push_back({transform_point(board_world, *first), transform_point(board_world, *second), color});
  };
  const std::array<Color, 3> colors{{{229, 99, 95, 230}, {111, 189, 126, 230}, {105, 155, 224, 230}}};
  for (const auto& id : selection) {
    const auto* group = doc.find_group(id);
    if (!group || !group->alembic_proxy || doc.owning_artboard(id) != board) continue;
    const auto world = spatial_world(doc, id);
    if (!world) continue;
    const auto origin = world->map({});
    if (!project_spatial_view_point(view, origin)) continue;
    SpatialMatrix plane; plane.m[11] = view.world_to_view.map(origin).z;
    const auto c = view.project(plane).coefficients;
    const double scale = std::hypot(board_world.a, board_world.b) * projection.scale;
    const double length = 36 / std::max(1e-9, std::abs(c[0] / c[8]) * scale);
    for (unsigned axis = 0; axis < 3; ++axis) {
      const auto& m = world->m;
      const double size = std::hypot(m[axis], m[4+axis], m[8+axis]);
      if (size > 1e-10) line(origin, {origin.x + length*m[axis]/size,
          origin.y + length*m[4+axis]/size, origin.z + length*m[8+axis]/size}, colors[axis]);
    }
    if (!group->camera) continue;
    // Reuse the complete native film gate rather than approximating a focal-length cone.
    const CameraView camera{*group->camera, {}, view.width, view.height, false};
    SpatialMatrix front; front.m[11] = length;
    const auto inverse_gate = camera.project(front).inverted();
    if (!inverse_gate) continue;
    std::array<SpatialPoint, 4> corners;
    bool valid = true;
    for (unsigned i = 0; i < 4; ++i) {
      const auto xy = inverse_gate->map({(i==1 || i==2) ? camera.width : 0., i>=2 ? camera.height : 0.});
      if (!xy) { valid = false; break; }
      corners[i] = world->map({xy->x, xy->y, length});
    }
    if (valid) for (unsigned i = 0; i < 4; ++i) {
      line(origin, corners[i], {235, 188, 93, 230});
      line(corners[i], corners[(i+1)%4], {235, 188, 93, 230});
    }
  }
  return lines;
}
} // namespace vecto::core
