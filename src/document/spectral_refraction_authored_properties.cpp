#include "spectral_refraction_authored_properties.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_node_access.hpp"
#include "vecto/core/graph_effects.hpp"

#include <algorithm>
#include <deque>
#include <utility>

namespace vecto::core {
namespace {
template<class D>
match_const_t<D, EffectEntry>* effect_in(D& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  // A Style's FX, or an FX node member of one of object `owner`'s graphs.
  auto* effects = effect_list_in(document, owner, binding.ids[0]);
  if (!effects) return nullptr;
  const auto effect = std::ranges::find(*effects, binding.ids[0], &EffectEntry::id);
  return effect != effects->end() && effect->type == EffectType::spectral_refraction ? &*effect : nullptr;
}
template<class D>
match_const_t<D, SpectralLight>* light_in(D& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* effect = effect_in(document, binding, owner);
  if (!effect) return nullptr;
  const auto light = std::ranges::find(effect->spectral_refraction.lights, binding.ids[1], &SpectralLight::id);
  return light == effect->spectral_refraction.lights.end() ? nullptr : &*light;
}

struct Properties final {
  std::deque<std::string> ids;
  std::vector<AuthoredProperty> values;
  Properties() {
    AuthoredProperty mode{"effect.*.spectral_refraction.mode", AnimationValueType::text};
    mode.step = true;
    mode.finalize = SampleFinalize::effects;
    mode.read = [](const PropertyBinding& binding, const Document& doc, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
      const auto* effect = effect_in(doc, binding, owner);
      return effect ? std::optional<AnimationValue>{std::string(spectral_interaction_name(effect->spectral_refraction.mode))} : std::nullopt;
    };
    mode.write = [](const PropertyBinding& binding, Document& doc, const Uuid& owner, const AnimationValue& value) {
      const auto parsed = parse_spectral_interaction(std::get<std::string>(value));
      if (!parsed || !effect_in(std::as_const(doc), binding, owner)) return false;
      effect_in(doc, binding, owner)->spectral_refraction.mode = *parsed;
      return true;
    };
    values.push_back(mode);
    for (const auto& spec : spectral_refraction_properties()) {
      AuthoredProperty property{ids.emplace_back("effect.*." + std::string(spec.id)),
          AnimationValueType::number, spec.minimum, spec.maximum, true};
      property.context = &spec;
      property.finalize = SampleFinalize::effects;
      property.read = [](const PropertyBinding& binding, const Document& doc, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
        const auto* effect = effect_in(doc, binding, owner);
        if (!effect) return std::nullopt;
        return effect->spectral_refraction.*static_cast<const SpectralNumberProperty*>(binding.property->context)->member;
      };
      property.write = [](const PropertyBinding& binding, Document& doc, const Uuid& owner, const AnimationValue& value) {
        if (!effect_in(std::as_const(doc), binding, owner)) return false;
        effect_in(doc, binding, owner)->spectral_refraction.*static_cast<const SpectralNumberProperty*>(binding.property->context)->member = std::get<double>(value);
        return true;
      };
      values.push_back(property);
    }
    for (const auto& spec : spectral_light_properties()) {
      AuthoredProperty property{ids.emplace_back("effect.*.spectral_refraction.light.*." + std::string(spec.field)),
          AnimationValueType::number, spec.minimum, spec.maximum, true};
      property.context = &spec;
      property.finalize = SampleFinalize::effects;
      property.read = [](const PropertyBinding& binding, const Document& doc, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
        const auto* light = light_in(doc, binding, owner);
        if (!light) return std::nullopt;
        return light->*static_cast<const SpectralLightNumberProperty*>(binding.property->context)->member;
      };
      property.write = [](const PropertyBinding& binding, Document& doc, const Uuid& owner, const AnimationValue& value) {
        if (!light_in(std::as_const(doc), binding, owner)) return false;
        light_in(doc, binding, owner)->*static_cast<const SpectralLightNumberProperty*>(binding.property->context)->member = std::get<double>(value);
        return true;
      };
      values.push_back(property);
    }
    AuthoredProperty enabled{"effect.*.spectral_refraction.light.*.enabled", AnimationValueType::boolean};
    enabled.step = true;
    enabled.finalize = SampleFinalize::effects;
    enabled.read = [](const PropertyBinding& binding, const Document& doc, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
      const auto* light = light_in(doc, binding, owner);
      return light ? std::optional<AnimationValue>{light->enabled} : std::nullopt;
    };
    enabled.write = [](const PropertyBinding& binding, Document& doc, const Uuid& owner, const AnimationValue& value) {
      if (!light_in(std::as_const(doc), binding, owner)) return false;
      light_in(doc, binding, owner)->enabled = std::get<bool>(value);
      return true;
    };
    values.push_back(enabled);
    AuthoredProperty incoming{"effect.*.spectral_refraction.light.*.show_incoming", AnimationValueType::boolean};
    incoming.step = true;
    incoming.finalize = SampleFinalize::effects;
    incoming.read = [](const PropertyBinding& binding, const Document& doc, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
      const auto* light = light_in(doc, binding, owner);
      return light ? std::optional<AnimationValue>{light->show_incoming} : std::nullopt;
    };
    incoming.write = [](const PropertyBinding& binding, Document& doc, const Uuid& owner, const AnimationValue& value) {
      if (!light_in(std::as_const(doc), binding, owner)) return false;
      light_in(doc, binding, owner)->show_incoming = std::get<bool>(value);
      return true;
    };
    values.push_back(incoming);
    AuthoredProperty pulse{"effect.*.spectral_refraction.light.*.pulse_enabled", AnimationValueType::boolean};
    pulse.step = true;
    pulse.finalize = SampleFinalize::effects;
    pulse.read = [](const PropertyBinding& binding, const Document& doc, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
      const auto* light = light_in(doc, binding, owner);
      return light ? std::optional<AnimationValue>{light->pulse_enabled} : std::nullopt;
    };
    pulse.write = [](const PropertyBinding& binding, Document& doc, const Uuid& owner, const AnimationValue& value) {
      if (!light_in(std::as_const(doc), binding, owner)) return false;
      light_in(doc, binding, owner)->pulse_enabled = std::get<bool>(value);
      return true;
    };
    values.push_back(pulse);
    AuthoredProperty color{"effect.*.spectral_refraction.light.*.color", AnimationValueType::color};
    color.finalize = SampleFinalize::effects;
    color.read = [](const PropertyBinding& binding, const Document& doc, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
      const auto* light = light_in(doc, binding, owner);
      return light ? std::optional<AnimationValue>{light->color} : std::nullopt;
    };
    color.write = [](const PropertyBinding& binding, Document& doc, const Uuid& owner, const AnimationValue& value) {
      if (!light_in(std::as_const(doc), binding, owner)) return false;
      light_in(doc, binding, owner)->color = std::get<Color>(value);
      return true;
    };
    values.push_back(color);
  }
};
} // namespace
std::span<const AuthoredProperty> spectral_refraction_authored_properties() {
  static const Properties properties;
  return properties.values;
}
} // namespace vecto::core
