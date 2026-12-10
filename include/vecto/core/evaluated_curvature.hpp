#pragma once
#include "vecto/core/content_fingerprint.hpp"
#include "vecto/core/curvature_settings.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include <memory>

namespace vecto::core {
class CurvatureAnalysis;
// Immutable geometry program carried to pixel consumers, not a CPU-sampled image.
struct EvaluatedCurvatureParameter final {
  std::shared_ptr<const CurvatureAnalysis> analysis;
  ContentFingerprint geometry_key;
  int rays{};
  CurvatureSettings settings;
  AffineTransform owner_to_world;
  bool invert{}, value{};
  FieldBlendMode blend{FieldBlendMode::replace};
  double strength{1}, low{}, high{1}, base{}, neutral{}, minimum{}, maximum{1};
  friend bool operator==(const EvaluatedCurvatureParameter& a, const EvaluatedCurvatureParameter& b) {
    return a.geometry_key == b.geometry_key && a.rays == b.rays && a.settings == b.settings &&
        a.owner_to_world == b.owner_to_world && a.invert == b.invert && a.value == b.value &&
        a.blend == b.blend && a.strength == b.strength && a.low == b.low && a.high == b.high &&
        a.base == b.base && a.neutral == b.neutral && a.minimum == b.minimum && a.maximum == b.maximum;
  }
};
}  // namespace vecto::core
