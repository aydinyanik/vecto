#include "playback_output_frames.hpp"
#include "../../renderer/output_path_tracer.hpp"
#include "../../renderer/skia_appearance_probe.hpp"
#include "../../renderer/skia_layer_3d_draw.hpp"
#include "../../renderer/skia_output.hpp"
#include "vecto/core/artboard_render_settings.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/output_intent.hpp"
#include "vecto/core/playback_cache_scene.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace vecto::ui::windows {
namespace {
// One evaluated frame waiting for the output GPU thread.
struct Job final {
  core::PlaybackFrameKey frame;  // admission ticket stays live through evaluation and publication
  std::string view;
  std::shared_ptr<const application::OutputSnapshot> base;
  std::shared_ptr<const core::PlaybackScene> saved;  // the canvas scene, for presentation
  core::EvaluatedScene scene;
  core::Document sampled;
};
// Board-space area of the output pixel grid: export places output pixel (0, 0) at the
// bleed corner and maps `scale` pixels to one artboard unit.
core::Rect output_board_rect(const core::ArtboardIntent& board, const application::OutputSize& size) {
  const auto& bleed = board.settings.bleed;
  return {-bleed.left, -bleed.top, size.width / size.scale, size.height / size.scale};
}
}  // namespace

struct PlaybackOutputFrames::Shared final {
  std::mutex mutex;
  std::condition_variable_any wake;
  std::deque<Job> queue;
  std::atomic<unsigned> in_flight{};
  std::stop_source stop;
  core::AppearanceProbeRenderer probe = renderer::make_appearance_renderer();
  // Captured export snapshot of the cached revision, board and pixel grid.
  std::shared_ptr<const application::OutputSnapshot> base;
  std::uint64_t base_session{}, base_source{}, base_render_revision{};
  std::string base_view;
  // A document whose output capture failed (live physics, unresolved media) keeps
  // Canvas Zoom frames until it changes.
  std::uint64_t unavailable_revision{};
  std::string unavailable_view;
  // Source of a frame Output could not render. Retrying every frame of that source would fail the same
  // way, so the UI thread moves it to Canvas Zoom frames too.
  std::atomic<std::uint64_t> failed_source{};
  // The output GPU thread holds an OutputRenderer (`live`). `release` (under `mutex`) asks it
  // to destroy the renderer once its queue is empty: see release_renderer().
  std::atomic<bool> live{};
  bool release{};
  std::jthread render;

  void run(std::stop_token token);
  void release_renderer();
  void publish(Job&, renderer::OutputRenderer&, renderer::OutputPathTracer&, std::stop_token);
};

