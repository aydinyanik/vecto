#pragma once
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/material.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace vecto::core {
// Disposable scalar channels a Data Gradient fill reads, sampled on a regular
// grid in the producer's space. Producers fill only the channels some fill
// requests; the renderer filters between texels, the item's path supplies the
// silhouette. Texel i spans [i, i+1) and its value sits at i+0.5.
struct DataGradientGrid final {
  std::uint32_t width{}, height{};
  // Row-major width*height values per channel in channel units; empty when unrequested.
  std::array<std::vector<float>, kDataGradientChannelCount> channels{};
  // Nonzero where the producer had data (liquid), rather than an extension of it.
  std::vector<std::uint8_t> covered{};

  [[nodiscard]] const std::vector<float>* channel(DataGradientChannel value) const noexcept {
    const auto index = static_cast<std::size_t>(value);
    if (index >= channels.size()) return nullptr;
    const auto& values = channels[index];
    return width && height && values.size() == std::size_t(width) * height ? &values : nullptr;
  }
  [[nodiscard]] std::size_t bytes() const noexcept {
    std::size_t total = sizeof(*this);
    for (const auto& values : channels) total += values.capacity() * sizeof(float);
    return total + covered.capacity();
  }
};
// One evaluated item's view of a shared grid.
struct DataGradientField final {
  std::shared_ptr<const DataGradientGrid> grid;
  AffineTransform texel_to_local{}; // texel space to the item's local space
};
[[nodiscard]] inline bool same_data_gradient_field(const std::shared_ptr<const DataGradientField>& a,
    const std::shared_ptr<const DataGradientField>& b) noexcept {
  return a == b || (a && b && a->grid == b->grid && a->texel_to_local == b->texel_to_local);
}

// Bilinear value at an item-local point, clamped to the edge texels, matching
// the renderer's filtered texture. Nullopt when the channel is absent.
[[nodiscard]] inline std::optional<double> sample_data_gradient_field(
    const DataGradientField& field, DataGradientChannel channel, Point local) noexcept {
  const auto* values = field.grid ? field.grid->channel(channel) : nullptr;
  const auto to_texel = inverse(field.texel_to_local);
  if (!values || !to_texel) return std::nullopt;
  const auto& grid = *field.grid;
  const auto texel = transform_point(*to_texel, local);
  const double x = std::clamp(texel.x - .5, 0., double(grid.width - 1));
  const double y = std::clamp(texel.y - .5, 0., double(grid.height - 1));
  const auto x0 = std::uint32_t(x), y0 = std::uint32_t(y);
  const auto x1 = std::min(x0 + 1, grid.width - 1), y1 = std::min(y0 + 1, grid.height - 1);
  const double fx = x - x0, fy = y - y0;
  const auto at = [&](std::uint32_t i, std::uint32_t j) { return double((*values)[std::size_t(j) * grid.width + i]); };
  return (at(x0, y0) * (1 - fx) + at(x1, y0) * fx) * (1 - fy) + (at(x0, y1) * (1 - fx) + at(x1, y1) * fx) * fy;
}

// Auto Range for Min/Max: the 2nd to 98th percentile over covered texels, so a
// few spray droplets cannot flatten the ramp. Nonnegative channels start at 0;
// Vorticity is centred on 0 so a diverging ramp keeps still liquid in its middle.
[[nodiscard]] inline std::optional<std::pair<double, double>> data_gradient_auto_range(
    const DataGradientGrid& grid, DataGradientChannel channel) {
  const auto* values = grid.channel(channel);
  if (!values) return std::nullopt;
  std::vector<float> samples;
  samples.reserve(values->size());
  for (std::size_t i = 0; i < values->size(); ++i)
    if (grid.covered.size() != values->size() || grid.covered[i]) samples.push_back((*values)[i]);
  if (samples.empty()) return std::nullopt;
  const auto percentile = [&](double q) {
    const auto k = std::size_t(q * double(samples.size() - 1));
    std::nth_element(samples.begin(), samples.begin() + std::ptrdiff_t(k), samples.end());
    return double(samples[k]);
  };
  double low = percentile(.02), high = percentile(.98);
  if (channel == DataGradientChannel::vorticity) {
    const double extent = std::max(std::abs(low), std::abs(high));
    low = -extent; high = extent;
  } else if (channel != DataGradientChannel::age) low = 0;
  if (!(high - low > 1e-6)) high = low + 1;
  return std::pair{low, high};
}
} // namespace vecto::core
