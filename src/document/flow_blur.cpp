#include "vecto/core/flow_blur.hpp"
#include <cmath>
namespace vecto::core {
void apply_flow_blur_patch(FlowBlurSettings& value, const FlowBlurPatch& patch) {
  for (const auto& field : kFlowBlurParameters)
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
}
bool valid_flow_blur(const FlowBlurSettings& value) noexcept {
  for (const auto& field : kFlowBlurParameters) {
    const double v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return true;
}
} // namespace vecto::core
