#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/perspective.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/document_algorithms.hpp"

namespace vecto::core {
ActionResult PerspectiveCommands::create_perspective_grid(CreationMode mode) {
  const PerspectiveIntent intent;
  return editor_.creation.create_node(NodeKind::group, mode, ConstraintKind::hinge, nullptr, ForceKind::directional, false, &intent);
}
ActionResult PerspectiveCommands::create_perspective_plane(CreationMode mode) {
  PerspectiveIntent intent; intent.role = PerspectiveRole::plane;
  return editor_.creation.create_node(NodeKind::group, mode, ConstraintKind::hinge, nullptr, ForceKind::directional, false, &intent);
}
ActionResult PerspectiveCommands::create_perspective_assembly(CreationMode mode) {
  PerspectiveIntent intent; intent.role = PerspectiveRole::assembly;
  return editor_.creation.create_node(NodeKind::group, mode, ConstraintKind::hinge, nullptr, ForceKind::directional, false, &intent);
}
ActionResult PerspectiveCommands::set_drawing_plane(std::optional<Uuid> plane) {
  if (editor_.session_.transaction || editor_.session_.text_edit || editor_.tools_.pen_session || editor_.tools_.pencil_stroke)
    return {false, "Finish the current gesture before changing planes"};
  if (plane && (!perspective_plane_available(*plane) ||
      editor_.session_.document.effective_lock(*plane, LockScope::hierarchy))) return {false, "This plane is unavailable for drawing"};
  editor_.tools_.drawing_plane = std::move(plane);
  return {true, {}};
}
std::optional<Uuid> PerspectiveCommands::drawing_plane() const {
  // A deleted/unavailable destination must never silently redirect a stroke to
  // the artboard. It remains explicit until the artist chooses another plane.
  return editor_.tools_.drawing_plane;
}
bool PerspectiveCommands::perspective_plane_available(const Uuid& plane) const {
  const auto mapping = perspective_plane_mapping(editor_.session.evaluated_document(), plane);
  return mapping && std::ranges::find(editor_.evaluation_.evaluator().scene().stale_perspective_grids, mapping->grid) ==
      editor_.evaluation_.evaluator().scene().stale_perspective_grids.end();
}
std::optional<Point> PerspectiveCommands::drawing_world_to_source(Point world) const {
  if (const auto plane = drawing_plane()) {
    if (!perspective_plane_available(*plane)) return {};
    const auto map = perspective_plane_mapping(editor_.session.evaluated_document(), *plane);
    if (!map) return {};
    const auto source = map->world_to_source_world.map(world);
    if (!source || !map->source_world_to_world.in_front(*source)) return {};
    return source;
  }
  return world;
}
std::optional<Point> PerspectiveCommands::drawing_source_to_world(Point source) const {
  if (const auto plane = drawing_plane()) {
    if (!perspective_plane_available(*plane)) return {};
    const auto map = perspective_plane_mapping(editor_.session.evaluated_document(), *plane);
    return map && map->source_world_to_world.in_front(source) ? map->source_world_to_world.map(source) : std::nullopt;
  }
  return source;
}
std::optional<HierarchyTarget> PerspectiveCommands::drawing_target() const {
  const auto* board = editor_.session.evaluated_document().find_artboard(editor_.session_.active_artboard_id);
  if (!board) return {};
  if (const auto plane = drawing_plane()) {
    if (!perspective_plane_available(*plane) || editor_.session_.document.effective_lock(*plane, LockScope::hierarchy)) return {};
    const auto* owner = editor_.session_.document.owning_artboard(*plane);
    return owner ? std::optional<HierarchyTarget>{{owner->id, plane, editor_.session_.document.children_of(*plane)->size()}} : std::nullopt;
  }
  // On a Drawing Layer: the shown drawing (see DrawingLayerCommands::prepare_vector_target).
  if (const auto parent = editor_.drawing_layers.vector_drawing_parent())
    if (const auto* owner = editor_.session_.document.owning_artboard(*parent))
      return HierarchyTarget{owner->id, parent, editor_.session_.document.children_of(*parent)->size()};
  return HierarchyTarget{board->id, std::nullopt, board->children.size()};
}
std::optional<Point> PerspectiveCommands::target_local_point(const HierarchyTarget& target, Point world) const {
  if (!target.parent || drawing_plane()) return drawing_local_point(world);
  const auto parent = editor_.session_.document.world_matrix(*target.parent);
  const auto local = parent ? inverse(*parent) : std::nullopt;
  return local ? std::optional<Point>{transform_point(*local, world)} : std::nullopt;
}
std::optional<AffineTransform> PerspectiveCommands::drawing_parent_world() const {
  const auto target = drawing_target();
  if (!target) return {};
  return target->parent ? editor_.session.evaluated_document().world_matrix(*target->parent) :
      std::optional<AffineTransform>{affine_from(editor_.session.evaluated_document().find_artboard(target->artboard)->transform)};
}
std::optional<Point> PerspectiveCommands::drawing_local_point(Point world) const {
  const auto parent = drawing_parent_world();
  const auto local = parent ? inverse(*parent) : std::nullopt;
  const auto source = drawing_world_to_source(world);
  return local && source ? std::optional<Point>{transform_point(*local, *source)} : std::nullopt;
}

void PerspectiveCommands::set_perspective_grid_size(double value) noexcept {
    if (std::isfinite(value) && value >= 1 && value <= 10000) editor_.tools_.perspective_grid_size = value;
  }

void PerspectiveCommands::set_perspective_guide_extent(double value) noexcept {
    if (std::isfinite(value) && value >= 24 && value <= 100000) editor_.tools_.perspective_guide_extent = value;
  }

double PerspectiveCommands::perspective_grid_size() const noexcept { return editor_.tools_.perspective_grid_size; }

void PerspectiveCommands::set_perspective_guide_height(double value) noexcept {
    if (std::isfinite(value) && value >= 24 && value <= 100000) editor_.tools_.perspective_guide_height = value;
  }

double PerspectiveCommands::perspective_guide_height() const noexcept { return editor_.tools_.perspective_guide_height; }

double PerspectiveCommands::perspective_guide_extent() const noexcept { return editor_.tools_.perspective_guide_extent; }

void PerspectiveCommands::set_perspective_guides_visible(bool visible) noexcept { editor_.tools_.perspective_guides_visible = visible; }

bool PerspectiveCommands::perspective_guides_visible() const noexcept { return editor_.tools_.perspective_guides_visible; }

} // namespace vecto::core
