#pragma once
// Learned dense matcher (motion-tracking.md 4.12): RoMa v2 reads two frames and returns, for every cell
// of a fixed grid over the first frame, where it lies in the second (and the reverse), how sure it is
// that the cell is visible in both, and the match's precision. Dense Point Cloud triangulates these
// matches from the solved cameras. The application installs the provider; the model runs in
// vecto-depth-worker, never inside Vecto.
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace vecto::core {
// The model's fixed input and output grid: frames are scaled (not cropped) to this square.
inline constexpr std::uint32_t kDenseMatcherSide = 640;
inline constexpr std::size_t kDenseMatcherCells = std::size_t(kDenseMatcherSide) * kDenseMatcherSide;

// One frame: sRGB bytes, three per pixel, kDenseMatcherSide x kDenseMatcherSide.
struct DenseMatcherFrame final {
  std::vector<std::uint8_t> rgb;
};

// The matches between frames A and B, row-major over the grid.
struct DenseMatchField final {
  // Per cell of A: its position in B, normalised to [-1, 1] (pixel = (w + 1) / 2 * size); and the reverse.
  std::vector<float> warp_ab, warp_ba;  // two values per cell
  std::vector<float> overlap_ab;        // 0..1: the cell is seen in both frames
  // The 2 x 2 precision of each A -> B match (p00, p10, p11) in grid pixels of B: its inverse is the
  // match's covariance.
  std::vector<float> precision_ab;      // three values per cell
};

// One running model. All calls may block and throw std::runtime_error on failure.
class DenseMatcher {
 public:
  virtual ~DenseMatcher() = default;
  [[nodiscard]] virtual DenseMatchField match(const DenseMatcherFrame& a, const DenseMatcherFrame& b) = 0;
  // "GPU" or "CPU"; may change after a failed GPU run.
  [[nodiscard]] virtual std::string device() const = 0;
  // Ends the model from another thread: a blocked match() throws promptly.
  virtual void cancel() noexcept = 0;
};

struct DenseMatcherProvider final {
  std::function<bool()> installed;
  std::function<std::unique_ptr<DenseMatcher>()> start;
};

// Installed by the application whenever the AI folder changes.
void install_dense_matcher(DenseMatcherProvider);
[[nodiscard]] bool dense_matcher_installed();
// A new model process; null when no dense matcher is installed.
[[nodiscard]] std::unique_ptr<DenseMatcher> start_dense_matcher();
}  // namespace vecto::core
