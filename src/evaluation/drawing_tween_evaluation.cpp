#include "drawing_tween_evaluation.hpp"

#include "layer_3d_occurrences.hpp"
#include "morph_evaluator.hpp"
#include "scan_image_evaluation.hpp"

namespace vecto::core {

void finish_drawing_cel(EvaluatedBranch& branch, const DrawingSheetIntent& sheet, const DrawingCelContext& context,
                        const std::function<EvaluatedBranch(const Uuid&)>& evaluate) {
  apply_scan_cleanup(context.document, sheet, branch.items);
  if (context.fatal) return;
  const auto tween = drawing_tween_at(context.document, sheet, context.frame);
  if (!tween) return;
  auto target = evaluate(tween->to);
  if (context.fatal) return;
  apply_scan_cleanup(context.document, sheet, target.items);
  if (!context.cache) context.cache = make_morph_cache();
  std::optional<EvaluationWarning> warning;
  auto morphed = evaluate_drawing_tween(context.eval, context.document, *tween, context.owner, context.world,
      std::move(branch.items).take(), std::move(target.items).take(), *context.cache, context.metrics, warning,
      context.visible);
  if (warning) context.nonfatal(std::move(*warning));
  context.metrics.scene_items_rebuilt += morphed.size();
  // The in-between replaces cel A's records: plain items, like a generator's output.
  branch.occurrences = {};
  append_occurrence_items(branch.occurrences, morphed.size());
  branch.items = DrawItemRuns(std::move(morphed));
  branch.translatable = false;
}

std::vector<TweenMatchLine> drawing_tween_match_lines(const Document& document, const DrawingSheetIntent& sheet,
    double frame, AffineTransform world, const std::function<EvaluatedBranch(const Uuid&)>& evaluate,
    std::shared_ptr<MorphCache>& cache, EvaluationMetrics& metrics) {
  const auto tween = drawing_tween_at(document, sheet, frame);
  if (!tween) return {};
  auto from = evaluate(tween->from), to = evaluate(tween->to);
  // Cleaned like the drawn cels, so the correspondence is the cached one.
  apply_scan_cleanup(document, sheet, from.items);
  apply_scan_cleanup(document, sheet, to.items);
  if (!cache) cache = make_morph_cache();
  constexpr std::size_t kMatchLineLimit = 1500;
  return drawing_tween_match_lines(*tween, world, std::move(from.items).take(), std::move(to.items).take(), *cache,
                                   metrics, kMatchLineLimit);
}

}  // namespace vecto::core
