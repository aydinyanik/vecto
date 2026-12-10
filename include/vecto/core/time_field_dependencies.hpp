#pragma once

#include "vecto/core/document.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/field_parameter_targets.hpp"

namespace vecto::core {

inline constexpr std::size_t kMaxTimeFieldDepth = 64;

// References are structural, including dormant settings when Type is keyed.
// Validate a complete replacement batch before committing any member of it.
inline bool valid_time_field_reference(const Document& document, const FieldIntent& field,
    std::span<const FieldIntent> replacements = {}) noexcept {
  std::array<const FieldIntent*, kMaxTimeFieldDepth + 1> ancestors{};
  const auto validate = [&](auto&& self, const FieldIntent& source, std::size_t depth) -> bool {
    if (depth > kMaxTimeFieldDepth) return false;
    for (std::size_t i = 0; i < depth; ++i) if (ancestors[i]->id == source.id) return false;
    ancestors[depth] = &source;
    if (!valid_field_layers(source.fields)) return false;
    for (const auto& layer : source.fields) {
      for (const auto& target : layer.target_properties) {
        bool allowed = target == "*" || field_parameter_input_property(target);
        visit_time_field_parameters(source.time, source.time, [&](auto property, auto, auto&, auto, auto, auto) {
          allowed |= target == property;
        });
        if (!allowed) return false;
      }
      if (layer.kind != FieldLayerKind::source) continue;
      const auto* next = document.find_field(layer.field_id);
      for (const auto& replacement : replacements)
        if (replacement.id == layer.field_id) { next = &replacement; break; }
      if (!next || !self(self, *next, depth + 1)) return false;
    }
    return true;
  };
  return validate(validate, field, 0);
}

template<class Visitor>
void visit_field_sources(const Document& document, const FieldIntent& source, Visitor&& visitor) {
  std::vector<Uuid> visited;
  const auto walk = [&](auto&& self, const FieldIntent& field, std::size_t depth) -> void {
    if (depth > kMaxTimeFieldDepth || std::ranges::find(visited, field.id) != visited.end()) return;
    visited.push_back(field.id); visitor(field);
    for (const auto& layer : field.fields) if (layer.kind == FieldLayerKind::source)
      if (const auto* next = document.find_field(layer.field_id)) self(self, *next, depth + 1);
  };
  walk(walk, source, 0);
}

} // namespace vecto::core
