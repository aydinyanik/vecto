#include "reaction_diffusion_live.hpp"

#include "skia_effect_bounds.hpp"
#include "skia_lenia.hpp"
#include "skia_reaction_diffusion.hpp"
#include "skia_render_caches.hpp"
#include "skia_scene_draw_internal.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace vecto::renderer {
namespace {

using Clock = std::chrono::steady_clock;

struct Controls final {
  std::mutex mutex;
  std::unordered_map<core::Uuid, bool> paused;
  std::unordered_map<core::Uuid, std::uint64_t> restarts;
  struct Capture final {
    std::promise<ReactionDiffusionCapture> promise;
    std::shared_future<ReactionDiffusionCapture> future;
  };
  std::unordered_map<core::Uuid, std::shared_ptr<Capture>> captures;
};

Controls& controls() {
  static Controls instance;
  return instance;
}

std::atomic<bool> redraw_requested{};

} // namespace

void set_reaction_diffusion_paused(const core::Uuid& effect, bool paused) {
  auto& c = controls();
  std::lock_guard lock(c.mutex);
  c.paused[effect] = paused;
  redraw_requested = true;
}

bool reaction_diffusion_paused(const core::Uuid& effect) {
  auto& c = controls();
  std::lock_guard lock(c.mutex);
  const auto found = c.paused.find(effect);
  return found != c.paused.end() && found->second;
}

void restart_reaction_diffusion(const core::Uuid& effect) {
  auto& c = controls();
  std::lock_guard lock(c.mutex);
  ++c.restarts[effect];
  redraw_requested = true;
}

std::shared_future<ReactionDiffusionCapture> capture_reaction_diffusion(const core::Uuid& effect) {
  auto& c = controls();
  std::lock_guard lock(c.mutex);
  auto& capture = c.captures[effect];
  if (!capture) {
    capture = std::make_shared<Controls::Capture>();
    capture->future = capture->promise.get_future().share();
  }
  redraw_requested = true;
  return capture->future;
}

bool take_reaction_diffusion_redraw_request() noexcept {
  return redraw_requested.exchange(false);
}

