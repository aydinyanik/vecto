#pragma once

#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"

#include <utility>

namespace vecto::core {
inline bool animated_effector_kind(EffectorKind kind) {
  return kind == EffectorKind::sampler || kind == EffectorKind::sound || kind == EffectorKind::text;
}
template <class D> [[nodiscard]] match_const_t<D, std::vector<EffectorAssignment>>* sampler_assignments_in(D& doc, const Uuid& owner) {
  if (auto* value = find_in<PointCloudIntent>(doc, owner)) return &value->effectors;
  if (auto* value = find_in<PointGeneratorIntent>(doc, owner)) return &value->effectors;
  if (auto* value = find_in<TextIntent>(doc, owner)) return &value->effectors;
  if (auto* value = find_in<BlendIntent>(doc, owner)) return &value->effectors;
  if (auto* value = find_in<GenerateModifierIntent>(doc, owner)) return &value->cloner_effectors;
  return nullptr;
}
[[nodiscard]] inline const std::vector<EffectorAssignment>* sampler_assignments(const Document& doc, const Uuid& owner) { return sampler_assignments_in(doc, owner); }
[[nodiscard]] inline std::vector<EffectorAssignment>* mutable_sampler_assignments(Document& doc, const Uuid& owner) { return sampler_assignments_in(doc, owner); }
inline std::string sampler_strength_property(const Uuid& effector) {
  return "effector.assignment." + effector.text() + ".strength";
}
template <class D> [[nodiscard]] match_const_t<D, EffectorAssignment>* sampler_strength_assignment_in(D& doc,
    const Uuid& owner, std::string_view property) {
  if (!property.starts_with("effector.assignment.") || !property.ends_with(".strength")) return nullptr;
  auto* values = sampler_assignments_in(doc, owner);
  if (!values) return nullptr;
  for (auto& assignment : *values) {
    const auto* effector = std::as_const(doc).find_effector(assignment.effector_id);
    if (effector &&
        property == sampler_strength_property(effector->id)) return &assignment;
  }
  return nullptr;
}
[[nodiscard]] inline const EffectorAssignment* sampler_strength_assignment(const Document& doc,
    const Uuid& owner, std::string_view property) { return sampler_strength_assignment_in(doc, owner, property); }
[[nodiscard]] inline EffectorAssignment* mutable_sampler_strength_assignment(Document& doc,
    const Uuid& owner, std::string_view property) { return sampler_strength_assignment_in(doc, owner, property); }
} // namespace vecto::core
