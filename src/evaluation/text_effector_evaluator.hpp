#pragma once

#include "vecto/core/evaluator.hpp"
#include "text_effector_prepare.hpp"

namespace vecto::core {

struct EvaluatedTextEffectorOutput final {
  std::shared_ptr<const CanonicalPath> path;
  std::shared_ptr<const TextPaintPlan> paint_plan;
  std::optional<std::string> warning;
  std::shared_ptr<const EvaluatedTextLayout> layout{};
};

// Converts disposable shaped clusters into Character or Word members, applies
// the ordered Text-to-Effector relationships, and publishes one aggregate Text
// result. Source UTF-8, spans, and glyph outlines are never modified.
[[nodiscard]] EvaluatedTextEffectorOutput evaluate_text_effectors(
    const EvalContext& eval, const Document& document, const TextIntent& text,
    const EvaluatedTextLayout& layout,
    const std::shared_ptr<const CanonicalPath>& aggregate,
    const std::shared_ptr<const TextPaintPlan>& paint_plan,
    AffineTransform text_world_inverse, const AppearanceProbeResolver& probe = {}, double time_seconds = 0.0, const SoundAudioResolver& audio = {}, const EvaluatedTextLayout* reference = nullptr, const TextEffectorPreparation* prepared = nullptr);

}  // namespace vecto::core
