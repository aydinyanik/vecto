#include "vecto/core/document.hpp"
#include "vecto/core/blend_sources.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "transform_validation.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <utility>

namespace vecto::core {
namespace {

using detail::finite_invertible_transform;

bool valid_blend(const BlendIntent& value) noexcept {
  if (!finite_invertible_transform(value.transform) || !is_uuid_v7(value.id.text()) ||
      blend_color_space_name(value.color_space).empty() ||
      blend_spline_name(value.shape_spline).empty() ||
      blend_spline_name(value.color_spline).empty() ||
      !valid_trim_profile(value.fill_profile, 1.0) ||
      !valid_trim_profile(value.stroke_profile, 1.0) ||
      !valid_trim_profile(value.shape_profile, 1.0) ||
      value.intermediate_count > 998 ||
      !is_finite(value.distance) || value.distance < 0.000001 ||
      !is_finite(value.range_start) || value.range_start < 0.0 || value.range_start > 1.0 ||
      !is_finite(value.range_end) || value.range_end < 0.0 || value.range_end > 1.0 ||
      !is_finite(value.range_offset) || std::abs(value.range_offset) > kBlendRangeOffsetLimit ||
      (value.align == BlendAlign::path && !value.spine))
    return false;
  const bool stable_path_correspondence =
      value.start_anchor_a && value.start_anchor_b;
  const bool evaluated_correspondence = !value.start_anchor_a &&
      !value.start_anchor_b && value.segment_pairs.empty();
  if (!stable_path_correspondence && !evaluated_correspondence) return false;
  if (evaluated_correspondence) return true;
  if (!is_uuid_v7(value.start_anchor_a->text()) ||
      !is_uuid_v7(value.start_anchor_b->text())) return false;
  std::unordered_set<std::string> left;
  std::unordered_set<std::string> right;
  return std::ranges::all_of(value.segment_pairs, [&](const BlendSegmentPair& pair) {
    return is_uuid_v7(pair.source_a.text()) && is_uuid_v7(pair.source_b.text()) &&
        left.insert(pair.source_a.text()).second && right.insert(pair.source_b.text()).second;
  });
}

bool blend_source_kind(const Document& document, const Uuid& id) noexcept {
  const auto kind = document.node_kind(id);
  return kind && is_blend_source_kind(*kind);
}

bool blend_spine_kind(const Document& document, const Uuid& id) noexcept {
  const auto kind = document.node_kind(id);
  return kind && (*kind == NodeKind::path ||
      (*kind >= NodeKind::circle && *kind <= NodeKind::grid));
}

std::vector<Uuid> blend_sources(const Document& document,
                                const BlendIntent& blend) {
  std::vector<Uuid> result;
  for (const auto& child : blend.children)
    if (blend_source_kind(document, child)) result.push_back(child);
  return result;
}

bool valid_blend_children_and_effectors(const Document& document,
                                        const BlendIntent& blend) noexcept {
  const auto sources = blend_sources(document, blend);
  if (blend.source_a != (sources.empty()
          ? std::nullopt : std::optional<Uuid>{sources[0]}) ||
      blend.source_b != (sources.size() < 2
          ? std::nullopt : std::optional<Uuid>{sources[1]}))
    return false;
  if (!std::ranges::all_of(blend.children, [&](const Uuid& child) {
        return blend_source_kind(document, child) || document.find_effector(child) || document.masks.find(child);
      }))
    return false;
  std::unordered_set<std::string> assigned;
  return blend.effectors.size() <= 16 &&
      std::ranges::all_of(blend.effectors, [&](const EffectorAssignment& assignment) {
        return document.find_effector(assignment.effector_id) &&
            is_finite(assignment.strength) && !assignment.selection_id &&
            !assignment.weight_map_id &&
            assignment.member_anchor <= GeneratedMemberAnchor::baseline &&
            assigned.insert(assignment.effector_id.text()).second;
      });
}

}  // namespace

bool set_blend_source_reversal(const Document& document, BlendIntent& blend,
                               bool source_a, bool reversed) noexcept {
  auto index_a = blend.start_index_a;
  auto index_b = blend.start_index_b;
  const auto* left = blend.source_a ? document.find_path(*blend.source_a) : nullptr;
  const auto* right = blend.source_b ? document.find_path(*blend.source_b) : nullptr;
  if (left && right && left->contours.size() == 1 &&
      right->contours.size() == 1 && blend.start_anchor_a && blend.start_anchor_b) {
    const auto& a = left->contours[0].anchors;
    const auto& b = right->contours[0].anchors;
    const auto anchor_a = std::ranges::find(a, *blend.start_anchor_a, &PathAnchorIntent::id);
    const auto anchor_b = std::ranges::find(b, *blend.start_anchor_b, &PathAnchorIntent::id);
    if (anchor_a == a.end() || anchor_b == b.end()) return false;
    index_a = static_cast<std::uint32_t>(anchor_a - a.begin());
    index_b = static_cast<std::uint32_t>(anchor_b - b.begin());
  }
  // Refresh both companions even for a no-op flag assignment, independently of order.
  (source_a ? blend.reverse_a : blend.reverse_b) = reversed;
  blend.segment_pairs.clear();
  blend.start_index_a = index_a;
  blend.start_index_b = index_b;
  return true;
}

const std::vector<BlendIntent>& Document::blends() const noexcept { return blends_; }

const BlendIntent* Document::find_blend(const Uuid& id) const noexcept {
  return indexed(blends_, id);
}

Uuid Document::create_blend(const HierarchyTarget& target,
                            TransformIntent transform) {
  const auto* board = find_artboard(target.artboard);
  const bool eligible_parent = !target.parent || find_group(*target.parent) ||
      find_bend(*target.parent) || find_boolean(*target.parent) ||
      find_blend(*target.parent) || find_generate_modifier(*target.parent);
  if (!board || !eligible_parent || !finite_invertible_transform(transform) ||
      board->locks.contains(LockScope::hierarchy) ||
      (target.parent && effective_lock(*target.parent, LockScope::hierarchy, true)))
    return {};
  BlendIntent value;
  value.id = make_uuid_v7();
  value.transform = std::move(transform);
  append(blends_, value);
  if (!attach(value.id, target)) {
    pop_back(blends_);
    return {};
  }
  append(appearances_, ObjectAppearanceIntent{value.id, {}, {}});
  mark_changed({value.id}, true);
  return value.id;
}

bool Document::replace_blend(const Uuid& id, BlendIntent replacement) noexcept {
  auto* found = mutable_find<BlendIntent>(id);
  if (!found || replacement.id != id || replacement.parent != found->parent ||
      replacement.children != found->children || !valid_blend(replacement) ||
      !valid_blend_children_and_effectors(*this, replacement) ||
      (replacement.spine && !blend_spine_kind(*this, *replacement.spine)))
    return false;
  const bool paint_only = same_blend_geometry(replacement, *found);
  *found = std::move(replacement);
  if (paint_only) mark_paint_changed({id});
  else mark_changed({id}, false);
  return true;
}

bool Document::replace_blends(std::vector<BlendIntent> replacements) noexcept {
  if (replacements.empty()) return false;
  std::vector<Uuid> changed;
  changed.reserve(replacements.size());
  bool paint_only = true;
  for (auto& replacement : replacements) {
    const auto* found = find_blend(replacement.id);
    if (!found || replacement.parent != found->parent ||
        replacement.children != found->children || !valid_blend(replacement) ||
        !valid_blend_children_and_effectors(*this, replacement) ||
        (replacement.spine && !blend_spine_kind(*this, *replacement.spine)))
      return false;
    paint_only &= same_blend_geometry(replacement, *found);
    changed.push_back(replacement.id);
  }
  for (auto& replacement : replacements)
    *mutable_find<BlendIntent>(replacement.id) = std::move(replacement);
  if (paint_only) mark_paint_changed(std::move(changed));
  else mark_changed(std::move(changed), false);
  return true;
}

}  // namespace vecto::core
