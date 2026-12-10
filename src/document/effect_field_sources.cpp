#include "vecto/core/document.hpp"
#include "vecto/core/effect_fields.hpp"
#include <algorithm>

namespace vecto::core {
bool valid_effect_field_sources(const Document& document, EffectType type, const std::vector<FieldAssignment>& layers) {
  return std::ranges::all_of(layers, [&](const auto& layer) {
    // A Lens Flare's Field layers only occlude its light: no parameter is a target.
    if (type == EffectType::lens_flare && std::ranges::any_of(layer.target_properties, [](const std::string& target) {
          return target != "*" && target != kLensFlareOcclusionTarget;
        })) return false;
    if (layer.kind != FieldLayerKind::source) return true;
    const auto* field = document.find_field(layer.field_id);
    const auto property = std::ranges::find(layer.target_properties, "opacity") != layer.target_properties.end() ? "opacity" : "";
    return field && effect_accepts_field(type, field->kind, property);
  });
}
std::vector<FieldAssignment> effect_field_layers(const EffectEntry& effect) {
  auto layers = effect.fields;
  const auto targets = effect_field_targets(effect);
  for (auto& layer : layers) if (std::ranges::find(layer.target_properties, "*") != layer.target_properties.end()) {
    layer.target_properties.clear();
    for (const auto& target : targets) if (effect_field_target_in_all(target.property))
      layer.target_properties.emplace_back(target.property);
  }
  return layers;
}
} // namespace vecto::core
