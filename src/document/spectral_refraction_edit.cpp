#include "vecto/core/spectral_refraction_edit.hpp"
#include "vecto/core/appearance.hpp"
#include <algorithm>

namespace vecto::core {
const EffectEntry* spectral_refraction_edit_source(
    std::span<const EffectEntry* const> effects, const SpectralRefractionPatch& patch) noexcept {
  if (effects.empty() || (patch.light && patch.lights)) return nullptr;
  if (patch.light) {
    const auto source = std::ranges::find_if(effects, [&](const auto* effect) { return effect->id == patch.light->source_effect; });
    return source == effects.end() ? nullptr : *source;
  }
  if (patch.lights) {
    const EffectEntry* source{};
    for (const auto* effect : effects) for (const auto& light : *patch.lights)
      if (std::ranges::find(effect->spectral_refraction.lights, light.id, &SpectralLight::id) != effect->spectral_refraction.lights.end()) {
        if (source && source != effect) return nullptr;
        source = effect;
      }
    if (source) return source;
  }
  return effects.front();
}

bool map_spectral_refraction_patch(const EffectEntry& source, const EffectEntry& target,
    const SpectralRefractionPatch& patch, SpectralRefractionPatch& mapped) {
  if (source.type != EffectType::spectral_refraction || target.type != EffectType::spectral_refraction ||
      (patch.light && patch.lights)) return false;
  const auto& from = source.spectral_refraction.lights;
  const auto& to = target.spectral_refraction.lights;
  if ((patch.light || patch.lights) && from.size() != to.size()) return false;
  mapped = patch;
  if (mapped.light) {
    if (mapped.light->source_effect != source.id) return false;
    const auto light = std::ranges::find(from, mapped.light->light, &SpectralLight::id);
    if (light == from.end()) return false;
    mapped.light->source_effect = target.id;
    mapped.light->light = to[static_cast<std::size_t>(light - from.begin())].id;
  }
  if (mapped.lights && source.id != target.id) {
    for (auto& light : *mapped.lights) {
      const auto existing = std::ranges::find(from, light.id, &SpectralLight::id);
      if (existing != from.end()) light = to[static_cast<std::size_t>(existing - from.begin())];
      else light.id = make_uuid_v7();
    }
  }
  return true;
}
} // namespace vecto::core
