#include "preview_worker.hpp"
#include "vecto/core/resource_budget.hpp"

namespace vecto::application {
// Platforms without a hard per-worker memory cap refuse rather than run an
// uncapped preview. macOS still needs an enforceable launcher and output runtime.
PreviewResult run_preview_worker(const OutputSnapshot& capture, std::span<const PreviewTarget>, std::stop_token,
    std::size_t) {
  validate_preview_transfer(capture);
  throw core::ResourceLimit("hard preview memory enforcement is not yet available on this platform");
}
} // namespace vecto::application
