#include "vecto/core/lenia.hpp"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace vecto::core {
namespace {

// Hash of a lattice point and variation seed in [0, 1), the same float formula as the GPU
// seed (SkSL has no integer bit operations).
float lattice_hash(float x, float y, int variation) noexcept {
  const float vx = x + float(variation) * 0.618034F;
  const float vy = y + float(variation) * 1.324718F;
  const float h = std::sin(vx * 12.9898F + vy * 78.233F) * 43758.5453F;
  return h - std::floor(h);
}

struct Tap final {
  int dx, dy;
  float weight;
};

std::vector<Tap> kernel_taps(const LeniaRule& rule) {
  std::vector<Tap> taps;
  double total = 0;
  constexpr int radius = kLeniaKernelRadius;
  for (int dy = -radius; dy <= radius; ++dy) {
    for (int dx = -radius; dx <= radius; ++dx) {
      const double r = std::hypot(double(dx), double(dy)) / radius;
      const double value = lenia_kernel_shell(r, rule.rings, rule.heights);
      if (value <= 0) continue;
      taps.push_back({dx, dy, float(value)});
      total += value;
    }
  }
  for (auto& tap : taps) tap.weight = float(tap.weight / std::max(total, 1e-12));
  return taps;
}

} // namespace

double lenia_cells_per_unit(double scale) noexcept {
  return kLeniaKernelRadius / std::max(scale, 1e-3);
}

double lenia_kernel_shell(double r, int rings, const std::array<double, 3>& heights) noexcept {
  if (!(r > 0) || r >= 1) return 0;
  const int count = std::clamp(rings, 1, kLeniaMaximumRings);
  const double band = r * count;
  const int index = std::min(int(band), count - 1);
  const double x = band - index;
  if (x <= 0 || x >= 1) return 0;
  return heights[std::size_t(index)] * std::exp(4.0 - 1.0 / (x * (1.0 - x)));
}

double lenia_growth(double potential, double center, double width) noexcept {
  const double d = potential - center;
  return 2.0 * std::exp(-d * d / (2.0 * width * width)) - 1.0;
}

std::array<double, 3> lenia_ring_sums(int rings, double ratio) noexcept {
  std::array<double, 3> sums{};
  const double radius = kLeniaKernelRadius * std::clamp(ratio, kLeniaMinimumScaleRatio, 1.0);
  const int count = std::clamp(rings, 1, kLeniaMaximumRings);
  for (int dy = -kLeniaKernelRadius; dy <= kLeniaKernelRadius; ++dy) {
    for (int dx = -kLeniaKernelRadius; dx <= kLeniaKernelRadius; ++dx) {
      const double r = std::hypot(double(dx), double(dy)) / radius;
      if (!(r > 0) || r >= 1) continue;
      for (int ring = 0; ring < count; ++ring) {
        std::array<double, 3> unit{};
        unit[std::size_t(ring)] = 1;
        sums[std::size_t(ring)] += lenia_kernel_shell(r, count, unit);
      }
    }
  }
  return sums;
}

