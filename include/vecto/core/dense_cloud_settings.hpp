#pragma once
// Dense Point Cloud settings (TRACK-005; motion-tracking.md 4.12): analysis inputs of a Motion
// Tracker. They are stored with the tracker and never animated; changing one does not change a
// cloud that was already built.
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {
// The analysis size (540 / 720 / 1080 px on the longer side) and a point every 3 / 2 / 2 pixels of it.
enum class DenseCloudDensity : std::uint8_t { low, medium, high };

// The stored and scripted name of a density ("low", "medium", "high").
[[nodiscard]] constexpr std::string_view dense_cloud_density_name(DenseCloudDensity density) noexcept {
  switch (density) {
    case DenseCloudDensity::low: return "low";
    case DenseCloudDensity::medium: return "medium";
    case DenseCloudDensity::high: return "high";
  }
  return {};
}

[[nodiscard]] constexpr std::optional<DenseCloudDensity> dense_cloud_density_of_name(std::string_view name) noexcept {
  if (name == "low") return DenseCloudDensity::low;
  if (name == "medium") return DenseCloudDensity::medium;
  if (name == "high") return DenseCloudDensity::high;
  return std::nullopt;
}

// The name the interface shows ("Low", "Medium", "High").
[[nodiscard]] constexpr std::string_view dense_cloud_density_label(DenseCloudDensity density) noexcept {
  switch (density) {
    case DenseCloudDensity::low: return "Low";
    case DenseCloudDensity::medium: return "Medium";
    case DenseCloudDensity::high: return "High";
  }
  return {};
}

inline constexpr double kDenseCloudMinAngleLow = .2;
inline constexpr double kDenseCloudMinAngleHigh = 20;

struct DenseCloudSettings final {
  DenseCloudDensity density{DenseCloudDensity::medium};
  double min_angle{2}; // degrees: the smallest angle between a kept point's viewing rays
  friend bool operator==(const DenseCloudSettings&, const DenseCloudSettings&) = default;
};

[[nodiscard]] inline bool valid_dense_cloud_settings(const DenseCloudSettings& settings) noexcept {
  return settings.density <= DenseCloudDensity::high && std::isfinite(settings.min_angle) &&
      settings.min_angle >= kDenseCloudMinAngleLow && settings.min_angle <= kDenseCloudMinAngleHigh;
}
}  // namespace vecto::core
