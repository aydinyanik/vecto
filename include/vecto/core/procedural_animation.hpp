#pragma once

#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/deformer_target_animation.hpp"
#include "vecto/core/envelope_coordinates.hpp"
#include "vecto/core/particle_components.hpp"
#include "vecto/core/particle_references.hpp"
#include "vecto/core/puzzle_properties.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include "vecto/core/fluid_intent.hpp"

namespace vecto::core {

// One typed binding defines base reads, sampled writes and key validation.
// Existing specialized families keep their own binding and editing paths.
template<class Intent>
std::optional<AnimationValue> procedural_animation_base(
    const Intent& value, std::string_view property) noexcept {
  [[maybe_unused]] const auto kind = [&] {
    if constexpr (requires { value.kind; }) return value.kind; else return 0;
  }();
  using Kind [[maybe_unused]] = decltype(kind);
#define VECTO_PARAMETER_NUMBER(P, M, L, H, E) if (property == P && (E)) return value.M;
#define VECTO_PARAMETER_INTEGER(P, M, L, H, E) if (property == P && (E)) return static_cast<std::int64_t>(value.M);
#define VECTO_PARAMETER_BOOL(P, M, E) if (property == P && (E)) return value.M;
#define VECTO_PARAMETER_CHOICE(P, M, NAME, PARSE, E) if (property == P && (E)) return std::string(NAME(value.M));
  if constexpr (std::is_same_v<Intent, FluidIntent>) {
#include "vecto/core/fluid_animation_properties.inc"
  } else if constexpr (std::is_same_v<Intent, BendIntent>) {
#include "vecto/core/deformer_animation_properties.inc"
  } else if constexpr (std::is_same_v<Intent, PointGeneratorIntent>) {
#include "vecto/core/point_display_animation_properties.inc"
  } else if constexpr (std::is_same_v<Intent, PointCloudIntent>) {
#include "vecto/core/point_cloud_animation_properties.inc"
  } else if constexpr (std::is_same_v<Intent, EffectorIntent>) {
#include "vecto/core/effector_animation_properties.inc"
  } else if constexpr (std::is_same_v<Intent, FieldIntent>) {
#include "vecto/core/field_animation_properties.inc"
  } else {
    if (kind == Kind::particle_system)
      if (auto component = particle_component_base(value.particles, property)) return component;
#include "vecto/core/generate_animation_properties.inc"
  }
#undef VECTO_PARAMETER_NUMBER
#undef VECTO_PARAMETER_INTEGER
#undef VECTO_PARAMETER_BOOL
#undef VECTO_PARAMETER_CHOICE
  return std::nullopt;
}

inline std::optional<AnimationValue> procedural_animation_base(
    const Document& document, const Uuid& owner, std::string_view property) noexcept {
  if (property.starts_with("fluid."))
    if (const auto* value = document.physics.fluid(owner)) return procedural_animation_base(*value, property);
  if (const auto* value = document.find_bend(owner)) return procedural_animation_base(*value, property);
  if (const auto* value = document.find_generate_modifier(owner)) {
    if (property.starts_with("particle.")) {
      if (!particle_property_available(document, *value, property)) return std::nullopt;
      if (property.starts_with("particle.prototype.") && property.ends_with(".weight"))
        if (!particle_component_base(value->particles, property)) return 1.0;
    }
    return procedural_animation_base(*value, property);
  }
  if (const auto* value = document.find_point_generator(owner)) return procedural_animation_base(*value, property);
  if (const auto* value = document.find_point_cloud(owner)) return procedural_animation_base(*value, property);
  if (const auto* value = document.find_effector(owner)) return procedural_animation_base(*value, property);
  if (const auto* value = document.find_field(owner)) return procedural_animation_base(*value, property);
  return std::nullopt;
}

inline bool procedural_animation_property(std::string_view property) noexcept {
  if (property.starts_with("particle.burst.") || property.starts_with("particle.prototype.") || property == "particle.color") return true;
#define VECTO_PARAMETER_NUMBER(P, ...) if (property == P) return true;
#define VECTO_PARAMETER_INTEGER VECTO_PARAMETER_NUMBER
#define VECTO_PARAMETER_BOOL VECTO_PARAMETER_NUMBER
#define VECTO_PARAMETER_CHOICE VECTO_PARAMETER_NUMBER
#include "vecto/core/deformer_animation_properties.inc"
#include "vecto/core/generate_animation_properties.inc"
#include "vecto/core/point_display_animation_properties.inc"
#include "vecto/core/point_cloud_animation_properties.inc"
#include "vecto/core/effector_animation_properties.inc"
#include "vecto/core/field_animation_properties.inc"
#include "vecto/core/fluid_animation_properties.inc"
#undef VECTO_PARAMETER_NUMBER
#undef VECTO_PARAMETER_INTEGER
#undef VECTO_PARAMETER_BOOL
#undef VECTO_PARAMETER_CHOICE
  return false;
}

template<class Intent>
bool apply_procedural_animation_value(Intent& value, std::string_view property,
    const AnimationValue& sample, bool sampled = false) noexcept {
  [[maybe_unused]] const auto kind = [&] {
    if constexpr (requires { value.kind; }) return value.kind; else return 0;
  }();
  using Kind [[maybe_unused]] = decltype(kind);
  constexpr double limit = (std::numeric_limits<double>::max)();
  constexpr double positive = (std::numeric_limits<double>::min)();
#define VECTO_PARAMETER_NUMBER(P, M, L, H, E) \
  if (property == P && (E)) { \
    const auto* number = std::get_if<double>(&sample); \
    if (!number || !std::isfinite(*number)) return false; \
    const double next = sampled ? std::clamp(*number, double(L), double(H)) : *number; \
    if (next < (L) || next > (H)) { return false; } value.M = next; return true; \
  }
#define VECTO_PARAMETER_INTEGER(P, M, L, H, E) \
  if (property == P && (E)) { \
    const auto* number = std::get_if<std::int64_t>(&sample); \
    if (!number || *number < std::int64_t(L) || *number > std::int64_t(H)) return false; \
    value.M = static_cast<decltype(value.M)>(*number); return true; \
  }
#define VECTO_PARAMETER_BOOL(P, M, E) \
  if (property == P && (E)) { const auto* flag = std::get_if<bool>(&sample); \
    if (!flag) { return false; } value.M = *flag; return true; }
#define VECTO_PARAMETER_CHOICE(P, M, NAME, PARSE, E) \
  if (property == P && (E)) { const auto* text = std::get_if<std::string>(&sample); \
    const auto parsed = text ? PARSE(*text) : std::nullopt; \
    if (!parsed) { return false; } value.M = *parsed; return true; }
  if constexpr (std::is_same_v<Intent, FluidIntent>) {
#include "vecto/core/fluid_animation_properties.inc"
  } else if constexpr (std::is_same_v<Intent, BendIntent>) {
#include "vecto/core/deformer_animation_properties.inc"
  } else if constexpr (std::is_same_v<Intent, PointGeneratorIntent>) {
#include "vecto/core/point_display_animation_properties.inc"
  } else if constexpr (std::is_same_v<Intent, PointCloudIntent>) {
#include "vecto/core/point_cloud_animation_properties.inc"
  } else if constexpr (std::is_same_v<Intent, EffectorIntent>) {
#include "vecto/core/effector_animation_properties.inc"
  } else if constexpr (std::is_same_v<Intent, FieldIntent>) {
#include "vecto/core/field_animation_properties.inc"
  } else {
    if (kind == Kind::particle_system && (particle_component_base(value.particles, property) ||
        (property.starts_with("particle.prototype.") && property.ends_with(".weight"))))
      return apply_particle_component(value.particles, property, sample, sampled);
#include "vecto/core/generate_animation_properties.inc"
  }
#undef VECTO_PARAMETER_NUMBER
#undef VECTO_PARAMETER_INTEGER
#undef VECTO_PARAMETER_BOOL
#undef VECTO_PARAMETER_CHOICE
  return false;
}

inline bool valid_procedural_animation_value(const Document& document,
    const Uuid& owner, std::string_view property, const AnimationValue& sample) {
  if (property.starts_with("fluid.")) if (const auto* source = document.physics.fluid(owner)) {
    auto copy = *source;
    return apply_procedural_animation_value(copy, property, sample);
  }
  if (const auto* source = document.find_bend(owner)) {
    auto copy = *source;
    return apply_procedural_animation_value(copy, property, sample);
  }
  if (const auto* source = document.find_generate_modifier(owner)) {
    if (property.starts_with("particle.") && !particle_property_available(document, *source, property)) return false;
    auto copy = *source;
    return apply_procedural_animation_value(copy, property, sample);
  }
  if (const auto* source = document.find_point_generator(owner)) {
    auto copy = *source;
    return apply_procedural_animation_value(copy, property, sample);
  }
  if (document.find_point_cloud(owner)) {
    PointCloudIntent copy;  // Display validation does not need the authored point array.
    return apply_procedural_animation_value(copy, property, sample);
  }
  if (const auto* source = document.find_effector(owner)) {
    auto copy = *source;
    return apply_procedural_animation_value(copy, property, sample);
  }
  if (const auto* source = document.find_field(owner)) {
    auto copy = *source;
    return apply_procedural_animation_value(copy, property, sample);
  }
  return false;
}

}  // namespace vecto::core
