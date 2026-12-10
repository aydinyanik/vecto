#pragma once

#include "vecto/core/color_range_field.hpp"
#include "vecto/core/document_primitives.hpp"
#include <cstddef>
#include <memory>
#include <vector>

namespace vecto::core {
struct ImagePixels;

// Immutable, renderer-independent image inputs. Coordinates are FX owner-local.
// Only flat scalar Mask stacks without remapping/history use this fast path.
struct EvaluatedColorRangeLayer final {
  std::shared_ptr<const ImagePixels> pixels;
  AffineTransform owner_to_image;
  Rect bounds;
  ColorRangeFieldSettings settings;
  FieldBlendMode blend{FieldBlendMode::replace};
  double strength{1};
  bool invert{};
  std::size_t assignment_index{};
  friend bool operator==(const EvaluatedColorRangeLayer&, const EvaluatedColorRangeLayer&) = default;
};
// Three independent HSL parameter trees plus the effect inputs must fit the
// 16-sampler baseline. Larger stacks retain the parallel CPU path.
inline constexpr std::size_t kColorRangeGpuLayers = 4;

struct EvaluatedColorRangeParameter final {
  std::vector<EvaluatedColorRangeLayer> layers;
  double base{}, minimum{}, maximum{}, neutral{};
  friend bool operator==(const EvaluatedColorRangeParameter&, const EvaluatedColorRangeParameter&) = default;
};
} // namespace vecto::core
