#pragma once
#include "vecto/core/evaluator.hpp"

namespace vecto::core {
[[nodiscard]] std::shared_ptr<PackingCache> make_packing_cache();
[[nodiscard]] std::vector<DrawItem> evaluate_packing(
    const EvalContext& eval, const Document&, const GenerateModifierIntent&, const Uuid& owner,
    AffineTransform world, const std::vector<DrawItem>& sources, std::optional<EvaluationWarning>& warning, PackingCache* cache = nullptr);
}
