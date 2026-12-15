#include "cloner_time_offset.hpp"
#include "rig_pose_layer.hpp"
#include "dependency_index.hpp"
#include "vecto/core/alembic_intent.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/cmyk_conversion.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/particle_output.hpp"
#include "vecto/core/path_point_binding.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_map>

namespace vecto::core {
namespace {
// Distinct frames one Cloner evaluation resamples; more offsets share the nearest frame.
constexpr std::size_t kMaxTimeOffsetFrames = 128;
// Retained frames per Cloner: playback reuses a lagging member's frame on later frames.
constexpr std::size_t kMaxCachedFrames = 256;
constexpr std::size_t kMaxCachedItems = 200'000;
constexpr std::size_t kMaxCachedCloners = 32;
constexpr unsigned kMaxTimeOffsetDepth = 3;
// Cache keys resolve 1/64 frame, the Final-quality offset resolution.
constexpr double kFrameKeyScale = 64.0;

// Simulations advance from their own history, not from a resampled frame.
bool simulated_branch(const Document& document, const Uuid& root) {
  std::vector<Uuid> pending{root};
  while (!pending.empty()) {
    const auto id = pending.back();
    pending.pop_back();
    if (document.physics.rigid_body(id) || document.physics.rope(id) || document.physics.fluid(id))
      return true;
    if (const auto* generate = document.find_generate_modifier(id);
        generate && (generate->kind == GenerateModifierKind::particle_system ||
                     generate->kind == GenerateModifierKind::trail))
      return true;
    if (const auto* children = document.children_of(id))
      pending.insert(pending.end(), children->begin(), children->end());
  }
  return false;
}

bool descends_from(const Document& document, Uuid id, const Uuid& ancestor) {
  for (auto parent = document.parent_of(id); parent; parent = document.parent_of(*parent))
    if (*parent == ancestor) return true;
  return false;
}
}  // namespace

struct ClonerTimeOffsetCache final {
  struct Frame final {
    std::shared_ptr<const TimeShiftedSources> sources;
    std::uint64_t revision{}, render_revision{}, used{};
  };
  struct Lane final {
    std::shared_ptr<RectangleEvaluator> evaluator;
    Uuid document;
    std::uint64_t structural{};
    std::vector<Uuid> roots;
    EvaluationQuality quality{};
    double view_scale{};
    std::map<std::int64_t, Frame> frames;
    std::size_t items{};
    std::uint64_t used{};
  };
  std::unordered_map<Uuid, Lane> lanes;
  std::uint64_t clock{};
};

TimeShiftedBuckets RectangleEvaluator::time_shifted_cloner_sources(const Document& document,
    const GenerateModifierIntent& cloner, std::span<const double> delays, std::span<const Uuid> roots) {
  TimeShiftedBuckets result;
  result.bucket_of.assign(delays.size(), -1);
  if (roots.empty()) return result;
  if (time_offset_depth_ >= kMaxTimeOffsetDepth) {
    result.warning = "Nested Time Offset Cloners exceed the depth limit; inner members use the current frame";
    return result;
  }
  const Document& authored = composition_authored_ ? *composition_authored_ : document;

  // Interactive quality resamples whole frames; Final keeps 1/64-frame offsets.
  const double unit = quality_ == EvaluationQuality::final ? 1.0 / kFrameKeyScale : 1.0;
  std::vector<std::int64_t> keys(delays.size());
  for (std::size_t i = 0; i < delays.size(); ++i)
    keys[i] = std::isfinite(delays[i]) ? std::llround(delays[i] / unit) : 0;
  std::vector<std::int64_t> distinct;
  for (const auto key : keys) if (key != 0) distinct.push_back(key);
  std::ranges::sort(distinct);
  distinct.erase(std::unique(distinct.begin(), distinct.end()), distinct.end());
  if (distinct.size() > kMaxTimeOffsetFrames) {
    // Snap to an even grid spanning the requested range: at most kMaxTimeOffsetFrames multiples.
    const auto width = (distinct.back() - distinct.front()) / std::int64_t{kMaxTimeOffsetFrames - 2} + 1;
    for (auto& key : keys)
      key = std::llround(static_cast<double>(key) / static_cast<double>(width)) * width;
    distinct.clear();
    for (const auto key : keys) if (key != 0) distinct.push_back(key);
    std::ranges::sort(distinct);
    distinct.erase(std::unique(distinct.begin(), distinct.end()), distinct.end());
    result.warning = "Time Offset spans more than " + std::to_string(kMaxTimeOffsetFrames) +
        " distinct frames; nearby members share a frame";
  }
  if (distinct.empty()) return result;

  if (!time_offset_cache_) time_offset_cache_ = std::make_shared<ClonerTimeOffsetCache>();
  auto& cache = *time_offset_cache_;
  const auto now = ++cache.clock;
  if (!cache.lanes.contains(cloner.id) && cache.lanes.size() >= kMaxCachedCloners)
    cache.lanes.erase(std::ranges::min_element(cache.lanes, {},
        [](const auto& entry) { return entry.second.used; }));
  auto& lane = cache.lanes[cloner.id];
  lane.used = now;
  const std::vector<Uuid> root_list(roots.begin(), roots.end());
  if (lane.document != authored.id() || lane.structural != authored.structural_revision() ||
      lane.roots != root_list || lane.quality != quality_ || lane.view_scale != view_scale_) {
    lane.frames.clear();
    lane.items = 0;
    lane.document = authored.id();
    lane.structural = authored.structural_revision();
    lane.roots = root_list;
    lane.quality = quality_;
    lane.view_scale = view_scale_;
  }
  if (!lane.evaluator) lane.evaluator = std::make_shared<RectangleEvaluator>();

  // A retained frame stays valid while no authored change reaches the Cloner's sources.
  std::unordered_map<std::uint64_t, bool> sources_unchanged;
  const auto still_valid = [&](ClonerTimeOffsetCache::Frame& frame) {
    if (frame.render_revision == authored.render_revision()) return true;
    const auto [validity, inserted] = sources_unchanged.try_emplace(frame.revision, false);
    if (inserted) {
      const auto changes = authored.changes_since(frame.revision);
      bool unchanged = changes && !changes->unattributed;
      if (unchanged) {
        NodeSet dirty{changes->nodes};
        dependencies(document).propagate(document, dirty, [](const Uuid&) {});
        unchanged = std::ranges::none_of(dirty, [&](const Uuid& id) { return descends_from(document, id, cloner.id); });
      }
      validity->second = unchanged;
    }
    if (!validity->second) return false;
    frame.revision = authored.mutation_revision();
    frame.render_revision = authored.render_revision();
    return true;
  };

  const auto evaluate = [&](double frame) -> std::shared_ptr<const TimeShiftedSources> {
    const CmykConversionScope cmyk_scope(authored);
    Document sampled = authored;
    const auto revision = authored.mutation_revision() + 1;
    apply_animation_samples(sampled, sample_animation_frame(authored, frame, true), revision, {});
    GraphEvaluation graphs;
    if (authored.has_node_graphs()) {
      graphs = evaluate_node_graphs(sampled, frame, &authored, nullptr, {},
          {quality_, {view_scale_, 0, 0, view_scale_, 0, 0}, {}}, {}, image_resolver(), sound_audio_resolver(),
          -1, {}, &eval_context());
      apply_graph_writes(sampled, graphs.writes, revision, {});
    }
    (void)apply_rig_poses(sampled, revision);
    apply_path_point_bindings(sampled);
    sample_alembic_references(sampled, frame);
    const auto world = sampled.world_matrix(cloner.id);
    const auto world_inverse = world ? inverse(*world) : std::nullopt;
    if (!world_inverse) return nullptr;

    auto& shifted = *lane.evaluator;
    shifted.quality_ = quality_;
    shifted.view_scale_ = view_scale_;
    shifted.image_pixels_ = image_pixels_;
    shifted.sound_audio_ = sound_audio_; shifted.data_tables_ = data_tables_;
    shifted.image_trace_cache_ = image_trace_cache_;
    shifted.output_fonts_ = output_fonts_;
    shifted.font_environment_generation_ = font_environment_generation_;
    shifted.available_font_families_ = available_font_families_;
    shifted.appearance_probe_renderer_ = appearance_probe_renderer_;
    shifted.time_offset_depth_ = time_offset_depth_ + 1;
    shifted.composition_authored_ = &authored;
    shifted.trim_frame_ = frame;
    shifted.graph_evaluation_ = std::move(graphs);
    // Each frame is a different sampled document: never reuse another frame's branches.
    shifted.subtree_cache_.clear();
    shifted.clone_member_cache_.clear();
    shifted.structural_revision_ = 0;
    EvalContext context = eval_context();
    context.authored = &authored;
    context.sampled = &sampled;
    context.frame = frame;
    context.motion = {};
    context.motion_pose = {};
    context.points = {};
    context.curves = {};
    context.curve_document = nullptr;
    context.particle_owner.reset();
    TimeOffsetCapture capture{cloner.id, {}, false};
    shifted.time_offset_capture_ = &capture;
    EvaluationMetrics metrics;
    std::optional<EvaluationWarning> warning, nonfatal;
    std::optional<Rect> dirty;
    std::vector<DrawItem> unused;
    const bool ok = shifted.rebuild_scene(context, sampled, {}, metrics, warning, nonfatal, dirty, &cloner.id, &unused);
    shifted.time_offset_capture_ = nullptr;
    shifted.composition_authored_ = nullptr;
    if (!ok || !capture.reached) return nullptr;

    auto sources = std::make_shared<TimeShiftedSources>();
    sources->cloner_inverse = *world_inverse;
    sources->items = std::move(capture.items);
    expand_particle_batches(sources->items);  // Members consume source geometry.
    sources->root_matrices.reserve(sources->items.size());
    for (const auto& item : sources->items) {
      const auto& item_source = item.source.text().empty() ? item.owner : item.source;
      sources->root_matrices.push_back(sampled.world_matrix(
          item.instance_source_root.text().empty() ? item_source : item.instance_source_root));
    }
    sources->unshifted.reserve(roots.size());
    for (const auto& root : roots) sources->unshifted.push_back(!root.empty() && simulated_branch(authored, root));
    return sources;
  };

  bool failed{};
  // Bucket of each distinct key; -1 where its frame failed (members use the current sources).
  std::vector<std::int32_t> bucket_for(distinct.size(), -1);
  for (std::size_t distinct_index = 0; distinct_index < distinct.size(); ++distinct_index) {
    const auto key = distinct[distinct_index];
    const double frame = trim_frame_ - static_cast<double>(key) * unit;
    const auto frame_key = std::llround(frame * kFrameKeyScale);
    auto found = lane.frames.find(frame_key);
    if (found != lane.frames.end() && !still_valid(found->second)) {
      lane.items -= found->second.sources ? found->second.sources->items.size() : 0;
      lane.frames.erase(found);
      found = lane.frames.end();
    }
    if (found == lane.frames.end()) {
      auto sources = evaluate(frame);
      if (!sources) { failed = true; continue; }
      lane.items += sources->items.size();
      found = lane.frames.emplace(frame_key, ClonerTimeOffsetCache::Frame{std::move(sources),
          authored.mutation_revision(), authored.render_revision(), now}).first;
    }
    found->second.used = now;
    const auto bucket = static_cast<std::int32_t>(result.buckets.size());
    result.buckets.push_back(found->second.sources);
    bucket_for[distinct_index] = bucket;
  }
  // One pass over the members: `distinct` is sorted and holds every nonzero key.
  for (std::size_t i = 0; i < keys.size(); ++i) {
    if (keys[i] == 0) continue;
    const auto at = std::ranges::lower_bound(distinct, keys[i]);
    if (at != distinct.end() && *at == keys[i])
      result.bucket_of[i] = bucket_for[static_cast<std::size_t>(at - distinct.begin())];
  }
  // Retain recent frames only; this evaluation's frames are always kept.
  while (lane.frames.size() > kMaxCachedFrames || lane.items > kMaxCachedItems) {
    const auto oldest = std::ranges::min_element(lane.frames, {}, [](const auto& entry) { return entry.second.used; });
    if (oldest == lane.frames.end() || oldest->second.used == now) break;
    lane.items -= oldest->second.sources->items.size();
    lane.frames.erase(oldest);
  }
  if (failed && !result.warning)
    result.warning = "Time Offset could not evaluate the sources at some frames; those members use the current frame";
  return result;
}

}  // namespace vecto::core
