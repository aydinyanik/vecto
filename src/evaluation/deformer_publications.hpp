#pragma once
#include "effector_field_evaluator.hpp"
#include "../modifiers/puppet_plan.hpp"
#include "vecto/core/evaluator.hpp"

#include <functional>

namespace vecto::core {
// Rig Bindings also warp images and paint cels.
[[nodiscard]] constexpr bool deformer_warps_rasters(DeformerKind kind) noexcept {
  return kind == DeformerKind::rig_binding;
}
// Carries the per-deformer publications (Slice Extend cutters, solved Mesh bindings) of
// the deformers `keep` accepts from the previous scene into the next one.
void carry_deformer_publications(const EvaluatedScene& previous, EvaluatedScene& next,
                                 const std::function<bool(const Uuid&)>& keep);
// A Mesh binding's Stiffness Fields (0..1) at points of its space; empty without them.
[[nodiscard]] std::function<double(Point)> rig_mesh_stiffness_sampler(const BendIntent& bend,
                                                                      const FieldStackSampler& sampler,
                                                                      Point whole_object);
// A Mesh binding's mesh depth (folds) in its space; empty otherwise.
[[nodiscard]] std::function<double(Point)> rig_mesh_depth(const BendEvaluationContext& context);
// A Mesh binding's off-mesh test in its space (nearly transparent artwork); empty otherwise.
[[nodiscard]] std::function<bool(Rect)> rig_mesh_off_mesh(const BendEvaluationContext& context);
}  // namespace vecto::core
