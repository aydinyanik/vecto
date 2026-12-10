#pragma once
// Dense Point Cloud (TRACK-005; motion-tracking.md 4.12): a keyframe's depth by matching it directly
// against other solved frames. For every grid pixel the depths of a range are tried along the pixel's
// viewing ray; at each depth the pixel's surroundings are compared with where that 3-D point falls
// in the other frames (ZNCC of a small patch, warped as a surface facing the keyframe would be).
// Distant frames give wide baselines without following pixels frame to frame, which drifts: this is
// what measures surfaces far ahead of a camera that walks towards them.
#include "vecto/core/optical_flow_estimation.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace vecto::core {
struct CameraSolve;

struct DenseMatchSource final {
  std::shared_ptr<const OpticalFlowLuma> luma;
  std::uint32_t camera{};  // index into CameraSolve::cameras
};

struct DenseMatchRequest final {
  const CameraSolve* solve{};
  std::shared_ptr<const OpticalFlowLuma> luma;  // the keyframe, analysis size
  std::uint32_t camera{};
  std::vector<DenseMatchSource> sources;        // at least two
  double scale_x{1}, scale_y{1};                // source px per analysis px
  // The grid: node (column, row) is the analysis pixel (step + column * step, step + row * step).
  std::uint32_t step{2}, columns{}, rows{};
  double near{}, far{};                         // the depth range tried, in the keyframe's camera
  double min_angle{2};                          // degrees between the keyframe's ray and a matching frame's
};

// A node's measured point; depth 0 where nothing matched well enough.
struct DenseMatch final {
  std::array<float, 3> position{};  // solver world
  float depth{};                    // in the keyframe's camera
  float angle{};                    // widest angle to a frame that matched, degrees
};

// Whether analysis pixel (x, y) has texture of its own to measure: the patch samples about as bright
// as the pixel deviate enough. Smooth sky does not: optical flow there only interpolates its
// surroundings, and matching it finds any depth.
[[nodiscard]] bool dense_pixel_textured(const OpticalFlowLuma& luma, std::uint32_t x, std::uint32_t y);

// Row-major, columns x rows. Runs on the work pool.
[[nodiscard]] std::vector<DenseMatch> match_keyframe(const DenseMatchRequest& request);
}  // namespace vecto::core
