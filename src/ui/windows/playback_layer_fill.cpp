#include "vecto/platform/environment.hpp"
#include "playback_layer_fill.hpp"
#include "path_tracer_views.hpp"
#include "product_canvas_filament.hpp"
#include "../../renderer/skia_layer_3d_draw.hpp"
#include "../../renderer/skia_scene_draw.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/core/playback_cache_scene.hpp"
#include "vecto/core/rect_geometry.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::ui::windows {
namespace {
using Clock = std::chrono::steady_clock;
using BodyState = renderer::PlaybackLayerBodyState;

// Bounds the fill controller's render targets, like the viewport controller's budget.
constexpr std::size_t kBudgetBytes = 4ULL << 30;
// A frame whose bodies made no progress for this long is given up. A new controller gets
// longer for its first pass: its renderer starts up and compiles its materials first.
constexpr auto kStallLimit = std::chrono::seconds(2);
constexpr auto kFirstPassLimit = std::chrono::seconds(20);
// So is a frame that keeps working without ever settling. Generous: a particle simulation
// replaying from a checkpoint is progress, and it continues with the next frame.
constexpr auto kFrameLimit = std::chrono::seconds(120);
// A longer gap between two prepare() calls means the fill did not run (and the bodies
// paused): it does not count towards the limits above.
constexpr auto kPausedGap = std::chrono::milliseconds(100);
// Without a prepare() for this long the controller and its GPU memory are released.
constexpr auto kIdleRelease = std::chrono::seconds(3);
// After this many failed frames in a row, frames of the same document revision fail at
// once instead of costing a time limit each.
constexpr unsigned kFailureLimit = 3;
// After GPU memory pressure dropped the controller this many times for one document
// revision, its frames fail at once: creating it again would only fill the memory again.
constexpr unsigned kMemoryReleaseLimit = 2;

// The canvas's working view (Canvas Zoom frames).
struct CanvasView final {
  core::CanvasProjection projection;
  unsigned width{}, height{};
};

bool same_canvas_view(const CanvasView& a, const CanvasView& b) noexcept {
  return a.width == b.width && a.height == b.height && a.projection.scale == b.projection.scale &&
      a.projection.offset.x == b.projection.offset.x && a.projection.offset.y == b.projection.offset.y &&
      a.projection.device_scale == b.projection.device_scale;
}

// The layer views of a display-only output frame: only the target board, on its output
// pixel grid, so a body's pixels land 1:1 on the frame's.
std::vector<PathTracerController::ArtboardView> output_views(const core::EvaluatedScene& scene,
    const core::Document& sampled, const renderer::PlaybackOutputTarget& target) {
  const auto grid = renderer::playback_output_projection(scene, target);
  const auto board = std::ranges::find(scene.artboards, target.artboard, &core::EvaluatedArtboard::id);
  if (!grid || board == scene.artboards.end()) {
    return {};
  }
  auto projection = *grid;
  unsigned width = target.width;
  unsigned height = target.height;
  // The frame's canvas matrix undoes a board's rotation or scale (identity for a board that
  // is only moved). Such a board's body is rendered for the world-aligned window around the
  // board instead and resampled by that matrix, at no more than twice the frame's size.
  const auto to_world = core::affine_from(board->transform);
  const bool moved_only = to_world.a == 1.0 && to_world.b == 0.0 && to_world.c == 0.0 && to_world.d == 1.0;
  if (!moved_only) {
    const auto window = core::transformed_bounds(target.board_rect, to_world);
    const double longest = std::max(window.width, window.height);
    const double limit = 2.0 * std::max(target.width, target.height);
    if (!(longest > 0.0)) {
      return {};
    }
    const double scale = std::min(target.scale, limit / longest);
    projection = core::CanvasProjection{scale, {-scale * window.x, -scale * window.y}, 1.0};
    width = static_cast<unsigned>(std::ceil(window.width * scale));
    height = static_cast<unsigned>(std::ceil(window.height * scale));
  }
  auto views = path_tracer_views(scene, sampled, nullptr, projection, width, height);
  for (auto& view : views) {
    if (view.artboard != target.artboard) {
      view.view.reset();
    }
  }
  return views;
}

// VECTO_PLAYBACK_FILL_TRACE (see renderer/skia_playback_cache.cpp): one stderr line per
// frame whose bodies became ready or were given up, and per release of the controller.
bool tracing() {
  static const bool enabled = vecto::platform::environment_set("VECTO_PLAYBACK_FILL_TRACE");
  return enabled;
}

void trace(const char* outcome, double frame, Clock::duration elapsed, const std::string& detail) {
  if (!tracing()) {
    return;
  }
  std::fprintf(stderr, "fill-trace layer-bodies frame=%.3f %s after_ms=%.1f %s\n", frame, outcome,
      std::chrono::duration<double, std::milli>(elapsed).count(), detail.c_str());
}

// For the trace: what the shared device's 3D render ledger holds (every 3D Layer renderer
// and particle simulation of the process), in MiB.
std::string ledger_text() {
  const auto ledger = FilamentLayerController::ledger_bytes();
  if (!ledger) {
    return "ledger=unknown";
  }
  constexpr double kMiB = 1024.0 * 1024.0;
  char text[96];
  std::snprintf(text, sizeof(text), "ledger=%.0f bodies=%.0f MiB", static_cast<double>(ledger->total) / kMiB,
      static_cast<double>(ledger->bodies) / kMiB);
  return text;
}
}  // namespace

