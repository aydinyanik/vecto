#pragma once

#include "vecto/core/wave_shape_intent.hpp"
#include "vecto/core/document_value_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace vecto::core {
struct BendIntent;

// One cycle of a Wave profile. `cycle` is the wave angle divided by 2π, so a
// Sine profile is sin(2π cycle). `normal` displaces across the source; `tangent`
// moves along it (only Loop uses it). Slopes are derivatives per unit cycle.
struct WaveValue final {
  double normal{};
  double tangent{};
  double normal_slope{};
  double tangent_slope{};
};

class WaveProfile final {
public:
  // `continuous` gives every jump a minimum ramp, for point maps that must stay
  // continuous (Linear, Radial and Angular spaces).
  WaveProfile(const WaveShapeIntent& shape, bool continuous) noexcept;

  // side < 0 takes the limit from smaller cycle values at a corner or jump.
  [[nodiscard]] WaveValue at(double cycle, int side = 1) const noexcept;

  // Cycle offsets in [0, 1) of the profile's corners and jumps.
  [[nodiscard]] std::span<const double> breakpoints() const noexcept {
    return {cycle_breaks_.data(), count_};
  }
  // True when a jump is still a step (no rounding window): the two one-sided
  // values at that breakpoint differ.
  [[nodiscard]] bool has_steps() const noexcept { return steps_; }

private:
  struct Break final {
    double at{};  // In trough-aligned coordinates (see wave_profile.cpp).
    double half_width{};
  };
  [[nodiscard]] WaveValue raw(double v, int side) const noexcept;
  [[nodiscard]] WaveValue piece(std::int64_t cycle, double v, int side) const noexcept;

  WaveWaveform waveform_{};
  WaveBias bias_{};
  double fullness_{};
  double trough_{};  // Where a cycle starts for Alternating (trough-aligned coordinates).
  double peak_{0.5};  // Skew warp: the peak position within the cycle.
  double duty_{0.5};
  double ease_{};
  std::array<Break, 2> breaks_{};
  std::array<double, 2> cycle_breaks_{};
  std::size_t count_{};
  bool steps_{};
};

// The Wave map for the cage-space modes (Linear, Radial, Angular).
[[nodiscard]] Point wave_point(Point point, const BendIntent& wave, Rect scope_bounds) noexcept;

// Angular space and Whole Cycles use a whole number of cycles (at least one,
// and an even count of at least two when Bias is Alternating).
[[nodiscard]] double whole_wave_cycles(double frequency, bool alternating) noexcept;
}  // namespace vecto::core
