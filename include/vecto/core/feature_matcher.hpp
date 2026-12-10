#pragma once
// Learned feature matcher (motion-tracking.md 4.13): ALIKED finds keypoints and their descriptors in
// one frame; LightGlue matches the keypoints of two frames. Camera Track matches every frame of a
// sampled set against a window of nearby frames and joins the matches into long tracks. The
// application installs the provider; the models run in vecto-depth-worker, never inside Vecto.
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace vecto::core {
// Values per keypoint descriptor.
inline constexpr std::size_t kFeatureDescriptorSize = 128;

// One frame: sRGB bytes, three per pixel, row-major.
struct FeatureMatcherFrame final {
  std::uint32_t width{}, height{};
  std::vector<std::uint8_t> rgb;
};

// The keypoints of one frame, strongest first.
struct FeatureSet final {
  std::uint32_t width{}, height{};    // the frame they were found in
  std::vector<float> positions;       // x, y per keypoint in that frame's pixels, pixel centres at +0.5
  std::vector<float> scores;          // one per keypoint
  std::vector<float> descriptors;     // kFeatureDescriptorSize per keypoint, unit length
  // Per keypoint, non-zero: matched like the others but never used (masked, or beyond the frame).
  // Keeping them keeps every set the same size, which the GPU matcher runs much faster.
  std::vector<std::uint8_t> ignored;
  [[nodiscard]] std::size_t size() const noexcept { return scores.size(); }
};

// Keypoint `first` of set A is keypoint `second` of set B.
struct FeatureMatch final {
  std::uint32_t first{}, second{};
  float score{};
};

// One running model pair. All calls may block and throw std::runtime_error on failure.
class FeatureMatcher {
 public:
  virtual ~FeatureMatcher() = default;
  [[nodiscard]] virtual FeatureSet extract(const FeatureMatcherFrame&, std::uint32_t max_keypoints) = 0;
  [[nodiscard]] virtual std::vector<FeatureMatch> match(const FeatureSet& a, const FeatureSet& b) = 0;
  // Where LightGlue runs: "GPU" or "CPU"; may change after a failed GPU run. ALIKED runs on the CPU.
  [[nodiscard]] virtual std::string device() const = 0;
  // Ends the models from another thread: a blocked call throws promptly.
  virtual void cancel() noexcept = 0;
};

struct FeatureMatcherProvider final {
  std::function<bool()> installed;
  std::function<std::unique_ptr<FeatureMatcher>()> start;
};

// Installed by the application whenever the AI folder changes.
void install_feature_matcher(FeatureMatcherProvider);
[[nodiscard]] bool feature_matcher_installed();
// A new model process; null when no feature matcher is installed.
[[nodiscard]] std::unique_ptr<FeatureMatcher> start_feature_matcher();
}  // namespace vecto::core
