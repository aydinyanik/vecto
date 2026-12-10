#include "fluid_data_field.hpp"
#include "vecto/core/physics.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

namespace vecto::core {
namespace {
constexpr std::uint32_t channel_bit(DataGradientChannel channel) { return 1U << unsigned(channel); }
// Interactive bound: a 512x512 grid uploads in well under a millisecond.
constexpr double kMaxTexels = 512.0 * 512.0;

template <class Entries> void collect(const Entries& entries, std::uint32_t& mask) {
  for (const auto& entry : entries)
    if (entry.kind == AppearanceEntryKind::fill && entry.material.type == FillMaterialType::data_gradient)
      mask |= channel_bit(entry.material.data_channel);
}

// Fills texels no particle reached from their filled neighbours, ring by ring,
// so filtering near the surface never blends toward an arbitrary value.
void extrapolate(std::vector<std::vector<float>*> channels, std::vector<char> valid,
                 std::uint32_t width, std::uint32_t height, int rings) {
  std::vector<std::size_t> pending;
  for (std::size_t i = 0; i < valid.size(); ++i) if (!valid[i]) pending.push_back(i);
  std::vector<std::pair<std::size_t, std::vector<float>>> updates;
  for (int ring = 0; ring < rings && !pending.empty(); ++ring) {
    updates.clear();
    for (const auto index : pending) {
      const auto x = std::uint32_t(index % width), y = std::uint32_t(index / width);
      std::vector<float> sum(channels.size());
      int count{};
      for (std::uint32_t j = y ? y - 1 : 0; j <= std::min(y + 1, height - 1); ++j)
        for (std::uint32_t i = x ? x - 1 : 0; i <= std::min(x + 1, width - 1); ++i) {
          const auto n = std::size_t(j) * width + i;
          if (!valid[n]) continue;
          for (std::size_t c = 0; c < channels.size(); ++c) sum[c] += (*channels[c])[n];
          ++count;
        }
      if (!count) continue;
      for (auto& value : sum) value /= float(count);
      updates.emplace_back(index, std::move(sum));
    }
    if (updates.empty()) break;
    for (auto& [index, values] : updates) {
      for (std::size_t c = 0; c < channels.size(); ++c) (*channels[c])[index] = values[c];
      valid[index] = 1;
    }
    std::erase_if(pending, [&](std::size_t index) { return valid[index] != 0; });
  }
}

// Box filter of `radius` texels with zero outside the grid, separably in
// O(texels) whatever the radius. Two passes give a smooth tent-like response.
void box_blur(std::vector<float>& values, std::uint32_t width, std::uint32_t height, int radius) {
  if (radius <= 0) return;
  std::vector<float> line(std::max(width, height)), out(values.size());
  const auto pass = [&](std::uint32_t lines, std::uint32_t length, auto&& at) {
    for (std::uint32_t l = 0; l < lines; ++l) {
      for (std::uint32_t i = 0; i < length; ++i) line[i] = values[at(l, i)];
      double sum{};
      for (int i = 0; i < std::min<int>(radius, int(length)); ++i) sum += line[std::size_t(i)];
      for (std::uint32_t i = 0; i < length; ++i) {
        if (i + std::uint32_t(radius) < length) sum += line[i + std::uint32_t(radius)];
        out[at(l, i)] = float(sum / (2 * radius + 1));
        if (i >= std::uint32_t(radius)) sum -= line[i - std::uint32_t(radius)];
      }
    }
    values.swap(out);
  };
  for (int repeat = 0; repeat < 2; ++repeat) {
    pass(height, width, [&](std::uint32_t y, std::uint32_t x) { return std::size_t(y) * width + x; });
    pass(width, height, [&](std::uint32_t x, std::uint32_t y) { return std::size_t(y) * width + x; });
  }
}

// Two-pass chamfer distance, in texels, from the nearest liquid-free texel.
std::vector<float> depth_texels(const std::vector<float>& density, std::uint32_t width, std::uint32_t height) {
  const float far = float(width + height);
  std::vector<float> distance(density.size());
  for (std::size_t i = 0; i < density.size(); ++i) distance[i] = density[i] >= .5F ? far : 0.F;
  const float diagonal = std::numbers::sqrt2_v<float>;
  const auto relax = [&](std::uint32_t x, std::uint32_t y, int dx, int dy, float step) {
    const auto nx = std::int64_t(x) + dx, ny = std::int64_t(y) + dy;
    if (nx < 0 || ny < 0 || nx >= width || ny >= height) return;
    auto& value = distance[std::size_t(y) * width + x];
    value = std::min(value, distance[std::size_t(ny) * width + std::size_t(nx)] + step);
  };
  for (std::uint32_t y = 0; y < height; ++y)
    for (std::uint32_t x = 0; x < width; ++x) {
      relax(x, y, -1, 0, 1.F); relax(x, y, 0, -1, 1.F); relax(x, y, -1, -1, diagonal); relax(x, y, 1, -1, diagonal);
    }
  for (std::uint32_t y = height; y-- > 0;)
    for (std::uint32_t x = width; x-- > 0;) {
      relax(x, y, 1, 0, 1.F); relax(x, y, 0, 1, 1.F); relax(x, y, 1, 1, diagonal); relax(x, y, -1, 1, diagonal);
    }
  // The silhouette sits about half a texel outside the last liquid texel centre.
  for (auto& value : distance) value = std::max(0.F, value - .5F);
  return distance;
}
} // namespace

std::uint32_t requested_data_gradient_channels(const Document& document, const Uuid& owner,
                                               std::span<const DrawItem> items) {
  std::uint32_t mask{};
  collect(resolve_appearance(document, owner), mask);
  for (const auto& item : items) {
    collect(item.appearance_program, mask);
    collect(item.appearance_layers, mask);
    for (const auto& style : item.style_program) collect(style.entries, mask);
  }
  return mask;
}

FluidDataGrid fluid_data_grid(const Document& document, const FluidIntent& fluid, const PhysicsFluidFrame& frame,
                              std::uint32_t channels) {
  FluidDataGrid result;
  const auto* board = document.find_artboard(frame.artboard);
  const auto* world = document.physics.physics_world(frame.artboard);
  if (!channels || !board || !world || !(world->units_per_meter > 0) || frame.particles.empty()) return result;
  const double units = world->units_per_meter;
  const double tank_x = board->width / units, tank_y = board->height / units;
  if (!(tank_x > 0) || !(tank_y > 0) || !std::isfinite(tank_x * tank_y)) return result;
  const double detail = std::clamp(std::round(fluid.data_detail), 1., 4.);
  const double texel = std::max(fluid.cell_size / units / detail, std::sqrt(tank_x * tank_y / kMaxTexels));
  if (!(texel > 0) || !std::isfinite(texel)) return result;
  const auto width = std::uint32_t(std::clamp(std::ceil(tank_x / texel), 1., 4096.));
  const auto height = std::uint32_t(std::clamp(std::ceil(tank_y / texel), 1., 4096.));
  const std::size_t count = std::size_t(width) * height;
  const auto wants = [&](DataGradientChannel channel) { return (channels & channel_bit(channel)) != 0; };
  const bool speed = wants(DataGradientChannel::speed), vorticity = wants(DataGradientChannel::vorticity);
  const bool age = wants(DataGradientChannel::age), depth = wants(DataGradientChannel::depth);
  const bool foam = wants(DataGradientChannel::foam);

  // Splat every particle with a smooth compact kernel about 1.5 particle
  // spacings wide, plus a liquid fill fraction. Velocity is averaged as a
  // vector, so the random jitter of resting FLIP particles cancels instead of
  // reading as speed.
  const bool motion = speed || vorticity;
  std::vector<float> weight(count), density(count);
  std::vector<float> ages(age ? count : 0), foams(foam ? count : 0);
  std::vector<float> vx(motion ? count : 0), vy(motion ? count : 0);
  for (const auto& p : frame.particles) {
    const double radius = std::max(1.5 * std::sqrt(std::max(p.area, 0.)), texel);
    const double inverse_area = 3 / (std::numbers::pi * radius * radius);
    const double cx = p.position.x / texel - .5, cy = p.position.y / texel - .5, reach = radius / texel;
    const auto x0 = std::max<std::int64_t>(0, std::int64_t(std::ceil(cx - reach)));
    const auto x1 = std::min<std::int64_t>(width - 1, std::int64_t(std::floor(cx + reach)));
    const auto y0 = std::max<std::int64_t>(0, std::int64_t(std::ceil(cy - reach)));
    const auto y1 = std::min<std::int64_t>(height - 1, std::int64_t(std::floor(cy + reach)));
    for (auto y = y0; y <= y1; ++y)
      for (auto x = x0; x <= x1; ++x) {
        const double q2 = ((x - cx) * (x - cx) + (y - cy) * (y - cy)) / (reach * reach);
        if (q2 >= 1) continue;
        const auto w = float((1 - q2) * (1 - q2));
        const auto index = std::size_t(y) * width + std::size_t(x);
        weight[index] += w; density[index] += float(w * p.area * inverse_area);
        if (age) ages[index] += w * float(p.age);
        if (foam) foams[index] += w * float(p.foam);
        if (motion) { vx[index] += w * float(p.display_velocity.x); vy[index] += w * float(p.display_velocity.y); }
      }
  }
  std::vector<std::vector<float>*> splatted;
  for (auto* values : {&ages, &foams, &vx, &vy}) if (!values->empty()) splatted.push_back(values);
  // Data Smoothing widens the average to whole cells: blur the weighted sums
  // and their weights alike (a normalized convolution).
  const int radius = int(std::lround(std::clamp(fluid.data_smoothing, 0., 4.) * fluid.cell_size / units / texel));
  if (radius > 0) {
    box_blur(weight, width, height, radius);
    for (auto* values : splatted) box_blur(*values, width, height, radius);
  }
  std::vector<char> valid(count);
  for (std::size_t i = 0; i < count; ++i) {
    if (!(weight[i] > 1e-4F)) continue;
    valid[i] = 1;
    for (auto* values : splatted) (*values)[i] /= weight[i];
  }
  // Reach past the widest surface the reconstruction can draw (three cells).
  if (!splatted.empty()) extrapolate(splatted, valid, width, height, int(3 * detail) + 3);

  auto grid = std::make_shared<DataGradientGrid>();
  grid->width = width; grid->height = height;
  grid->covered.resize(count);
  for (std::size_t i = 0; i < count; ++i) grid->covered[i] = density[i] >= .5F;
  const auto store = [&](DataGradientChannel channel, std::vector<float> values) {
    grid->channels[std::size_t(channel)] = std::move(values);
  };
  if (vorticity) {
    // Counter-clockwise spin is positive (rows run up in metric space), per second.
    std::vector<float> curl(count), smooth(count);
    const auto at = [&](const std::vector<float>& v, std::int64_t x, std::int64_t y) {
      x = std::clamp<std::int64_t>(x, 0, width - 1); y = std::clamp<std::int64_t>(y, 0, height - 1);
      return v[std::size_t(y) * width + std::size_t(x)];
    };
    for (std::int64_t y = 0; y < height; ++y)
      for (std::int64_t x = 0; x < width; ++x)
        curl[std::size_t(y) * width + std::size_t(x)] = float(
            ((at(vy, x + 1, y) - at(vy, x - 1, y)) - (at(vx, x, y + 1) - at(vx, x, y - 1))) / (2 * texel));
    // One box pass removes the checkerboard of central differences.
    for (std::int64_t y = 0; y < height; ++y)
      for (std::int64_t x = 0; x < width; ++x) {
        float sum{};
        for (int j = -1; j <= 1; ++j) for (int i = -1; i <= 1; ++i) sum += at(curl, x + i, y + j);
        smooth[std::size_t(y) * width + std::size_t(x)] = sum / 9;
      }
    store(DataGradientChannel::vorticity, std::move(smooth));
  }
  if (speed) {
    std::vector<float> speeds(count);
    for (std::size_t i = 0; i < count; ++i) speeds[i] = float(std::hypot(vx[i], vy[i]) * units);
    store(DataGradientChannel::speed, std::move(speeds));
  }
  if (age) store(DataGradientChannel::age, std::move(ages));
  if (foam) store(DataGradientChannel::foam, std::move(foams));
  if (depth) {
    auto distance = depth_texels(density, width, height);
    for (auto& value : distance) value = float(value * texel * units);
    store(DataGradientChannel::depth, std::move(distance));
  }
  result.grid = std::move(grid);
  result.texel_to_metric = {texel, 0, 0, texel, 0, 0};
  return result;
}
} // namespace vecto::core
