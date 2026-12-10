#pragma once
// Dense Point Cloud (TRACK-005; motion-tracking.md 4.12): a keyframe's depth from the multi-view
// depth model (multi_view_depth.hpp) instead of following and matching pixels. The model reads the
// keyframe with a few solved frames around it and returns a depth map in its own units; the map is
// scaled to the camera solve by the solve's landmarks seen on the keyframe, then every grid pixel is
// placed along its viewing ray of the solved camera. Pixels the model is not confident about (sky,
// surfaces it could not see) stay unmeasured.
#include "dense_cloud_match.hpp"
#include "vecto/core/multi_view_depth.hpp"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace vecto::core {
struct CameraSolve;

// Model confidence below this is not a measurement: sky comes out at 1.0, measured ground at 1.1-2.
inline constexpr float kLearnedMinConfidence = 1.1f;

struct LearnedDepthRequest final {
  const CameraSolve* solve{};
  std::uint32_t camera{};                       // the keyframe's solved camera
  const MultiViewDepthResult* result{};         // the model's output for the keyframe
  double source_width{}, source_height{};       // the footage, px
  double scale_x{1}, scale_y{1};                // source px per analysis px
  // The grid: node (column, row) is the analysis pixel (step + column * step, step + row * step).
  std::uint32_t step{2}, columns{}, rows{};
  std::vector<std::uint32_t> companions;        // solved cameras of the window's other frames
  double min_angle{2};                          // degrees between the keyframe's ray and a companion's
};

struct LearnedDepth final {
  std::vector<DenseMatch> nodes;  // row-major, columns x rows; depth 0 where nothing was measured
  double scale{};                 // solver units per model unit; 0 when the keyframe could not be scaled
  std::size_t landmarks{};        // landmarks that set the scale
  double spread{};                // median relative disagreement of those landmarks with the scale
};

// Runs on the work pool.
[[nodiscard]] LearnedDepth measure_learned_keyframe(const LearnedDepthRequest& request);
}  // namespace vecto::core
