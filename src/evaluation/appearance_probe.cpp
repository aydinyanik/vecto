#include "depth_ai_focus.hpp"
#include "vecto/core/focus_blur_depth_source.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/evaluated_input.hpp"
#include "vecto/core/cryptomatte.hpp"
#include "lens_flare_effect_evaluation.hpp"
#include "paint_layer_item.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/effect_fields.hpp"
#include "vecto/core/playback_cache_scene.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "effect_field_raster.hpp"
#include "effector_field_evaluator.hpp"
#include "vecto/core/eval_context.hpp"
#include "layer_3d_capture.hpp"
#include "material_channel_capture.hpp"

#include <algorithm>
#include <unordered_set>

namespace vecto::core {
struct AppearanceProbeCache final {
  struct Entry {
    Uuid document, sampler, consumer;
    std::uint64_t revision{};
    std::vector<Point> positions;
    AppearanceProbeResult result;
    bool reference{};
    std::shared_ptr<const EvaluatedScene> source_scene{};
  };
  // Eight bounded entries, at most 65536 reference samples each, independent of zoom.
  std::vector<Entry> entries;
  struct DrawingEntry {
    Uuid document, source;
    std::uint64_t revision{};
    double frame{};
    Rect bounds;
    std::shared_ptr<const ImagePixels> pixels;
    std::shared_ptr<const EvaluatedScene> scene;
  };
  std::vector<DrawingEntry> drawings;  // Eight entries, at most 256 x 256 pixels each.
};

void RectangleEvaluator::set_appearance_probe_renderer(AppearanceProbeRenderer renderer) {
  appearance_probe_renderer_ = std::move(renderer);
  appearance_probe_cache_.reset();
}

AppearanceProbeResolver RectangleEvaluator::appearance_probe_resolver(
    const Document& document, const Uuid& consumer) {
  return [this, &document, consumer](const Uuid& sampler, std::span<const Point> positions) {
    return sample_appearance(document, sampler, consumer, positions);
  };
}

AppearanceProbeResult RectangleEvaluator::sample_appearance(const Document& document,
    const Uuid& sampler, const Uuid& consumer, std::span<const Point> positions) {
  const auto unavailable = [](std::string reason) {
    return AppearanceProbeResult{{}, "Sampler: " + std::move(reason)};
  };
  if (!appearance_probe_renderer_) return unavailable("appearance sampling is unavailable");
  if (positions.empty()) return {};
  if (positions.size() > 4096 || appearance_probe_depth_ >= 8)
    return unavailable("appearance sampling exceeds its bounded work budget");
  if (!appearance_probe_cache_) appearance_probe_cache_ = std::make_shared<AppearanceProbeCache>();
  auto& entries = appearance_probe_cache_->entries;
  for (const auto& entry : entries)
    if (!entry.reference && entry.document == document.id() && entry.revision == document.mutation_revision() &&
        entry.sampler == sampler && entry.consumer == consumer &&
        std::ranges::equal(entry.positions, positions)) return entry.result;

  const auto* board = document.owning_artboard(sampler);
  if (!board || document.owning_artboard(consumer) != board)
    return unavailable("the probe and consumer must belong to the same artboard");
  std::unordered_set<Uuid> retained;
  bool reached{};
  std::size_t visits{};
  const auto collect = [&](auto&& self, const Uuid& id) -> void {
    if (++visits > 16384 || reached) return;
    if (id == sampler) { reached = true; return; }
    retained.insert(id);
    if (const auto* children = document.children_of(id))
      for (const auto& child : *children) self(self, child);
  };
  for (const auto& root : board->children) collect(collect, root);
  if (!reached || visits > 16384) return unavailable("upstream hierarchy is unavailable or exceeds its work budget");
  const auto exclude = [&](auto&& self, const Uuid& id) -> void {
    retained.erase(id);
    if (const auto* children = document.children_of(id))
      for (const auto& child : *children) self(self, child);
  };
  exclude(exclude, consumer);
  // A partially evaluated generator/modifier is not upstream artwork. Groups
  // may retain their preceding children and their ordinary compositing scope.
  for (auto parent = document.parent_of(sampler); parent; parent = document.parent_of(*parent))
    if (!document.find_group(*parent)) exclude(exclude, *parent);

  Document prefix = document;
  const auto prune = [&](auto& objects) {
    const auto dropped = [&](const auto& object) { return !retained.contains(object.id); };
    if constexpr (requires { objects.values(); }) prefix.erase_where(objects, dropped);
    else std::erase_if(objects, dropped);
    for (auto& object : objects)
      std::erase_if(object.children, [&](const auto& child) { return !retained.contains(child); });
  };
  prune(prefix.texts_); prune(prefix.groups_);
  prune(prefix.instances_); prune(prefix.bends_); prune(prefix.booleans_);
  prune(prefix.blends_); prune(prefix.generate_modifiers_); prune(prefix.effectors_);
  prune(prefix.fields_); prune(prefix.primitives_); prune(prefix.paths_); prune(prefix.masks_);
  prune(prefix.splines_3d_);
  prune(prefix.images_); prune(prefix.paint_layers_); prune(prefix.point_generators_); prune(prefix.point_clouds_);
  prune(prefix.physics_forces_); prune(prefix.physics_constraints_);
  prefix.artboards_.erase_if([&](const auto& value) { return value.id != board->id; });
  std::erase_if(prefix.artboards_.front().children,
      [&](const auto& id) { return !retained.contains(id); });
  prefix.erase_where(prefix.appearances_, [&](const auto& value) { return !retained.contains(value.owner); });
  prefix.style_tags_.erase_if([&](const auto& value) { return !retained.contains(value.owner); });
  prefix.animation_tracks_ = std::make_shared<std::vector<AnimationTrack>>();
  prefix.animation_layers_.reset();
  prefix.composed_animation_tracks_.reset();
  prefix.animation_track_lookup_.reset(false);
  // Evaluation already supplied sampled authored intent. Physics requires its
  // own frame publication; never start another simulation to guess that output.
  for (const auto& id : retained)
    if (document.physics.rigid_body(Uuid{id}) || document.physics.rope(Uuid{id}) || document.attachments.attachment_tag(Uuid{id}))
      return unavailable("an upstream physics publication is unavailable");
  prefix.rigid_bodies_.clear(); prefix.ropes_.clear(); prefix.physics_bakes_.clear();
  prefix.attachment_tags_.clear();
  prefix.mark_changed({}, true);
  // Keep references intact. A dependency on an excluded, forward or consuming
  // branch must fail, rather than be silently cleared into a different result.
  if (!prefix.finite()) return unavailable("upstream artwork has an unavailable, forward or cyclic dependency");

  RectangleEvaluator evaluator;
  evaluator.sound_audio_ = sound_audio_; evaluator.data_tables_ = data_tables_; evaluator.trim_frame_ = trim_frame_;
  evaluator.appearance_probe_depth_ = appearance_probe_depth_ + 1;
  evaluator.set_appearance_probe_renderer(appearance_probe_renderer_);
  for (const auto& image : prefix.raster.images()) {
    // A file chosen by a Data Source is read through the data tables set above.
    if (!image.data_file.empty()) continue;
    if (const auto pixels = image_pixels(image)) evaluator.publish_image(prefix, image_content_key(image), pixels);
  }
  const auto evaluated = evaluator.evaluate(prefix, board->id, context_);
  if (evaluated.warning || !evaluated.scene)
    return unavailable(evaluated.warning ? evaluated.warning->detail : "upstream appearance is unavailable");
  auto result = appearance_probe_renderer_(*evaluated.scene, positions);
  if (result.warning || result.colors.size() != positions.size())
    return unavailable(result.warning.value_or("appearance publication is incomplete"));
  if (entries.size() == 8) entries.erase(entries.begin());
  entries.push_back({document.id(), sampler, consumer, document.mutation_revision(),
      {positions.begin(), positions.end()}, result});
  return result;
}

#include "drawing_field_capture.inc"
#include "reference_appearance_probe.inc"
#include "mask_source_evaluation.inc"
} // namespace vecto::core
