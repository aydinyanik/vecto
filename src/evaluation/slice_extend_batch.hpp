#pragma once
#include "../modifiers/slice_extend_path.hpp"
#include "deformer_field_evaluation.hpp"

namespace vecto::core {
struct SliceExtendBatch final {
  std::vector<std::shared_ptr<const SliceExtendPlan>> plans;
  std::vector<Point> shifts;
  double fraction{1};
  std::optional<std::string> warning;
};
[[nodiscard]] SliceExtendBatch prepare_slice_extend_batch(const Document&, const BendIntent&,
    const std::vector<DrawItem>&, AffineTransform document_to_modifier,
    const BendEvaluationContext&, const FieldStackSampler&);
void apply_slice_extend_push(DrawItem&, Point modifier_shift, AffineTransform modifier_to_world);
} // namespace vecto::core
