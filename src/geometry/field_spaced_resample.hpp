#pragma once

#include "vecto/core/canonical_path.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace vecto::geometry {

// Equal arc-length intervals. Refuses an oversized result before allocating samples.
[[nodiscard]] std::optional<std::vector<core::Point>> uniform_spaced_resample(
    const std::vector<core::Point>& points, bool closed, double spacing,
    std::size_t max_segments, double epsilon);

// Local spacing for one probe: polyline edge, probe midpoint and probe ordinal.
using FieldSpacing = std::function<double(std::size_t, core::Point, std::uint32_t)>;

// Resamples a polyline so every interval spans one local spacing. Spacing is read
// along each edge, giving smooth transitions under spatially varying Fields.
[[nodiscard]] std::vector<core::Point> field_spaced_resample(
    const std::vector<core::Point>& points, bool closed, double spacing,
    const FieldSpacing& spacing_at);

}  // namespace vecto::geometry
