#include "vecto/core/catcher_outline.hpp"

#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/area_light_intent.hpp"

#include <algorithm>
#include "vecto/core/spatial_viewport.hpp"

namespace vecto::core {
bool catcher_active(const Document& doc, const Uuid& owner) noexcept {
  if (!doc.effective_visibility(owner)) return false;
  for (std::optional<Uuid> cursor = owner; cursor; cursor = doc.parent_of(*cursor))
    if (doc.enabled_of(*cursor) == false) return false;
  return true;
}

std::vector<CatcherOutline> catcher_outlines(const Document& doc, const Uuid& artboard, const CameraView& view) {
  std::vector<CatcherOutline> outlines;
  const auto* board = doc.find_artboard(artboard);
  if (!board || doc.planes.planes().empty()) return outlines;
  const auto board_world = affine_from(board->transform);
  for (const auto& plane : doc.planes.planes()) {
    const auto* owner = doc.owning_artboard(plane.owner);
    if (!owner || owner->id != artboard || !catcher_active(doc, plane.owner)) continue;
    const auto world = spatial_world(doc, plane.owner);
    if (!world) continue;
    CatcherOutline outline{plane.owner, {}};
    bool valid = true;
    for (unsigned i = 0; i < 4 && valid; ++i) {
      const double x = (i == 1 || i == 2 ? 0.5 : -0.5) * plane.width, y = (i >= 2 ? 0.5 : -0.5) * plane.height;
      const auto pixel = project_spatial_view_point(view, world->map({x, y, 0}));
      if (!pixel) valid = false;
      else outline.corners[i] = transform_point(board_world, *pixel);
    }
    if (valid) outlines.push_back(outline);
  }
  return outlines;
}
std::vector<LightOutline> area_light_outlines(const Document& doc, const Uuid& artboard, const CameraView& view) {
  std::vector<LightOutline> outlines;
  const auto* board = doc.find_artboard(artboard);
  if (!board || doc.area_lights.area_lights().empty()) return outlines;
  const auto board_world = affine_from(board->transform);
  for (const auto& light : doc.area_lights.area_lights()) {
    const auto* owner = doc.owning_artboard(light.owner);
    if (!owner || owner->id != artboard || !catcher_active(doc, light.owner)) continue;
    const auto world = spatial_world(doc, light.owner);
    if (!world) continue;
    LightOutline outline{light.owner, {}, {}};
    bool valid = true;
    const auto project = [&](SpatialPoint local, Point& out) {
      const auto pixel = project_spatial_view_point(view, world->map(local));
      if (!pixel) valid = false;
      else out = transform_point(board_world, *pixel);
    };
    for (unsigned i = 0; i < 4 && valid; ++i)
      project({(i == 1 || i == 2 ? 0.5 : -0.5) * light.width, (i >= 2 ? 0.5 : -0.5) * light.height, 0},
              outline.corners[i]);
    if (valid) project({0, 0, 0}, outline.aim[0]);
    if (valid) project({0, 0, std::min(light.width, light.height) * 0.5}, outline.aim[1]);
    if (valid) outlines.push_back(outline);
  }
  return outlines;
}
}  // namespace vecto::core
