#include "hsv_curve_editing.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/animation.hpp"

namespace vecto::core {
namespace {
#include "profile_point_animation_edit.inc"
template<class D> auto* find_curve_effect(D& document, const EffectSelection& target) {
  const auto address = effect_animation_property(target.effect, {});
  auto field = std::string_view(address);
  auto* result = effect_animation_target_in(document, target.definition, field);
  return result && result->type == EffectType::hsv_curves ? result : nullptr;
}
}
bool HsvCurveEditing::map(const Document& displayed, const std::vector<EffectSelection>& targets,
    const EffectSelection& target, HsvCurveEdit& edit) {
  if (edit.channel >= kHsvCurveNames.size()) return false;
  const auto primary = std::ranges::find(targets, edit.source_effect, &EffectSelection::effect);
  if (primary == targets.end()) return false;
  const auto* source = find_curve_effect(displayed, *primary);
  const auto* shown = find_curve_effect(displayed, target);
  if (!source || !shown) return false;
  const auto& original = source->hsv.curves[edit.channel];
  auto points = corresponding_profile_edit(original, shown->hsv.curves[edit.channel],
      edit.points, target == *primary, edit.replace_values, true, true);
  if (!points) return false;
  if (edit.coordinate) {
    const auto found = std::ranges::find(original, edit.coordinate->first, &SplineProfilePoint::id);
    if (found == original.end() || edit.points.size() != original.size()) return false;
    const auto index = std::size_t(found - original.begin());
    const auto mapped = corresponding_profile_index(index, original.size(), points->size());
    if (!mapped) return false;
    if (edit.coordinate->second == "position") (*points)[*mapped].position = edit.points[index].position;
    else if (edit.coordinate->second == "value") (*points)[*mapped].value = edit.points[index].value;
    else return false;
    edit.coordinate->first = (*points)[*mapped].id;
  }
  // Alias the circular endpoints in displayed edits, retaining both stable IDs.
  if (edit.channel < 3 && points->size() >= 2) {
    const bool last_changed = !edit.replace_values && edit.points.back().value != original.back().value;
    if (last_changed) points->front().value = points->back().value;
    else points->back().value = points->front().value;
    normalize_hsv_seam(*points);
    if (edit.coordinate && edit.coordinate->first == points->back().id && edit.coordinate->second == "value")
      edit.coordinate->first = points->front().id;
  }
  edit.source_effect = target.effect; edit.points = std::move(*points);
  return true;
}
bool HsvCurveEditing::animate(Document& candidate, const Document& base, const Document& displayed,
    const std::vector<EffectSelection>& targets, const HsvCurveEdit& requested, bool auto_key,
    std::int32_t frame, AnimationInterpolation interpolation) {
  std::vector<AnimationSample> keys;
  std::vector<EffectSelection> visited;
  for (const auto& target : targets) {
    if (std::ranges::find(visited, target) != visited.end()) continue;
    visited.push_back(target);
    const auto* old = find_curve_effect(base, target); const auto* shown = find_curve_effect(displayed, target);
    auto* next = find_curve_effect(candidate, target);
    if (!old || !shown || !next) return false;
    auto mapped = requested;
    if (!map(displayed, targets, target, mapped)) return false;
    std::optional<std::pair<Uuid, std::string_view>> explicit_coordinate;
    if (mapped.coordinate) explicit_coordinate = {mapped.coordinate->first, mapped.coordinate->second};
    if (!stage_profile_point_animation(candidate, base, target.definition, next->hsv.curves[requested.channel],
        old->hsv.curves[requested.channel], shown->hsv.curves[requested.channel],
        [&](const Uuid& point, std::string_view field) {
          const auto& points=next->hsv.curves[requested.channel];
          const auto index=std::size_t(std::ranges::find(points,point,&SplineProfilePoint::id)-points.begin());
          if (!field.empty() && !hsv_curve_field_used(requested.channel,field,index,points.size())) return std::string{};
          return effect_animation_property(target.effect, hsv_curve_point_field(requested.channel, point, field));
        }, auto_key, keys, true, explicit_coordinate) || !valid_hsv_curves(next->hsv)) return false;
    if (requested.channel<3) normalize_hsv_seam(next->hsv.curves[requested.channel]);
  }
  for (const auto& key : keys)
    if (!candidate.upsert_animation_key(key.owner, key.property, frame, key.value, interpolation)) return false;
  return true;
}
} // namespace vecto::core
