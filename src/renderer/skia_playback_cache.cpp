#include "vecto/platform/environment.hpp"
#include "skia_playback_cache.hpp"
#include "skia_refinement_yield.hpp"
#include "vecto/core/interaction_trace.hpp"
#include "gpu_image_cost.hpp"
#include "playback_layer_bodies.hpp"
#include "skia_adapter_conversions.hpp"
#include "skia_layer_3d_draw.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include "vecto/application/histogram.hpp"
#include "skia_reaction_diffusion.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/playback_cache_scene.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "include/core/SkData.h"
#include "include/core/SkPixmap.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <unordered_set>
#include <utility>

namespace vecto::renderer {
namespace {
thread_local PlaybackRenderScope* current_scope{};
thread_local bool fill_render{};
struct FillRenderScope final {
  FillRenderScope() noexcept { fill_render = true; }
  ~FillRenderScope() { fill_render = false; }
  FillRenderScope(const FillRenderScope&) = delete;
  FillRenderScope& operator=(const FillRenderScope&) = delete;
};
std::string bits(double value) { return std::to_string(std::bit_cast<std::uint64_t>(value)); }
// Ganesh stages each write in a buffer of a ×1.5 size class (GrResourceProvider::createBuffer) and
// recycles only buffers of the same class. Written whole, a raster growing every frame crossed classes
// (Ink at 4K: 57 → 80 MB) and the loop back to its first frame crossed them back; each crossing put a
// fresh 64–96 MiB host allocation into the presentation flush (22–47 ms). Bands of whole rows filling
// more than 3/4 of kUploadBand all take its class. The last band ends at the bottom row and rewrites
// rows of the band before it with the same pixels.
bool write_banded(SkCanvas& canvas, const SkPixmap& pixels) {
  constexpr std::size_t kUploadBand = (std::size_t{16} << 20) - (std::size_t{64} << 10);
  const auto row = std::max<std::size_t>(pixels.info().minRowBytes(), 1);
  const int band = int(std::max<std::size_t>(std::min<std::size_t>(kUploadBand / row, std::size_t(std::max(pixels.height(), 1))), 1));
  for (int top = 0; top < pixels.height(); top += band) {
    const int y = std::min(top, pixels.height() - band);
    SkPixmap rows;
    if (!pixels.extractSubset(&rows, SkIRect::MakeXYWH(0, y, pixels.width(), band)) ||
        !canvas.writePixels(rows.info(), rows.addr(), rows.rowBytes(), 0, y)) return false;
  }
  return true;
}
bool needs_effect_raster(const core::EvaluatedScene& scene) {
  return (scene.layers_3d && std::ranges::any_of(scene.layers_3d->outer_program, [](const auto& command) {
    return command.operation == core::Layer3DPaintOperation::draw_particles;
  })) || std::ranges::any_of(scene.items, [](const auto& item) {
    return item.filter_input || detail::has_live_effects(item);
  }) || std::ranges::any_of(scene.paint_scopes, [](const auto& scope) { return scope.filter_layer; });
}
// VECTO_PLAYBACK_FILL_TRACE: the fill's refusal and retry counters and its ledger on stderr when the
// counters change, at most every 100 ms (diagnostic for budget-tight fills).
void trace_fill(const core::PlaybackCache& cache) {
  static const bool enabled = vecto::platform::environment_set("VECTO_PLAYBACK_FILL_TRACE");
  if (!enabled) return;
  const auto metrics = cache.metrics();
  static std::array<std::uint64_t, std::size_t(core::PlaybackFillEvent::count)> last{};
  static auto printed = std::chrono::steady_clock::time_point{};
  const auto now = std::chrono::steady_clock::now();
  if (metrics.fill == last || now - printed < std::chrono::milliseconds(100)) return;
  last = metrics.fill; printed = now;
  constexpr double mib = 1 << 20;
  std::fprintf(stderr, "fill-trace t=%.3f refused=%llu retry=%llu incomplete=%llu gpu_wait=%llu throttle=%llu readback_wait=%llu "
      "copy_refused=%llu resume=%llu evictions=%llu ram=%.0f/%.0f scratch=%.0f gpu=%.0f/%.0f MiB\n",
      std::chrono::duration<double>(now.time_since_epoch()).count(),
      static_cast<unsigned long long>(last[0]), static_cast<unsigned long long>(last[1]), static_cast<unsigned long long>(last[2]),
      static_cast<unsigned long long>(last[3]), static_cast<unsigned long long>(last[4]), static_cast<unsigned long long>(last[5]),
      static_cast<unsigned long long>(last[6]), static_cast<unsigned long long>(last[7]), static_cast<unsigned long long>(metrics.evictions),
      double(metrics.ram) / mib, double(metrics.ram_limit) / mib, double(metrics.scratch) / mib,
      double(metrics.gpu) / mib, double(metrics.gpu_limit) / mib);
}
struct WarmFrame {
  core::PlaybackFrameKey frame;
  std::string view;
  std::vector<std::string> required;
  std::shared_ptr<std::atomic<unsigned>> pending;
  FillGpuPacer::Ticket gpu;
  unsigned callbacks{2};
  bool full{}, submitted{};
  void complete() {
    if (--callbacks) return;
    gpu.complete();
    core::PlaybackCache::instance().mark_rendered(frame, std::move(view), std::move(required), full, submitted);
    --*pending;
    delete this;
  }
};
// Submits the GPU work recorded so far as one fill unit; the pacer counts it until it has finished.
void submit_fill_unit(GrDirectContext& context, FillGpuPacer& pacer) {
  struct Unit { FillGpuPacer::Ticket gpu; };
  auto* unit = new Unit{pacer.begin()};
  GrFlushInfo flush;
  flush.fFinishedContext = unit;
  flush.fFinishedProc = [](void* opaque) {
    auto* done = static_cast<Unit*>(opaque);
    done->gpu.complete();
    delete done;
  };
  context.flush(flush);
  context.submit(GrSyncCpu::kNo);
}
// A display-only output frame: the board's output pixel grid (bleed corner at pixel
// (0, 0), `scale` pixels per board unit) drawn from the cache range's scene, which
// was evaluated at that scale. Empty when the scene lacks the board. `overrides` carries
// the frame's 3D Layer bodies, if any.
std::optional<SceneDrawMetrics> draw_output_frame(SkCanvas& canvas, const core::EvaluatedScene& scene,
    const PlaybackOutputTarget& target, const SceneDrawOverrides* overrides) {
  const auto board = std::ranges::find(scene.artboards, target.artboard, &core::EvaluatedArtboard::id);
  if (board == scene.artboards.end()) return {};
  const auto to_board = core::inverse(core::affine_from(board->transform));
  if (!to_board) return {};
  // The projection keeps the output scale (text quantization, effect rasters read it);
  // the canvas matrix undoes the board's own placement, identity for a moved board.
  const auto projection = playback_output_projection(scene, target);
  if (!projection) return {};
  const auto s = target.scale;
  auto matrix = SkMatrix::Scale(float(s), float(s));
  matrix.preTranslate(float(-target.board_rect.x), float(-target.board_rect.y));
  matrix.preConcat(detail::sk_matrix(*to_board));
  matrix.preScale(float(1.0 / s), float(1.0 / s));
  matrix.preTranslate(float(-projection->offset.x), float(-projection->offset.y));
  canvas.setMatrix(matrix);
  return draw_evaluated_scene(canvas, scene, target.width, target.height, {}, 0.0, 0.0, 1.0,
      nullptr, nullptr, nullptr, false, &*projection, overrides);
}
}
std::optional<core::CanvasProjection> playback_output_projection(const core::EvaluatedScene& scene,
    const PlaybackOutputTarget& target) {
  const auto board = std::ranges::find(scene.artboards, target.artboard, &core::EvaluatedArtboard::id);
  if (board == scene.artboards.end()) {
    return {};
  }
  const auto to_world = core::affine_from(board->transform);
  const auto s = target.scale;
  const auto corner = detail::sk_matrix(to_world).mapPoint({float(target.board_rect.x), float(target.board_rect.y)});
  return core::CanvasProjection{s, {-s * corner.x(), -s * corner.y()}, 1.0};
}
PlaybackRenderScope::PlaybackRenderScope(SkiaPlaybackCache& owner, core::PlaybackFrameKey frame, std::string view, bool output_frame)
    : owner_(owner), frame_(std::move(frame)), view_(std::move(view)), output_frame_(output_frame),
      previous_(current_scope) {
  current_scope = this;
}
PlaybackRenderScope::~PlaybackRenderScope() { current_scope = previous_; }
bool playback_fill_render_active() noexcept { return fill_render; }
PlaybackRenderSuspend::PlaybackRenderSuspend() : previous_(current_scope) { current_scope = nullptr; }
PlaybackRenderSuspend::~PlaybackRenderSuspend() { current_scope = previous_; }
void PlaybackRenderScope::finish(sk_sp<SkImage> image, bool complete, GrDirectContext* background, bool pending) {
  const bool submitted = publish(std::move(image), complete, background, pending);
  // A fill render that publishes nothing (a refused or incomplete frame) has still recorded its
  // draws. Left for a later flush they are allocated outside any fill unit, and the next canvas
  // frame starts on top of them. Submit them here, counted like every other fill unit.
  if (background && !submitted) submit_fill_unit(*background, owner_.pacer_);
}
bool PlaybackRenderScope::publish(sk_sp<SkImage> image, bool complete, GrDirectContext* background, bool pending) {
  // An asynchronous replay has not failed or consumed its one range attempt.
  if (pending) {
    owner_.retry_later_ = true;
    // A resumable render advanced one chunk: submit it now as one fill unit, so the next one is
    // recorded only once the pacer has room for it (see FillGpuPacer).
    if (background) submit_fill_unit(*background, owner_.pacer_);
    return background != nullptr;
  }
  auto& cache = core::PlaybackCache::instance();
  if (core::playback_output_view(view_) && !output_frame_) {
    // Output frames come from the export pipeline. A live viewport frame is only
    // the paused backdrop that keeps every other board still during playback.
    if (complete && image) { owner_.backdrop_ = std::move(image); owner_.backdrop_view_ = owner_.presented_view_; }
    return false;
  }
  if (view_.empty() || !cache.valid(frame_)) return false;
  // Not a frame the cache could not hold (PlaybackEffect::leave_to_fill): leave its state alone.
  if (left_to_fill_) return false;
  const bool full = cache.preferences().mode == core::PlaybackCacheMode::full_frames;
  const auto incomplete = [&] {
    cache.note_budget_limited(frame_);
    cache.mark_rendered(frame_, view_, {}, full, false);
  };
  // Refused only for room that pending RAM copies will free: leave the frame
  // unrendered so this pass renders it again, rather than marking a gap that
  // only a later pass would fill. RAM full or nothing to free: a real limit.
  const auto refused = [&] {
    const auto metrics = cache.metrics();
    if (owner_.backing_pending() && metrics.ram + (256ULL << 20) < metrics.ram_limit && cache.unbacked_gpu()) {
      cache.note_fill(core::PlaybackFillEvent::render_retry); owner_.retry_later_ = true; return;
    }
    cache.note_fill(core::PlaybackFillEvent::render_incomplete);
    incomplete();
  };
  if (!complete || !complete_) { complete && budget_refused_ ? refused() : incomplete(); return false; }
  if (full) {
    const auto key = frame_.key(core::PlaybackCacheKind::frame, view_);
    if (!owner_.retain(key, frame_, core::PlaybackCacheKind::frame, std::move(image))) { refused(); return false; }
    required_ = {key};
    bool interaction_ready{};
    if (auto value = cache.find(frame_.key(core::PlaybackCacheKind::scene), frame_, false)) {
      auto saved = std::static_pointer_cast<const core::PlaybackScene>(value->payload);
      if (!saved->interaction_only) {
        // The copy's scratch never evicts a completed frame: it waits (refused() below) instead.
        auto scratch = cache.reserve_if_free(core::playback_scene_copy_size(saved->scene), false);
        if (scratch) {
          auto interaction = std::make_shared<core::PlaybackScene>(*saved);
          core::compact_playback_interaction(*interaction); scratch.reset();
          interaction->scene.playback_image = cache.find(key, frame_, false);
          interaction->scene.playback_view = view_;
          interaction_ready = bool(cache.retain(frame_.key(core::PlaybackCacheKind::scene, view_), frame_, core::PlaybackCacheKind::scene,
              interaction, core::playback_scene_allocations(*interaction), true));
        }
      } else interaction_ready = saved->scene.playback_image && saved->scene.playback_view == view_;
    }
    if (!interaction_ready) { incomplete(); return false; }
    // The range scene only seeded this zoom-independent frame; keep one copy per frame.
    if (output_frame_) cache.discard(frame_.key(core::PlaybackCacheKind::scene), frame_);
  }
  if (background) {
    // A snapshot can still contain deferred Ganesh work. Submit it while idle
    // and publish solid coverage only after GPU completion, never on first use.
    // Claim the attempt now: later frames render while this one completes on the GPU.
    cache.mark_rendered(frame_, view_, {}, full, false);
    auto* pending = new WarmFrame{frame_, view_, std::move(required_), owner_.warming_,
        owner_.pacer_.begin(), 2, full};
    ++*owner_.warming_;
    GrFlushInfo flush;
    flush.fSubmittedContext = pending;
    flush.fSubmittedProc = [](void* opaque, bool success) {
      auto* frame = static_cast<WarmFrame*>(opaque); frame->submitted = success; frame->complete();
    };
    flush.fFinishedContext = pending;
    flush.fFinishedProc = [](void* opaque) { static_cast<WarmFrame*>(opaque)->complete(); };
    background->flush(flush);
    background->submit(GrSyncCpu::kNo);
  } else cache.mark_rendered(frame_, view_, std::move(required_), full);
  return background != nullptr;
}
PlaybackEffect::PlaybackEffect(int width, int height, std::string_view stable_address, bool absolute,
                               bool every_view, std::string_view window) : scope_(current_scope) {
  if (!scope_) return;
  auto& cache = core::PlaybackCache::instance();
  if (scope_->view_.empty() || cache.preferences().mode != core::PlaybackCacheMode::vectors_effects || !cache.valid(scope_->frame_)) { scope_ = nullptr; return; }
  // Visible artwork tiles change with pan. Their addresses (and child FX paths)
  // must follow document-space tiles, not their current viewport traversal order.
  scope_->addresses_.push_back(stable_address.empty()
      ? std::to_string(++scope_->cursors_.back()) : std::string(stable_address));
  // An "output:" key leaves out the view and its evaluation scale (core::playback_output_view),
  // so zooming neither misses the image nor releases it with the view it was first drawn in.
  std::string suffix = every_view ? std::string("output:raster:") : scope_->view_ + ":";
  const bool own_address = absolute || every_view;
  for (auto address = own_address ? scope_->addresses_.end() - 1 : scope_->addresses_.begin(); address != scope_->addresses_.end(); ++address)
    suffix += std::to_string(address->size()) + ":" + *address + ".";
  suffix += std::to_string(width) + "x" + std::to_string(height);
  suffix += window;
  key_ = scope_->frame_.key(core::PlaybackCacheKind::effect, suffix);
  required_start_ = scope_->required_.size(); scope_->cursors_.push_back(0);
}
PlaybackEffect::~PlaybackEffect() {
  if (!scope_) return;
  scope_->cursors_.pop_back();
  scope_->addresses_.pop_back();
  if (!retained_) scope_->complete_ = false;
}
sk_sp<SkImage> PlaybackEffect::find(SkRect* source) {
  if (!scope_) return {};
  if (source) *source = SkRect::MakeEmpty();
  auto image = scope_->owner_.find(key_, scope_->frame_, source);
  if (image) { retained_ = true; scope_->required_.push_back(key_); }
  if (image && source && source->isEmpty()) *source = SkRect::Make(image->bounds());
  return image;
}
void PlaybackEffect::leave_to_fill() {
  if (scope_) scope_->left_to_fill_ = true;
}
void PlaybackEffect::discard() {
  if (!scope_) return;
  auto& cache = core::PlaybackCache::instance();
  cache.discard(key_, scope_->frame_); cache.discard(key_ + ":decoded", scope_->frame_);
}
void PlaybackEffect::retain(sk_sp<SkImage> image) {
  if (!scope_ || !image) return;
  if (scope_->owner_.retain(key_, scope_->frame_, core::PlaybackCacheKind::effect, std::move(image))) {
    retained_ = true; scope_->required_.resize(required_start_); scope_->required_.push_back(key_);
  } else scope_->budget_refused_ = true;
}
SkiaPlaybackCache::~SkiaPlaybackCache() { reset(); }
std::string SkiaPlaybackCache::view(core::CanvasCamera camera, double width, double height,
    double scale, const CanvasOverlay* overlay, const Layer3DDrawProvider* layers) const {
  // Selection, handles and display exposure are composited after this image.
  if (overlay && (overlay->preview || !overlay->pencil_cleanup_originals.empty() || !overlay->pencil_cleanup_preview.empty())) return {};
  const auto preferences = core::PlaybackCache::instance().preferences();
  if (output_ && preferences.mode == core::PlaybackCacheMode::full_frames &&
      preferences.resolution == core::PlaybackCacheResolution::output) return output_->view;
  // A path-traced body belongs to its sampled frame and refines with every sample
  // batch: caching its presentations would restart the range fill, re-evaluate and
  // retain a frame per batch. Idle warming skips such bodies for the same reason.
  // Output frames come from the export pipeline and stay cacheable. So do Full Frames
  // with the bodies of a repeatable renderer (the Filament viewport layer): the fill has
  // it build each frame's settled body again (PlaybackLayerBodies).
  const bool repeatable_frames = layers && layers->repeatable &&
      preferences.mode == core::PlaybackCacheMode::full_frames;
  if (layers && !layers->bodies.empty() && !repeatable_frames) return {};
  return canvas_view(camera, width, height, scale, overlay, layers);
}
void SkiaPlaybackCache::set_output_target(std::optional<PlaybackOutputTarget> target) {
  if (target == output_) return;
  output_ = std::move(target); backdrop_.reset(); backdrop_view_.clear();
}
std::string SkiaPlaybackCache::canvas_view(core::CanvasCamera camera, double width, double height,
    double scale, const CanvasOverlay* overlay, const Layer3DDrawProvider* layers) const {
  // Effect rasters are local/world-space results. Viewport placement and extent
  // affect their final compositing, not their pixels; raster size/scale stay keyed.
  // Full Frames must retain the actual viewport transform and dimensions.
  const auto mode = core::PlaybackCache::instance().preferences().mode;
  if (mode == core::PlaybackCacheMode::vectors_effects) {
    camera.pan = {};
    width = height = 0;
  }
  auto key = std::to_string(reinterpret_cast<std::uintptr_t>(this)) + ":linear-F16-premul-v1:" +
      bits(camera.pan.x) + ":" + bits(camera.pan.y) + ":" + bits(camera.zoom) + ":" +
      bits(width) + ":" + bits(height) + ":" + bits(scale) + ":" +
      std::to_string(overlay ? unsigned(overlay->transparency_background) : 0);
  // A turned view's working image keeps the window's fitted zoom.
  if (width && (camera.fit_width > 0.0 || camera.fit_height > 0.0))
    key += ":fit:" + bits(camera.fit_width) + ":" + bits(camera.fit_height);
  if (overlay && mode == core::PlaybackCacheMode::full_frames) {
    const auto append_color = [&key](const core::Color& color) {
      key += ":" + bits(color.red) + ":" + bits(color.green) + ":" + bits(color.blue);
    };
    append_color(overlay->background_palette.workspace[overlay->light_workspace_background ? 1 : 0]);
    for (const auto& color : overlay->background_palette.checker_light) append_color(color);
    for (const auto& color : overlay->background_palette.checker_dark) append_color(color);
  }
  // A repeatable body is frame content, like any other artwork: its identity changes with
  // every frame and must not enter the key, which also keys the evaluator's range.
  if (layers && layers->repeatable) {
    return key + ":layer:viewport";
  }
  return key + ":layer:" + std::to_string(layer_3d_presentation_identity(layers));
}
sk_sp<SkImage> SkiaPlaybackCache::find(const std::string& key, const core::PlaybackFrameKey& frame, SkRect* source) {
  auto& cache = core::PlaybackCache::instance();
  if (auto value = cache.find(key, frame)) {
    if (source && playing_ && mixed_tiers_) if (auto image = upload_backing(key, frame, source)) return image;
    return std::static_pointer_cast<const Image>(value->payload)->image;
  }
  if (auto decoded = cache.find(key + ":decoded", frame, false)) {
    const auto pixels = std::static_pointer_cast<const core::PlaybackPixels>(decoded->payload);
    auto* lease = new core::PlaybackValue(decoded);
    auto data = SkData::MakeWithProc(pixels->bytes.data(), pixels->bytes.size(), [](const void*, void* p) {
      delete static_cast<core::PlaybackValue*>(p);
    }, lease);
    auto raster = SkImages::RasterFromData(working_info(pixels->width, pixels->height), std::move(data), pixels->row_bytes);
    if (!raster) return {};
    auto image = raster;
    if (context_) {
      // Promote into free GPU room only. Evicting another valid frame for it thrashed
      // looping playback longer than the GPU tier holds: every loop re-promoted the
      // frames it had just evicted (a new 80 MB texture and upload per frame at 4K).
      // One refusal answers for the rest of the presented frame or idle tick: a tiled effect asks
      // once per tile, and each refused request scans the whole cache for stale entries.
      std::shared_ptr<void> upload;
      if (!gpu_tier_full_) {
        upload = cache.reserve_if_free(pixels->bytes.size(), true);
        drain();
        gpu_tier_full_ = !upload;
      }
      if (playing_) mixed_tiers_ = !upload;
      if (!upload) {
        // Reuse cached pixels instead of rerunning FX. Drawing the raster made Ganesh upload it into a
        // new texture whenever its size changed (see SkiaPlaybackCache::upload).
        SkPixmap pixmap;
        if (source && raster->peekPixels(&pixmap)) {
          if (auto reused = this->upload(pixmap)) { *source = SkRect::Make(pixmap.bounds()); return reused; }
        }
        return raster;
      }
      // The playback cache's GPU ledger bounds retained frames: outside Ganesh's budget (see mipmapped_target).
      // Written in bands like an upload slot: whole, an 80 MB promotion allocated a 96 MiB staging block.
      // A surface without Dynamic MSAA, so its snapshot needs no plain copy.
      SkPixmap pixmap;
      auto target = raster->peekPixels(&pixmap) ?
          SkSurfaces::RenderTarget(context_, skgpu::Budgeted::kNo, pixmap.info(), 0, kTopLeft_GrSurfaceOrigin, nullptr) :
          sk_sp<SkSurface>{};
      image = target && write_banded(*target->getCanvas(), pixmap) ? target->makeImageSnapshot() : nullptr;
      // The retained image takes over this room. Holding both charged the frame twice, so one that
      // just fitted was refused or pushed out another valid frame.
      upload.reset();
    }
    if (image) {
      const auto kind = key == frame.key(core::PlaybackCacheKind::frame, cache.view(frame)) ?
          core::PlaybackCacheKind::frame : core::PlaybackCacheKind::effect;
      if (!retain(key, frame, kind, image, true)) return raster; // Keep the already-accounted RAM backing usable.
    }
    return image ? image : raster;
  }
  cache.request_pixels(key, frame); return {};
}
sk_sp<SkImage> SkiaPlaybackCache::frame(const core::EvaluatedScene& scene, const std::string& view, GrDirectContext* context,
    const PlaybackPresentation& presentation) {
  context_ = context;
  gpu_tier_full_ = false;
  // Ganesh recycles a submitted command buffer's resources, its upload staging among them, only when it
  // next checks for finished work (after a submit). Checked before this frame draws, its uploads reuse
  // the staging of frames the GPU has finished: 4K playback from RAM otherwise held three frames of
  // staging (15 × 16 MiB), and each peak beyond the transfer pool's kept blocks allocated in the flush.
  if (playing_ && context) context->checkAsyncWorkCompletion();
  const bool output = core::playback_output_view(view);
  if (output) presented_view_ = canvas_view(presentation.camera, presentation.logical_width, presentation.logical_height,
      presentation.device_scale, presentation.overlay, presentation.layers);
  // A histogram samples FX stage inputs, so it needs this frame drawn live. An interaction-only
  // scene (Full Frames) carries no FX to draw: it shows its cached image, and the histogram waits
  // for the next complete scene (the evaluator restores none outside interactive evaluation).
  const bool interaction_scene = scene.playback_image && scene.playback_view == view &&
      core::PlaybackCache::instance().valid(scene.playback);
  if (!interaction_scene && application::HistogramService::instance().needs_render(scene.playback.session_id)) return {};
  const auto& frame = scene.playback;
  // Exact Preview convergence can deliberately skip retention. Keep only the
  // last admission context for idle work; normal validity still rejects edits,
  // clears and mode changes. No Interactive image is used as a Preview hit.
  if (!frame.session.expired()) idle_context_ = frame;
  drain(false); auto& cache = core::PlaybackCache::instance(); cache.set_view(frame, view);
  cache.prefetch(frame, view);
  if (view.empty() || cache.preferences().mode != core::PlaybackCacheMode::full_frames) return {};
  if (output) {
    // Output frames publish their RAM pixels; the first presentation uploads them.
    const auto image = find(frame.key(core::PlaybackCacheKind::frame, view), frame);
    return image ? compose(scene, *image, context, presentation) : image;
  }
  if (scene.playback_image && scene.playback_view == view && cache.valid(frame)) {
    (void)cache.find(frame.key(core::PlaybackCacheKind::frame, view), frame);
    return std::static_pointer_cast<const Image>(scene.playback_image->payload)->image;
  }
  auto image = find(frame.key(core::PlaybackCacheKind::frame, view), frame);
  if (image && (!context_ || image->isTextureBacked())) {
    // Publish interaction snapshots for promoted images. A RAM fallback stays
    // eligible for GPU promotion once headroom returns instead of pinning it here.
    PlaybackRenderScope promotion(*this, frame, view); promotion.finish(image, true);
  }
  return image;
}
sk_sp<SkImage> SkiaPlaybackCache::compose(const core::EvaluatedScene& scene, const SkImage& board, GrDirectContext* context,
    const PlaybackPresentation& presentation) const {
  if (!output_ || !presentation.pixel_width || !presentation.pixel_height) return {};
  // Top-left like every cached surface: a bottom-left one (the default) is flipped for each readback.
  auto surface = context ? SkSurfaces::RenderTarget(context, skgpu::Budgeted::kYes,
      working_info(presentation.pixel_width, presentation.pixel_height), 0, kTopLeft_GrSurfaceOrigin, nullptr) : SkSurfaces::Raster(
      working_info(presentation.pixel_width, presentation.pixel_height));
  if (!surface) return {};
  // Without a backdrop of this exact view (pan/zoom during playback) the other boards
  // draw from the presented scene; the next live frame restores the paused backdrop.
  const auto* backdrop = backdrop_ && backdrop_view_ == presented_view_ && backdrop_->width() == int(presentation.pixel_width) &&
      backdrop_->height() == int(presentation.pixel_height) ? backdrop_.get() : nullptr;
  const PlaybackBoardImage cached{output_->artboard, &board, output_->board_rect, backdrop};
  const SceneDrawOverrides overrides{.full_redraw = true, .layers_3d = presentation.layers, .board_image = &cached};
  (void)draw_evaluated_scene(*surface->getCanvas(), scene, presentation.pixel_width, presentation.pixel_height,
      presentation.camera, presentation.logical_width, presentation.logical_height, presentation.device_scale,
      nullptr, nullptr, presentation.overlay, false, nullptr, &overrides);
  return surface->makeImageSnapshot();
}
std::shared_ptr<void> SkiaPlaybackCache::reserve_gpu(std::uint64_t bytes) {
  auto& cache = core::PlaybackCache::instance();
  auto reservation = cache.reserve(bytes, false, true);
  // Core eviction defers destruction to this renderer. Release those images
  // before allocating their replacements; pinned victims are not free space.
  drain();
  if (!reservation) return {};
  const auto metrics = cache.metrics();
  if (metrics.gpu > metrics.gpu_limit) return {};
  return reservation;
}
// A surface snapshot keeps the surface's render target alive, with the Dynamic MSAA
// color and stencil attachments it acquired: about 4.5 times the image, uncharged.
// Retained images outlive their frame, so keep a plain copy instead. The playback
// cache's GPU ledger bounds these copies, so they stay outside Ganesh's budget:
// counted there, they kept Ganesh permanently over its limit and it freed every
// scratch texture at once (a RAM-backed frame then allocated, uploaded and freed a
// new 80 MB texture per presented frame at 4K).
namespace {
sk_sp<SkImage> without_attachments(GrDirectContext* context, sk_sp<SkImage> image) {
  if (!context || !image->isTextureBacked() || !image->isValid(context->asRecorder())) return image;
  // Mip levels are kept (Ganesh regenerates them from the copy when they are sampled).
  auto surface = SkSurfaces::RenderTarget(context, skgpu::Budgeted::kNo, image->imageInfo(), 0,
      kTopLeft_GrSurfaceOrigin, nullptr, image->hasMipmaps());
  if (!surface) return image;
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc);
  surface->getCanvas()->drawImage(image, 0, 0, SkSamplingOptions{}, &paint);
  return surface->makeImageSnapshot();
}
}  // namespace
bool SkiaPlaybackCache::retain(const std::string& key, const core::PlaybackFrameKey& frame,
    core::PlaybackCacheKind kind, sk_sp<SkImage> image, bool plain) {
  drain(); if (!image) return false;
  if (!plain) image = without_attachments(context_, std::move(image));
  auto& cache = core::PlaybackCache::instance();
  const bool gpu = image->isTextureBacked();
  const auto bytes = gpu ? gpu_image_cost(context_, *image) : std::uint64_t(image->width()) * image->height() * 8;
  auto resource = std::make_shared<Image>(Image{std::move(image)});
  SkPixmap raster;
  const void* identity = resource->image->peekPixels(&raster) ? raster.addr() : static_cast<const void*>(resource->image.get());
  const auto allocation = core::PlaybackAllocation{identity, bytes, gpu};
  auto value = cache.retain(key, frame, kind, resource, {allocation});
  if (!value) {
    drain();
    value = cache.retain(key, frame, kind, resource, {allocation});
  }
  if (!value) return false;
  // Every cached GPU image gets a RAM-tier copy (and a disk copy when enabled)
  // while idle, so GPU eviction keeps its pixels. Uploads from RAM need no new copy.
  constexpr std::size_t queued_readbacks = 4096;
  // A frame a track edit dropped keeps its key (PlaybackCache::retain_frames): its old image, which
  // the cache may still be retiring, is released here like any other dropped image.
  auto [owned, added] = owned_.try_emplace(key, value);
  if (!added && owned->second != value) { superseded_.push_back(std::exchange(owned->second, value)); added = true; }
  if (added && readbacks_.size() < queued_readbacks &&
      !cache.has_backing(key, frame))
    readbacks_.push_back({key, value, cache.disk_ticket()});
  return true;
}
void SkiaPlaybackCache::set_playing(bool playing) {
  if (playing && !playing_ && !mixed_tiers_) {
    // Frames beyond a full GPU tier are RAM-only: engage before the first of them is reached.
    const auto metrics = core::PlaybackCache::instance().metrics();
    mixed_tiers_ = metrics.gpu_limit && metrics.gpu + metrics.gpu_limit / 32 >= metrics.gpu_limit;
  }
  playing_ = playing;
}
sk_sp<SkImage> SkiaPlaybackCache::upload_backing(const std::string& key, const core::PlaybackFrameKey& frame, SkRect* source) {
  const auto decoded = core::PlaybackCache::instance().find(key + ":decoded", frame, false);
  if (!decoded) return {};
  const auto pixels = std::static_pointer_cast<const core::PlaybackPixels>(decoded->payload);
  const SkPixmap pixmap(working_info(pixels->width, pixels->height), pixels->bytes.data(), pixels->row_bytes);
  auto image = upload(pixmap);
  if (image) *source = SkRect::Make(pixmap.bounds());
  return image;
}
sk_sp<SkImage> SkiaPlaybackCache::upload(const SkPixmap& pixels) {
  // Ganesh recycles an upload texture only at exactly the same size (GrResourceProvider::getExactScratch),
  // and an effect raster such as a spreading Ink Bleed changes width every frame: each RAM hit allocated
  // a new 80 MB texture at 4K (a driver call per played frame). Rewrite a slot at least that large instead.
  // Ganesh orders the write after earlier draws from the slot; the caller drops the snapshot after its
  // draw, so the write needs no copy-on-write. Slots are not charged to the cache ledger: the budget
  // counts them with other renderer usage, and an unused slot is freed by drain().
  if (!context_) return {};
  const auto area = [](int width, int height) { return std::int64_t(width) * height; };
  // Round up so a growing raster keeps its slot for many frames.
  const int limit = context_->maxTextureSize();
  const auto round = [limit](int value) { return std::min((value + 511) / 512 * 512, limit); };
  const int width = round(pixels.width());
  const int height = round(pixels.height());
  // A slot may be up to twice the size a new one for these pixels would get. Measured against the
  // pixels themselves, a slot made for a raster just over a multiple of 512 (a 516 px Noise tile:
  // 1024 x 1024) or for a narrow edge tile was too large for the very raster it was made for, and
  // every tile of every played frame allocated a new texture.
  const auto fits = [&](const Upload& slot) {
    return slot.surface && slot.surface->width() >= pixels.width() && slot.surface->height() >= pixels.height() &&
        area(slot.surface->width(), slot.surface->height()) <= 2 * area(width, height);
  };
  auto slot = std::find_if(uploads_.begin(), uploads_.end(), fits);
  if (slot == uploads_.end()) {
    slot = std::min_element(uploads_.begin(), uploads_.end(), [](const auto& a, const auto& b) { return a.used < b.used; });
    // Top-left origin: Ganesh flips rows written to a bottom-left surface (the default) through a
    // temporary CPU copy of the whole write (80 MB per 4K Ink frame) before staging them.
    slot->surface = SkSurfaces::RenderTarget(context_, skgpu::Budgeted::kNo,
        pixels.info().makeWH(width, height), 0, kTopLeft_GrSurfaceOrigin, nullptr);
    if (!slot->surface) return {};
  }
  slot->used = std::chrono::steady_clock::now();
  if (!write_banded(*slot->surface->getCanvas(), pixels)) return {};
  return slot->surface->makeImageSnapshot();
}
void SkiaPlaybackCache::drain(bool release) {
  std::erase_if(owned_, [&](auto& value) {
    if (value.second.use_count() != 1) return false;
    released_.push_back(std::move(value.second));
    return true;
  });
  std::erase_if(superseded_, [&](auto& value) {
    if (value.use_count() != 1) return false;
    released_.push_back(std::move(value));
    return true;
  });
  std::erase_if(readbacks_, [](const auto& value) { return value.value.expired(); });
  if (release) released_.clear();
  if (release) {
    const auto idle = std::chrono::steady_clock::now() - std::chrono::seconds(2);
    for (auto& slot : uploads_) if (slot.surface && slot.used < idle) slot.surface.reset();
  }
}
void SkiaPlaybackCache::reset() {
  auto& cache = core::PlaybackCache::instance();
  std::unordered_set<std::uint64_t> sessions;
  for (const auto& [key, value] : owned_) {
    if (sessions.insert(value->frame.session_id).second) cache.clear(value->frame.session_id);
    // Interaction snapshots may outlive the context; release their texture on
    // this thread, leaving an invalid, empty handle in those snapshots.
    std::static_pointer_cast<const Image>(value->payload)->image.reset();
  }
  for (const auto& value : superseded_) std::static_pointer_cast<const Image>(value->payload)->image.reset();
  owned_.clear(); superseded_.clear(); released_.clear(); readbacks_.clear(); idle_context_ = {}; backdrop_.reset(); mixed_tiers_ = false;
  gpu_tier_full_ = false;
  for (auto& slot : uploads_) slot.surface.reset();
}
void SkiaPlaybackCache::readback(GrDirectContext* context) {
  auto& cache = core::PlaybackCache::instance();
  if (!context) return;
  // Several transfers in flight keep the RAM tier close behind the GPU fill
  // instead of copying one image per idle tick. Idle-only: never during playback.
  constexpr unsigned reads_in_flight = 4;
  bool submitted{};
  // Keep failed requests, not an owner pointer, across asynchronous completion.
  // Three attempts use backoff; exhausted images wait for genuinely more RAM.
  const auto now = std::chrono::steady_clock::now();
  for (auto remaining = std::min<std::size_t>(readbacks_.size(), 64); remaining; --remaining) {
    auto pending = std::move(readbacks_.front()); readbacks_.pop_front();
    const auto value = pending.value.lock();
    if (!value || !cache.valid(value->frame) || pending.disk_ticket != cache.disk_ticket() ||
        cache.has_backing(pending.key, value->frame) || *pending.state == ReadbackState::finished) continue;
    if (*pending.state == ReadbackState::running) { readbacks_.push_back(std::move(pending)); continue; }
    if (*pending.state == ReadbackState::failed) {
      *pending.state = ReadbackState::queued;
      pending.retry_after = now + std::chrono::milliseconds(250 * (1u << std::min(pending.attempts, 3u)));
    }
    const auto budget = cache.metrics();
    const auto room = budget.ram_limit - std::min(budget.ram, budget.ram_limit);
    if (pending.attempts >= 3 && room > pending.ram_room) pending.attempts = 0;
    if (pending.attempts >= 3 || now < pending.retry_after || *reads_ >= reads_in_flight) {
      readbacks_.push_back(std::move(pending)); continue;
    }
    const auto image = std::static_pointer_cast<const Image>(value->payload)->image;
    if (!image) continue;
    const auto bytes = std::uint64_t(image->width()) * image->height() * 8;
    // Transfer staging, plus the disk record's encoding work when the disk tier is on. A copy waits for
    // room rather than evicting completed frames (the fill's tail, while lanes still hold scratch).
    auto staging = cache.reserve_if_free((cache.preferences().disk_enabled ? bytes * 4 : bytes) + (64 << 10), false);
    if (!staging) {
      cache.note_fill(core::PlaybackFillEvent::readback_wait); pending.capacity_wait = true;
      readbacks_.push_back(std::move(pending)); continue;
    }
    pending.capacity_wait = false; pending.ram_room = room; ++pending.attempts;
    *pending.state = ReadbackState::running;
    struct Read {
      std::string key;
      core::PlaybackFrameKey frame;
      std::shared_ptr<void> staging;
      std::shared_ptr<std::atomic<unsigned>> count;
      std::shared_ptr<std::atomic<ReadbackState>> state;
      std::uint32_t width, height;
      std::uint64_t ticket;
      ~Read() { --*count; }
    };
    auto* read = new Read{pending.key, value->frame, staging, reads_, pending.state,
        std::uint32_t(image->width()), std::uint32_t(image->height()), pending.disk_ticket};
    readbacks_.push_back(std::move(pending));
    ++*reads_; cache.note_readback(bytes);
    image->asyncRescaleAndReadPixels(working_info(image->width(), image->height()), image->bounds(),
        SkImage::RescaleGamma::kSrc, SkImage::RescaleMode::kNearest,
        [](void* opaque, std::unique_ptr<const SkImage::AsyncReadResult> result) {
          std::shared_ptr<Read> request(static_cast<Read*>(opaque));
          auto& store = core::PlaybackCache::instance();
          if (!store.valid(request->frame) || request->ticket != store.disk_ticket()) {
            *request->state = ReadbackState::finished; return;
          }
          if (!result) { *request->state = ReadbackState::failed; return; }
          // Copy on a cache worker (16 MB per 1080p frame): Skia lets clients consume mapped read
          // buffers on any thread, and the request still counts against reads_in_flight until done.
          store.enqueue([request, result = std::shared_ptr<const SkImage::AsyncReadResult>(std::move(result))] {
            auto& store = core::PlaybackCache::instance();
            try {
              auto pixels = std::make_shared<core::PlaybackPixels>(); pixels->width = request->width;
              pixels->height = request->height; pixels->row_bytes = pixels->width * 8;
              pixels->allocate(std::size_t(pixels->row_bytes) * pixels->height);
              for (unsigned y = 0; y < pixels->height; ++y)
                std::memcpy(pixels->bytes.data() + std::size_t(y) * pixels->row_bytes,
                    static_cast<const std::byte*>(result->data(0)) + y * result->rowBytes(0), pixels->row_bytes);
              // RAM tier: when the GPU image is evicted, these pixels upload on use. Without a disk record to
              // encode, the copy takes the room its staging reserved (never evicting a completed frame for it).
              const bool disk = store.preferences().disk_enabled;
              if (!disk) request->staging.reset();
              const bool retained = bool(store.retain(request->key + ":decoded", request->frame, core::PlaybackCacheKind::pixels,
                  pixels, {pixels->allocation()}));
              if (!retained) store.note_fill(core::PlaybackFillEvent::ram_copy_refused);
              if (disk) {
                store.write_pixels(std::move(request->key), request->frame, pixels, std::move(request->staging), request->ticket,
                    [state = request->state, retained](bool backed) {
                      *state = retained || backed ? ReadbackState::finished : ReadbackState::failed;
                    });
              } else *request->state = retained ? ReadbackState::finished : ReadbackState::failed;
            } catch (const std::exception&) { *request->state = ReadbackState::failed; }
          });
        }, read);
    submitted = true;
  }
  if (submitted) context->submit(GrSyncCpu::kNo);
}
bool SkiaPlaybackCache::backing_pending() const {
  return *reads_ || std::ranges::any_of(readbacks_, [](const auto& pending) {
    return !pending.capacity_wait && (pending.attempts < 3 || *pending.state == ReadbackState::running);
  });
}
void SkiaPlaybackCache::idle(GrDirectContext* context, SkSurface& target, const core::EvaluatedScene& current,
    core::CanvasCamera camera, double width, double height, double scale, const CanvasOverlay* overlay,
    const Layer3DDrawProvider* layers, PlaybackLayerBodies* bodies) {
  context_ = context; backlog_ = false; drain(false);
  if (context) context->checkAsyncWorkCompletion();
  gpu_tier_full_ = false;
  auto& cache = core::PlaybackCache::instance();
  trace_fill(cache);
  if (cache.foreground_busy()) return;
  // Images an interactive frame left (an edit drops the whole cached range) are freed a bounded batch per
  // tick, before any new fill work, so freeing them never delays an input by more than one batch.
  for (const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(2);
       !released_.empty() && std::chrono::steady_clock::now() < until;) released_.pop_back();
  if (!released_.empty()) return;
  // RAM-tier copies keep pace with background warming: a GPU image evicted
  // before its copy exists would drop its frame from the cache.
  readback(context);
  // Frames still completing on the GPU are claimed (PlaybackRenderScope::finish), so
  // the next ones render meanwhile; a few in flight hide each frame's fence latency. The
  // pacer counts their GPU work, not their CPU time: heavy frames and resumable-render
  // chunks keep at most one more unit queued behind the one running (FillGpuPacer).
  if (!pacer_.ready() || hold_renders_) return;
  // A retained body belongs to its sampled frame. Warming another time requires
  // that time's completed body, which this provider does not own. Only a repeatable
  // provider's renderer builds it again (through `bodies`, below), for whole frames.
  const bool full = cache.preferences().mode == core::PlaybackCacheMode::full_frames;
  const bool repeatable = layers && layers->repeatable && full;
  if (layers && !layers->bodies.empty() && !repeatable) return;
  const auto signature = view(camera, width, height, scale, overlay, layers);
  if (signature.empty()) return;
  const auto frame = cache.current_context(current.playback.session.expired() ? idle_context_ : current.playback);
  // Paused, too: bring disk-only frames just ahead of the playhead back into RAM
  // (frames behind it go first when RAM is full), so playback starts from RAM.
  cache.prefetch(frame, signature);
  // Output frames are rendered by the export pipeline (ui/windows/playback_output_frames),
  // except display-only targets: their range scenes render onto the output grid here.
  const bool output = core::playback_output_view(signature);
  if (output && (!output_ || !output_->display_only || output_->view != signature)) return;
  const auto pixel_width = output ? int(output_->width) : target.width();
  const auto pixel_height = output ? int(output_->height) : target.height();
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(4);
  // Drain cheap completions together, but yield between expensive frames.
  retry_later_ = false;
  for (unsigned serviced = 0; serviced < 32 && pacer_.ready() && !cache.foreground_busy() && !retry_later_; ++serviced) {
    const auto started = std::chrono::steady_clock::now();
    // Render no further ahead than RAM copies can back. Unbacked GPU images
    // would fill the budget and be refused, scattering gaps that only later
    // passes fill. While RAM has room for copies, wait for them instead.
    const auto metrics = cache.metrics();
    if (backing_pending() && metrics.ram + (256ULL << 20) < metrics.ram_limit &&
        cache.unbacked_gpu() > metrics.gpu_limit / 2) { cache.note_fill(core::PlaybackFillEvent::render_throttle); return; }
    auto pending = cache.next_unrendered(frame, signature, *warming_ != 0);
    if (!pending) return;
    auto scene =std::static_pointer_cast<const core::PlaybackScene>(pending->payload);
    const auto incomplete = [&] { cache.mark_rendered(pending->frame, signature, {}, full, false); };
    if (scene->interaction_only) { incomplete(); return; }
    const auto& complete = scene->scene; // complete, immutable render input
    // A running Live Reaction Diffusion grows in real time on the canvas: its frames are never
    // cached, and drawing it here would advance the canvas's own simulation.
    if (detail::reaction_diffusion_running_live(complete)) { incomplete(); return; }
    // A frame with 3D Layers needs the bodies of its own time. The viewport's layer renderer
    // builds them without blocking this thread: an unfinished body leaves the frame unrendered,
    // so the next idle tick offers it again. Only settled bodies are drawn and cached.
    const bool layered = repeatable && complete.layers_3d && !complete.layers_3d->layers.empty();
    Layer3DDrawProvider frame_layers;
    if (layered) {
      const auto state = bodies && scene->sampled
          ? bodies->prepare(pending->frame, scene, output ? &*output_ : nullptr, frame_layers)
          : PlaybackLayerBodyState::failed;
      if (state == PlaybackLayerBodyState::pending) {
        retry_later_ = true;
        return;
      }
      if (state == PlaybackLayerBodyState::failed) {
        cache.note_fill(core::PlaybackFillEvent::render_incomplete);
        incomplete();
        return;
      }
    }
    const SceneDrawOverrides layer_overrides{.layers_3d = &frame_layers};
    const SceneDrawOverrides* overrides = layered ? &layer_overrides : nullptr;
    if (!full && !needs_effect_raster(complete)) {
      // Vectors + Effects already owns everything needed for a vector-only
      // frame. Drawing and flushing a discarded full-canvas image adds no cache.
      cache.mark_rendered(pending->frame, signature, {}, false);
    } else {
      auto scratch = reserve_gpu(std::uint64_t(pixel_width) * pixel_height * 8);
      if (!scratch) {
        // No GPU room yet: wait for RAM copies to free some unless none can.
        const auto metrics = cache.metrics();
        if (backing_pending() && metrics.ram + (256ULL << 20) < metrics.ram_limit && cache.unbacked_gpu()) {
          cache.note_fill(core::PlaybackFillEvent::render_gpu_wait); return;
        }
        cache.note_budget_limited(pending->frame, 0, std::uint64_t(pixel_width) * pixel_height * 8);
        cache.note_fill(core::PlaybackFillEvent::render_incomplete); incomplete(); return;
      }
      auto surface = target.makeSurface(working_info(pixel_width, pixel_height));
      if (!surface) { incomplete(); return; }
      PlaybackRenderScope scope(*this, pending->frame, signature, output);
      const ProgressiveDrawScope progressive(std::chrono::milliseconds(4), true);
      const bool paced = !playing_ && !output;
      if (paced) {
        if (fill_budget_scene_ != scene.get() || fill_budget_view_ != signature) {
          fill_budget_.begin_sequence();
          fill_budget_scene_ = scene.get();
          fill_budget_view_ = signature;
        }
        fill_budget_.begin_pass();
      }
      // Rasters the budget leaves out make the frame provisional: it is offered again below.
      const EffectRenderBudgetScope render_budget(paced && !fill_budget_.stuck() ? &fill_budget_ : nullptr);
      const double trace_begin = core::interaction_trace_now();
      // A fill frame is one GPU unit of up to a Final frame's work; it yields to input like the
      // canvas's Final refinement (skia_refinement_yield.hpp) and an abandoned one stays provisional.
      RefinementYieldScope yield_to_input(context);
      const auto metrics = [&] {
        const FillRenderScope filling;
        return output ? draw_output_frame(*surface->getCanvas(), complete, *output_, overrides) :
            std::optional{draw_evaluated_scene(*surface->getCanvas(), complete, target.width(), target.height(),
                camera, width, height, scale, nullptr, nullptr, overlay, false, nullptr, overrides)};
      }();
      auto image = surface->makeImageSnapshot(); surface.reset(); scratch.reset();
      const bool refining = metrics && !metrics->effect_surface_failures && metrics->provisional_effect_stages;
      core::interaction_trace("FILL", "begin=%.2f frame=%.2f cpu_ms=%.1f paced=%d refining=%d effect_misses=%llu abandoned=%d",
          trace_begin, pending->frame.frame, core::interaction_trace_now() - trace_begin, int(paced), int(refining),
          static_cast<unsigned long long>(metrics ? metrics->effect_cache_misses : 0), int(yield_to_input.abandoned()));
      if (yield_to_input.abandoned()) {
        // Input is waiting: hand the UI thread back now and offer this frame again later.
        scope.finish({}, false, context, true);
        backlog_ = false;
        return;
      }
      scope.finish(std::move(image), metrics && !metrics->effect_surface_failures && !refining, context, refining);
      // A resumable render's chunk went to the GPU: draw the next one on the next event-loop pass
      // while the pacer has room, rather than after the idle timer's interval.
      if (refining) { backlog_ = pacer_.ready(); return; }
    }
    // Start another frame only while one like this still fits the budget: a pass stays
    // within 4 ms or one frame, so input never waits behind two pipelined frames.
    const auto now = std::chrono::steady_clock::now();
    if (now + (now - started) >= deadline) { backlog_ = true; return; }
  }
}
} // namespace vecto::renderer
