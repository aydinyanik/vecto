#include "vecto/core/reaction_diffusion.hpp"

#include "motion_tracking_codec.hpp"

#include <algorithm>
#include <barrier>
#include <cmath>
#include <latch>
#include <thread>

namespace vecto::core {
namespace {

double band_edge(const std::array<double, kReactionDiffusionBandKnots>& edge, double feed) noexcept {
  const auto& knots = kReactionDiffusionBandFeed;
  if (feed <= knots.front()) return edge.front();
  for (std::size_t index = 1; index < knots.size(); ++index) {
    if (feed <= knots[index]) {
      const double t = (feed - knots[index - 1]) / (knots[index] - knots[index - 1]);
      return edge[index - 1] + (edge[index] - edge[index - 1]) * t;
    }
  }
  return edge.back();
}

// The saddle-node curve: above it B cannot sustain a uniform state.
double band_curve(double feed) noexcept {
  return std::sqrt(std::max(feed, 0.0)) * 0.5 - feed;
}

// Stable integer hash of a lattice point.
float lattice_hash(int x, int y) noexcept {
  auto h = static_cast<std::uint32_t>(x) * 374761393U + static_cast<std::uint32_t>(y) * 668265263U;
  h = (h ^ (h >> 13U)) * 1274126177U;
  h ^= h >> 16U;
  return float(h) / 4294967296.0F;
}

// Seed nuclei as on the GPU: value noise at half the pattern period, thresholded
// into blobs of high B, so every pattern starts across the whole shape.
float seed_b(int x, int y) noexcept {
  const float fx = float(x) / 6.0F;
  const float fy = float(y) / 6.0F;
  const int ix = int(std::floor(fx));
  const int iy = int(std::floor(fy));
  const auto smooth = [](float t) { return t * t * (3.0F - 2.0F * t); };
  const float tx = smooth(fx - float(ix));
  const float ty = smooth(fy - float(iy));
  const float top = lattice_hash(ix, iy) + (lattice_hash(ix + 1, iy) - lattice_hash(ix, iy)) * tx;
  const float bottom = lattice_hash(ix, iy + 1) + (lattice_hash(ix + 1, iy + 1) - lattice_hash(ix, iy + 1)) * tx;
  const float noise = top + (bottom - top) * ty - 0.5F;
  const float t = std::clamp((noise - 0.08F) / 0.08F, 0.0F, 1.0F);
  return 0.08F + (0.45F - 0.08F) * t * t * (3.0F - 2.0F * t);
}

} // namespace

ReactionDiffusionRates reaction_diffusion_rates(ReactionDiffusionMapPoint point) noexcept {
  const double feed = kReactionDiffusionMapFeedMinimum +
      (kReactionDiffusionMapFeedMaximum - kReactionDiffusionMapFeedMinimum) * point.y;
  const double left = band_edge(kReactionDiffusionBandLeft, feed);
  const double right = band_edge(kReactionDiffusionBandRight, feed);
  return {feed, band_curve(feed) + left + (right - left) * point.x};
}

ReactionDiffusionMapPoint reaction_diffusion_map_point(ReactionDiffusionRates rates) noexcept {
  const double y = (rates.feed - kReactionDiffusionMapFeedMinimum) /
      (kReactionDiffusionMapFeedMaximum - kReactionDiffusionMapFeedMinimum);
  const double left = band_edge(kReactionDiffusionBandLeft, rates.feed);
  const double right = band_edge(kReactionDiffusionBandRight, rates.feed);
  return {(rates.kill - band_curve(rates.feed) - left) / (right - left), y};
}

ReactionDiffusionRates reaction_diffusion_mixed_rates(
    ReactionDiffusionRates a, ReactionDiffusionRates b, double mix) noexcept {
  const double t = std::clamp(mix, 0.0, 1.0);
  if (t <= 0) return a;
  if (t >= 1) return b;
  const auto from = reaction_diffusion_map_point(a);
  const auto to = reaction_diffusion_map_point(b);
  return reaction_diffusion_rates({from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t});
}

double reaction_diffusion_cell(double scale) noexcept {
  return std::max(scale, 1e-3) / kReactionDiffusionCellsPerPeriod;
}

double reaction_diffusion_reach(double steps, double scale) noexcept {
  return std::max(steps, 0.0) * kReactionDiffusionFrontSpeed * reaction_diffusion_cell(scale);
}

std::vector<std::uint8_t> reaction_diffusion_map_preview(int cells, int steps) {
  cells = std::clamp(cells, 8, 1024);
  const auto size = std::size_t(cells) * std::size_t(cells);
  std::vector<float> feed(size), kill(size), a(size), b(size), next_a(size), next_b(size);
  for (int y = 0; y < cells; ++y) {
    for (int x = 0; x < cells; ++x) {
      const auto index = std::size_t(y) * std::size_t(cells) + std::size_t(x);
      const auto rates = reaction_diffusion_rates({(x + 0.5) / cells, 1.0 - (y + 0.5) / cells});
      feed[index] = float(rates.feed);
      kill[index] = float(rates.kill);
      // Seed blocks on a regular lattice: the spot patterns need a solid start to show.
      const bool seeded = x % 32 < 16 && y % 32 < 16;
      b[index] = seeded ? seed_b(x, y) : 0.0F;
      a[index] = seeded ? 0.5F : 1.0F;
    }
  }
  const auto diffusion_a = float(kReactionDiffusionDiffusionA);
  const auto diffusion_b = float(kReactionDiffusionDiffusionB);
  // The same explicit step and 3x3 kernel as the GPU; rows split across threads.
  const auto rows = [&](int first, int last) {
    for (int y = first; y < last; ++y) {
      const int up = std::max(y - 1, 0);
      const int down = std::min(y + 1, cells - 1);
      for (int x = 0; x < cells; ++x) {
        const int left = std::max(x - 1, 0);
        const int right = std::min(x + 1, cells - 1);
        const auto at = [cells](int column, int row) {
          return std::size_t(row) * std::size_t(cells) + std::size_t(column);
        };
        const auto laplacian = [&](const std::vector<float>& v) {
          return -v[at(x, y)] +
              0.2F * (v[at(left, y)] + v[at(right, y)] + v[at(x, up)] + v[at(x, down)]) +
              0.05F * (v[at(left, up)] + v[at(right, up)] + v[at(left, down)] + v[at(right, down)]);
        };
        const auto index = at(x, y);
        const float reaction = a[index] * b[index] * b[index];
        next_a[index] = std::clamp(a[index] + diffusion_a * laplacian(a) - reaction + feed[index] * (1.0F - a[index]),
            0.0F, 1.0F);
        next_b[index] = std::clamp(b[index] + diffusion_b * laplacian(b) + reaction - (kill[index] + feed[index]) * b[index],
            0.0F, 1.0F);
      }
    }
  };
  const int count = int(std::clamp(std::thread::hardware_concurrency() / 2U, 1U, 16U));
  std::barrier sync(count, [&]() noexcept {
    a.swap(next_a);
    b.swap(next_b);
  });
  {
    std::latch startup(1);
    bool run_parallel = false;
    std::vector<std::jthread> threads;
    try {
      threads.reserve(static_cast<std::size_t>(count));
      for (int worker = 0; worker < count; ++worker) {
        threads.emplace_back([&, worker] {
          startup.wait();
          if (!run_parallel) return;
          const int first = cells * worker / count;
          const int last = cells * (worker + 1) / count;
          for (int step = 0; step < steps; ++step) {
            rows(first, last);
            sync.arrive_and_wait();
          }
        });
      }
      run_parallel = true;
    } catch (...) {
      // Allocation or thread startup failed; no worker has touched the grids.
      // Release and join the incomplete team, then reuse the buffers serially.
    }
    startup.count_down();
    if (!run_parallel) {
      threads.clear();
      for (int step = 0; step < steps; ++step) {
        rows(0, cells);
        a.swap(next_a);
        b.swap(next_b);
      }
    }
  }
  std::vector<std::uint8_t> image(size);
  for (std::size_t index = 0; index < size; ++index) {
    const float ink = std::clamp((b[index] - float(kReactionDiffusionInkLevel)) * 8.0F + 0.5F, 0.0F, 1.0F);
    image[index] = std::uint8_t(std::lround(ink * 255.0F));
  }
  return image;
}

void apply_reaction_diffusion_patch(ReactionDiffusionSettings& value, const ReactionDiffusionPatch& patch) {
  for (const auto& field : kReactionDiffusionParameters) {
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
  }
  if (patch.mode) value.mode = *patch.mode;
  if (patch.seed) value.seed = *patch.seed;
  if (patch.keep_source) value.keep_source = *patch.keep_source;
  if (patch.frozen_playback) value.frozen_playback = *patch.frozen_playback;
  if (patch.frozen) value.frozen = *patch.frozen;
}

bool valid_reaction_diffusion_frozen(const ReactionDiffusionFrozen& value) noexcept {
  constexpr int kLimit = 8192;
  if (value.width <= 0 || value.height <= 0 || value.width > kLimit || value.height > kLimit) return false;
  if (!std::isfinite(value.x) || !std::isfinite(value.y) || !std::isfinite(value.steps) || value.steps < 0) return false;
  if (!std::isfinite(value.scale) || value.scale <= 0) return false;
  const auto cells = std::size_t(value.width) * std::size_t(value.height);
  return value.chemicals.size() == cells * 2 && value.pigment.size() == cells * 4;
}

std::string encode_reaction_diffusion_frozen(const ReactionDiffusionFrozen& value) {
  std::string raw;
  raw.reserve(value.chemicals.size() * 2 + value.pigment.size());
  for (const auto chemical : value.chemicals) {
    raw.push_back(char(chemical & 0xFFU));
    raw.push_back(char(chemical >> 8U));
  }
  raw.append(reinterpret_cast<const char*>(value.pigment.data()), value.pigment.size());
  return encode_tracking_blob(std::move(raw));
}

std::shared_ptr<const ReactionDiffusionFrozen> decode_reaction_diffusion_frozen(
    int width, int height, double x, double y, double scale, double steps, std::string_view data) {
  auto frozen = std::make_shared<ReactionDiffusionFrozen>();
  frozen->width = width;
  frozen->height = height;
  frozen->x = x;
  frozen->y = y;
  frozen->scale = scale;
  frozen->steps = steps;
  if (width <= 0 || height <= 0 || width > 8192 || height > 8192) return nullptr;
  const auto cells = std::size_t(width) * std::size_t(height);
  const auto raw = decode_tracking_blob(data);
  if (raw.size() != cells * 8) return nullptr;
  frozen->chemicals.resize(cells * 2);
  for (std::size_t index = 0; index < frozen->chemicals.size(); ++index) {
    const auto low = std::uint8_t(raw[index * 2]);
    const auto high = std::uint8_t(raw[index * 2 + 1]);
    frozen->chemicals[index] = std::uint16_t(low | (high << 8U));
  }
  frozen->pigment.assign(raw.begin() + std::ptrdiff_t(cells * 4), raw.end());
  if (!valid_reaction_diffusion_frozen(*frozen)) return nullptr;
  return frozen;
}

bool valid_reaction_diffusion(const ReactionDiffusionSettings& value) noexcept {
  for (const auto& field : kReactionDiffusionParameters) {
    const double number = value.*field.member;
    if (!std::isfinite(number) || number < field.minimum || number > field.maximum) return false;
  }
  if (value.frozen && !valid_reaction_diffusion_frozen(*value.frozen)) return false;
  return !reaction_diffusion_seed_name(value.seed).empty() && !reaction_diffusion_mode_name(value.mode).empty() &&
      !reaction_diffusion_frozen_name(value.frozen_playback).empty();
}

} // namespace vecto::core
