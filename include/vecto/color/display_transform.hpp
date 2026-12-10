#pragma once
// ICC-002 monitor presentation: Vecto's extended linear-sRGB working space to one
// monitor profile's encoded RGB. Values only: no Qt, Skia or engine handles, and
// nothing here is authoritative document state or an export transform.
//
// Qualified model (the GPU presenter and CPU swatches evaluate the same one):
//   display_linear = M * (exposure * working_rgb)       (3x3, unbounded)
//   encoded_c      = curve_c(cbrt(clamp(display_linear_c, 0, 1)))
// Only matrix/TRC monitor profiles (no B2A LUT) qualify: the model is that route's
// own math. M and the per-channel curves are extracted from the compiled ICC
// transform, and the model is checked against it (the CPU reference) over the
// working unit cube and a neutral ramp. Outside the cube the unbounded matrix keeps
// wide-gamut working colors that the monitor can show. Profiles the model cannot
// reproduce within the tolerance are not presented (explicit sRGB fallback).
#include "vecto/color/icc.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace vecto::color {

// Maximum |model - CMM| in display encoding over the qualification set. Half an
// 8-bit display code is 1.96e-3; F16 presentation adds at most ~5e-4 on the GPU.
inline constexpr double kDisplayTransformTolerance = 1e-3;
// Pure power-law curves have infinite slope at black, where profile quantization
// alone moves encoded values by more than the tolerance. A channel whose display-
// linear difference is within this floor (of display white) is counted as exact.
inline constexpr double kDisplayLinearFloor = 1e-5;

struct DisplayTransform final {
  static constexpr std::size_t kCurveSize = 4096;
  std::string profile_sha256;  // Identity of the monitor profile bytes.
  std::string description;     // Presentation only.
  // Row-major working linear sRGB -> neutral-normalized display-linear RGB.
  std::array<float, 9> to_display{};
  // Sample i holds the encoded output for display-linear v = (i / (kCurveSize - 1))^3;
  // the cube-root spacing keeps pure-power and sRGB-toe curves accurate near black.
  std::vector<std::array<float, 3>> curve;
  double reference_error{};  // Measured at qualification, display encoding.

  [[nodiscard]] float encode(std::size_t channel, float linear) const noexcept {
    if (!(linear > 0.0F)) linear = 0.0F;  // Also maps NaN to black.
    const float u = std::cbrt(std::min(linear, 1.0F)) * static_cast<float>(kCurveSize - 1);
    const auto index = std::min(static_cast<std::size_t>(u), kCurveSize - 2);
    const float t = u - static_cast<float>(index);
    const float a = curve[index][channel], b = curve[index + 1][channel];
    return a + (b - a) * t;
  }
  // Inverse of encode() on the tabulated curve (qualification and tests only).
  [[nodiscard]] double decode(std::size_t channel, double encoded) const noexcept {
    const auto above = std::upper_bound(curve.begin(), curve.end(), encoded,
        [channel](double value, const std::array<float, 3>& sample) { return value < sample[channel]; });
    if (above == curve.begin()) return 0.0;
    if (above == curve.end()) return 1.0;
    const auto index = static_cast<std::size_t>(above - curve.begin()) - 1;
    const double a = curve[index][channel], b = curve[index + 1][channel];
    const double u = (static_cast<double>(index) + (b > a ? (encoded - a) / (b - a) : 0.0)) /
                     static_cast<double>(kCurveSize - 1);
    return u * u * u;
  }
  // Display error of one encoded channel against a reference, per the tolerance
  // contract above: zero when the display-linear difference is within the floor.
  [[nodiscard]] double error(std::size_t channel, double encoded, double reference) const noexcept {
    if (std::abs(decode(channel, encoded) - decode(channel, reference)) <= kDisplayLinearFloor) return 0.0;
    return std::abs(encoded - reference);
  }
  // Straight RGBA in, straight display-encoded RGBA out, clipped to [0, 1]. Alpha
  // is coverage and passes through unchanged.
  [[nodiscard]] Pixel apply(Pixel straight, float exposure_scale = 1.0F) const noexcept {
    const float r = straight[0] * exposure_scale, g = straight[1] * exposure_scale,
                b = straight[2] * exposure_scale;
    Pixel result{};
    for (std::size_t c = 0; c < 3; ++c)
      result[c] = encode(c, to_display[c * 3] * r + to_display[c * 3 + 1] * g + to_display[c * 3 + 2] * b);
    result[3] = straight[3];
    return result;
  }
};

struct DisplayTransformResult final {
  std::shared_ptr<const DisplayTransform> transform;  // Null: present sRGB.
  std::string fallback_reason;                        // Set when transform is null.
};

// Worker thread only: compiles through the ICC adapter (shared transform cache),
// extracts and qualifies the model. Results are memoized by profile digest in a
// small bounded cache so monitor switches back and forth do not recompile.
[[nodiscard]] DisplayTransformResult compile_display_transform(
    const std::shared_ptr<const icc::Profile>& profile);

}  // namespace vecto::color
