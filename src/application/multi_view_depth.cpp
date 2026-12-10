#include "vecto/core/multi_view_depth.hpp"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <utility>

namespace vecto::core {
namespace {
struct ProviderState final {
  std::mutex mutex;
  MultiViewDepthProvider provider;
};

ProviderState& provider_state() {
  static ProviderState state;
  return state;
}

MultiViewDepthProvider current_provider() {
  auto& state = provider_state();
  std::lock_guard lock(state.mutex);
  return state.provider;
}
}  // namespace

std::array<std::uint32_t, 2> multi_view_depth_input_size(std::uint32_t source_width, std::uint32_t source_height) noexcept {
  if (source_width == 0 || source_height == 0) return {kMultiViewDepthSide, kMultiViewDepthSide};
  // The longer side becomes the model's side; the shorter keeps the aspect in multiples of 14.
  const bool wide = source_width >= source_height;
  const double longer = wide ? source_width : source_height;
  const double shorter = wide ? source_height : source_width;
  const auto rounded = static_cast<std::uint32_t>(std::lround(shorter * kMultiViewDepthSide / longer / 14.0)) * 14u;
  const auto side = std::clamp<std::uint32_t>(rounded, 14u, kMultiViewDepthSide);
  return wide ? std::array<std::uint32_t, 2>{kMultiViewDepthSide, side} : std::array<std::uint32_t, 2>{side, kMultiViewDepthSide};
}

void install_multi_view_depth(MultiViewDepthProvider provider) {
  auto& state = provider_state();
  std::lock_guard lock(state.mutex);
  state.provider = std::move(provider);
}

bool multi_view_depth_installed() {
  const auto provider = current_provider();
  return provider.installed && provider.installed();
}

std::unique_ptr<MultiViewDepthEstimator> start_multi_view_depth() {
  const auto provider = current_provider();
  if (!provider.installed || !provider.start || !provider.installed()) return nullptr;
  return provider.start();
}
}  // namespace vecto::core
