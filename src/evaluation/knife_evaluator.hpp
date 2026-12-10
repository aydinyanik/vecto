#pragma once
#include "vecto/core/evaluator.hpp"

namespace vecto::core {
struct KnifeCache;
[[nodiscard]] std::shared_ptr<KnifeCache> make_knife_cache();
[[nodiscard]] std::vector<DrawItem> evaluate_knife(
    const Document& document, const GenerateModifierIntent& knife, const Uuid& owner,
    const std::vector<DrawItem>& inputs, EvaluationQuality quality, KnifeCache& cache,
    EvaluationMetrics& metrics, std::optional<EvaluationWarning>& warning, bool visible);
}  // namespace vecto::core
