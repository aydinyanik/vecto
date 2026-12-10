#pragma once
#include "vecto/core/particle_intent.hpp"
#include "vecto/core/animation.hpp"

namespace vecto::core {
inline std::string particle_burst_property(const Uuid& id, std::string_view field) {
  return "particle.burst." + id.text() + "." + std::string(field);
}
inline std::string particle_prototype_property(const Uuid& id, std::string_view field) {
  return "particle.prototype." + id.text() + "." + std::string(field);
}
template<class Intent, class Visitor>
bool visit_particle_component(Intent& intent, std::string_view property, Visitor&& visit) {
  if (property.starts_with("particle.burst.")) {
    const auto tail = property.substr(15);
    if (tail.size() < 38 || tail[36] != '.') return false;
    const auto found = std::ranges::find_if(intent.bursts, [&](const auto& burst) { return burst.id.text() == tail.substr(0, 36); });
    if (found == intent.bursts.end()) return false;
    const auto field = tail.substr(37);
    if (field == "frame") return visit(found->frame, -1000000., 1000000., false);
    if (field == "count") return visit(found->count, 0., 1000000., true);
    if (field == "enabled") return visit(found->enabled, 0., 1., false);
  } else if (property.starts_with("particle.prototype.")) {
    const auto tail = property.substr(19);
    if (tail.size() != 43 || tail.substr(36) != ".weight") return false;
    const auto found = std::ranges::find_if(intent.prototype_bindings, [&](const auto& binding) { return binding.prototype.text() == tail.substr(0, 36); });
    if (found != intent.prototype_bindings.end()) return visit(found->weight, 0., 1000000., false);
  }
  return false;
}
inline std::optional<AnimationValue> particle_component_base(const ParticleIntent& intent, std::string_view property) {
  if (property == "particle.color") return intent.color;
  std::optional<AnimationValue> result;
  visit_particle_component(intent, property, [&](const auto& value, double, double, bool integral) {
    if constexpr (std::is_same_v<std::remove_cvref_t<decltype(value)>, bool>) result = value;
    else if (integral) result = static_cast<std::int64_t>(value);
    else result = value;
    return true;
  });
  return result;
}
inline bool apply_particle_component(ParticleIntent& intent, std::string_view property,
                                    const AnimationValue& sample, bool sampled) {
  if (property == "particle.color") {
    const auto* color = std::get_if<Color>(&sample);
    if (!color || !valid_color(*color)) return false;
    intent.color = *color; return true;
  }
  if (property.starts_with("particle.prototype.") && property.ends_with(".weight")) {
    const auto text = property.substr(std::string_view("particle.prototype.").size(), 36);
    if (!is_uuid_v7(text)) return false;
    const Uuid id{std::string(text)};
    if (std::ranges::find(intent.prototype_bindings, id, &ParticlePrototypeBinding::prototype) == intent.prototype_bindings.end())
      intent.prototype_bindings.push_back({id, 1, {}});
  }
  return visit_particle_component(intent, property, [&](auto& target, double low, double high, bool integral) {
    if constexpr (std::is_same_v<std::remove_cvref_t<decltype(target)>, bool>) {
      const auto* value = std::get_if<bool>(&sample);
      if (!value) return false;
      target = *value;
    } else {
      const auto* integer = std::get_if<std::int64_t>(&sample);
      const auto* number = std::get_if<double>(&sample);
      if (integral ? !integer : !number) return false;
      double value = integral ? static_cast<double>(*integer) : *number;
      if (!std::isfinite(value)) return false;
      if (sampled) value = std::clamp(value, low, high);
      if (value < low || value > high) return false;
      target = value;
    }
    return true;
  });
}
} // namespace vecto::core
