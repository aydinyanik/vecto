#pragma once
#include "vecto/core/match_const.hpp"
#include <concepts>
#include "vecto/core/modifier_field_targets.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/document_intents.hpp"
#include <algorithm>
#include <optional>

namespace vecto::core {
// map_deformer_point with a caller-owned copy for Field sampling: pass the same
// empty optional for every point of one deformer, so it is copied once.
[[nodiscard]] DeformerPointMapResult map_deformer_point(
    Point point, const BendIntent& authored, Rect scope_bounds,
    const BendEvaluationContext& context, std::optional<BendIntent>& sampled) noexcept;

inline double deformer_parameter_field_value(const BendEvaluationContext& context,
    std::string_view property, double authored, double neutral, Point point,
    const CanonicalPath* path, std::size_t start, std::size_t end, double t = 0.0) {
  if (!context.parameter_value) return authored;
  const auto a = context.parameter_value(property, authored, point, path, start);
  const auto b = start == end || !context.field_depends_on_components ? a :
      context.parameter_value(property, authored, point, path, end);
  if (!a.has_value && !a.has_mask && !b.has_value && !b.has_mask) return authored;
  const double sampled = std::lerp(a.value, b.value, t);
  const double mask = std::clamp(std::lerp(a.mask, b.mask, t), 0.0, 1.0);
  return std::lerp(neutral, sampled, mask);
}

inline void apply_deformer_parameter_fields(BendIntent& out, const BendIntent& base,
    const BendEvaluationContext& context, Point point, const CanonicalPath* path = nullptr,
    std::size_t start = 0, std::size_t end = 0, double t = 0.0) {
  if (!context.parameter_value) return;
  visit_deformer_field_parameters(out, base,
      [&](auto property, auto, auto& value, auto authored, double low, double high, double neutral) {
    assign_modifier_field_value(value, deformer_parameter_field_value(context, property,
        static_cast<double>(authored), neutral, point, path, start, end, t), low, high);
  });
}

// The existing deformation target addresses the modifier's primary deformation
// channel. Cage/reference-driven modifiers use displacement intensity instead.
template <class Bend> requires std::same_as<std::remove_const_t<Bend>, BendIntent>
match_const_t<Bend, double>* deformer_field_parameter(Bend& intent) {
  switch (intent.kind) {
    case DeformerKind::bend: case DeformerKind::twist: return &intent.strength;
    case DeformerKind::wave: return &intent.amplitude;
    case DeformerKind::taper: return &intent.amount;
    case DeformerKind::noise: return &intent.noise_strength;
    case DeformerKind::inflate: return &intent.inflate.amount;
    case DeformerKind::fit_curve: return &intent.fit_curve.strength;
    case DeformerKind::slice_extend: return &intent.slice_extend.distance;
    case DeformerKind::angle_snap: return &intent.angle_snap_strength;
    case DeformerKind::circle_inversion: return &intent.inversion_strength;
    case DeformerKind::julia: return &intent.julia.strength;
    default: return nullptr;
  }
}
inline double deformer_field_base(const BendIntent& intent) {
  const auto* parameter = deformer_field_parameter(intent);
  return parameter ? *parameter : 1.0;
}
inline void apply_deformer_field_value(BendIntent& intent, double value) {
  if (auto* parameter = deformer_field_parameter(intent)) {
    if (intent.kind == DeformerKind::circle_inversion || intent.kind == DeformerKind::julia)
      value = std::clamp(value, 0.0, 1.0);
    *parameter = std::clamp(value, -1e9, 1e9);
  }
}
} // namespace vecto::core
