#include "vecto/core/document.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "replacement_validation.hpp"
#include "transform_validation.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {

using detail::finite_invertible_transform;

}  // namespace

const std::vector<BooleanIntent>& Document::booleans() const noexcept { return booleans_; }

const BooleanIntent* Document::find_boolean(const Uuid& id) const noexcept {
  return indexed(booleans_, id);
}

Uuid Document::create_boolean(const HierarchyTarget& target, TransformIntent transform) {
  const auto* board = find_artboard(target.artboard);
  const bool eligible_parent = !target.parent || is_rectangle(find_primitive(*target.parent)) ||
      find_text(*target.parent) || find_group(*target.parent) ||
      find_bend(*target.parent) || find_boolean(*target.parent);
  if (!board || !eligible_parent || !finite_invertible_transform(transform) ||
      board->locks.contains(LockScope::hierarchy) ||
      (target.parent && effective_lock(*target.parent, LockScope::hierarchy, true))) return {};
  BooleanIntent value;
  value.id = make_uuid_v7();
  value.transform = std::move(transform);
  append(booleans_, value);
  if (!attach(value.id, target)) {
    pop_back(booleans_);
    return {};
  }
  // A Boolean's top fill starts disabled.
  appearance.add_default_appearance(value.id, FillIntent{make_uuid_v7()}, false);
  mark_changed({value.id}, true);
  return value.id;
}

bool Document::replace_boolean(const Uuid& id, BooleanIntent replacement) noexcept {
  auto* found = mutable_find<BooleanIntent>(id);
  if (replacement.id != id || !detail::valid_boolean_replacement(replacement, found)) return false;
  *found = std::move(replacement);
  mark_changed({id}, false);
  return true;
}

bool Document::replace_booleans(std::vector<BooleanIntent> replacements) noexcept {
  if (replacements.empty()) return false;
  std::vector<Uuid> changed;
  changed.reserve(replacements.size());
  for (const auto& replacement : replacements) {
    if (!detail::valid_boolean_replacement(replacement, find_boolean(replacement.id)))
      return false;
    changed.push_back(replacement.id);
  }
  for (auto& replacement : replacements) {
    const Uuid id = replacement.id;
    *mutable_find<BooleanIntent>(id) = std::move(replacement);
  }
  mark_changed(std::move(changed), false);
  return true;
}

}  // namespace vecto::core
