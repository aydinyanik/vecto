#include "vecto/core/dense_matcher.hpp"

#include <mutex>
#include <utility>

namespace vecto::core {
namespace {
struct ProviderState final {
  std::mutex mutex;
  DenseMatcherProvider provider;
};

ProviderState& provider_state() {
  static ProviderState state;
  return state;
}

DenseMatcherProvider current_provider() {
  auto& state = provider_state();
  std::lock_guard lock(state.mutex);
  return state.provider;
}
}  // namespace

void install_dense_matcher(DenseMatcherProvider provider) {
  auto& state = provider_state();
  std::lock_guard lock(state.mutex);
  state.provider = std::move(provider);
}

bool dense_matcher_installed() {
  const auto provider = current_provider();
  return provider.installed && provider.installed();
}

std::unique_ptr<DenseMatcher> start_dense_matcher() {
  const auto provider = current_provider();
  if (!provider.installed || !provider.start || !provider.installed()) return nullptr;
  return provider.start();
}
}  // namespace vecto::core