namespace detail {
namespace {

// The most a single display frame advances, so a stalled frame cannot burst.
constexpr int kMaximumStepsPerFrame = 400;
constexpr double kMaximumFrameSeconds = 0.1;
constexpr auto kForgetAfter = std::chrono::seconds(10);

struct LiveEntry final {
  ReactionDiffusionState state;
  ReactionDiffusionSurfaces surfaces;
  LeniaSurfaces lenia_surfaces;
  std::array<sk_sp<SkSurface>, 2> seeds;
  std::size_t seed_cursor{};
  std::shared_ptr<const core::ReactionDiffusionFrozen> frozen_from;
  std::uint64_t restart{};
  Clock::time_point last{};
  bool started{};
  double carry{};
};

// Per GPU context (canvas, output renderer): one running simulation per effect and owner.
struct LiveCache final {
  std::unordered_map<std::uint64_t, LiveEntry> entries;
};

std::uint64_t entry_key(const core::EvaluatedEffect& effect, const core::DrawItem& item) {
  return (std::uint64_t(effect.effect.handle()) << 32U) | item.owner.handle();
}

double map_support(const core::EvaluatedEffect& effect, std::string_view property, double base) {
  double value = base;
  for (const auto& map : effect.parameter_maps) {
    if (map.property == property) value = std::max(value, map.support);
  }
  return value;
}

sk_sp<SkSurface> grid_surface(SkSurface& destination, sk_sp<SkSurface>& target, int width, int height) {
  if (!target || target->width() != width || target->height() != height) {
    target = destination.makeSurface(SkImageInfo::Make(width, height, kRGBA_F16_SkColorType, kPremul_SkAlphaType));
  }
  return target;
}

int cells(double extent, double scale) {
  return std::max(1, int(std::lround(extent * scale)));
}

// The Live settings shared by the grid simulations (Reaction Diffusion, Lenia).
struct Simulation final {
  bool lenia{};
  double speed{}, evolution{}, spread{}, scale{};
  bool spreads{};  // whether growth beyond the source stops at Spread
  std::shared_ptr<const core::ReactionDiffusionFrozen> frozen;
  core::ReactionDiffusionFrozenPlayback frozen_playback{};
  std::string_view speed_property, spread_property;
  // Encoded values of an empty cell: active cells differ from them.
  double empty[2]{};
};

Simulation simulation(const core::EvaluatedEffect& effect) {
  if (effect.type == core::EffectType::lenia) {
    const auto& s = effect.lenia;
    return {true, s.speed, s.evolution, s.spread, s.scale, true, s.frozen, s.frozen_playback,
        "lenia.speed", "lenia.spread", {0, 0}};
  }
  const auto& s = effect.reaction_diffusion;
  return {false, s.speed, s.evolution, s.spread, s.scale, s.seed == core::ReactionDiffusionSeed::shape, s.frozen,
      s.frozen_playback, "reaction_diffusion.speed", "reaction_diffusion.spread", {1, 0}};
}

// The grid frame of a Live simulation: owner-local, with the FX's own Fields.
core::EvaluatedEffect::DatamoshFrame live_frame(const core::EvaluatedEffect& effect, core::Rect region,
    core::Rect source) {
  core::EvaluatedEffect::DatamoshFrame frame;
  frame.reaction_diffusion = effect.reaction_diffusion;
  frame.lenia = effect.lenia;
  frame.parameter_maps = effect.parameter_maps;
  frame.enabled = true;
  frame.source.source.owner_bounds = region;
  frame.organic_source_bounds = source;
  return frame;
}

bool plan(const Simulation& sim, const core::EvaluatedEffect::DatamoshFrame& frame,
    const ReactionDiffusionState* previous, ReactionDiffusionState& grid) {
  return sim.lenia ? plan_lenia(frame, previous, grid) : plan_reaction_diffusion(frame, previous, grid);
}

bool advance(const Simulation& sim, SkSurface& destination, const core::EvaluatedEffect::DatamoshFrame& frame,
    ReactionDiffusionState& grid, const ReactionDiffusionState* previous, LiveEntry& entry,
    SceneDrawMetrics& metrics, const ReactionDiffusionLiveSteps& steps) {
  return sim.lenia
      ? step_lenia(destination, frame, grid, previous, entry.lenia_surfaces, std::nullopt, metrics, steps)
      : step_reaction_diffusion(destination, frame, grid, previous, entry.surfaces, std::nullopt, metrics, steps);
}

bool output(const Simulation& sim, SkSurface& destination, const core::EvaluatedEffect& effect,
    const sk_sp<SkImage>& input, core::Rect bounds, double raster_scale, const ReactionDiffusionState& grid,
    SceneDrawMetrics& metrics) {
  return sim.lenia
      ? draw_lenia_output(destination, effect, input, bounds, raster_scale, grid, metrics, true)
      : draw_reaction_diffusion_output(destination, effect, input, bounds, raster_scale, grid, metrics, true);
}

// The source below this FX, from its input raster onto the grid.
sk_sp<SkImage> capture_source(SkSurface& destination, LiveEntry& entry, const ReactionDiffusionState& grid,
    const sk_sp<SkImage>& input, core::Rect bounds, double raster_scale, SceneDrawMetrics& metrics) {
  auto& target = entry.seeds[entry.seed_cursor++ % 2];
  if (!grid_surface(destination, target, cells(grid.bounds.width, grid.scale), cells(grid.bounds.height, grid.scale))) {
    return nullptr;
  }
  auto& canvas = *target->getCanvas();
  canvas.clear(SK_ColorTRANSPARENT);
  SkAutoCanvasRestore restore(&canvas, true);
  const double k = grid.scale / raster_scale;
  canvas.concat(SkMatrix::ScaleTranslate(float(k), float(k), float((bounds.x - grid.bounds.x) * grid.scale),
      float((bounds.y - grid.bounds.y) * grid.scale)));
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  canvas.drawImage(input, 0, 0, SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kNone), &paint);
  ++metrics.draw_calls;
  return target->makeImageSnapshot();
}

// A frozen capture back on the GPU: chemicals as hi + lo / 1024 pairs, pigment straight.
bool upload_frozen(SkSurface& destination, LiveEntry& entry, const core::ReactionDiffusionFrozen& frozen) {
  const int width = frozen.width;
  const int height = frozen.height;
  const auto count = std::size_t(width) * std::size_t(height);
  std::vector<float> state(count * 4), pigment(count * 4);
  for (std::size_t cell = 0; cell < count; ++cell) {
    for (int channel = 0; channel < 2; ++channel) {
      const double value = frozen.chemicals[cell * 2 + std::size_t(channel)] / 65535.0;
      const double high = std::floor(value * 1024.0) / 1024.0;
      state[cell * 4 + std::size_t(channel) * 2] = float(high);
      state[cell * 4 + std::size_t(channel) * 2 + 1] = float(std::clamp((value - high) * 1024.0, 0.0, 1.0));
    }
    const bool set = frozen.pigment[cell * 4 + 3] >= 128;
    for (int channel = 0; channel < 3; ++channel) {
      // Stored with a 1 / 2.2 curve, so 8 bits keep the dark source colors.
      const double encoded = frozen.pigment[cell * 4 + std::size_t(channel)] / 255.0;
      pigment[cell * 4 + std::size_t(channel)] = set ? float(std::pow(encoded, 2.2)) : 0.0F;
    }
    pigment[cell * 4 + 3] = set ? 1.0F : 0.0F;
  }
  const auto info = SkImageInfo::Make(width, height, kRGBA_F32_SkColorType, kPremul_SkAlphaType);
  auto& state_surface = entry.surfaces.state[0];
  auto& pigment_surface = entry.surfaces.pigment[0];
  if (!grid_surface(destination, state_surface, width, height) ||
      !grid_surface(destination, pigment_surface, width, height)) return false;
  state_surface->writePixels(SkPixmap(info, state.data(), std::size_t(width) * 16U), 0, 0);
  pigment_surface->writePixels(SkPixmap(info, pigment.data(), std::size_t(width) * 16U), 0, 0);
  entry.state = {};
  entry.state.state = state_surface->makeImageSnapshot();
  entry.state.pigment = pigment_surface->makeImageSnapshot();
  entry.state.bounds = {frozen.x, frozen.y, width / frozen.scale, height / frozen.scale};
  entry.state.scale = frozen.scale;
  entry.state.steps = std::max(frozen.steps, 1.0);
  return entry.state.state && entry.state.pigment;
}

// Freeze: the running state read back once, cropped to its active cells.
ReactionDiffusionCapture read_back(SkSurface& destination, const ReactionDiffusionState& grid,
    const Simulation& sim) {
  auto* direct = GrAsDirectContext(destination.recordingContext());
  if (!grid.state || !grid.pigment) return nullptr;
  const int width = grid.state->width();
  const int height = grid.state->height();
  const auto info = SkImageInfo::Make(width, height, kRGBA_F32_SkColorType, kPremul_SkAlphaType);
  const auto count = std::size_t(width) * std::size_t(height);
  std::vector<float> state(count * 4), pigment(count * 4);
  if (!grid.state->readPixels(direct, info, state.data(), std::size_t(width) * 16U, 0, 0) ||
      !grid.pigment->readPixels(direct, info, pigment.data(), std::size_t(width) * 16U, 0, 0)) return nullptr;
  const auto chemical = [&](std::size_t cell, int channel) {
    return std::clamp(double(state[cell * 4 + std::size_t(channel) * 2]) +
        double(state[cell * 4 + std::size_t(channel) * 2 + 1]) / 1024.0, 0.0, 1.0);
  };
  int left = width, top = height, right = -1, bottom = -1;
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      const auto cell = std::size_t(y) * std::size_t(width) + std::size_t(x);
      if (std::abs(chemical(cell, 1) - sim.empty[1]) > 0.002 || std::abs(chemical(cell, 0) - sim.empty[0]) > 0.002 ||
          pigment[cell * 4 + 3] > 0.5F) {
        left = std::min(left, x);
        top = std::min(top, y);
        right = std::max(right, x);
        bottom = std::max(bottom, y);
      }
    }
  }
  if (right < left) return nullptr;
  constexpr int kMargin = 8;
  left = std::max(0, left - kMargin);
  top = std::max(0, top - kMargin);
  right = std::min(width - 1, right + kMargin);
  bottom = std::min(height - 1, bottom + kMargin);
  auto frozen = std::make_shared<core::ReactionDiffusionFrozen>();
  frozen->width = right - left + 1;
  frozen->height = bottom - top + 1;
  frozen->x = grid.bounds.x + left / grid.scale;
  frozen->y = grid.bounds.y + top / grid.scale;
  frozen->scale = grid.scale;
  frozen->steps = grid.steps;
  const auto cropped = std::size_t(frozen->width) * std::size_t(frozen->height);
  frozen->chemicals.resize(cropped * 2);
  frozen->pigment.resize(cropped * 4);
  for (int y = 0; y < frozen->height; ++y) {
    for (int x = 0; x < frozen->width; ++x) {
      const auto from = std::size_t(y + top) * std::size_t(width) + std::size_t(x + left);
      const auto to = std::size_t(y) * std::size_t(frozen->width) + std::size_t(x);
      for (int channel = 0; channel < 2; ++channel) {
        frozen->chemicals[to * 2 + std::size_t(channel)] = std::uint16_t(std::lround(chemical(from, channel) * 65535.0));
      }
      const bool set = pigment[from * 4 + 3] > 0.5F;
      for (int channel = 0; channel < 3; ++channel) {
        const double linear = std::clamp(double(pigment[from * 4 + std::size_t(channel)]), 0.0, 1.0);
        frozen->pigment[to * 4 + std::size_t(channel)] = set ? std::uint8_t(std::lround(std::pow(linear, 1 / 2.2) * 255.0)) : 0;
      }
      frozen->pigment[to * 4 + 3] = set ? 255 : 0;
    }
  }
  return frozen;
}

