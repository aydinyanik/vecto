#include "held_children.hpp"
#include "solved_channel_edits.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/frame_document.hpp"
#include "vecto/core/transform_prefix_space.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace vecto::core {
namespace {
// The position/rotation/scale/origin part of a transform, without its input-space prefix.
AffineTransform local_trs(const TransformIntent& transform) {
  TransformIntent local;
  local.position = transform.position;
  local.rotation = transform.rotation;
  local.scale = transform.scale;
  local.origin = transform.origin;
  local.affine = transform.affine;
  return affine_from(local);
}

// Each held child with every ancestor: the owners whose tracks place it on the current frame.
std::vector<Uuid> placement_owners(const Document& document, const std::vector<Uuid>& children) {
  std::vector<Uuid> owners;
  const auto add = [&](const Uuid& id) {
    if (std::ranges::find(owners, id) == owners.end()) owners.push_back(id);
  };
  for (const auto& child : children) {
    add(child);
    for (auto parent = document.parent_of(child); parent; parent = document.parent_of(*parent))
      add(*parent);
  }
  return owners;
}

bool near(double a, double b) { return std::abs(a - b) <= 1e-9 * std::max(1.0, std::abs(a)); }
} // namespace

void capture_held_children(EditorCore& editor) {
  auto& transaction = editor.session_.transaction;
  if (!transaction) return;
  const auto& before = transaction->before.document;
  const auto& captured = transaction->captured_targets;
  std::vector<Uuid> children;
  for (const auto& root : before.hierarchy_roots(captured)) {
    const auto* list = before.children_of(root);
    if (!list) continue;
    for (const auto& child : *list)
      if (std::ranges::find(captured, child) == captured.end() && before.transform_of(child))
        children.push_back(child);
  }
  std::vector<Transaction::HeldChild> held;
  if (!children.empty()) {
    const auto owners = placement_owners(before, children);
    const auto sampled = sampled_owners_at_frame(before, editor.timeline_.current_frame, owners);
    const Document& frame = sampled;
    for (const auto& child : children) {
      const auto world = frame.world_matrix(child);
      const auto* transform = frame.transform_of(child);
      if (world && transform) held.push_back({child, *world, transform->rotation});
    }
  }
  transaction->held_children = std::move(held);
}

ActionResult keep_held_children_in_place(EditorCore& editor) {
  auto& transaction = editor.session_.transaction;
  if (!transaction || !transaction->held_children || transaction->held_children->empty()) return {true, {}};
  const auto& document = editor.session_.document;
  std::vector<Uuid> children;
  for (const auto& held : *transaction->held_children)
    if (document.contains_node(held.id) && !document.effective_lock(held.id, LockScope::transform) &&
        !document.effective_lock(held.id, LockScope::full_branch))
      children.push_back(held.id);
  drop_solved_targets(editor, children, {kTransformPositionX, kTransformPositionY, kTransformRotation,
                                         kTransformScaleX, kTransformScaleY});
  if (children.empty()) return {true, {}};

  const auto owners = placement_owners(document, children);
  const auto sampled = sampled_owners_at_frame(document, editor.timeline_.current_frame, owners);
  const Document& frame = sampled;
  std::vector<PropertyEdit> edits;
  std::vector<std::vector<Uuid>> edit_owners;
  std::vector<Uuid> targets;
  for (const auto& held : *transaction->held_children) {
    if (std::ranges::find(children, held.id) == children.end()) continue;
    const auto* transform = frame.transform_of(held.id);
    const auto input = transform_input_world_matrix(frame, held.id);
    const auto input_inverse = input ? inverse(*input) : std::nullopt;
    if (!transform || !input_inverse) continue;
    // A rotated child under a non-uniform parent scale would need shear; the TRS part is kept.
    const auto next = decompose(compose(*input_inverse, held.world), transform->origin);
    if (!next) continue;
    const double rotation = next->rotation + 360. * std::round((held.rotation - next->rotation) / 360.);
    const auto current = local_trs(*transform);
    const auto wanted = [&] {
      TransformIntent value = *next;
      value.rotation = rotation;
      value.affine.reset();
      return local_trs(value);
    }();
    if (!transform->affine && near(current.a, wanted.a) && near(current.b, wanted.b) &&
        near(current.c, wanted.c) && near(current.d, wanted.d) &&
        near(current.tx, wanted.tx) && near(current.ty, wanted.ty)) continue;
    const std::pair<std::string_view, double> values[] = {
        {kTransformPositionX, next->position.x}, {kTransformPositionY, next->position.y},
        {kTransformRotation, rotation}, {kTransformScaleX, next->scale.x}, {kTransformScaleY, next->scale.y}};
    for (const auto& [property, value] : values) {
      edits.push_back({std::string(property), value});
      edit_owners.push_back({held.id});
    }
    targets.push_back(held.id);
  }
  if (edits.empty()) return {true, {}};
  return editor.apply_edits(edits, targets, &edit_owners);
}
} // namespace vecto::core