void PlaybackOutputFrames::Shared::run(std::stop_token token) {
  // OutputRenderer and the path tracer live and die on this thread.
  std::optional<renderer::OutputRenderer> output;
  std::optional<renderer::OutputPathTracer> tracer;
  std::shared_ptr<const application::OutputSnapshot> traced_base;
  auto& cache = core::PlaybackCache::instance();
  for (;;) {
    Job job;
    {
      std::unique_lock lock(mutex);
      if (!wake.wait(lock, token, [&] { return !queue.empty() || release; })) return;
      if (queue.empty()) {
        // release_renderer(): the tracer renders with the renderer, so it goes first.
        release = false;
        lock.unlock();
        tracer.reset();
        traced_base.reset();
        output.reset();
        live = false;
        continue;
      }
      job = std::move(queue.front()); queue.pop_front();
    }
    std::stop_source cancellation;
    const auto cancel = [&] { cancellation.request_stop(); };
    std::stop_callback shutdown(token, cancel);
    std::stop_callback range(cache.range_stop_token(job.frame), cancel);
    const auto job_stop = cancellation.get_token();
    // Output jobs hold the foreground: they keep this GPU and the CPU budget.
    while (cache.foreground_busy() && !job_stop.stop_requested()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    try {
      // The tracer retains meshes per revision, like one output job.
      if (!job_stop.stop_requested() && cache.valid(job.frame)) {
        if (!output) {
          output.emplace();
          live = true;
        }
        if (!tracer || traced_base != job.base) { tracer.emplace(); traced_base = job.base; }
        publish(job, *output, *tracer, job_stop);
      }
    } catch (const std::exception&) {
      // A frame Output itself cannot render stays uncached; cancellation says nothing about the source.
      if (!job_stop.stop_requested()) failed_source = job.frame.source;
    }
    --in_flight;
  }
}

// The output renderer's GPU context keeps what its frames needed: effect caches and, for 3D
// Particle Systems, whole simulation histories (gigabytes). Once the canvas renders the cache
// frames instead (the document gained a 3D Layer or live physics, or the cache left Output
// resolution), nothing uses them: the GPU thread destroys the renderer after its queued jobs
// and creates a new one with the next output frame.
void PlaybackOutputFrames::Shared::release_renderer() {
  if (!live) {
    return;
  }
  {
    std::lock_guard lock(mutex);
    release = true;
  }
  wake.notify_all();
}

void PlaybackOutputFrames::Shared::publish(Job& job, renderer::OutputRenderer& output,
    renderer::OutputPathTracer& tracer, std::stop_token token) {
  auto& cache = core::PlaybackCache::instance();
  const auto& size = job.base->size;
  const core::Point origin{job.scene.artboard_bounds.x, job.scene.artboard_bounds.y};
  const auto traced = tracer.trace(output, job.scene, job.sampled, job.base->artboard, size.width, size.height,
      size.scale, origin, {}, token);
  renderer::Layer3DDrawProvider layers;
  if (traced) layers = traced->provider();
  auto pixels = std::make_shared<core::PlaybackPixels>(output.render_working(traced ? traced->scene : job.scene,
      size.width, size.height, size.scale, token, origin, traced ? &layers : nullptr));
  const auto key = job.frame.key(core::PlaybackCacheKind::frame, job.view);
  const auto value = cache.retain(key + ":decoded", job.frame, core::PlaybackCacheKind::pixels, pixels,
      {pixels->allocation()}, true);
  if (!value) return;  // RAM budget: the frame stays uncached
  if (cache.preferences().disk_enabled)
    if (auto staging = cache.reserve(pixels->bytes.size() * 4 + 4096))
      cache.write_pixels(key, job.frame, pixels, std::move(staging), cache.disk_ticket());
  // Zoom-independent interaction scene: playback presents this frame without evaluating.
  if (auto scratch = cache.reserve(core::playback_scene_copy_size(job.saved->scene))) {
    auto interaction = std::make_shared<core::PlaybackScene>(*job.saved);
    core::compact_playback_interaction(*interaction); scratch.reset();
    interaction->scene.playback_image = value; interaction->scene.playback_view = job.view;
    if (cache.retain(job.frame.key(core::PlaybackCacheKind::scene, job.view), job.frame, core::PlaybackCacheKind::scene,
            interaction, core::playback_scene_allocations(*interaction), true))
      // The canvas-zoom scene only seeded this frame; keep one copy per frame.
      cache.discard(job.frame.key(core::PlaybackCacheKind::scene), job.frame);
  }
  cache.mark_rendered(job.frame, job.view, {key}, true, true);
}

PlaybackOutputFrames::PlaybackOutputFrames(core::EditorServices& editor)
    : editor_(editor), shared_(std::make_shared<Shared>()) {}

PlaybackOutputFrames::~PlaybackOutputFrames() {
  shared_->stop.request_stop();
  if (shared_->render.joinable()) { shared_->render.request_stop(); shared_->render.join(); }
}

std::optional<renderer::PlaybackOutputTarget> PlaybackOutputFrames::target() {
  const auto preferences = core::PlaybackCache::instance().preferences();
  if (preferences.mode != core::PlaybackCacheMode::full_frames ||
      preferences.resolution != core::PlaybackCacheResolution::output || !editor_.session.document_open()) return {};
  const auto& document = editor_.session.document();
  const auto* board = document.find_artboard(editor_.session.active_artboard_id());
  if (!board) return {};
  application::OutputSize size;
  const auto preset = core::canonical_output_preset(board->output_preset);
  try { size = application::resolve_output_size(document, *board, preset); }
  catch (const std::exception&) { return {}; }
  auto view = application::playback_output_view(board->id, size, preset);
  bool display_only = application::has_live_physics(document) ||
      (!path_tracing_ && renderer::OutputPathTracer::traces(document));
  if (!display_only) {
    std::lock_guard lock(shared_->mutex);
    display_only = shared_->unavailable_revision == document.mutation_revision() && shared_->unavailable_view == view;
  }
  // Output cannot capture this revision: the canvas renders the cache range's own frames
  // at the output grid. A distinct view keeps Output from ever delivering them.
  if (display_only) view += ":display";
  return renderer::PlaybackOutputTarget{board->id, std::move(view), output_board_rect(*board, size),
      size.width, size.height, size.scale, display_only};
}

void PlaybackOutputFrames::service() {
  auto& cache = core::PlaybackCache::instance();
  const auto target = this->target();
  if (!target || target->display_only) {
    shared_->release_renderer();
    return;
  }
  if (cache.foreground_busy()) return;
  auto context = editor_.timeline.playback_context(); context.quality = cache.quality();
  if (!cache.valid(context)) return;
  auto& s = *shared_;
  if (const auto failed = s.failed_source.exchange(0); failed && failed == context.source) {
    std::lock_guard lock(s.mutex);
    s.unavailable_revision = editor_.session.document().mutation_revision(); s.unavailable_view = target->view;
    return;
  }
  // A key edit keeps the source, so the frames it left unchanged stay cached, but the frames
  // it dropped must render from the new keys.
  const auto render_revision = editor_.session.document().render_revision();
  if (!s.base || s.base_session != context.session_id || s.base_source != context.source ||
      s.base_render_revision != render_revision || s.base_view != target->view) {
    try {
      const auto* board = editor_.session.document().find_artboard(target->artboard);
      auto preset = core::canonical_output_preset(board->output_preset);
      preset.format = core::OutputFormat::png;  // raster pipeline; the pixel grid ignores the format
      s.base = std::make_shared<const application::OutputSnapshot>(application::capture_output(editor_, target->artboard, preset));
      s.base_session = context.session_id; s.base_source = context.source;
      s.base_render_revision = render_revision; s.base_view = target->view;
    } catch (const std::exception&) {
      std::lock_guard lock(s.mutex);
      s.unavailable_revision = editor_.session.document().mutation_revision(); s.unavailable_view = target->view;
      return;
    }
  }
  if (!s.render.joinable()) s.render = std::jthread([&s](std::stop_token token) { s.run(token); });
  // Evaluations overlap on the cache workers; one output GPU thread renders them.
  const unsigned limit = std::clamp(cache.worker_limit() / 2, 1u, 4u);
  while (s.in_flight < limit) {
    const auto next = cache.next_unrendered(context, target->view, s.in_flight != 0);
    if (!next) break;
    // Attempted in this range; the GPU thread publishes the finished frame.
    cache.mark_rendered(next->frame, target->view, {}, true, false);
    ++s.in_flight;
    cache.enqueue([shared = shared_, base = s.base, view = target->view, admitted = next->frame,
                   saved = std::static_pointer_cast<const core::PlaybackScene>(next->payload)] {
      auto& store = core::PlaybackCache::instance();
      std::stop_source cancellation;
      const auto cancel = [&] { cancellation.request_stop(); };
      std::stop_callback shutdown(shared->stop.get_token(), cancel);
      std::stop_callback range(store.range_stop_token(admitted), cancel);
      try {
        if (!cancellation.stop_requested() && store.valid(admitted)) {
          auto snapshot = *base;
          snapshot.frame = static_cast<std::int64_t>(admitted.span().first);
          Job job{admitted, view, base, saved, {}, {}};
          // HQ off caches Interactive quality: display only, never delivered by Output.
          job.scene = application::evaluate_output(snapshot, cancellation.get_token(), shared->probe, &job.sampled,
              static_cast<core::EvaluationQuality>(admitted.quality));
          std::lock_guard lock(shared->mutex);
          if (!cancellation.stop_requested()) {
            shared->queue.push_back(std::move(job)); shared->wake.notify_one();
            return;
          }
        }
      } catch (const std::exception&) {}
      --shared->in_flight;
    });
  }
}

void attach_playback_output_frames(const core::EditorServices& editor, application::OutputSnapshot& snapshot) {
  auto& cache = core::PlaybackCache::instance();
  const auto preferences = cache.preferences();
  if (preferences.mode != core::PlaybackCacheMode::full_frames ||
      preferences.resolution != core::PlaybackCacheResolution::output ||
      cache.quality() != static_cast<std::uint8_t>(core::EvaluationQuality::final) ||
      snapshot.preset.format == core::OutputFormat::svg || snapshot.preset.format == core::OutputFormat::pdf) return;
  // Cached frames show the board's active render setting, which is the board itself.
  const auto* board = editor.session.document().find_artboard(snapshot.artboard);
  const auto* active = board ? core::active_render_setting(*board) : nullptr;
  if (!active || active->id != snapshot.render_setting) return;
  auto context = editor.timeline.playback_context(); context.quality = cache.quality();
  if (!cache.valid(context)) return;
  context.range_ticket = 0;
  snapshot.playback_frames = std::move(context);
  snapshot.playback_view = application::playback_output_view(snapshot.artboard, snapshot.size, snapshot.preset);
}

std::shared_ptr<const core::PlaybackPixels> cached_output_frame(const application::OutputSnapshot& snapshot,
    std::int64_t frame) {
  if (!snapshot.playback_frames) return {};
  auto key = *snapshot.playback_frames;
  key.frame = static_cast<double>(frame);
  auto& cache = core::PlaybackCache::instance();
  const auto value = cache.find(key.key(core::PlaybackCacheKind::frame, snapshot.playback_view) + ":decoded", key, false);
  if (!value || value->kind != core::PlaybackCacheKind::pixels) return {};
  auto pixels = std::static_pointer_cast<const core::PlaybackPixels>(value->payload);
  if (pixels->width != snapshot.size.width || pixels->height != snapshot.size.height) return {};
  return std::shared_ptr<const core::PlaybackPixels>(value, pixels.get());  // keeps the cache entry alive
}
}  // namespace vecto::ui::windows
