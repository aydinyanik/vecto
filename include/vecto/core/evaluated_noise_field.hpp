#pragma once
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/noise.hpp"

namespace vecto::core {
// A Noise Field FX parameter evaluated per pixel on the GPU from its authored signal,
// not a CPU-sampled image.
struct EvaluatedNoiseFieldParameter final {
  ScalarNoiseSettings noise;  // its signed Remap also carries the Field's Invert and Remap
  AffineTransform owner_to_noise;  // FX owner-local coordinates to the noise domain
  bool value{};
  FieldBlendMode blend{FieldBlendMode::replace};
  double strength{1}, low{}, high{1}, base{}, neutral{}, minimum{}, maximum{1};
  friend bool operator==(const EvaluatedNoiseFieldParameter&, const EvaluatedNoiseFieldParameter&) = default;
};
}  // namespace vecto::core
