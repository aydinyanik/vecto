#include "deformer_publications.hpp"

#include "deformer_field_evaluation.hpp"
#include "../modifiers/deformer_field_parameters.hpp"
#include "../modifiers/puppet_plan.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <algorithm>

namespace vecto::core {
void carry_deformer_publications(const EvaluatedScene& previous, EvaluatedScene& next,
                                 const std::function<bool(const Uuid&)>& keep) {
  for (const auto& [id, path] : previous.slice_cutter_paths)
    if (keep(id)) next.slice_cutter_paths.emplace(id, path);
  for (const auto& [id, plan] : previous.rig_mesh_plans)
    if (keep(id)) next.rig_mesh_plans.emplace(id, plan);
}

std::function<double(Point)> rig_mesh_stiffness_sampler(const BendIntent& bend, const FieldStackSampler& sampler,
                                                        Point whole_object) {
  if (!sampler || bend.field_assignments.empty()) return {};
  BendEvaluationContext probe;
  bind_deformer_fields(probe, bend, sampler, FieldSampleIndex{}, {}, whole_object);
  if (!probe.parameter_value) return {};
  return [probe = std::move(probe)](Point point) {
    return deformer_parameter_field_value(probe, kRigMeshStiffness, 0, 0, point, nullptr, 0, 0);
  };
}

std::function<double(Point)> rig_mesh_depth(const BendEvaluationContext& context) {
  if (!context.puppet_plan || !context.puppet_plan->layered()) return {};
  return [plan = context.puppet_plan, part = context.puppet_part](Point rest) { return plan->depth(rest, part); };
}

std::function<bool(Rect)> rig_mesh_off_mesh(const BendEvaluationContext& context) {
  if (!context.puppet_plan) return {};
  return [plan = context.puppet_plan, part = context.puppet_part](Rect rest) { return plan->off_mesh(rest, part); };
}
}  // namespace vecto::core
