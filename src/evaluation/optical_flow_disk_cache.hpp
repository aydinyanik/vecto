#pragma once
#include "vecto/core/optical_flow_analysis.hpp"
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>
namespace vecto::core {
// One analyzed source sample: its PTS interval and encoded grid (shared by repeats).
struct OpticalFlowRecord final {
  double begin{}, end{};
  std::shared_ptr<const std::string> encoded;
};
// Finished analyses persist in an "optical-flow" folder inside the playback cache
// folder of the first enabled disk-cache location, named by the media digest and
// every analysis input. Null when disk caching is off or the media has no digest.
[[nodiscard]] std::optional<std::filesystem::path> optical_flow_cache_file(const OpticalFlowAnalysisKey&);
// False when the file is missing or invalid (it is then ignored).
[[nodiscard]] bool load_optical_flow_cache(const std::filesystem::path&, std::vector<OpticalFlowRecord>&);
// Atomic write, then oldest-first eviction to keep the folder within its bound.
void save_optical_flow_cache(const std::filesystem::path&, const std::vector<OpticalFlowRecord>&) noexcept;
} // namespace vecto::core
