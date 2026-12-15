#include "trail_evaluator.hpp"
#include "node_graph_trail.hpp"
#include "replay_invalidation.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <cmath>

namespace vecto::core {
bool RectangleEvaluator::begin_trail_frame(const Document& document, double frame,
    std::optional<Uuid> artboard, std::vector<Uuid>& changed) {
  std::vector<Uuid> trails;
  for (const auto& generate : document.generate_modifiers()) if (generate.kind == GenerateModifierKind::trail) {
    trails.push_back(generate.id);
    for (const auto& id : animation_affected_owners(document, generate.id))
      if (std::ranges::find(changed, id) == changed.end()) changed.push_back(id);
  }
  if (trails.empty()) { trail_state_.reset(); return false; }
  if (!trail_state_) trail_state_ = std::make_shared<TrailEvaluationState>();
  auto& state = *trail_state_;
  if (state.replaying) return true;
  const double first = document.timeline(artboard.value_or(document.artboards().front().id)).playback_start;
  const double target = std::floor(frame);
  if (target < first || target - first > 16384) {
    state.generators.clear(); state.history.reset(); state.frame.reset();
    state.warning = target < first ? "" : "Trail history exceeds the 16384-frame reconstruction budget";
    return true;
  }
  // An edit that cannot reach a Trail's sources keeps the replayed history (see replay_inputs_changed).
  const bool rebuild = !state.history || state.document != document.id() ||
      replay_inputs_changed(document, *animation_document_, dependencies(*animation_document_), state.revision, trails) ||
      state.artboard != artboard ||
      !state.frame || target < *state.frame || state.history->quality_ != quality_ ||
      state.history->view_scale_ != view_scale_ || state.history->image_pixels_ != image_pixels_ ||
      state.history->sound_audio_ != sound_audio_ || state.history->font_environment_generation_ != font_environment_generation_;
  if (rebuild) {
    state.history = std::make_shared<RectangleEvaluator>();
    state.history->trail_state_ = std::make_shared<TrailEvaluationState>();
    state.history->trail_state_->replaying = true;
    // Graph Trails step forward with the replay instead of replaying their own history each frame.
    state.history->graph_cache_.document = document.id();
    state.history->graph_cache_.trail = std::make_shared<GraphTrailState>();
    state.history->graph_cache_.trail->replaying = true;
    state.generators.clear(); state.frame = first - 1; state.warning.clear();
    state.document = document.id(); state.artboard = artboard;
  }
  state.revision = document.mutation_revision();
  auto& history = *state.history;
  history.image_pixels_ = image_pixels_;
  history.image_trace_cache_ = image_trace_cache_;
  history.sound_audio_ = sound_audio_; history.data_tables_ = data_tables_;
  history.output_fonts_ = output_fonts_;
  history.available_font_families_ = available_font_families_;
  history.font_environment_generation_ = font_environment_generation_;
  history.set_quality(quality_);
  (void)history.set_view_scale(view_scale_);
  for (double sample = *state.frame + 1; sample <= target; ++sample) {
    const auto evaluated = history.evaluate_frame(document, sample, artboard, context_);
    if (!evaluated.scene) { state.warning = "Trail source history could not be evaluated"; break; }
    state.frame = sample;
    // Bound retained source samples, strand keys and deque allocation overhead
    // across all Trail objects. Full historical scenes are never retained.
    std::size_t bytes{};
    for (const auto& [id, generator] : history.trail_state_->generators) {
      bytes += sizeof(TrailHistory) + id.capacity();
      for (const auto& [key, strand] : generator.strands)
        bytes += sizeof(TrailStrand) + key.capacity() + 1024 + strand.samples.size() * sizeof(TrailSample);
    }
    if (bytes > 32 * 1024 * 1024) {
      state.warning = "Trail history exceeds the 32 MiB sample cache budget";
      state.generators.clear(); state.history.reset(); state.frame.reset();
      return true;
    }
  }
  return true;
}

std::vector<DrawItem> RectangleEvaluator::apply_trail(const Document& document,
    const GenerateModifierIntent& generate, const ArtboardIntent& artboard, const Uuid& owner,
    AffineTransform world, std::span<const DrawItem> inputs, const PointSourceResolver& points,
    std::optional<EvaluationWarning>& warning, bool visible) {
  const auto inv = inverse(world);
  if (!inv) { warning = EvaluationWarning{generate.id, "Trail transform cannot be inverted", false}; return {}; }
  if (!trail_state_) return {};
  auto& state = *trail_state_;
  if (!state.warning.empty()) { warning = EvaluationWarning{generate.id, state.warning, false}; return {}; }
  const auto key = generate.id.text() + '/' + owner.text();
  const auto fields = prepare_trail_fields(eval_context(), document, generate, *inv);
  if (state.replaying) {
    const auto sources = collect_trail_points(document, generate, world, inputs, points);
    advance_trail_history(state.generators[key], generate, sources, trim_frame_,
        document.timeline(artboard.id).fps, *inv, fields);
  }
  const auto& generators = !state.replaying && state.history ? state.history->trail_state_->generators : state.generators;
  const auto found = generators.find(key);
  if (found == generators.end()) return {};
  if (found->second.overflow) {
    warning = EvaluationWarning{generate.id, "Trail exceeds the 4096-strand or 200000-sample budget", false}; return {};
  }
  return draw_trail_history(document, generate, artboard, owner, world, found->second, fields, quality_, warning, visible);
}
} // namespace vecto::core
