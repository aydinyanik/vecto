#pragma once
namespace vecto::core {
// Half-width and half-height (source px) of a pattern or search rectangle centred on its feature.
struct TrackingExtent final {
  double x{}, y{};
  friend bool operator==(const TrackingExtent&, const TrackingExtent&) = default;
};
// Smallest distance (source px) the search box keeps beyond the pattern box on each side.
inline constexpr double kTrackingSearchMargin = 4;
inline constexpr double kTrackingPatternMin = 2, kTrackingPatternMax = 128, kTrackingSearchMax = 2048;
// Largest attach offset from the tracked pattern (source px), on each axis.
inline constexpr double kTrackingAttachLimit = 1e9;
} // namespace vecto::core
