#pragma once
#include "optical_flow_accumulate.hpp"
#include "vecto/core/optical_flow_estimation.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
namespace vecto::core {
// One unique frame's accumulated maps as stored: quantized like the codec, with
// 0-255 confidences and the forward map's dominant (camera) fits.
struct OpticalFlowAccumulatedFrame final {
  std::vector<float> forward, inverse;
  std::vector<std::uint8_t> forward_confidence, inverse_confidence;
  std::array<float, 2> translation{};
  std::array<float, 6> similarity{};
};
// Chains unique frames from a reference: frames before it walk backward once the
// reference is known, later frames follow as their pairs arrive. Unique frame k is
// reached through pair k (unique k-1 -> unique k); unique 0 is the first frame.
//
// Drift correction: at every unique frame that is a multiple of `drift_interval`,
// movement is re-estimated directly against the reference (seeded with the chained
// result) and adopted per pixel where it matches the images better. The correction
// is spread linearly over the frames since the previous anchor, so frames between
// anchors are finished only when the next anchor (or finish()) is reached.
class OpticalFlowChain final {
 public:
  OpticalFlowChain(OpticalFlowEstimateSettings estimate, std::uint32_t drift_interval)
      : estimate_(estimate), interval_(drift_interval) {}
  // The reference frame, when it is known before its pair arrives; keeps its image.
  void expect_reference(std::size_t unique) { expected_ = unique; }
  // Frame 0's image (an anchor), before the first pair.
  void add_first(std::shared_ptr<const OpticalFlowLuma> luma) { keep(0, std::move(luma)); }
  // Pair k = pairs added so far + 1 with quantized flows and frame k's image.
  void add_pair(std::uint32_t width, std::uint32_t height, const std::vector<float>& forward,
      const std::vector<float>& backward, std::shared_ptr<const OpticalFlowLuma> to);
  // Requires at least one pair; a reference beyond the last pair becomes the last frame.
  void set_reference(std::size_t unique);
  // No more pairs: finishes frames waiting for an anchor.
  void finish();
  [[nodiscard]] bool has_reference() const noexcept { return reference_.has_value(); }
  // A finished frame's maps, or null while it is not reached yet.
  [[nodiscard]] const OpticalFlowAccumulatedFrame* frame(std::size_t unique) const noexcept;
  void release(std::size_t unique) { frames_.erase(unique); }
 private:
  struct Walk final {
    OpticalFlowAccumulation state;
    std::size_t at{}, anchor{};
    std::vector<std::pair<std::size_t, OpticalFlowAccumulation>> held; // since `anchor`
  };
  void keep(std::size_t unique, std::shared_ptr<const OpticalFlowLuma> luma);
  void step(Walk&, std::size_t unique, const std::vector<float>& next, const std::vector<float>& back);
  void flush(Walk&);
  void correct(Walk&, std::size_t unique);
  void store(std::size_t unique, const OpticalFlowAccumulation&);
  OpticalFlowEstimateSettings estimate_;
  std::uint32_t interval_{};
  std::array<std::unique_ptr<OpticalFlowEstimator>, 2> estimators_; // forward and inverse residuals
  std::size_t pairs_{};
  std::optional<std::size_t> reference_, expected_;
  std::map<std::size_t, std::pair<std::string, std::string>> encoded_; // pair -> forward, backward
  std::map<std::size_t, std::shared_ptr<const OpticalFlowLuma>> lumas_; // anchors and the reference
  std::optional<Walk> forward_walk_;
  std::map<std::size_t, OpticalFlowAccumulatedFrame> frames_;
};
} // namespace vecto::core
