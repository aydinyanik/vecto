#pragma once
// Dense Point Cloud (TRACK-005; motion-tracking.md 4.12): a keyframe's depth from the learned dense
// matcher (dense_matcher.hpp, RoMa v2). The keyframe is matched against a few solved frames around
// it; every grid pixel's match is triangulated from the two solved cameras through the solved lens.
// A match counts when the matcher sees the pixel in both frames, the reverse match returns to it, its
// predicted uncertainty is small, the rays open Min Angle and the point reprojects into both frames.
// Depths from different partners must agree; the agreeing ones are averaged by their precision.
#include "dense_cloud_match.hpp"
#include "vecto/core/dense_matcher.hpp"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace vecto::core {
struct CameraSolve;

struct MatchedDepthPartner final {
  std::uint32_t camera{};                       // its solved camera
  const DenseMatcherFrame* frame{};
};

struct MatchedDepthRequest final {
  const CameraSolve* solve{};
  std::uint32_t camera{};                       // the keyframe's solved camera
  const DenseMatcherFrame* frame{};             // the keyframe
  std::vector<MatchedDepthPartner> partners;    // at least two
  double source_width{}, source_height{};       // the footage, px
  double scale_x{1}, scale_y{1};                // source px per analysis px
  // The grid: node (column, row) is the analysis pixel (step + column * step, step + row * step).
  std::uint32_t step{2}, columns{}, rows{};
  double min_angle{2};                          // degrees between the two cameras' rays
};

struct MatchedDepth final {
  std::vector<DenseMatch> nodes;  // row-major, columns x rows; depth 0 where nothing was measured
  std::size_t pairs{};            // pairs matched
};

// The matcher's partners of keyframe `frame` (solved camera `camera`): frames that still see at least
// half of the landmarks the keyframe sees (the matcher needs the views to overlap: on the fast dune
// flight 8 % of the depth was 70-110 frames, and most of the view had changed), one each way with the
// camera travel nearest 8 % of `typical` (the keyframe's median landmark depth) and a third nearest 13 %.
// `camera_of_frame` maps frames to solved cameras (-1 none); `seen` lists each camera's landmark tracks
// (sorted).
[[nodiscard]] std::vector<std::size_t> matcher_partners(const CameraSolve& solve, const std::vector<std::int32_t>& camera_of_frame,
    std::size_t frame, std::uint32_t camera, double typical, const std::vector<std::vector<std::uint32_t>>& seen);

// One matcher call per partner; the geometry runs on the work pool. Throws what the matcher throws.
[[nodiscard]] MatchedDepth measure_matched_keyframe(const MatchedDepthRequest& request, DenseMatcher& matcher);

// sRGB bytes resized (bilinear) from `width` x `height` to `target_width` x `target_height`.
[[nodiscard]] std::vector<std::uint8_t> resize_rgb(const std::vector<std::uint8_t>& rgb, std::uint32_t width,
    std::uint32_t height, std::uint32_t target_width, std::uint32_t target_height);
}  // namespace vecto::core
