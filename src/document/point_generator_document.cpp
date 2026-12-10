#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/point_population.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace vecto::core {
bool valid_point_source(const PointSourceIntent& value) noexcept {
  if (!is_finite(value.display_size) || value.display_size < 1 ||
      value.display_size > 24 || !valid_color(value.display_color) ||
      value.effectors.size() > 16) return false;
  std::unordered_set<std::string> assigned;
  for (const auto& a : value.effectors)
    if (!is_uuid_v7(a.effector_id.text()) || !assigned.insert(a.effector_id.text()).second ||
        !is_finite(a.strength) || std::abs(a.strength) > 1 ||
        a.selection_id || a.weight_map_id || a.member_anchor > GeneratedMemberAnchor::baseline)
      return false;
  return true;
}
bool valid_point_generator(const PointGeneratorIntent& value) noexcept {
  return valid_point_source(value) && valid_cloner_intent(value);
}
const PointGeneratorIntent* Document::find_point_generator(const Uuid& id) const noexcept {
  return indexed(point_generators_, id);
}
const PointSourceIntent* Document::point_source(const Uuid& id) const noexcept {
  if (const auto* cloud = find_point_cloud(id)) return cloud;
  return find_point_generator(id);
}
Uuid Document::create_point_generator(const HierarchyTarget& target, TransformIntent transform) {
  if (!is_finite(transform.position.x) || !is_finite(transform.position.y) ||
      !is_finite(transform.rotation) || !is_finite(transform.scale.x) ||
      !is_finite(transform.scale.y) || !is_finite(transform.origin.x) ||
      !is_finite(transform.origin.y) || (transform.affine &&
       !std::ranges::all_of(*transform.affine,[](double v){return is_finite(v);}))) return {};
  const auto* board = find_artboard(target.artboard);
  if (!board || board->locks.contains(LockScope::hierarchy) ||
      (target.parent && effective_lock(*target.parent, LockScope::hierarchy, true))) return {};
  PointGeneratorIntent value;
  value.id = make_uuid_v7(); value.transform = std::move(transform);
  append(point_generators_, value);
  if (!attach(value.id, target)) { pop_back(point_generators_); return {}; }
  mark_changed({value.id}, true);
  return value.id;
}
bool Document::replace_point_generator(const Uuid& id, PointGeneratorIntent value) {
  auto* found = mutable_find<PointGeneratorIntent>(id);
  if (!found || value.id != id || value.parent != found->parent ||
      value.children != found->children || !valid_point_generator(value)) return false;
  const auto before = *found;
  *found = std::move(value);
  if (!finite()) { *found = before; return false; }
  mark_changed({id}, false);
  return true;
}
} // namespace vecto::core
