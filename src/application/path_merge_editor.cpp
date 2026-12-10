#include "vecto/core/editor_core.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/motion_commands.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {

ActionResult failure(std::string message) {
  return {false, "Merge Curves: " + std::move(message)};
}

bool is_within(const Document& document, const Uuid& node, const Uuid& ancestor) {
  for (auto cursor = std::optional{node}; cursor; cursor = document.parent_of(*cursor))
    if (*cursor == ancestor) return true;
  return false;
}

// Re-expresses a contour in another object's local space. Handles are relative
// vectors, so they take only the linear part; IDs stay unique across objects.
PathContourIntent transformed_contour(PathContourIntent contour, AffineTransform transform) {
  auto linear = transform;
  linear.tx = linear.ty = 0.0;
  const double radius_scale = std::sqrt(std::abs(transform.a * transform.d - transform.b * transform.c));
  for (auto& anchor : contour.anchors) {
    anchor.position = transform_point(transform, anchor.position);
    if (anchor.incoming) anchor.incoming = transform_point(linear, *anchor.incoming);
    if (anchor.outgoing) anchor.outgoing = transform_point(linear, *anchor.outgoing);
    if (anchor.corner_radius) *anchor.corner_radius *= radius_scale;
    if (anchor.binding) anchor.binding->bind_position = transform_point(transform, anchor.binding->bind_position);
    anchor.point_id.reset();
  }
  return contour;
}

}  // namespace

// Converts every selected non-curve root first, then joins all resulting curves
// into the last-selected curve. That curve keeps its ID, transform, hierarchy
// place and appearance; per-object fills and strokes cannot share one shape.
ActionResult PathCommands::merge_selected_curves() {
  auto& session = editor_.session_;
  if (!session.document_open || session.transaction || session.text_edit)
    return failure("finish the active edit first");
  if (session.selection.ordered.empty()) return failure("select two or more objects");
  auto selected = session.selection.ordered;
  std::erase_if(selected, [&](const auto& id) {
    const auto* image = session.document.raster.find_image(id);
    return image && is_editorial_audio(*image);
  });
  if (selected.empty()) return failure("select drawable objects");
  if (std::ranges::any_of(selected, [&](const auto& id) { return session.document.raster.find_paint_layer(id) != nullptr; }))
    return failure("Paint Layers are pixels and cannot become curves");
  const Uuid last = selected.back();
  const auto roots = session.document.hierarchy_roots(selected);
  Document candidate = session.document;
  std::vector<Uuid> convert;
  for (const auto& root : roots) {
    const auto* children = candidate.children_of(root);
    if (!candidate.find_path(root) || (children && !children->empty())) convert.push_back(root);
  }
  if (!convert.empty())
    if (const auto converted = editor_.hierarchy.collapse_into(candidate, convert); !converted.ok) return converted;

  std::vector<Uuid> curves;
  const auto collect = [&](const auto& self, const Uuid& id) -> void {
    if (candidate.find_path(id)) curves.push_back(id);
    if (const auto* children = candidate.children_of(id))
      for (const auto& child : *children) self(self, child);
  };
  for (const auto& root : roots) collect(collect, root);
  if (curves.size() < 2) return failure("select two or more curves, or objects that convert to curves");
  for (const auto& id : curves)
    if (candidate.effective_lock(id, LockScope::hierarchy) || candidate.effective_lock(id, LockScope::transform) ||
        candidate.effective_lock(id, LockScope::selection))
      return failure("a selected curve is locked");

  // The last-selected object supplies the result. A converted Text or Null has
  // become a Null of curves; its first curve takes the Null's hierarchy place.
  const auto target_root = std::ranges::find_if(roots, [&](const auto& root) {
    return is_within(candidate, last, root);
  });
  if (target_root == roots.end()) return failure("the last-selected object is unavailable");
  Uuid target = *std::ranges::find_if(curves, [&](const auto& id) { return is_within(candidate, id, *target_root); });
  if (candidate.find_path(last) && std::ranges::find(curves, last) != curves.end()) target = last;
  if (target != *target_root) {
    const auto* board = candidate.owning_artboard(*target_root);
    const auto parent = candidate.parent_of(*target_root);
    const auto* siblings = parent ? candidate.children_of(*parent) : board ? &board->children : nullptr;
    if (!board || !siblings) return failure("the last-selected object's place is unavailable");
    const auto index = static_cast<std::size_t>(std::ranges::find(*siblings, *target_root) - siblings->begin());
    if (index == siblings->size() || !candidate.hierarchy.move_hierarchy({target}, {board->id, parent, index}))
      return failure("the result curve could not take the last-selected object's place");
  }

  const auto frame = editor_.timeline_.current_frame;
  const auto sampled = sampled_document_at_frame(candidate, frame, candidate.mutation_revision(), {});
  const auto target_world = sampled->world_matrix(target);
  const auto target_inverse = target_world ? inverse(*target_world) : std::nullopt;
  if (!target_inverse) return failure("the result curve's transform is singular");
  auto merged = *candidate.find_path(target);
  for (const auto& id : curves) {
    if (id == target) continue;
    const auto world = sampled->world_matrix(id);
    // The source's displayed points: deleting it removes its point animation.
    const auto* displayed = sampled->find_path(id);
    if (!world || !displayed) return failure("a curve's transform is unavailable");
    const auto relative = compose(*target_inverse, *world);
    for (const auto& contour : displayed->contours)
      merged.contours.push_back(transformed_contour(contour, relative));
  }

  std::vector<Uuid> erase;
  for (const auto& root : roots) if (root != target) erase.push_back(root);
  for (const auto& id : curves) if (id != target) erase.push_back(id);
  if (!candidate.replace_path(target, std::move(merged)) || !candidate.erase_nodes(erase) || !candidate.finite())
    return failure("the merged curve would invalidate the document");

  editor_.motion.end_motion_audition();
  editor_.timeline_.current_frame = frame;
  const auto before = editor_.snapshot();
  session.document = std::move(candidate);
  session.selection.ordered = {target};
  session.selection.primary = target;
  editor_.repair_selection();
  std::erase_if(editor_.timeline_.timeline_selection.tracks, [&](const auto& id) { return !session.document.find_container_animation_track(id); });
  std::erase_if(editor_.timeline_.timeline_selection.keys, [&](const auto& key) { return !session.document.find_container_animation_track(key.track); });
  if (editor_.timeline_.timeline_selection.primary_key && !session.document.find_container_animation_track(editor_.timeline_.timeline_selection.primary_key->track))
    editor_.timeline_.timeline_selection.primary_key.reset();
  editor_.evaluate();
  editor_.push_history("Merge Curves", before);
  return {true, std::to_string(curves.size()) + " curves merged"};
}

}  // namespace vecto::core