void step_lenia_reference(LeniaGrid& grid, const LeniaRule& rule, bool wrap, int steps) {
  const int width = grid.width;
  const int height = grid.height;
  const auto cells = std::size_t(width) * std::size_t(height);
  if (width <= 0 || height <= 0 || grid.state.size() != cells || steps <= 0) return;
  grid.potential.assign(cells, 0.0F);
  // The state with a kernel-radius border (wrapped or empty), so a tap is one indexed read.
  constexpr int border = kLeniaKernelRadius;
  const int padded_width = width + 2 * border;
  std::vector<float> padded(std::size_t(padded_width) * std::size_t(height + 2 * border), 0.0F);
  const auto pad = [&] {
    for (int y = -border; y < height + border; ++y) {
      for (int x = -border; x < width + border; ++x) {
        float value = 0;
        if (wrap) {
          const int sx = (x % width + width) % width;
          const int sy = (y % height + height) % height;
          value = grid.state[std::size_t(sy) * std::size_t(width) + std::size_t(sx)];
        } else if (x >= 0 && y >= 0 && x < width && y < height) {
          value = grid.state[std::size_t(y) * std::size_t(width) + std::size_t(x)];
        }
        padded[std::size_t(y + border) * std::size_t(padded_width) + std::size_t(x + border)] = value;
      }
    }
  };
  const auto taps = kernel_taps(rule);
  std::vector<std::ptrdiff_t> offsets;
  offsets.reserve(taps.size());
  for (const auto& tap : taps) offsets.push_back(std::ptrdiff_t(tap.dy) * padded_width + tap.dx);
  std::vector<float> next(cells);
  const float dt = float(1.0 / std::max(rule.time_resolution, 1e-6));
  const float center = float(rule.growth_center);
  const float width_squared = float(2.0 * rule.growth_width * rule.growth_width);
  const float habitat_bias = float(2.0 * (1.0 - rule.habitat));
  const float keep = float(1.0 - rule.kill);
  // Inject is a floor: cells under it hold at least that much mass.
  const float inject = float(rule.inject);
  const auto rows = [&](int first, int last) {
    for (int y = first; y < last; ++y) {
      for (int x = 0; x < width; ++x) {
        const float* origin = padded.data() + std::size_t(y + border) * std::size_t(padded_width) + std::size_t(x + border);
        float u = 0;
        for (std::size_t tap = 0; tap < taps.size(); ++tap) u += taps[tap].weight * origin[offsets[tap]];
        const auto cell = std::size_t(y) * std::size_t(width) + std::size_t(x);
        const float d = u - center;
        const float growth = 2.0F * std::exp(-d * d / width_squared) - 1.0F - habitat_bias;
        next[cell] = std::max(std::clamp(grid.state[cell] + dt * growth, 0.0F, 1.0F), inject) * keep;
        grid.potential[cell] = u;
      }
    }
  };
  pad();
  const int workers = std::clamp(int(std::thread::hardware_concurrency()), 1, std::clamp(height / 16, 1, 16));
  if (workers == 1) {
    for (int step = 0; step < steps; ++step) {
      rows(0, height);
      grid.state.swap(next);
      pad();
    }
    return;
  }
  // A plain generation barrier: the last worker of a step swaps the buffers, pads the new
  // state and releases the rest.
  std::mutex mutex;
  std::condition_variable released;
  int arrived = 0;
  std::uint64_t generation = 0;
  const auto sync = [&] {
    std::unique_lock lock(mutex);
    const auto current = generation;
    if (++arrived == workers) {
      arrived = 0;
      grid.state.swap(next);
      pad();
      ++generation;
      released.notify_all();
      return;
    }
    released.wait(lock, [&] { return generation != current; });
  };
  std::vector<std::jthread> threads;
  threads.reserve(std::size_t(workers));
  for (int worker = 0; worker < workers; ++worker) {
    threads.emplace_back([&, worker] {
      const int first = height * worker / workers;
      const int last = height * (worker + 1) / workers;
      for (int step = 0; step < steps; ++step) {
        rows(first, last);
        sync();
      }
    });
  }
}

double lenia_mass(const LeniaGrid& grid) noexcept {
  double mass = 0;
  for (const float value : grid.state) mass += value;
  return mass;
}

float lenia_seed_noise(int x, int y, int variation) noexcept {
  // Value noise at a third of the kernel radius: blobs a creature can grow from.
  constexpr auto period = float(kLeniaSeedPeriod);
  const float fx = float(x) / period;
  const float fy = float(y) / period;
  const int ix = int(std::floor(fx));
  const int iy = int(std::floor(fy));
  const auto smooth = [](float t) { return t * t * (3.0F - 2.0F * t); };
  const float tx = smooth(fx - float(ix));
  const float ty = smooth(fy - float(iy));
  const float a = lattice_hash(float(ix), float(iy), variation);
  const float b = lattice_hash(float(ix + 1), float(iy), variation);
  const float c = lattice_hash(float(ix), float(iy + 1), variation);
  const float d = lattice_hash(float(ix + 1), float(iy + 1), variation);
  const float top = a + (b - a) * tx;
  const float bottom = c + (d - c) * tx;
  return top + (bottom - top) * ty;
}

float lenia_seed_value(LeniaSeed seed, float weight, float density, int x, int y, int variation) noexcept {
  const float w = std::clamp(weight, 0.0F, 1.0F);
  const float n = lenia_seed_noise(x, y, variation);
  if (seed != LeniaSeed::soup) {
    // The artwork (or its tones) itself, lightly broken up so a uniform shape does not
    // die as one block.
    return std::clamp(w * density * (0.75F + 0.5F * n), 0.0F, 1.0F);
  }
  // Soup: noise blobs inside the source, Seed Density of them alive.
  const float alive = std::clamp((n - (1.0F - density)) / std::max(density, 1e-3F), 0.0F, 1.0F);
  return w * alive;
}

