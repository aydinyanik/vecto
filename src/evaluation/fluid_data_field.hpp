#pragma once
#include "vecto/core/evaluator.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/physics_fluid.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <utility>

namespace vecto::core {
// Bit mask over DataGradientChannel of the channels read by the items' fills or
// by the fluid owner's own appearance (point sources paint with it).
[[nodiscard]] std::uint32_t requested_data_gradient_channels(const Document&, const Uuid& owner,
                                                            std::span<const DrawItem> items);

// The requested Data Gradient channels of one fluid frame, sampled over the tank
// in simulation (metric) space at Data Detail texels per target cell. Speeds and
// depths are document units; `texel_to_metric` places the grid.
struct FluidDataGrid final {
  std::shared_ptr<const DataGradientGrid> grid;
  AffineTransform texel_to_metric{};
};
[[nodiscard]] FluidDataGrid fluid_data_grid(const Document&, const FluidIntent&, const PhysicsFluidFrame&,
                                            std::uint32_t channels);
inline constexpr std::uint32_t kAllDataGradientChannels = (1U << kDataGradientChannelCount) - 1;

// Looks `key` up in an evaluator's bounded grid cache (oldest first), building
// and storing the grid on a miss.
template <class Cache, class Key, class Build>
[[nodiscard]] FluidDataGrid cached_fluid_data_grid(Cache& cache, std::size_t& bytes, const Key& key, Build&& build) {
  for (const auto& [stored, value] : cache)
    if (stored == key) return {value.first, value.second};
  auto data = build();
  if (!data.grid) return data;
  constexpr std::size_t budget = 64U * 1024U * 1024U;
  cache.emplace_back(key, std::pair{data.grid, data.texel_to_metric});
  bytes += data.grid ? data.grid->bytes() : 0;
  while (bytes > budget && cache.size() > 1) {
    const auto& old = cache.front().second.first;
    bytes -= old ? old->bytes() : 0;
    cache.pop_front();
  }
  return data;
}
} // namespace vecto::core