struct PlaybackLayerFill::Impl final {
  std::unique_ptr<FilamentLayerController> controller;
  // The frame in work, or the last one whose bodies became ready: asked again (the frame's
  // draw can take several ticks), it gets the same bodies without a new build.
  std::shared_ptr<const core::PlaybackScene> scene;
  double frame{};
  std::optional<renderer::PlaybackOutputTarget> output;
  CanvasView view;    // of the frame in work, when it has no output target
  CanvasView canvas;  // the canvas's current working view
  // The controller finished a pass since the last frame() call: a layer may wait for another.
  bool refreshed{};
  bool ready_traced{};  // the trace line of the frame in work was printed
  bool warmed{};        // the controller finished a pass since its creation
  std::string error;    // the controller's last reported error, for the trace
  std::uint64_t steps{};
  Clock::time_point started, progressed, used;
  core::Uuid document;
  std::uint64_t session{};
  // The document revision and history epoch (PlaybackScene) of the last frame asked for.
  std::pair<std::uint64_t, std::uint64_t> revision{};
  unsigned failures{};         // failed frames in a row
  unsigned memory_releases{};  // times GPU memory pressure dropped the controller for `revision`
  // Frames of `revision` fail at once: kFailureLimit frames failed in a row, or GPU memory
  // pressure dropped the controller kMemoryReleaseLimit times. An edit tries again.
  bool refused{};

  // Frees the controller with its GPU memory and forgets the frame in work. The trace line
  // shows the ledger before and after, so what the controller held.
  void drop(const char* reason) {
    if (controller && tracing()) {
      const auto before = ledger_text();
      const auto idle = Clock::now() - used;
      controller.reset();
      trace("released", frame, idle, std::string(reason) + ": " + before + " -> " + ledger_text());
    }
    controller.reset();
    scene.reset();
    output.reset();
    refreshed = false;
    warmed = false;
  }

  void submit() {
    refreshed = false;
    const auto views = output ? output_views(scene->scene, *scene->sampled, *output)
                              : path_tracer_views(scene->scene, *scene->sampled, nullptr, view.projection,
                                    view.width, view.height);
    (void)controller->frame(scene->scene, *scene->sampled, views);
  }

  void begin(std::shared_ptr<const core::PlaybackScene> next, double next_frame,
      std::optional<renderer::PlaybackOutputTarget> target, Clock::time_point now) {
    if (!controller) {
      // The callbacks run inside the controller's calls and timer on the UI thread, never
      // after its destruction; they only take notes for the next prepare().
      controller = std::make_unique<FilamentLayerController>(
          [this](bool) { refreshed = true; },
          [this](const std::string& message) { error = message; },
          kBudgetBytes);
    }
    scene = std::move(next);
    frame = next_frame;
    output = std::move(target);
    view = canvas;
    started = now;
    progressed = now;
    steps = controller->steps();
    ready_traced = false;
    error.clear();
    // Frames of different cache lanes can carry equal layer revisions for different content.
    controller->restart();
    submit();
  }

