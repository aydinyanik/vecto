#include "spectral_refraction_editing.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/spectral_refraction_edit.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {
const EffectEntry* find(const Document& document, const EffectSelection& target) {
  const auto* effects = document.effects.effect_entries(target.definition, target.effect);
  if (!effects) return nullptr;
  const auto effect = std::ranges::find(*effects, target.effect, &EffectEntry::id);
  return effect != effects->end() && effect->type == EffectType::spectral_refraction ? &*effect : nullptr;
}
std::vector<const EffectEntry*> entries(const Document& doc, const std::vector<EffectSelection>& targets) {
  std::vector<const EffectEntry*> result;
  for (const auto& target : targets) {
    const auto* effect = find(doc, target);
    if (!effect) return {};
    if (std::ranges::find(result, effect) == result.end()) result.push_back(effect);
  }
  return result;
}
std::optional<Rect> incoming_bounds(const EvaluatedScene& scene, const Uuid& owner, const Uuid& definition) {
  // Paint-scope filters use the world frame; ordinary and deformed DrawItems use
  // their evaluated local frame, exactly as the renderer and the light handles do.
  for (const auto& scope : scene.paint_scopes) if (scope.owner == owner && !scope.input_bounds.empty())
    if (scope.filter_layer || std::ranges::any_of(scope.filters, [&](const auto& style) { return style.definition == definition; }))
      return scope.input_bounds;
  std::optional<Rect> bounds;
  std::optional<AffineTransform> frame;
  for (const auto& item : scene.items) if (item.owner == owner) {
    const auto source = item.local_bounds;
    if (source.empty() || (frame && *frame != item.world_matrix)) continue;
    frame = item.world_matrix;
    bounds = bounds ? united(*bounds, source) : source;
  }
  if (bounds) return bounds;
  for (const auto& scope : scene.paint_scopes)
    if (scope.owner == owner && !scope.input_bounds.empty()) return scope.input_bounds;
  return std::nullopt;
}
} // namespace

bool initialize_spectral_refraction_lights(Document& document, const EvaluatedScene& scene,
    const std::vector<Uuid>& created, std::optional<Uuid> preferred_owner) {
  for (const auto& id : created) {
    std::optional<EffectSelection> target;
    for (const auto& definition : document.appearance.style_definitions())
      if (std::ranges::find(definition.effects, id, &EffectEntry::id) != definition.effects.end()) {
        target = EffectSelection{definition.id, id}; break;
      }
    const auto* effect = target ? find(document, *target) : nullptr;
    if (!effect || effect->spectral_refraction.lights.size() != 1) return false;
    auto owners = document.appearance.style_owners(target->definition);
    if (preferred_owner) if (const auto owner = std::ranges::find(owners, *preferred_owner); owner != owners.end())
      std::rotate(owners.begin(), owner, owner + 1);
    std::optional<Rect> bounds;
    for (const auto& owner : owners) if ((bounds = incoming_bounds(scene, owner, target->definition))) break;
    if (!bounds) continue; // An empty source has no placement seed yet; keep declared intent defaults.
    const double gap = std::max(32., bounds->width * .25);
    SpectralRefractionPatch patch;
    auto& light = patch.light.emplace();
    light.source_effect = id;
    light.light = effect->spectral_refraction.lights.front().id;
    light.x = bounds->x - gap;
    light.y = bounds->y + bounds->height * .5;
    patch.distance = std::max(effect->spectral_refraction.distance, bounds->width + 2 * gap);
    for (const auto& spec : spectral_light_properties())
      if (auto& value = (*patch.light).*spec.patch; value) *value = std::clamp(*value, spec.minimum, spec.maximum);
    for (const auto& spec : spectral_refraction_properties())
      if (auto& value = patch.*spec.patch; value) *value = std::clamp(*value, spec.minimum, spec.maximum);
    EffectProperties properties; properties.spectral_refraction = std::move(patch);
    // Creation-time mutation avoids Auto Key and joins the command's single history entry.
    if (!document.effects.set_effect_properties({*target}, properties)) return false;
  }
  return true;
}

bool spectral_refraction_color_only(const EffectProperties& properties) {
  if (!properties.spectral_refraction || !properties.spectral_refraction->light ||
      !properties.spectral_refraction->light->color) return false;
  const auto& light = *properties.spectral_refraction->light;
  EffectProperties color;
  auto& isolated = color.spectral_refraction.emplace().light.emplace();
  isolated.source_effect = light.source_effect; isolated.light = light.light; isolated.color = light.color;
  return properties == color;
}

