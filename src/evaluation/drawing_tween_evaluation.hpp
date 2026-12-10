#pragma once
// Drawing Layer cels in the hierarchy walk: Paper Cleanup and live tween in-betweens
// (docs/features/shape-tween.md section 4).
#include "parallel_walk.hpp"

#include <functional>
#include <memory>
#include <optional>

namespace vecto::core {
struct MorphCache;

struct DrawingCelContext final {
  const EvalContext& eval;
  const Document& document;
  Uuid owner;
  AffineTransform world;  // the Drawing Layer's
  double frame{};
  std::shared_ptr<MorphCache>& cache;
  EvaluationMetrics& metrics;
  std::function<void(EvaluationWarning)> nonfatal;
  const std::optional<EvaluationWarning>& fatal;  // the walk stops when set
  bool visible{};
};

// Finishes the branch of the cel a Drawing Layer shows: Paper Cleanup, and on a tween
// in-between the morph from key cel A toward key cel B, whose branch `evaluate` returns.
void finish_drawing_cel(EvaluatedBranch& branch, const DrawingSheetIntent& sheet, const DrawingCelContext& context,
                        const std::function<EvaluatedBranch(const Uuid&)>& evaluate);

// The Tween bar's match lines for `layer` at `frame` (empty off its in-betweens), from
// the key cels' cached branches.
[[nodiscard]] std::vector<TweenMatchLine> drawing_tween_match_lines(const Document& document, const DrawingSheetIntent& sheet,
    double frame, AffineTransform world, const std::function<EvaluatedBranch(const Uuid&)>& evaluate,
    std::shared_ptr<MorphCache>& cache, EvaluationMetrics& metrics);

}  // namespace vecto::core