  BodyState fail(const char* reason, Clock::time_point now) {
    trace(reason, frame, now - started, error.empty() && controller ? controller->message() : error);
    scene.reset();
    if (++failures >= kFailureLimit) {
      refused = true;
      drop("failed frames");
    }
    return BodyState::failed;
  }
};

PlaybackLayerFill::PlaybackLayerFill() : impl_(std::make_unique<Impl>()) {}
PlaybackLayerFill::~PlaybackLayerFill() = default;

void PlaybackLayerFill::set_canvas_view(const core::CanvasProjection& projection, unsigned pixel_width,
    unsigned pixel_height) {
  impl_->canvas = CanvasView{projection, pixel_width, pixel_height};
}

void PlaybackLayerFill::suspend() {
  auto& state = *impl_;
  if (!state.controller) {
    return;
  }
  state.controller->set_paused(true);
  if (Clock::now() - state.used > kIdleRelease) {
    state.drop("idle");
  }
}

void PlaybackLayerFill::release_for_memory() {
  auto& state = *impl_;
  if (!state.controller) {
    return;
  }
  state.drop("GPU memory pressure");
  if (++state.memory_releases >= kMemoryReleaseLimit) {
    state.refused = true;
  }
}

renderer::PlaybackLayerBodyState PlaybackLayerFill::prepare(const core::PlaybackFrameKey& frame,
    const std::shared_ptr<const core::PlaybackScene>& scene, const renderer::PlaybackOutputTarget* output,
    renderer::Layer3DDrawProvider& provider) {
  auto& state = *impl_;
  if (!scene || !scene->sampled) {
    return BodyState::failed;
  }
  const auto now = Clock::now();
  // Another document or playback session: its layers and particle simulations do not
  // carry over.
  const bool other_source = state.document != scene->sampled->id() || state.session != frame.session_id;
  if (other_source) {
    state.drop("other document or session");
    state.document = scene->sampled->id();
    state.session = frame.session_id;
  }
  // Nor do earlier failures, also after an edit.
  const std::pair<std::uint64_t, std::uint64_t> revision{scene->revision, scene->epoch};
  if (other_source || state.revision != revision) {
    state.revision = revision;
    state.failures = 0;
    state.memory_releases = 0;
    state.refused = false;
  }
  if (state.refused) {
    return BodyState::failed;
  }
  if (!output && (!state.canvas.width || !state.canvas.height)) {
    return BodyState::failed;
  }
  if (state.controller) {
    if (const auto gap = now - state.used; gap > kPausedGap) {
      state.started += gap;
      state.progressed += gap;
    }
    state.controller->set_paused(false);
  }
  state.used = now;

  std::optional<renderer::PlaybackOutputTarget> target;
  if (output) {
    target = *output;
  }
  const bool in_work = state.controller && state.scene == scene && state.output == target &&
      (target || same_canvas_view(state.view, state.canvas));
  if (!in_work) {
    state.begin(scene, frame.frame, std::move(target), now);
  } else if (state.refreshed && !state.controller->settled()) {
    // A finished pass may be what a deferred layer waited for (its children, its previous
    // build, its particles' preparation).
    state.submit();
  }

  auto& controller = *state.controller;
  if (controller.failed()) {
    return state.fail("failed", now);
  }
  if (controller.settled()) {
    if (!state.ready_traced) {
      state.ready_traced = true;
      trace("ready", state.frame, now - state.started, tracing() ? ledger_text() : std::string{});
    }
    state.failures = 0;
    provider = controller.provider();
    return BodyState::ready;
  }
  if (const auto steps = controller.steps(); steps != state.steps) {
    state.steps = steps;
    state.progressed = now;
    state.warmed = true;
  }
  if (now - state.progressed > (state.warmed ? kStallLimit : kFirstPassLimit)) {
    return state.fail("stalled", now);
  }
  if (now - state.started > kFrameLimit) {
    return state.fail("unsettled", now);
  }
  return BodyState::pending;
}
}  // namespace vecto::ui::windows
