#include "vecto/core/data_table_store.hpp"
#include "vecto/core/playback_cache_scene.hpp"
#include "vecto/core/evaluation_after_job.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include "vecto/core/video_time_map.hpp"
#include "video_denoise_pending.hpp"
#include "playback_frame_dependencies.hpp"
#include "playback_handle_refresh.hpp"
#include "animation_time_dependencies.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <limits>
#include <mutex>
#include <utility>

namespace vecto::core {
#include "playback_time_map.inc"
void RectangleEvaluator::set_onion(const DrawingSessionSettings& s) {
  const OnionRequest request{
      {s.onion ? std::max(0, s.onion_before) : 0, s.onion ? std::max(0, s.onion_after) : 0, s.onion_mode,
       std::max(1, s.onion_step), s.onion_roles},
      std::clamp(s.onion_before_opacity, 0.0, 1.0), std::clamp(s.onion_after_opacity, 0.0, 1.0),
      s.onion_before_tint, s.onion_after_tint, s.onion ? s.pinned : std::vector<Uuid>{},
      std::clamp(s.pinned_opacity, 0.0, 1.0), s.pinned_tint, onion_.tween_layer};
  if (request == onion_) return;
  onion_ = request;
  // Ghosts are rebuilt from the per-drawing subtree caches on the next pass.
  document_revision_ = 0; structural_revision_ = 0;
}
void RectangleEvaluator::set_tween_display(const Uuid& layer) {
  if (layer == onion_.tween_layer) return;
  onion_.tween_layer = layer;
  document_revision_ = 0; structural_revision_ = 0;
}
void RectangleEvaluator::set_onion_trace(std::vector<std::pair<Uuid, AffineTransform>> offsets) {
  if (offsets == onion_trace_) return;
  onion_trace_ = std::move(offsets);
  // Moves the ghosts of a published scene in place; true when any changed.
  const auto patch = [&](EvaluatedScene& scene) {
    bool changed{};
    for (auto& ghost : scene.onion_ghosts) {
      const auto found = std::ranges::find(onion_trace_, ghost.drawing, &std::pair<Uuid, AffineTransform>::first);
      const auto trace = found == onion_trace_.end() ? AffineTransform{} : found->second;
      changed = changed || ghost.trace != trace;
      ghost.trace = trace;
    }
    if (!changed) return false;
    ++scene.generation;
    scene.full_redraw = true;
    scene.dirty_region = scene.artboard_bounds;
    scene.dirty_item_indices.clear();
    return true;
  };
  (void)patch(scene_);
  // The workspace publication is immutable: republish a patched copy.
  if (workspace_scene_ && std::ranges::any_of(workspace_scene_->onion_ghosts, [&](const OnionGhost& ghost) {
        const auto found = std::ranges::find(onion_trace_, ghost.drawing, &std::pair<Uuid, AffineTransform>::first);
        return ghost.trace != (found == onion_trace_.end() ? AffineTransform{} : found->second);
      })) {
    auto copy = std::make_shared<EvaluatedScene>(*workspace_scene_);
    (void)patch(*copy);
    copy->dirty_region.reset();
    workspace_scene_ = std::move(copy);
  }
}
void RectangleEvaluator::enable_playback_cache() {
  if (playback_session_) return;
  playback_session_ = std::make_shared<PlaybackSession>();
  PlaybackCache::instance().register_session(playback_session_);
}
void RectangleEvaluator::invalidate_playback_cache() {
  playback_hit_.reset();
  playback_document_.reset();  // a closed or switched project's document is not held here
  if (playback_session_) PlaybackCache::instance().invalidate(playback_session_, true);
}
PlaybackFrameKey RectangleEvaluator::playback_context() const { return playback_frame_; }
bool RectangleEvaluator::set_playback_view(std::string view) {
  auto& cache = PlaybackCache::instance();
  cache.set_view(playback_frame_, view);
  if (playback_session_ && playback_frame_.publication != playback_session_->publication) return true;
  if (!playback_hit_) return false;
  const auto saved = std::static_pointer_cast<const PlaybackScene>(playback_hit_->payload);
  return !cache.valid(playback_frame_) || (saved->interaction_only &&
      (saved->scene.playback_view != view || !saved->scene.playback_image || !interaction_scene_allowed()));
}
bool RectangleEvaluator::interaction_scene_allowed() const noexcept {
  // A free 3D view (editor_camera_scene) cannot show the cached output-camera image, and an
  // interaction-only scene has no pixels left to draw it from: evaluate the frame instead.
  if (editor_camera_) return false;
  return !stage_inspection_ || quality_ == EvaluationQuality::interactive;
}
void RectangleEvaluator::prepare_playback(const Document& document, double frame, std::optional<Uuid> board) {
  playback_hit_.reset(); playback_frame_ = {};
  // A post-drag Final refinement still needs a current context for timeline
  // coverage and idle filling. Keep Final evaluation itself out of playback
  // restoration/retention, including its renderer-facing scene key.
  playback_skip_retention_ = std::exchange(playback_defer_next_, false) || quality_ == EvaluationQuality::final;
  // Candidates are separate documents. Never promote their revisions to the
  // committed cache identity, even though they still need normal evaluation.
  if (!playback_session_ || uncached_preview_) return;
  auto& cache = PlaybackCache::instance();
  auto evaluation = document.id().text() + "|" + (board ? board->text() : "") + "|" +
      std::to_string(std::bit_cast<std::uint64_t>((board ? document.timeline(*board) : document.timeline()).fps)) + "|" +
      std::to_string(font_environment_generation_);
  // Reloaded Data Sources are new frames (data-sources.md 10.1).
  if (data_tables_) evaluation += "|data:" + std::to_string(data_tables_->identity());
  if (workspace_playback_) evaluation += "|workspace:" + std::to_string(workspace_generation_);
  // Frames of objects showing another graph output or the Viewer are their own frames.
  if (!graph_channel_views_.empty()) {
    std::vector<std::string> channels;
    for (const auto& [object, view] : graph_channel_views_)
      channels.push_back(object.text() + '=' + view.output + '/' + view.viewer_tag.text());
    std::ranges::sort(channels);
    for (const auto& channel : channels) evaluation += "|channel:" + channel;
  }
  // Frames publishing the 3D Preview panel's channel captures are their own frames: a frame
  // cached before the panel asked for them has none.
  if (!material_channel_preview_.empty()) {
    std::vector<std::string> keys;
    for (const auto& request : material_channel_preview_) keys.push_back(request.key);
    std::ranges::sort(keys);
    for (const auto& key : keys) evaluation += "|material:" + key;
  }
  // Solo is audition, not document state, so its frames must not stand in for the full mix.
  if (const auto& solo = document.animation_layer_view().solo) evaluation += "|solo:" + solo->text();
  // Only changes to rendered state drop cached frames (tracking data is drawn as a live overlay).
  // A track-only edit keeps the frames whose samples it left as they were.
  const bool same_source = playback_document_id_ == document.id().text() && playback_font_generation_ == font_environment_generation_;
  if (!same_source || playback_render_revision_ != document.render_revision()) {
    const auto edited_time_map = [&] { return playback_time_map(document); };
    if (!same_source || !retain_unchanged_playback(document, evaluation, edited_time_map)) {
      // Checked images (3D particles) outlive rendered edits: an FX edit composites them again
      // instead of replaying simulations. Full Frames reads output snapshots per source.
      if (same_source && cache.preferences().mode == PlaybackCacheMode::vectors_effects) {
        cache.invalidate_except_checked(playback_session_);
        playback_time_map_context_.clear();  // the source stays, but the edit may move holds
      } else cache.invalidate(playback_session_, true);
    }
    playback_document_id_ = document.id().text(); playback_render_revision_ = document.render_revision();
    playback_font_generation_ = font_environment_generation_;
  }
  // Unrendered edits keep the frames too: they are this revision's as well.
  if (!playback_document_ || playback_document_->id() != document.id() ||
      playback_document_->mutation_revision() != document.mutation_revision() || playback_document_epoch_ != playback_restore_epoch_) {
    playback_document_ = std::make_shared<const Document>(document); playback_document_epoch_ = playback_restore_epoch_;
  }
  playback_source_revision_ = document.mutation_revision();
  playback_frame_ = {playback_session_, playback_session_->id, playback_session_->source,
      playback_session_->publication, std::move(evaluation), frame, static_cast<std::uint8_t>(quality_), playback_session_->storage};
  playback_frame_.view_scale = view_scale_;
  const auto map_context = std::to_string(playback_session_->source.load()) + ":" + playback_frame_.evaluation;
  if (playback_time_map_context_ != map_context) {
    playback_time_map_ = playback_time_map(document); playback_time_map_context_ = map_context;
  }
  playback_frame_.time_map = playback_time_map_;
  // Transient displays (FX compare, Mask mode coverage) never reuse or fill cached frames.
  if (!fx_stage_preview_.empty() || canvas_isolation_.active() || !effect_compare_targets_.empty() || mask_display_ != MaskDisplay::none || !cryptomatte_preview_.empty() || uncached_preview_ || !rest_bindings_.empty() || rig_setup_ || onion_.query.before + onion_.query.after > 0 || !onion_.pinned.empty() || !onion_.tween_layer.empty() || fail_next_ || fail_next_boolean_ || fail_next_bend_auxiliary_)
    playback_frame_.session.reset();
}
bool RectangleEvaluator::restore_playback(const Document& authored) {
  if (quality_ == EvaluationQuality::final) return false;
  auto& cache = PlaybackCache::instance();
  if (!cache.valid(playback_frame_)) return false;
  const bool full = cache.preferences().mode == PlaybackCacheMode::full_frames;
  std::string key;
  const auto lookup = [&] {
    key = playback_frame_.key(PlaybackCacheKind::scene, full ? cache.view(playback_frame_) : "");
    playback_hit_ = cache.find(key, playback_frame_);
    if (playback_hit_ && full) {
      const auto saved = std::static_pointer_cast<const PlaybackScene>(playback_hit_->payload);
      if (!saved->scene.playback_image || saved->scene.playback_view != cache.view(playback_frame_) ||
          (saved->interaction_only && !interaction_scene_allowed()))
        playback_hit_.reset();
    }
    // A camera miss needs new pixels, not a fresh evaluation of retained vectors.
    if (!playback_hit_ && full) {
      key = playback_frame_.key(PlaybackCacheKind::scene);
      playback_hit_ = cache.find(key, playback_frame_, false);
      if (playback_hit_ && std::static_pointer_cast<const PlaybackScene>(playback_hit_->payload)->interaction_only) playback_hit_.reset();
    }
    return bool(playback_hit_);
  };
  // Playback and scrubs show a higher-quality (High Quality: Final) cached frame
  // when one exists; a draft retained at the live quality is only the fallback.
  const auto live = playback_frame_.quality, cached = cache.quality();
  bool restored = false;
  if (cached > live) {
    playback_frame_.quality = cached;
    restored = lookup();
    if (!restored) playback_frame_.quality = live;
  }
  if (!restored && !lookup()) return false;
  // Unrendered edits since kept the pixels: bring the handles up to date once, in the cache too.
  const auto saved = std::static_pointer_cast<const PlaybackScene>(playback_hit_->payload);
  const auto revision = authored.mutation_revision();
  if (!animation_document_ || (saved->revision == revision && saved->epoch == playback_restore_epoch_)) return true;
  if (playback_handles_revision_ != revision || playback_handles_epoch_ != playback_restore_epoch_) {
    playback_handles_current_.clear();
    playback_handles_revision_ = revision;
    playback_handles_epoch_ = playback_restore_epoch_;
  }
  // A live entry at this address is this scene (playback_handles_current_).
  const void* const identity = saved.get();
  if (const auto known = playback_handles_current_.find(identity);
      known != playback_handles_current_.end() && !known->second.expired())
    return true;
  if (auto refreshed = refresh_playback_handles(*saved, authored, *animation_document_,
                                                playback_restore_epoch_, exclude_guides_)) {
    auto costs = playback_scene_copy_costs(refreshed->scene);
    auto value = cache.retain(std::move(key), playback_frame_, playback_hit_->kind, refreshed, std::move(costs.allocations), true);
    playback_hit_ = value ? std::move(value) : std::make_shared<const PlaybackCacheValue>(PlaybackCacheValue{
        refreshed, playback_hit_->accounting, playback_hit_->frame, playback_hit_->kind});
  } else {
    playback_handles_current_.insert_or_assign(identity, std::weak_ptr<const void>(playback_hit_->payload));
  }
  return true;
}
namespace {
// The sampled document a cached scene with 3D Layers keeps (PlaybackScene::sampled): the
// viewport's layer renderer builds the layer bodies of that frame from it when the cache
// fill draws the frame. Copy-on-write stores keep the copy cheap. None without layers.
std::shared_ptr<const Document> playback_sampled_document(const EvaluatedScene& scene, const Document* sampled) {
  if (!sampled || !scene.layers_3d || scene.layers_3d->layers.empty()) {
    return {};
  }
  return std::make_shared<const Document>(*sampled);
}
} // namespace
void RectangleEvaluator::retain_playback(const EvaluationResult& result) {
  if (workspace_evaluating_) return;
  const auto& retained_scene = workspace_scene_ ? *workspace_scene_ : scene_;
  const auto pending = [](const auto& self, const EvaluatedScene& scene) -> bool {
    if (pending_temporal_sources(scene)) return true;
    return std::ranges::any_of(scene.items, [&](const auto& item) {
      return item.image_pending || (item.filter_input && self(self, *item.filter_input));
    });
  };
  // Workspace metadata is finalized before its immutable scene is published.
  if (!workspace_scene_) {
    playback_skip_retention_ |= pending(pending, scene_);
    scene_.playback = playback_skip_retention_ ? PlaybackFrameKey{} : playback_frame_;
  }
  if (playback_skip_retention_) return;
  auto& cache = PlaybackCache::instance();
  if (!cache.valid(playback_frame_) || physics_pending_ || optical_flow_pending_.value || (result.warning && result.warning->stale_cache)) return;
  if (auto existing = cache.find(playback_frame_.key(PlaybackCacheKind::scene), playback_frame_, false))
    if (!std::static_pointer_cast<const PlaybackScene>(existing->payload)->interaction_only) return;
  // The copy shares the display list and resources, so it is cheap. Its ledger walk
  // and the transfer run after the caller has the frame, on the copy alone (never
  // evaluator state); a refused reservation drops the copy before it is retained.
  auto saved = std::make_shared<PlaybackScene>(PlaybackScene{retained_scene, result.warning, false, playback_source_revision_, playback_restore_epoch_});
  saved->sampled = playback_sampled_document(saved->scene, frame_document());
  saved->scene.full_redraw = true; saved->scene.dirty_region.reset(); saved->scene.dirty_item_indices.clear();
  EvaluationAfterJob::defer([saved = std::move(saved), frame = playback_frame_]() mutable {
    auto& cache = PlaybackCache::instance();
    auto costs = playback_scene_copy_costs(saved->scene);
    if (!cache.reserve(costs.copy_bytes)) { cache.note_budget_limited(frame); return; }
    (void)cache.retain(frame.key(PlaybackCacheKind::scene), frame,
        PlaybackCacheKind::scene, std::move(saved), std::move(costs.allocations), true);
  });
}
void RectangleEvaluator::cancel_playback_caching() const {
  if (!playback_session_) return;
  PlaybackCache::instance().cancel_range(playback_session_);
  // Every played frame is navigation, which resumes filling. End the pass and
  // pin its anchor, so filling during playback stays cancelled until playback
  // stops or the source changes.
  auto& ahead = playback_look_ahead_;
  ahead.remaining = 0; ahead.passes = 2; ahead.requested = false;
  ahead.anchor = -std::numeric_limits<double>::infinity();
}
void RectangleEvaluator::cache_playback_range(const Document& source, std::int32_t first, std::int32_t last,
    std::optional<Uuid> board) const {
  auto& cache = PlaybackCache::instance();
  if (!playback_session_ || first > last || cache.preferences().mode == PlaybackCacheMode::off) return;
  if (playback_document_id_ != source.id().text() || playback_source_revision_ != source.mutation_revision()) return;
  auto context = playback_context(); context.quality = cache.quality();
  const auto scale = playback_range_scale_.value_or(view_scale_);
  context.view_scale = scale;
  // Clear/mode changes advance retention, not authored identity. A command must
  // work immediately, without waiting for the next canvas submission.
  if (context.source == playback_session_->source) {
    context.publication = playback_session_->publication; context.storage = playback_session_->storage;
  }
  context = cache.begin_range(std::move(context), first, last);
  if (!cache.valid(context)) return;
  const auto generation = context.range_ticket;
  struct Range {
    PlaybackFrameKey context;
    std::weak_ptr<PlaybackSession> session;
    std::uint64_t generation{}, epoch{};  // epoch: playback_restore_epoch_ of its scenes
    std::atomic<std::int64_t> next{};
    std::int64_t last{};
    std::optional<Uuid> board;
    double scale{};
    std::atomic<unsigned> lanes{1};
    std::uint64_t scratch_bytes{};
    std::int64_t block_frames{1}, min_block_frames{1};
    // First frame the budget refused; later frames are not admitted (see finish).
    std::atomic<std::int64_t> refused{std::numeric_limits<std::int64_t>::max()};
    // Frames a lane handed back when the decoded-frame budget stopped it, claimed
    // before new blocks so coverage still grows outward from the playhead.
    std::mutex returned_mutex;
    std::vector<std::pair<std::int64_t, std::int64_t>> returned;
    bool independent{}, video{};
  };
  struct Lane {
    std::shared_ptr<void> scratch;
    Document source;
    RectangleEvaluator evaluator;
    std::int64_t next{}, last{-1};
    int budget_retries{}; // consecutive decoded-frame budget failures
    bool bootstrap{};
  };
  const auto prepare_readers = [](Lane& lane) {
    auto& readers = lane.evaluator.playback_video_readers_;
    for (const auto& image : lane.source.raster.images()) if (image.video && image.video_source && !readers.contains(image.video_source)) {
      auto reader = image.video_source->make_cache_reader();
      if (!reader) { readers.clear(); return false; }
      readers.emplace(image.video_source, std::move(reader));
    }
    return true;
  };
  auto range = std::make_shared<Range>(); range->context = std::move(context);
  range->session = playback_session_; range->generation = generation; range->next = first; range->last = last;
  range->board = board; range->scale = scale; range->independent = playback_independent_frames(source);
  range->epoch = playback_restore_epoch_;
  range->video = std::ranges::any_of(source.raster.images(), [](const auto& image) { return image.video && image.video_source; });
  // At least a second per codec amortizes startup/keyframe preroll on short
  // ranges; the recorder's keyframe interval is one second of source time.
  if (range->video) range->min_block_frames = std::max<std::int64_t>(1,
      static_cast<std::int64_t>(std::ceil((board ? source.timeline(*board) : source.timeline()).fps)));
  range->scratch_bytes = std::max<std::uint64_t>(8ULL << 20,
      std::max(playback_scene_size(scene_), playback_scene_size(scene())) * 3);
  // Static geometry is seeded from the live evaluator. Every lane owns mutable
  // evaluator state; only accepted immutable resources cross lane boundaries.
  auto scratch = cache.reserve(range->scratch_bytes);
  if (!scratch) { cache.note_budget_limited(range->context, range->scratch_bytes); cache.finish_building(range->context, true); return; }
  auto seed = std::make_shared<Lane>(); seed->scratch = std::move(scratch); seed->source = source; seed->bootstrap = true;
  // An ordered range's single lane also decodes through a cache reader: its
  // frames then keep decoded video in RAM rather than holding GPU planes.
  if (!prepare_readers(*seed)) range->independent = false;
  seed->evaluator.paths_ = paths_; seed->evaluator.image_pixels_ = image_pixels_;
  seed->evaluator.image_trace_cache_ = image_trace_cache_;
  seed->evaluator.sound_audio_ = sound_audio_; seed->evaluator.data_tables_ = data_tables_; seed->evaluator.output_fonts_ = output_fonts_;
  seed->evaluator.available_font_families_ = available_font_families_; seed->evaluator.font_environment_generation_ = font_environment_generation_;
  seed->evaluator.set_quality(static_cast<EvaluationQuality>(range->context.quality)); (void)seed->evaluator.set_view_scale(scale);
  copy_workspace_stills_to(seed->evaluator);
  // The range's key names the channel views and the Material channel captures (prepare): its
  // frames must hold them, or a filled frame without captures replaces the live one.
  seed->evaluator.graph_channel_views_ = graph_channel_views_;
  seed->evaluator.material_channel_preview_ = material_channel_preview_;
  const auto run = std::make_shared<std::function<void(std::shared_ptr<Lane>)>>();
  std::weak_ptr<std::function<void(std::shared_ptr<Lane>)>> weak_run = run;
  *run = [range, weak_run, prepare_readers](std::shared_ptr<Lane> lane) {
    auto session = range->session.lock(); auto& store = PlaybackCache::instance();
    const auto finish = [&] {
      if (--range->lanes) return;
      // A full cache stays one contiguous run from the playhead. A lane that
      // finished a farther block before the budget refused an earlier frame
      // would otherwise leave a gap that this pass never fills.
      if (const auto refused = range->refused.load(); session && refused < range->last) {
        auto stale = range->context;
        for (auto later = refused + 1; later <= range->last; ++later) {
          stale.frame = double(later);
          if (stale.span().first <= double(refused)) continue;  // held span still covers the refused frame
          store.discard(stale.key(PlaybackCacheKind::scene), stale);
          store.discard(stale.key(PlaybackCacheKind::frame, store.view(stale)), stale);
        }
      }
      store.finish_building(range->context);
    };
    const auto refuse = [&](std::int64_t at) {
      auto first = range->refused.load();
      while (at < first && !range->refused.compare_exchange_weak(first, at)) {}
      store.note_budget_limited(range->context, range->scratch_bytes);
      store.note_fill(PlaybackFillEvent::scene_refused);
    };
    int token{};
    const auto cleanup = [&](int*) { finish(); };
    std::unique_ptr<int, decltype(cleanup)> completion(&token, cleanup);
    if (!session || session->range_generation != range->generation || !store.valid(range->context)) return;
    auto context = range->context; std::int64_t frame{}, end{};
    if (lane->next > lane->last) {
      std::lock_guard lock(range->returned_mutex);
      if (const auto earliest = std::ranges::min_element(range->returned); earliest != range->returned.end()) {
        lane->next = earliest->first; lane->last = earliest->second;
        range->returned.erase(earliest);
      }
    }
    const bool block = range->block_frames > 1 || lane->next <= lane->last;
    if (block) {
      if (lane->next > lane->last) {
        lane->next = range->next.fetch_add(range->block_frames);
        lane->last = std::min(range->last, lane->next + range->block_frames - 1);
      }
      frame = lane->next;
      if (frame > lane->last) return;
      context.frame = double(frame); end = std::min(lane->last, static_cast<std::int64_t>(context.span().last));
      lane->next = end + 1;
    } else {
      frame = range->next.load();
      do {
        if (frame > range->last) return;
        context.frame = double(frame); end = std::min(range->last, static_cast<std::int64_t>(context.span().last));
      } while (!range->next.compare_exchange_weak(frame, end + 1));
    }
    if (frame > range->refused.load()) return;  // past the budget: keep coverage contiguous
    const auto completed = std::uint64_t(end - frame + 1);
    auto& evaluator = lane->evaluator;
    const auto existing = store.find(context.key(PlaybackCacheKind::scene), context, false);
    const auto cached = existing ? std::static_pointer_cast<const PlaybackScene>(existing->payload) : nullptr;
    const bool reusable = cached && (!cached->interaction_only || cached->scene.playback_view == store.view(context));
    bool warmed{};
    if (!reusable) {
      evaluator.video_analysis_stop_ = store.range_stop_token(context);
      std::optional<EvaluationResult> evaluated;
      try {
        evaluated = evaluator.evaluate_frame(lane->source, double(frame), range->board);
      } catch (const VideoFrameBudgetExhausted&) {
        // Other lanes hold the decoded frames this one needs (each temporal FX
        // window holds several) and release them as their frames finish: retry this
        // frame after the queued lanes, keeping the block. A lane that keeps failing
        // retires and hands its frames back, so fewer lanes fit the budget and the
        // others evaluate them next instead of a later pass.
        if (range->lanes.load() <= 1) throw;
        if (++lane->budget_retries <= 8) {
          if (block) lane->next = frame;
          else { std::lock_guard lock(range->returned_mutex); range->returned.emplace_back(frame, end); }
          if (auto retry = weak_run.lock()) {
            store.enqueue([retry, lane] { (*retry)(lane); });
            (void)completion.release(); // the queued retry now owns this lane
          }
          return;
        }
        std::lock_guard lock(range->returned_mutex);
        range->returned.emplace_back(frame, block ? lane->last : end);
        return;
      }
      lane->budget_retries = 0;
      auto& result = *evaluated;
      if (!store.valid(context)) return;
      if (evaluator.physics_pending()) { range->next -= completed; }
      // A frame still waiting for analysis or a background trace (Image Trace of a graph
      // image, which cache lanes cannot run) is not final: the live canvas evaluates it.
      else if (!pending_temporal_sources(evaluator.scene()) && !evaluator.optical_flow_pending() &&
               (!result.warning || !result.warning->stale_cache)) {
        auto copy = store.reserve(playback_scene_copy_size(evaluator.scene()));
        if (!copy) { refuse(frame); return; }
        auto saved = std::make_shared<PlaybackScene>(PlaybackScene{evaluator.scene(), result.warning, false,
            lane->source.mutation_revision(), range->epoch});
        saved->sampled = playback_sampled_document(saved->scene,
            evaluator.frame_document() ? evaluator.frame_document() : &lane->source);
        saved->scene.playback = context; saved->scene.playback.range_ticket = 0;
        saved->scene.full_redraw = true; saved->scene.dirty_region.reset(); saved->scene.dirty_item_indices.clear();
        copy.reset();
        if (!store.retain(context.key(PlaybackCacheKind::scene), context, PlaybackCacheKind::scene,
            saved, playback_scene_allocations(*saved), !reusable)) { refuse(frame); return; }
        // A higher-quality cached frame supersedes live drafts; free their budget.
        for (const auto draft : {EvaluationQuality::interactive, EvaluationQuality::preview}) {
          if (static_cast<std::uint8_t>(draft) >= context.quality) continue;
          auto stale = context; stale.quality = static_cast<std::uint8_t>(draft);
          store.discard(stale.key(PlaybackCacheKind::scene), stale);
          store.discard(stale.key(PlaybackCacheKind::frame, store.view(stale)), stale);
        }
        store.note_completed(context, completed);
        warmed = true;
      }
    } else store.note_completed(context, completed);
    auto continuation = weak_run.lock();
    if (!continuation) return;
    // Warm all static dependencies once before fan-out. Each lane copies its
    // document (including lazy indexes) and owns all mutable evaluator scratch.
    // Immutable source paths/media alone are shared with the warmed seed. A
    // cached prefix has not warmed this lane, so keep bootstrap pending on hits.
    if (lane->bootstrap && warmed && range->independent) {
      const auto lanes = std::min<std::uint64_t>(store.worker_limit(),
          std::max<std::int64_t>(1, (range->last - end) / range->min_block_frames));
      std::vector<std::shared_ptr<Lane>> siblings;
      for (unsigned i = 1; i < lanes && range->next <= range->last && store.valid(context); ++i) {
        // Extra lanes are optional: use spare RAM and keep one lane's estimated
        // footprint available for publishing results rather than evicting hits.
        const auto budget = store.metrics();
        if ((budget.ram_limit - std::min(budget.ram, budget.ram_limit)) / range->scratch_bytes < 2) break;
        auto reservation = store.reserve(range->scratch_bytes);
        if (!reservation) break; // fewer lanes, same complete range
        auto sibling = std::make_shared<Lane>(); sibling->scratch = std::move(reservation); sibling->source = lane->source;
        if (!prepare_readers(*sibling)) break;
        auto& other = sibling->evaluator;
        other.paths_ = evaluator.paths_;
        other.image_pixels_ = evaluator.image_pixels_; other.sound_audio_ = evaluator.sound_audio_; other.data_tables_ = evaluator.data_tables_;
        other.image_trace_cache_ = evaluator.image_trace_cache_;
        other.output_fonts_ = evaluator.output_fonts_; other.available_font_families_ = evaluator.available_font_families_;
        other.font_environment_generation_ = evaluator.font_environment_generation_;
        other.set_quality(static_cast<EvaluationQuality>(range->context.quality)); (void)other.set_view_scale(range->scale);
        evaluator.copy_workspace_stills_to(other);
        other.graph_channel_views_ = evaluator.graph_channel_views_;
        other.material_channel_preview_ = evaluator.material_channel_preview_;
        siblings.push_back(std::move(sibling));
      }
      // Inter-frame codecs need contiguous runs. Round-robin frame assignment
      // would repeatedly decode skipped frames (or seek backwards on a shared
      // decoder), erasing the benefit of the existing parallel worker pool.
      // Blocks of at most two seconds are claimed in order from the range
      // start (the playhead), so coverage grows outward from it instead of
      // appearing in one large slice per lane across the whole timeline.
      if (range->video) {
        const auto remaining = range->last - range->next.load() + 1;
        const auto count = std::uint64_t{1} + siblings.size();
        range->block_frames = std::max<std::int64_t>(1,
            std::min<std::int64_t>((remaining + count - 1) / count, 2 * range->min_block_frames));
      }
      for (const auto& sibling : siblings) {
        ++range->lanes;
        try {
          store.enqueue([continuation, sibling] { (*continuation)(sibling); });
        } catch (...) {
          --range->lanes;
          throw;
        }
      }
      lane->bootstrap = false;
    }
    store.enqueue([continuation, lane] { (*continuation)(lane); });
    (void)completion.release(); // the queued continuation now owns this lane
  };
  cache.enqueue([run, seed] { (*run)(seed); });
}
void RectangleEvaluator::service_playback_cache(const Document& document, std::int32_t first, std::int32_t last,
    std::optional<Uuid> board, bool playing) const {
  auto& cache = PlaybackCache::instance(); auto context = playback_context();
  if (playback_session_) cache.set_playback_range(playback_session_, first, last);
  if (!playback_session_ || first > last || !cache.valid(context) || cache.foreground_busy() ||
      playback_session_->idle_suspended || playback_session_->building || playback_session_->rendering) return;
  context.quality = cache.quality();
  const auto anchor = context.frame; context.frame = 0;
  const auto identity = context.key(PlaybackCacheKind::frame, cache.view(context));
  auto& ahead = playback_look_ahead_;
  const auto budget = cache.metrics();
  const auto ram_room = budget.ram_limit - std::min(budget.ram, budget.ram_limit);
  const auto gpu_room = budget.gpu_limit - std::min(budget.gpu, budget.gpu_limit);
  // Playback moves the anchor every frame: only a jump back (a loop) starts a new
  // pass, so its budget state and re-verification are not reset per frame.
  const bool moved = playing ? anchor < ahead.anchor : anchor != ahead.anchor;
  if (ahead.identity != identity || ahead.publication != context.publication || ahead.first != first || ahead.last != last || moved) {
    ahead = {identity, context.publication, first, last,
        std::clamp<std::int64_t>(static_cast<std::int64_t>(anchor), first, last), std::int64_t(last) - first + 1, anchor, 0, false,
        budget.backing_revision, ram_room, gpu_room, 0};
    playback_session_->budget_limited = false;
  }
  // One bounded pass per time/view/source. Do not churn through an oversized
  // range by repeatedly evicting and rebuilding the frames just retained. RAM
  // and disk backing or more free capacity can unblock a pass. Compare with
  // capacity before its attempt, so releasing its own temporary scratch does
  // not keep restarting the same oversized fill. Keep the two-second cooldown.
  if (playback_session_->budget_limited) {
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    const auto required_ram = std::max<std::uint64_t>(8ULL << 20, playback_session_->retry_ram.load());
    const auto required_gpu = playback_session_->retry_gpu.load();
    const bool capacity = ram_room >= required_ram && gpu_room >= required_gpu && budget.gpu <= budget.gpu_limit &&
        (ram_room > ahead.ram_room || (required_gpu && gpu_room > ahead.gpu_room));
    if ((budget.backing_revision == ahead.backing && !capacity) ||
        now - ahead.resumed_ms < 2000) return;
    ahead.resumed_ms = now; ahead.passes = 0;
    playback_session_->budget_limited = false;
    cache.note_fill(PlaybackFillEvent::resume);
    ahead.remaining = std::int64_t(last) - first + 1;
    ahead.next = std::clamp<std::int64_t>(static_cast<std::int64_t>(ahead.anchor), first, last);
  }
  // Each coverage query locks the shared cache and runs on the UI thread: bound them per
  // call so a long range cannot stall input or painting. The pass resumes where it stopped.
  constexpr std::int64_t kCoverageQueriesPerService = 1024;
  std::int64_t queries = 0;
  while (ahead.remaining > 0) {
    if (queries++ >= kCoverageQueriesPerService) return;
    const auto frame = static_cast<std::int32_t>(ahead.next);
    const auto state = cache.coverage(context, frame);
    if (state == PlaybackCoverage::resident || state == PlaybackCoverage::disk) {
      --ahead.remaining; ahead.next = frame == last ? first : std::int64_t(frame) + 1; continue;
    }
    // Request the whole uncached run (up to the query budget): one range fans out
    // into parallel lanes with contiguous blocks, so each video lane seeks once instead
    // of every few frames (a fresh decoder per small chunk re-decoded its whole GOP).
    auto end = frame;
    const auto bound = std::min<std::int64_t>(last, ahead.next + ahead.remaining - 1);
    while (end < bound && queries < kCoverageQueriesPerService) {
      ++queries;
      const auto following = cache.coverage(context, end + 1);
      if (following == PlaybackCoverage::resident || following == PlaybackCoverage::disk) break;
      ++end;
    }
    ahead.remaining -= std::int64_t(end) - frame + 1; ahead.next = end == last ? first : std::int64_t(end) + 1;
    ahead.backing = budget.backing_revision; ahead.ram_room = ram_room; ahead.gpu_room = gpu_room;
    cache_playback_range(document, frame, end, board);
    ahead.requested = true;
    return;
  }
  // Renders can fail or be evicted after the pass moved on. Verify the range
  // again (bounded) so such gaps fill instead of waiting for a playhead move.
  if (ahead.requested && ahead.passes < 2) {
    ++ahead.passes; ahead.requested = false; ahead.remaining = std::int64_t(last) - first + 1;
    ahead.next = std::clamp<std::int64_t>(static_cast<std::int64_t>(ahead.anchor), first, last);
  }
}
} // namespace vecto::core
