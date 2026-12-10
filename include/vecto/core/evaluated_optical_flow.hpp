#pragma once
// An Optical Flow Field layer evaluated per pixel on the GPU: the analysis grid as a
// texture plus the sampler's mapping (sample_optical_flow_field), the Field output and
// the layer blend. Renderer-independent. Only one flat source layer with an identity
// Remap and no Echo uses it; any other stack keeps the CPU parameter maps.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/optical_flow_analysis.hpp"

#include <array>
#include <memory>

namespace vecto::core {

enum class OpticalFlowVectors : std::uint8_t { motion, forward, inverse };

struct EvaluatedOpticalFlowParameter final {
  // Null, or without the selected vectors: no movement (zero confidence) inside the image.
  std::shared_ptr<const OpticalFlowGrid> grid;
  OpticalFlowVectors vectors{OpticalFlowVectors::motion};
  AffineTransform owner_to_uv;  // FX owner-local point -> image uv; outside [0, 1]^2 is no influence
  // Sampler (cells, then owner-local units per sampled frame).
  OpticalFlowCameraMotion camera{OpticalFlowCameraMotion::keep};
  std::array<float, 2> translation{};
  std::array<float, 6> similarity{};
  bool accumulated{}, lost_zero{};
  double time_scale{1}, deadzone{}, cell_source_pixels{1}, gain{1};
  std::array<double, 4> cell_to_owner{};
  // Field signal: the scalar Output, or each axis across the layer range (Vector2 Values).
  OpticalFlowOutput output{OpticalFlowOutput::magnitude};
  double full_magnitude{1};
  bool invert{}, vector_axes{};
  // Layer.
  int channel{};  // 0 X, 1 Y (Vector2 axes)
  bool value{};   // a Value layer; otherwise a Mask
  FieldBlendMode blend{FieldBlendMode::replace};
  double strength{1}, low{}, high{1};
  double base{}, neutral{}, minimum{}, maximum{};
  friend bool operator==(const EvaluatedOpticalFlowParameter&, const EvaluatedOpticalFlowParameter&) = default;
};

}  // namespace vecto::core