void fulfil_capture(SkSurface& destination, const core::Uuid& effect, const ReactionDiffusionState& grid,
    const Simulation& sim) {
  std::shared_ptr<Controls::Capture> capture;
  {
    auto& c = controls();
    std::lock_guard lock(c.mutex);
    const auto found = c.captures.find(effect);
    if (found == c.captures.end()) return;
    capture = std::move(found->second);
    c.captures.erase(found);
  }
  capture->promise.set_value(read_back(destination, grid, sim));
}

} // namespace

bool reaction_diffusion_running_live(const core::EvaluatedEffect& effect) {
  if (!core::is_grid_simulation(effect.type) || !core::grid_simulation_live(effect) || !effect_is_active(effect)) {
    return false;
  }
  const auto sim = simulation(effect);
  return !(sim.frozen && sim.frozen_playback == core::ReactionDiffusionFrozenPlayback::still);
}

bool reaction_diffusion_running_live(const core::EvaluatedScene& scene) {
  const auto running = [](const std::vector<core::EvaluatedStyleProgram>& program) {
    return std::ranges::any_of(program, [](const auto& style) {
      return std::ranges::any_of(style.effects, [](const auto& effect) { return reaction_diffusion_running_live(effect); });
    });
  };
  return std::ranges::any_of(scene.items, [&](const auto& item) {
        return running(item.style_program) || (item.filter_input && reaction_diffusion_running_live(*item.filter_input));
      }) ||
      std::ranges::any_of(scene.paint_scopes, [&](const auto& scope) { return running(scope.filters); });
}

