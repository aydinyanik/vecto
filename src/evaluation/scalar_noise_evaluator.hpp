#pragma once

#include "vecto/core/effector_field_intent.hpp"
#include <array>

namespace vecto::core {
[[nodiscard]] bool identity_noise_profile(const std::vector<SplineProfilePoint>&) noexcept;

[[nodiscard]] std::optional<double> evaluate_spline_profile(
    const std::vector<SplineProfilePoint>& profile, double position) noexcept;
[[nodiscard]] std::optional<double> sample_scalar_noise(
    const ScalarNoiseSettings& noise, Point size, Point point) noexcept;
// Override only the random stream without copying authored remap/curve storage.
[[nodiscard]] std::optional<double> sample_scalar_noise(
    const ScalarNoiseSettings& noise, Point size, Point point, std::int32_t seed) noexcept;
// Per-sample Offset, Frequency, Scale X/Y and Rotation (Field-driven noise parameters).
[[nodiscard]] std::optional<double> sample_scalar_noise(const ScalarNoiseSettings& noise, Point size,
    Point point, std::int32_t seed, const ScalarNoiseDomain& domain) noexcept;
// Metric XYZ domain; enabled W translates lattice Z, independently of scale.
// Planar callers retain their existing 2D / W-slice semantics above.
// Force Noise centers asymmetric families before contrast/remap; leave false for
// scalar artwork and Curl potentials.
// `domain` overrides Offset, Frequency, Scale X/Y and Rotation per sample.
[[nodiscard]] std::optional<double> sample_scalar_noise_volume(
    const ScalarNoiseSettings& noise, std::array<double,3> point,
    bool center_force = false, std::optional<std::int32_t> seed = {},
    const ScalarNoiseDomain* domain = nullptr) noexcept;
[[nodiscard]] std::size_t scalar_noise_sample_work(
    const ScalarNoiseSettings& noise) noexcept;

}  // namespace vecto::core
