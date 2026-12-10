#pragma once
#include "vecto/core/evaluator.hpp"

namespace vecto::core {
// Evaluated membrane state is disposable, never an intent.
struct InflateContourState final {
  std::vector<Point> positions;
};
[[nodiscard]] BendEvaluationResult evaluate_inflate_path(
    const std::shared_ptr<const CanonicalPath>&, const BendIntent&, const BendEvaluationContext&);
} // namespace vecto::core
