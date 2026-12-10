#pragma once
#include "vecto/core/document_value_types.hpp"
#include <array>
#include <memory>
#include <functional>
#include <utility>
#include <vector>
namespace vecto::core {
struct EvaluatedFieldPassProgram;
// Immutable normalized raw data, never artwork color. Canvas coordinates are document units.
struct MaterialFieldMap final {
  // Optional second raw map: scale deltas U/V (neutral zero, multiplier = 1 + delta).
  std::shared_ptr<const MaterialFieldMap> scale;
  Rect bounds;
  unsigned width{}, height{};
  double minimum{}, maximum{};
  std::shared_ptr<const std::vector<float>> pixels;
  std::shared_ptr<const EvaluatedFieldPassProgram> program{};
  double minimum_v{}, maximum_v{};
  double minimum_rotation{}, maximum_rotation{};
  std::shared_ptr<const EvaluatedFieldPassProgram> program_rotation{};
  std::shared_ptr<const EvaluatedFieldPassProgram> program_v{};
  // Channels sample the Field stack at the authored mapping value (the row the Field is on).
  // Renderers add a delta to that value (scale: multiply by 1 + delta), so channel c decodes as
  // decode_a[c] * value + decode_b[c]: offset/rotation subtract the authored value, scale divides by it.
  std::array<double, 3> decode_a{1, 1, 1}, decode_b{};
  // The decoded [low, high] of channel c (0 U, 1 V, 2 rotation): renderers' minimum and extent.
  [[nodiscard]] std::pair<double, double> decoded(unsigned channel) const {
    const double low = channel == 2 ? minimum_rotation : channel == 1 ? minimum_v : minimum;
    const double high = channel == 2 ? maximum_rotation : channel == 1 ? maximum_v : maximum;
    return {decode_a[channel] * low + decode_b[channel], decode_a[channel] * high + decode_b[channel]};
  }
  // Evaluator-prepared immutable sources; invoked only by CPU fallback/reference consumers.
  std::function<std::shared_ptr<const std::vector<float>>(unsigned)> reference_pixels{};
  [[nodiscard]] std::shared_ptr<const std::vector<float>> cpu_pixels(unsigned channel=0) const {
    if(channel==0 && pixels)return pixels;
    return reference_pixels ? reference_pixels(channel) : std::make_shared<const std::vector<float>>(std::size_t(width)*height,0.f);
  }
};
}
