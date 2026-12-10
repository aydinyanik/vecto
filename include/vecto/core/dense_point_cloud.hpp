#pragma once
// Dense Point Cloud (TRACK-005; motion-tracking.md 4.12): the surfaces a solved camera saw, measured
// from that camera. Pixels of a regular grid on evenly spread keyframes are followed through dense
// optical flow between neighbouring frames, and each path is triangulated from every solved frame it
// crosses. A point is kept only when the frames agree on it and its viewing rays open far enough, so
// areas without parallax stay empty instead of receiving a guessed depth.
#include "vecto/core/dense_cloud_settings.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stop_token>
#include <vector>

namespace vecto::core {
struct CameraSolve;
struct OpticalFlowLuma;
class MultiViewDepthEstimator;
class DenseMatcher;

// The analysis image of a source: `density`'s longer side (540 / 720 / 1080 px), never enlarged.
[[nodiscard]] std::array<std::uint32_t, 2> dense_cloud_analysis_size(std::uint32_t source_width,
    std::uint32_t source_height, DenseCloudDensity density) noexcept;

// One decoded frame at the analysis size.
struct DenseCloudFrame final {
  std::shared_ptr<const OpticalFlowLuma> luma;
  std::vector<std::uint8_t> rgb; // sRGB bytes, three per pixel; needed only where wants_color()
  // Auto Masks on a keyframe (nonzero: masked; empty: none): its masked grid pixels are not measured.
  std::vector<std::uint8_t> masked;
};

struct DenseCloudPoint final {
  std::array<float, 3> position{};      // solver world
  std::array<float, 3> normal{};        // unit surface normal facing its keyframe's camera, solver world
  float spacing{};                      // distance to its grid neighbours at its depth, solver units
  std::array<std::uint8_t, 3> color{};  // sRGB
  float angle{};                        // widest angle between its viewing rays, degrees
  std::uint32_t camera{};               // the solved camera (CameraSolve::cameras) of its keyframe
};

struct DenseCloudStats final {
  std::size_t frames{}, keyframes{};
  std::size_t paths{};        // grid pixels followed, over all keyframes
  std::size_t measured{};     // paths that passed the reprojection and angle tests
  std::size_t matched{};      // grid pixels measured by matching the keyframe against distant frames
  std::size_t learned{};      // grid pixels measured by the multi-view depth model
  std::size_t model_matched{};  // grid pixels measured by the learned dense matcher
  std::size_t unscaled{};     // keyframes left out: too few landmarks agreed on the model's scale
  std::size_t confirmed{};    // measured points that neighbouring keyframes measured too
  std::size_t points{};       // after merging overlapping keyframes
};

struct DenseCloud final {
  std::vector<DenseCloudPoint> points;
  DenseCloudStats stats;
};

// Streaming reconstruction: construct with the source PTS of every frame of the range in order, then
// add() those frames in the same order and finish(). Frames without a solved camera carry paths
// across but are never triangulated from. Throws std::runtime_error when the solve has no depth or
// no flow estimator is installed.
class DenseCloudBuilder final {
 public:
  DenseCloudBuilder(std::shared_ptr<const CameraSolve> solve, std::vector<std::int64_t> frame_pts,
      std::uint32_t source_width, std::uint32_t source_height, DenseCloudSettings settings);
  ~DenseCloudBuilder();
  DenseCloudBuilder(const DenseCloudBuilder&) = delete;
  DenseCloudBuilder& operator=(const DenseCloudBuilder&) = delete;

  [[nodiscard]] std::size_t frames() const noexcept;
  [[nodiscard]] std::array<std::uint32_t, 2> analysis_size() const noexcept;
  // Measure depth with the multi-view depth model instead of following and matching pixels. Call it
  // before the first add(); the builder then needs the colour of the frames the model reads.
  void use_learned_depth(std::shared_ptr<MultiViewDepthEstimator> model);
  // Measure depth by matching keyframes with the learned dense matcher and triangulating from the
  // solved cameras (preferred over use_learned_depth()). Call it before the first add().
  void use_dense_matcher(std::shared_ptr<DenseMatcher> matcher);
  // Whether frame `index` needs its colour: a keyframe, whose pixels colour its points, or a frame the
  // multi-view depth model reads.
  [[nodiscard]] bool wants_color(std::size_t index) const noexcept;
  // Whether frame `index` is a keyframe (the only frames whose masks the builder reads).
  [[nodiscard]] bool keyframe(std::size_t index) const noexcept;
  // The next frame of the range. A requested stop leaves the builder unusable.
  void add(DenseCloudFrame frame, std::stop_token stop = {});
  // Measures (matching, or the model) and fuses the keyframes; a requested stop ends it between
  // keyframes with what is merged so far.
  [[nodiscard]] DenseCloud finish(std::stop_token stop = {});

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace vecto::core
