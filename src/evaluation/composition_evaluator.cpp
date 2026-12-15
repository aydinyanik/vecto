#include "vecto/core/evaluator.hpp"
#include "vecto/core/composition_time.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
namespace vecto::core {
struct CompositionEvaluationContext final {
  struct Lane { std::shared_ptr<RectangleEvaluator> evaluator; std::uint64_t touched{}; };
  using Key = std::tuple<std::string, double, bool, EvaluationQuality, double>;
  std::map<std::string, Lane> lanes;
  std::map<Key, std::shared_ptr<const EvaluatedScene>> shared;
  std::optional<Document> local;
  std::uint64_t epoch{}, revision{};
  std::size_t work{}, items{};
};
void RectangleEvaluator::begin_composition_frame(const Document& document) {
  if (composition_depth_ || workspace_borrowed_) return;
  if (!composition_context_owner_) composition_context_owner_ = std::make_shared<CompositionEvaluationContext>();
  auto& context = *composition_context_owner_; composition_context_ = composition_context_owner_;
  ++context.epoch; context.work = context.items = 0; context.shared.clear();
  // Only Artboard Instances read the local copy; skip copying documents without
  // them (a whole-document copy per edited revision dominates large drags).
  if (std::ranges::none_of(document.groups(), [](const GroupIntent& group) { return group.composition.has_value(); })) {
    context.local.reset();
  } else if (!context.local || context.revision != document.mutation_revision() || context.local->id() != document.id()) {
    context.local = document; context.revision = document.mutation_revision();
    // Workspace layout is not composition input. Preserve authored revision and
    // change sets on this disposable copy; never change source intent.
    context.local->mutable_for_each<ArtboardIntent>([](ArtboardIntent& board) { board.transform = {}; });
  }
  while (context.lanes.size() > 128) {
    auto oldest = std::min_element(context.lanes.begin(), context.lanes.end(), [](const auto& a, const auto& b) { return a.second.touched < b.second.touched; });
    context.lanes.erase(oldest);
  }
}
std::shared_ptr<RectangleEvaluator> RectangleEvaluator::composition_evaluation_lane(const std::string& lane_id, double scale) {
  auto context = composition_context_.lock();
  auto found = context->lanes.find(lane_id);
  if (found == context->lanes.end() && context->lanes.size() >= 128) {
    auto oldest = std::min_element(context->lanes.begin(), context->lanes.end(), [](const auto& a, const auto& b) { return a.second.touched < b.second.touched; });
    if (oldest->second.touched != context->epoch) context->lanes.erase(oldest);
  }
  auto child = found == context->lanes.end() ? std::make_shared<RectangleEvaluator>() : found->second.evaluator;
  if (found != context->lanes.end()) found->second.touched = context->epoch;
  else if (context->lanes.size() < 128) context->lanes.emplace(lane_id, CompositionEvaluationContext::Lane{child,context->epoch});
  child->composition_context_ = context; child->composition_lane_ = lane_id;
  child->quality_ = quality_; child->view_scale_ = scale; child->exclude_guides_ = exclude_guides_;
  child->image_pixels_ = image_pixels_; child->sound_audio_ = sound_audio_; child->data_tables_ = data_tables_;
  child->output_fonts_ = output_fonts_; child->font_environment_generation_ = font_environment_generation_;
  child->available_font_families_ = available_font_families_;
  child->appearance_probe_renderer_ = appearance_probe_renderer_;
  return child;
}
std::shared_ptr<const EvaluatedScene> RectangleEvaluator::evaluate_composition(const Document& sampled,
    const GroupIntent& group, double parent_seconds, double scale, std::optional<EvaluationWarning>& warning) {
  auto context = composition_context_.lock();
  if (!context) { begin_composition_frame(composition_authored_ ? *composition_authored_ : sampled); context = composition_context_.lock(); }
  const auto fail = [&](std::string message) -> std::shared_ptr<const EvaluatedScene> { warning = EvaluationWarning{group.id, std::move(message), false}; return {}; };
  if (!context || !context->local || composition_depth_ >= 16 || ++context->work > 4096) return fail("Artboard composition exceeds its depth/work budget");
  const auto& c = *group.composition;
  const auto* source = context->local->find_artboard(c.source);
  if (!source) return fail("Artboard source is missing");
  const auto& timeline = context->local->timeline(source->id);
  const auto elapsed = composition_elapsed_seconds(*context->local, group.id, c.in_seconds, parent_seconds, c.speed);
  if (!std::isfinite(elapsed)) return fail("Animated artboard speed exceeds its integration budget");
  const auto time = composition_source_seconds(c, parent_seconds, timeline.playback_start, timeline.playback_end, timeline.fps, elapsed);
  if (!time) return {};
  CompositionEvaluationContext::Key key{c.source.text(), *time, c.ignore_background, quality_, scale};
  if (const auto found = context->shared.find(key); found != context->shared.end()) return found->second;
  const auto lane_id = composition_lane_ + '/' + group.id.text();
  auto child = composition_evaluation_lane(lane_id, scale);
  child->composition_root_ = source->id; child->composition_depth_ = composition_depth_ + 1;
  const auto result = child->evaluate_frame(*context->local, *time * timeline.fps, source->id, context_);
  if (result.warning) {
    warning = EvaluationWarning{group.id, "Artboard “" + source->name + "”: " + result.warning->detail, result.warning->stale_cache};
    return {};
  }
  auto scene = std::make_shared<EvaluatedScene>(*result.scene);
  context->items += scene->items.size();
  if (context->items > 250000) return fail("Artboard composition exceeds its scene-item budget");
  // A placement composites the complete source into a fresh isolation layer.
  // Source damage is only meaningful for that evaluator's retained destination.
  scene->full_redraw = false; scene->dirty_region.reset(); scene->dirty_item_indices.clear();
  if (c.ignore_background) for (auto& board : scene->artboards) board.color.alpha = 0;
  if (context->shared.size() < 256) context->shared.emplace(std::move(key), scene);
  return scene;
}
} // namespace vecto::core
