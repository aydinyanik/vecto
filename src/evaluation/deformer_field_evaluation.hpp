#pragma once

#include "effector_field_evaluator.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/modifier_field_targets.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <span>

namespace vecto::core {

// Where a deformer's Whole Object layers read: the center of its whole input in owner space.
inline Point deformer_input_center(std::span<const DrawItem> items, AffineTransform to_owner) {
  std::optional<Rect> box;
  for (const auto& item : items) {
    const auto bounds = transformed_bounds(item.local_bounds, compose(to_owner, item.world_matrix));
    box = box ? united(*box, bounds) : bounds;
  }
  return box ? Point{box->x + box->width * 0.5, box->y + box->height * 0.5} : Point{};
}

inline void bind_deformer_fields(BendEvaluationContext& context,
    const BendIntent& intent, const FieldStackSampler& sampler,
    FieldSampleIndex member, std::span<const SelectionSetRef> selections = {}, Point whole_object = {}) {
  if (intent.field_assignments.empty()) return;
  context.field_depends_on_components = sampler.depends_on_components;
  context.parallel_field_sample_work = sampler.parallel_samples ? sampler.history_sample_work : 0;
  auto typed_sampler = sampler;
  visit_deformer_field_parameters(intent, intent, [&](auto property, auto, const auto&, auto base, auto, auto, auto) {
    typed_sampler.bind_vector_component(property, double(base));
  });
  const auto sample = [sampler = std::move(typed_sampler), member, selections, whole_object](std::string_view property,
      double base, Point point, const CanonicalPath* path, std::size_t element) {
    SelectionSample site{path, element, nullptr, {}, 0, selections};
    site.whole_object = whole_object;
    return sampler.evaluate(base, point, 0, site, member, property);
  };
  const bool primary = std::ranges::any_of(intent.field_assignments, [](const auto& layer) {
    return field_assignment_affects(layer, kModifierFieldInfluence);
  });
  if (primary) {
    context.field_value = [sample](Point point, const CanonicalPath* path,
                                   std::size_t element, double base) {
      return sample(kModifierFieldInfluence, base, point, path, element);
    };
    context.influence = [sample](Point point) {
      return sample(kModifierFieldInfluence, 1.0, point, nullptr, 0).weighted();
    };
  } else {
    context.field_value = {};
    context.influence = {};
  }
  bool secondary = false;
  visit_deformer_field_parameters(intent, intent,
      [&](auto property, auto, const auto&, auto, auto, auto, auto) {
    secondary |= std::ranges::any_of(intent.field_assignments, [&](const auto& layer) {
      return field_assignment_affects(layer, property);
    });
  });
  context.parameter_value = secondary ? decltype(context.parameter_value){sample} : nullptr;
}

} // namespace vecto::core
