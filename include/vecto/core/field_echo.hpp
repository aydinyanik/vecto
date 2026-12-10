#pragma once
#include "vecto/core/effector_field_intent.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
struct FieldEchoCoefficients final {
  std::size_t trail_frames{}, spring_frames{};
  double power{1}, xx{}, xv{}, vx{}, vv{};
  [[nodiscard]] std::size_t history_frames() const noexcept { return trail_frames + spring_frames; }
};

// Exact one-frame transition of x'' + 2*zeta*omega*x' + omega^2*(x-input)=0.
// Damping is an artist-facing amount: its lowest setting still dissipates
// energy. Reconstruct until the transient envelope is below 1e-6, independently
// of the Trail window. No playback state or arbitrary trail-end settling kick.
inline FieldEchoCoefficients field_echo_coefficients(const FieldAssignment& layer) noexcept {
  FieldEchoCoefficients result;
  if (layer.echo_response != FieldEchoResponse::spring) {
    result.trail_frames = static_cast<std::size_t>(std::clamp(layer.echo_frames, std::int64_t{1}, kMaxFieldEchoFrames));
    result.power = 1 + 4 * layer.echo_fade;
  }
  if (layer.echo_response == FieldEchoResponse::trail) return result;
  const double omega = 2 * 3.14159265358979323846 / std::clamp(layer.echo_spring, 1., 120.);
  const double damping = .1 + .9 * std::clamp(layer.echo_damping, 0., 1.);
  const double decay = std::exp(-damping * omega);
  const double frequency = omega * std::sqrt(std::max(0., 1 - damping * damping));
  const double sine = frequency < 1e-8 ? 1. : std::sin(frequency) / frequency;
  const double cosine = std::cos(frequency);
  result.xx = decay * (cosine + damping * omega * sine);
  result.xv = decay * sine;
  result.vx = -omega * omega * result.xv;
  result.vv = decay * (cosine - damping * omega * sine);
  result.spring_frames = static_cast<std::size_t>(std::ceil(18 / (damping * omega)));
  return result;
}

inline double field_trail_weight(const FieldEchoCoefficients& coefficients, std::size_t age) noexcept {
  if (!age) return 1;
  if (age >= coefficients.trail_frames) return 0;
  return std::pow(1 - double(age) / coefficients.trail_frames, coefficients.power);
}
} // namespace vecto::core
