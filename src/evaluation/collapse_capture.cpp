#include "vecto/core/evaluator.hpp"
#include "vecto/core/action_result.hpp"
#include "point_source_grid_snap.hpp"
#include "vecto/core/eval_context.hpp"
#include <cmath>

namespace vecto::core {
ActionResult RectangleEvaluator::capture_graph_branch(const EvalContext& eval,
    const Document& sampled, const Uuid& root, double frame, std::vector<DrawItem>& output,
    const GeometryEvaluationContext& context, std::shared_ptr<const EvaluatedPointSource>* points,
    const GraphEvaluation* graph_results, bool keep_nonfatal) {
  if (!sampled.object_of(root)) return {false, "Graph target is unavailable."};
  quality_ = context.quality;
  const auto& view = context.local_to_view;
  (void)set_view_scale(std::max(std::hypot(view.a, view.b), std::hypot(view.c, view.d)));
  trim_frame_ = frame;
  graph_evaluation_ = graph_results ? *graph_results : GraphEvaluation{};
  EvaluationMetrics metrics;
  std::optional<EvaluationWarning> warning, nonfatal;
  std::optional<Rect> dirty;
  capture_keeps_nonfatal_ = keep_nonfatal;
  const bool captured = rebuild_scene(eval, sampled, {}, metrics, warning, nonfatal, dirty, &root, &output, nullptr, nullptr, points);
  capture_keeps_nonfatal_ = false;
  if (!captured) {
    const auto& diagnostic = warning ? warning : nonfatal;
    return {false, "Graph geometry: " + (diagnostic ? diagnostic->detail : std::string("target cannot be evaluated"))};
  }
  return {true, {}};
}
std::optional<EvaluatedScene> RectangleEvaluator::capture_drawable_branch(const EvalContext& eval, const Document& sampled,
    const Uuid& root, double frame, std::string& error, bool keep_nonfatal) {
  const auto* board = sampled.owning_artboard(root);
  if (!board || !sampled.object_of(root)) {error = "Capture target is unavailable.";return std::nullopt;}
  quality_ = EvaluationQuality::final;
  (void)set_view_scale(1);
  trim_frame_ = frame;
  graph_evaluation_ = GraphEvaluation{};
  EvaluationMetrics metrics;
  std::optional<EvaluationWarning> warning, nonfatal;
  std::optional<Rect> dirty;
  EvaluatedScene scene;
  capture_keeps_nonfatal_ = keep_nonfatal;
  const bool captured = rebuild_scene(eval, sampled, board->id, metrics, warning, nonfatal, dirty, &root, nullptr, &scene);
  capture_keeps_nonfatal_ = false;
  if (!captured) {
    const auto& diagnostic = warning ? warning : nonfatal;
    error = diagnostic ? diagnostic->detail : std::string("target cannot be evaluated");
    return std::nullopt;
  }
  return scene;
}
ActionResult RectangleEvaluator::capture_collapse_branch(
    const Document& sampled, const Uuid& root, std::vector<DrawItem>& output,
    std::shared_ptr<const EvaluatedPointSource>* points) const {
  if (!sampled.object_of(root)) return {false, "Collapse: selected object is unavailable"};
  RectangleEvaluator capture;
  capture.quality_ = EvaluationQuality::final;
  capture.image_pixels_ = image_pixels_;
  capture.image_trace_cache_ = image_trace_cache_;
  capture.trim_frame_ = trim_frame_;
  capture.sound_audio_ = sound_audio_; capture.data_tables_ = data_tables_;
  capture.appearance_probe_renderer_ = appearance_probe_renderer_;
  capture.available_font_families_ = available_font_families_;
  capture.font_environment_generation_ = font_environment_generation_;
  capture.output_fonts_ = output_fonts_;
  EvaluationMetrics metrics;
  std::optional<EvaluationWarning> warning, nonfatal;
  std::optional<Rect> dirty;
  std::vector<DrawItem> result;
  std::shared_ptr<const EvaluatedPointSource> point_result;
  // Point evaluation normally gathers Grid Snap operations from ancestors too.
  // Capture is pre-ancestor, so leave those operations live on the replacement.
  std::optional<Document> scoped;
  for (const auto* modifier : point_source_grid_modifiers(sampled, root)) {
    if (!modifier->enabled || modifier->id == root || modifier->parent == root) continue;
    if (!scoped) scoped = sampled;
    auto disabled = *modifier;
    disabled.enabled = false;
    if (!scoped->replace_bend(modifier->id, std::move(disabled)))
      return {false, "Collapse: ancestor point modifier could not be isolated"};
  }
  // Commands capture outside any evaluation: no frame, audio or graph inputs.
  if (!capture.rebuild_scene(EvalContext{}, scoped ? *scoped : sampled, {}, metrics, warning, nonfatal, dirty, &root, &result,
          nullptr, nullptr, points ? &point_result : nullptr)) {
    const auto& diagnostic = warning ? warning : nonfatal;
    return {false, "Collapse: " + (diagnostic ? diagnostic->detail :
        std::string("selected branch cannot be evaluated"))};
  }
  if (result.empty() && !point_result) return {false, "Collapse: selected subtree has no editable result; empty local modifiers do not consume their parent"};
  output = std::move(result);
  if (points) *points = std::move(point_result);
  return {true, {}};
}
} // namespace vecto::core
