#include "morphology_profile_editing.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/effect_animation.hpp"

namespace vecto::core {
namespace {
#include "profile_point_animation_edit.inc"
template<class D> auto* find_morphology(D& document, const EffectSelection& target) {
  const auto address = effect_animation_property(target.effect, {});
  auto field = std::string_view(address);
  auto* result = effect_animation_target_in(document, target.definition, field);
  return result && result->type == EffectType::erode_dilate ? result : nullptr;
}
}
bool MorphologyProfileEditing::map(const Document& displayed, const std::vector<EffectSelection>& targets,
    const EffectSelection& target, MorphologyProfileProperties& edit) {
  const auto primary = std::ranges::find(targets, edit.source_effect, &EffectSelection::effect);
  if (primary == targets.end()) return false;
  const auto* source = find_morphology(displayed, *primary);
  const auto* shown = find_morphology(displayed, target);
  if (!source || !shown) return false;
  auto points = corresponding_profile_edit(source->morphology.profile, shown->morphology.profile,
      edit.points, target == *primary, edit.replace_values, true);
  if (!points) return false;
  edit.source_effect = target.effect; edit.points = std::move(*points);
  return true;
}
bool MorphologyProfileEditing::animate(Document& candidate, const Document& base, const Document& displayed,
    const std::vector<EffectSelection>& targets, bool auto_key,
    std::int32_t frame, AnimationInterpolation interpolation) {
  std::vector<AnimationSample> keys;
  std::vector<EffectSelection> visited;
  for (const auto& target : targets) {
    if (std::ranges::find(visited, target) != visited.end()) continue;
    visited.push_back(target);
    const auto* old = find_morphology(base, target);
    const auto* shown = find_morphology(displayed, target);
    auto* next = find_morphology(candidate, target);
    if (!old || !shown || !next) return false;
    if (!stage_profile_point_animation(candidate, base, target.definition, next->morphology.profile,
        old->morphology.profile, shown->morphology.profile,
        [&](const Uuid& point, std::string_view field) {
          return effect_animation_property(target.effect, morphology_profile_field(point, field));
        }, auto_key, keys, true) || !valid_effect_entry(*next)) return false;
  }
  for (const auto& key : keys)
    if (!candidate.upsert_animation_key(key.owner, key.property, frame, key.value, interpolation)) return false;
  return true;
}
} // namespace vecto::core