namespace {

constexpr std::array<LeniaColorMapStop, 6> kLeniaMap{{
    {0.0, 11, 16, 51}, {0.2, 31, 79, 216}, {0.4, 34, 211, 238},
    {0.6, 34, 197, 94}, {0.8, 250, 204, 21}, {1.0, 239, 68, 68}}};
constexpr std::array<LeniaColorMapStop, 6> kInferno{{
    {0.0, 0, 0, 4}, {0.2, 66, 10, 104}, {0.4, 147, 38, 103},
    {0.6, 221, 81, 58}, {0.8, 252, 165, 10}, {1.0, 252, 255, 164}}};
constexpr std::array<LeniaColorMapStop, 6> kMagma{{
    {0.0, 0, 0, 4}, {0.2, 59, 15, 112}, {0.4, 140, 41, 129},
    {0.6, 222, 73, 104}, {0.8, 254, 159, 109}, {1.0, 252, 253, 191}}};
constexpr std::array<LeniaColorMapStop, 6> kViridis{{
    {0.0, 68, 1, 84}, {0.2, 65, 68, 135}, {0.4, 42, 120, 142},
    {0.6, 34, 168, 132}, {0.8, 122, 209, 81}, {1.0, 253, 231, 37}}};
// For Display Growth: shrinking red, steady black, growing green.
constexpr std::array<LeniaColorMapStop, 3> kGrowthDiverging{{
    {0.0, 214, 40, 40}, {0.5, 0, 0, 0}, {1.0, 47, 191, 74}}};
constexpr std::array<LeniaColorMapStop, 2> kMono{{{0.0, 0, 0, 0}, {1.0, 255, 255, 255}}};

constexpr std::array<LeniaColorMap, 6> kColorMaps{{
    {"lenia", "Lenia", kLeniaMap},
    {"inferno", "Inferno", kInferno},
    {"magma", "Magma", kMagma},
    {"viridis", "Viridis", kViridis},
    {"growth_diverging", "Growth Diverging", kGrowthDiverging},
    {"mono", "Mono", kMono},
}};

} // namespace

std::span<const LeniaColorMap> lenia_color_maps() noexcept {
  return kColorMaps;
}

const LeniaColorMap* find_lenia_color_map(std::string_view name) noexcept {
  for (const auto& map : kColorMaps) {
    if (map.name == name) return &map;
  }
  return nullptr;
}

std::vector<GradientStop> lenia_color_map_stops(const LeniaColorMap& map) {
  std::vector<GradientStop> stops;
  stops.reserve(map.stops.size());
  for (const auto& stop : map.stops) {
    stops.push_back({make_uuid_v7(), stop.offset, Color{stop.r, stop.g, stop.b, 255}});
  }
  return stops;
}

std::vector<GradientStop> default_lenia_stops() {
  return lenia_color_map_stops(kColorMaps.front());
}

double lenia_reach(double steps, double scale, double flow_strength, double speed) noexcept {
  const double cells = std::max(steps, 0.0) * kLeniaFrontSpeed + 2.0 * kLeniaKernelRadius;
  return cells / lenia_cells_per_unit(scale) + std::abs(flow_strength) * std::max(steps, 0.0) / std::max(speed, 1.0);
}

double lenia_flow_cells_per_step(double strength, double speed, double cells_per_unit) noexcept {
  return strength / std::max(speed, 1.0) * cells_per_unit;
}

void apply_lenia_patch(LeniaSettings& value, const LeniaPatch& patch) {
  for (const auto& field : kLeniaParameters) {
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
  }
  for (const auto& field : kLeniaIntegerParameters) {
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
  }
  if (patch.mode) value.mode = *patch.mode;
  if (patch.seed) value.seed = *patch.seed;
  if (patch.keep_source) value.keep_source = *patch.keep_source;
  if (patch.wrap_edges) value.wrap_edges = *patch.wrap_edges;
  if (patch.flow_shape) value.flow_shape = *patch.flow_shape;
  if (patch.display) value.display = *patch.display;
  if (patch.alpha) value.alpha = *patch.alpha;
  if (patch.source_colors) value.source_colors = *patch.source_colors;
  if (patch.frozen_playback) value.frozen_playback = *patch.frozen_playback;
  if (patch.frozen) value.frozen = *patch.frozen;
}

bool valid_lenia(const LeniaSettings& value) noexcept {
  for (const auto& field : kLeniaParameters) {
    const double number = value.*field.member;
    if (!std::isfinite(number) || number < field.minimum || number > field.maximum) return false;
  }
  for (const auto& field : kLeniaIntegerParameters) {
    const int number = value.*field.member;
    if (number < field.minimum || number > field.maximum) return false;
  }
  if (value.frozen && !valid_reaction_diffusion_frozen(*value.frozen)) return false;
  return !lenia_seed_name(value.seed).empty() && !reaction_diffusion_mode_name(value.mode).empty() &&
      !simulation_flow_shape_name(value.flow_shape).empty() && !lenia_display_name(value.display).empty() &&
      !lenia_alpha_name(value.alpha).empty() && !reaction_diffusion_frozen_name(value.frozen_playback).empty();
}

} // namespace vecto::core