bool draw_reaction_diffusion_live(SkSurface& destination, const core::DrawItem& item,
    const core::EvaluatedEffect& effect, const sk_sp<SkImage>& input, core::Rect bounds, double raster_scale,
    SceneDrawMetrics& metrics) {
  if (!input) return false;
  const auto sim = simulation(effect);
  // Only the interactive canvas runs in real time; output renders are reproducible.
  const bool canvas = progressive_draw_active();
  auto& cache = render_caches().get<LiveCache>();
  const auto now = Clock::now();
  std::erase_if(cache.entries, [&](const auto& entry) {
    return entry.second.started && now - entry.second.last > kForgetAfter;
  });
  // Live growth stops at Spread beyond the source.
  const auto source = local_effect_bounds(item, false);
  auto region = source;
  const double spread = map_support(effect, sim.spread_property, sim.spread);
  if (sim.spreads) {
    region = {region.x - spread, region.y - spread, region.width + 2 * spread, region.height + 2 * spread};
  }
  const auto frame = live_frame(effect, region, source);
  const double speed_max = std::max(map_support(effect, sim.speed_property, sim.speed), 1e-3);

  if (!canvas) {
    // Renders and exports: the frozen capture, or a fresh growth to Evolution steps.
    LiveEntry fresh;
    if (sim.frozen) {
      if (!upload_frozen(destination, fresh, *sim.frozen)) return false;
      return output(sim, destination, effect, input, bounds, raster_scale, fresh.state, metrics);
    }
    ReactionDiffusionState grid;
    if (!plan(sim, frame, nullptr, grid)) return false;
    grid.source = capture_source(destination, fresh, grid, input, bounds, raster_scale, metrics);
    if (!grid.source) return false;
    const ReactionDiffusionLiveSteps steps{int(std::clamp(std::floor(sim.evolution), 0.0, 1e9)), speed_max,
        sim.spreads ? spread * grid.scale : 0.0};
    if (!advance(sim, destination, frame, grid, nullptr, fresh, metrics, steps)) return false;
    return output(sim, destination, effect, input, bounds, raster_scale, grid, metrics);
  }

  auto& entry = cache.entries[entry_key(effect, item)];
  std::uint64_t restart{};
  bool paused{};
  {
    auto& c = controls();
    std::lock_guard lock(c.mutex);
    restart = c.restarts[effect.effect];
    paused = c.paused[effect.effect];
  }
  if (entry.restart != restart) {
    entry.state = {};
    entry.frozen_from.reset();
    entry.restart = restart;
  }
  // A new capture replaces the running state; Unfreeze keeps growing from where it is.
  if (sim.frozen && entry.frozen_from != sim.frozen) {
    if (!upload_frozen(destination, entry, *sim.frozen)) return false;
    entry.frozen_from = sim.frozen;
  }
  if (!sim.frozen) entry.frozen_from.reset();
  const bool still = sim.frozen && sim.frozen_playback == core::ReactionDiffusionFrozenPlayback::still;
  const double seconds = entry.started
      ? std::clamp(std::chrono::duration<double>(now - entry.last).count(), 0.0, kMaximumFrameSeconds)
      : 1.0 / 60.0;
  entry.started = true;
  entry.last = now;
  if (!still) {
    ReactionDiffusionState grid;
    const auto* previous = entry.state.state ? &entry.state : nullptr;
    if (!plan(sim, frame, previous, grid)) return false;
    grid.source = capture_source(destination, entry, grid, input, bounds, raster_scale, metrics);
    if (!grid.source) return false;
    const double wanted = paused ? 0.0 : sim.speed * seconds + entry.carry;
    const int count = std::min(int(std::floor(wanted)), kMaximumStepsPerFrame);
    entry.carry = paused ? 0.0 : std::clamp(wanted - count, 0.0, 1.0);
    if (!advance(sim, destination, frame, grid, previous, entry, metrics,
            ReactionDiffusionLiveSteps{count, speed_max, sim.spreads ? spread * grid.scale : 0.0})) return false;
    entry.state = std::move(grid);
  }
  fulfil_capture(destination, effect.effect, entry.state, sim);
  // Never cached: the next frame shows newer growth. Keep drawing while it runs.
  ++metrics.provisional_effect_stages;
  if (!paused && !still) metrics.paint_refine_pending = true;
  return output(sim, destination, effect, input, bounds, raster_scale, entry.state, metrics);
}

} // namespace detail
} // namespace vecto::renderer
