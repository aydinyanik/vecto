#pragma once
// Joins the temporal windows of the Depth (AI) model into one consistent sequence.
// Each window after the first reuses key frames of the previous window as its first
// inputs. Those shared frames give the scale and shift that aligns the new window and
// an 8-frame blend across the join, so depth does not jump at window boundaries.
#include <array>
#include <cstddef>
#include <vector>

namespace vecto::application {
inline constexpr std::size_t kDepthAiWindowFrames = 32;
inline constexpr std::size_t kDepthAiOverlapFrames = 10;
inline constexpr std::size_t kDepthAiBlendFrames = 8;
inline constexpr std::size_t kDepthAiAlignFrames = kDepthAiOverlapFrames - kDepthAiBlendFrames;
inline constexpr std::size_t kDepthAiStepFrames = kDepthAiWindowFrames - kDepthAiOverlapFrames;
// Positions in the previous window that feed the first inputs of the next window.
inline constexpr std::array<std::size_t, kDepthAiOverlapFrames> kDepthAiKeyFrames{0, 12, 24, 25, 26, 27, 28, 29, 30, 31};

using DepthAiFrame = std::vector<float>;

// The scale and shift that best map `prediction` onto `target` (least squares).
struct DepthAiAlignment final {
  double scale{1}, shift{};
};
[[nodiscard]] DepthAiAlignment depth_ai_alignment(const std::vector<const DepthAiFrame*>& prediction,
                                                  const std::vector<const DepthAiFrame*>& target);

class DepthAiStitcher final {
 public:
  // Takes one window of kDepthAiWindowFrames raw frames and returns the frames that are
  // now final, in order. The last kDepthAiBlendFrames stay open for the next join.
  [[nodiscard]] std::vector<DepthAiFrame> add_window(std::vector<DepthAiFrame> window);
  // The frames still open after the last window.
  [[nodiscard]] std::vector<DepthAiFrame> finish();

 private:
  std::vector<DepthAiFrame> open_;
  std::vector<DepthAiFrame> reference_;
};
} // namespace vecto::application
