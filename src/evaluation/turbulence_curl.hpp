#pragma once

#include "vecto/core/spatial.hpp"

namespace vecto::core {
// Position is in the force's metric noise frame. Axes map unit artboard-metric
// X/Y/Z displacements into that frame, including the noise Y reflection.
// Returns an artboard-axis curl, before magnitude, mass and Field influence.
[[nodiscard]] std::optional<SpatialPoint> sample_turbulence_curl(
    const ScalarNoiseSettings&, SpatialPoint position,
    const std::array<SpatialPoint,3>& axes, bool spatial) noexcept;
} // namespace vecto::core
