#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/path_commands.hpp"

#include <algorithm>

namespace vecto::core {
namespace {
const PathAnchorIntent* binding_target(const Document& document, const PathComponentRef& component) {
  if (component.component != PathComponent::anchor ||
      document.effective_lock(component.owner, LockScope::transform) ||
      document.effective_lock(component.owner, LockScope::hierarchy)) return nullptr;
  const auto* path = document.find_path(component.owner);
  if (!path) return nullptr;
  const auto contour = std::ranges::find(path->contours, component.contour, &PathContourIntent::id);
  if (contour == path->contours.end()) return nullptr;
  const auto anchor = std::ranges::find(contour->anchors, component.anchor, &PathAnchorIntent::id);
  return anchor != contour->anchors.end() && !anchor->binding ? &*anchor : nullptr;
}
}  // namespace

bool PathCommands::can_bind_selected_points_to_nulls() const {
  return std::ranges::any_of(editor_.session_.path_components, [&](const auto& component) {
    return binding_target(editor_.session_.document, component) != nullptr;
  });
}

ActionResult PathCommands::bind_selected_points_to_nulls() {
  if (editor_.session_.transaction) return {false, "Finish the active edit before binding points"};
  if (!can_bind_selected_points_to_nulls()) return {false, "Select unbound, editable curve points first"};
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  for (const auto& component : editor_.session_.path_components) {
    if (!binding_target(candidate, component)) continue;
    const auto* shown = binding_target(editor_.session.evaluated_document(), component);
    const auto* board = candidate.owning_artboard(component.owner);
    if (!shown || !board) return {false, "The selected point is unavailable"};
    const Point position = shown->position;
    TransformIntent transform;
    transform.position = position;
    const auto controller = candidate.create_group(
        {board->id, component.owner, candidate.children_of(component.owner)->size()}, transform,
        "Null (Point " + std::to_string(shown->point_id.value_or(0)) + ")");
    if (controller.text().empty()) return {false, "Could not create a child Null"};
    auto path = *candidate.find_path(component.owner);
    auto& contour = *std::ranges::find(path.contours, component.contour, &PathContourIntent::id);
    auto& anchor = *std::ranges::find(contour.anchors, component.anchor, &PathAnchorIntent::id);
    anchor.binding = PathPointBinding{controller, position};
    if (!candidate.replace_path(component.owner, std::move(path))) return {false, "Could not bind the selected point"};
  }
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Bind Points to Nulls", before);
  return {true, {}};
}

}  // namespace vecto::core
