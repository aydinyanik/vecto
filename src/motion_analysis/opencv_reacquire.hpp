#pragma once
// Geometry-verified relocalisation of lost point tracks (private to src/motion_analysis).
#include "vecto/core/motion_analysis.hpp"
#include <opencv2/core.hpp>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vecto::motion_analysis {
// Live keyframes (descriptors + appearance template) of all running jobs never exceed this.
inline constexpr std::size_t kKeyframeBudget = 32ULL << 20;
// Bytes of keyframes currently alive (for budgets and tests).
[[nodiscard]] std::size_t keyframe_bytes() noexcept;
// Describes the feature at `position` on its last valid frame, before budget admission. Null
// when its neighbourhood has too few distinctive keypoints.
[[nodiscard]] std::shared_ptr<core::AnalysisKeyframe> build_keyframe(const core::ImagePixels&, core::Point position,
    core::TrackingExtent pattern);
// Admits a built keyframe into the shared keyframe budget and the memory ledger; false when
// either is full (the track then stays lost with AnalysisLoss::budget).
[[nodiscard]] bool admit_keyframe(core::AnalysisKeyframe&);
// ORB keypoints of one frame, detected per fixed source-frame tile on demand. A tile's
// keypoints depend only on its own pixels, so a lane's candidate set (the tiles its search
// crop covers, cut to the crop) never depends on which other lanes exist: a track relocalises
// identically alone or in any batch, while overlapping lanes share the detection work.
class FrameTiles final : public core::AnalysisFrameFeatures {
 public:
  explicit FrameTiles(const core::ImagePixels&);
  // Rebinds the tiles to `image`, the same frame passed again by the caller; false (keep
  // nothing) when its size or source frame differs.
  [[nodiscard]] bool rebind(const core::ImagePixels& image) noexcept;
  // The tiles `request`'s search crop covers (row-major tile indices, ascending).
  [[nodiscard]] std::vector<int> cover(const core::AnalysisReacquire&) const;
  // Detects one tile; distinct tiles may be detected concurrently.
  void detect(int tile);
  struct Tile final {
    bool detected{};
    std::vector<cv::Point2f> points; // keypoint positions, source px (pixel centres at +.5)
    cv::Mat descriptors;              // ORB, one row per point
  };
  [[nodiscard]] const Tile& tile(int index) const { return tiles_.at(std::size_t(index)); }
  [[nodiscard]] const core::ImagePixels& image() const noexcept { return *image_; }
 private:
  const core::ImagePixels* image_;
  std::optional<core::SourceFrameId> frame_;
  unsigned image_width_{}, image_height_{};
  int columns_{}, rows_{};
  std::vector<Tile> tiles_;
};
// Relocalises one lost feature on the tiles' frame (its covered tiles must be detected); an
// invalid match keeps it lost.
[[nodiscard]] core::AnalysisMatch reacquire_feature(const FrameTiles&, const core::AnalysisReacquire&);
// The pattern half extents a keyframe was built with (a relocalised match's pattern).
[[nodiscard]] cv::Size keyframe_half(const core::AnalysisKeyframe&) noexcept;
[[nodiscard]] std::string reacquire_provenance();
} // namespace vecto::motion_analysis
