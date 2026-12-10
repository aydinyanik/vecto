#include "vecto/core/feature_matcher.hpp"

#include <mutex>
#include <utility>

namespace vecto::core {
namespace {
struct ProviderState final {
  std::mutex mutex;
  FeatureMatcherProvider provider;
};

ProviderState& provider_state() {
  static ProviderState state;
  return state;
}

FeatureMatcherProvider current_provider() {
  auto& state = provider_state();
  std::lock_guard lock(state.mutex);
  return state.provider;
}
}  // namespace

void install_feature_matcher(FeatureMatcherProvider provider) {
  auto& state = provider_state();
  std::lock_guard lock(state.mutex);
  state.provider = std::move(provider);
}

bool feature_matcher_installed() {
  const auto provider = current_provider();
  return provider.installed && provider.installed();
}

std::unique_ptr<FeatureMatcher> start_feature_matcher() {
  const auto provider = current_provider();
  if (!provider.installed || !provider.start || !provider.installed()) return nullptr;
  return provider.start();
}
}  // namespace vecto::core