bool set_spectral_refraction_color_base(Document& document, const EffectSelection& target,
    std::string_view field, Color color) {
  const auto* effect = find(document, target);
  if (!effect) return false;
  for (const auto& light : effect->spectral_refraction.lights) {
    if (field != spectral_light_field(light.id, "color")) continue;
    EffectProperties properties;
    auto& patch = properties.spectral_refraction.emplace().light.emplace();
    patch.source_effect = target.effect; patch.light = light.id; patch.color = color;
    return document.effects.set_effect_properties({target}, properties);
  }
  return false;
}

std::optional<std::vector<AnimationSample>> spectral_refraction_color_values(
    const Document& document, const std::vector<EffectSelection>& targets,
    const SpectralRefractionPatch& patch, bool preserve_alpha) {
  const auto selected = entries(document, targets);
  const auto* source = spectral_refraction_edit_source(selected, patch);
  if (!source || !patch.light || !patch.light->color) return std::nullopt;
  std::vector<AnimationSample> result;
  std::vector<EffectSelection> visited;
  for (const auto& target : targets) {
    if (std::ranges::find(visited, target) != visited.end()) continue;
    visited.push_back(target);
    SpectralRefractionPatch mapped;
    if (!map_spectral_refraction_patch(*source, *find(document, target), patch, mapped)) return std::nullopt;
    const auto property = effect_animation_property(target.effect, spectral_light_field(mapped.light->light, "color"));
    auto color = *mapped.light->color;
    if (preserve_alpha) {
      const auto current = animation_base_value(document, target.definition, property);
      if (!current || !std::holds_alternative<Color>(*current)) return std::nullopt;
      color.alpha = std::get<Color>(*current).alpha;
    }
    result.push_back({{}, target.definition, property, color});
  }
  return result;
}

bool stage_spectral_refraction_animation(Document& candidate, const Document& source,
    const std::vector<EffectSelection>& targets, const SpectralRefractionPatch& patch,
    bool auto_key, double frame, AnimationInterpolation interpolation) {
  const auto selected = entries(source, targets);
  const auto* primary = spectral_refraction_edit_source(selected, patch);
  if (!primary) return false;
  std::vector<EffectSelection> visited;
  for (const auto& target : targets) {
    if (std::ranges::find(visited, target) != visited.end()) continue;
    visited.push_back(target);
    SpectralRefractionPatch mapped;
    if (!map_spectral_refraction_patch(*primary, *find(source, target), patch, mapped)) return false;
    const auto key = [&](std::string_view field) {
      const auto property = effect_animation_property(target.effect, field);
      const AnimationPropertyAddress address{target.definition, property};
      if (!animation_component_editable(candidate, address)) return false;
      const auto* track = source.find_base_animation_track(target.definition, property);
      if (track ? !track->enabled : !auto_key) return true;
      const auto before = animation_base_value(source, target.definition, property);
      const auto value = animation_base_value(candidate, target.definition, property);
      const auto type = animatable_property_type(candidate, target.definition, property);
      if (!before || !value || !type || !candidate.upsert_animation_key(target.definition, property, frame,
          *value, continuous_animation_type(*type) ? interpolation : AnimationInterpolation::step)) return false;
      const auto binding = bind_authored_property(property);
      return binding && store_bound(binding, candidate, target.definition, *before);
    };
    if (mapped.mode && !key("spectral_refraction.mode")) return false;
    for (const auto& spec : spectral_refraction_properties())
      if (mapped.*spec.patch && !key(spec.id)) return false;
    if (mapped.light) {
      for (const auto& spec : spectral_light_properties())
        if ((*mapped.light).*spec.patch && !key(spectral_light_field(mapped.light->light, spec.field))) return false;
      if (mapped.light->enabled && !key(spectral_light_field(mapped.light->light, "enabled"))) return false;
      if (mapped.light->show_incoming && !key(spectral_light_field(mapped.light->light, "show_incoming"))) return false;
      if (mapped.light->pulse_enabled && !key(spectral_light_field(mapped.light->light, "pulse_enabled"))) return false;
      if (mapped.light->color && !key(spectral_light_field(mapped.light->light, "color"))) return false;
    }
  }
  // Structural edits are infrequent and must also reject cross-component UUID
  // collisions. Removed components leave dormant tracks, restored by undo.
  return !patch.lights || candidate.finite();
}
} // namespace vecto::core
