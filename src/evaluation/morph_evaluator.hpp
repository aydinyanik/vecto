#pragma once

#include "vecto/core/evaluator.hpp"
#include "effector_field_evaluator.hpp"

namespace vecto::core {

// Disposable, identical-topology contours for every stop. Correspondence never
// depends on Progress or sampled Field values. Fields only request denser output.
// With `bridges`, a closed contour missing from some stops may join its container
// (or nearest piece) through a zero-width bridge so it opens out of the outline;
// stroked members pass false because the bridge would be stroked.
[[nodiscard]] std::vector<CanonicalPath> compile_morph_paths(
    const std::vector<CanonicalPath>& sources,
    const std::vector<AffineTransform>& transforms, std::string& diagnostic, bool spatial_fields = false,
    bool bridges = true);
[[nodiscard]] std::shared_ptr<const CanonicalPath> sample_morph_paths(
    const std::vector<CanonicalPath>& stops, double progress,
    const std::function<FieldLayerResult(Point, std::size_t)>& field);

struct MorphCache;
[[nodiscard]] std::shared_ptr<MorphCache> make_morph_cache();
[[nodiscard]] std::vector<DrawItem> evaluate_morph(
    const EvalContext& eval, const Document& document, const GenerateModifierIntent& morph, const Uuid& owner,
    AffineTransform world, const std::vector<DrawItem>& inputs, MorphCache& cache, EvaluationMetrics& metrics,
    std::optional<EvaluationWarning>& warning, bool visible);
// A Drawing Layer tween in-between (docs/features/shape-tween.md section 4): key cel
// A's items morph into B's at the tween's eased progress through the Morph body, with
// its correspondence cached per tween ID. Without vector artwork on both cels, or on a
// Morph failure, A's items are shown with a warning on `owner`.
[[nodiscard]] std::vector<DrawItem> evaluate_drawing_tween(
    const EvalContext& eval, const Document& document, const DrawingTweenFrame& tween, const Uuid& owner,
    AffineTransform world, const std::vector<DrawItem>& from, const std::vector<DrawItem>& to, MorphCache& cache,
    EvaluationMetrics& metrics, std::optional<EvaluationWarning>& warning, bool visible);
// Match lines of that tween in world space: each on-curve point of A to its partner on
// B, numbered by shape pair; at most about `limit` lines (evenly thinned).
[[nodiscard]] std::vector<TweenMatchLine> drawing_tween_match_lines(
    const DrawingTweenFrame& tween, AffineTransform world, const std::vector<DrawItem>& from,
    const std::vector<DrawItem>& to, MorphCache& cache, EvaluationMetrics& metrics, std::size_t limit);

}  // namespace vecto::core
