#pragma once
#include <cstdint>
#include <vector>
namespace vecto::core {
// Movement accumulated since a reference frame, chained one frame pair at a time.
// Fields are two floats (dx, dy) per grid pixel; pixel centers sit on integers.
struct OpticalFlowAccumulation final {
  std::uint32_t width{}, height{};
  // Indexed at reference pixels: where that content has moved to.
  std::vector<float> forward;
  // Indexed at current pixels: how far the content now here moved since the reference.
  std::vector<float> inverse;
  // Trajectory confidence 0-1; 0 marks lost or newly revealed content, whose
  // displacement holds its last valid value.
  std::vector<float> forward_confidence, inverse_confidence;
};
// The reference frame itself: no displacement, full confidence.
[[nodiscard]] OpticalFlowAccumulation start_optical_flow_accumulation(std::uint32_t width, std::uint32_t height);
// Advances by one frame pair. `step` maps the previous frame to the next (indexed at
// previous-frame pixels) and `back` maps the next frame to the previous (indexed at
// next-frame pixels). Walking backward in time passes the pair's flows swapped.
void advance_optical_flow_accumulation(OpticalFlowAccumulation&, const std::vector<float>& step,
    const std::vector<float>& back);
// Forward/backward consistency of `flow` at pixel (x, y): 1 when `reverse` returns
// to the start, falling toward 0 with the round-trip error.
[[nodiscard]] float optical_flow_consistency(const std::vector<float>& flow, const std::vector<float>& reverse,
    std::uint32_t width, std::uint32_t height, float x, float y) noexcept;
} // namespace vecto::core
