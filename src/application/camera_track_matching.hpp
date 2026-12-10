#pragma once
// Camera Track's learned front end (motion-tracking.md 4.13). With a feature matcher installed,
// every few decoded frames (about 15 per second) are matched frames: ALIKED finds their keypoints,
// LightGlue matches each one against a window of earlier matched frames, and a robust epipolar
// check verifies every pair. The verified matches join into long tracks that survive view changes
// the frame-to-frame tracker loses. The strongest keypoints of a matched frame are tracked by the
// point tracker across the frames up to the next matched frame, so every frame gets observations.
#include "vecto/core/feature_matcher.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <stop_token>
#include <vector>

namespace vecto::core {
class MotionAnalyzer;

// Verified matches of two matched frames (indices into the matched frames, first < second):
// keypoint pairs (index in first, index in second).
struct FeaturePairMatches final {
  std::uint32_t first{}, second{};
  std::vector<std::array<std::uint32_t, 2>> matches;
};
// One track: (matched frame, keypoint) entries, matched frames strictly increasing.
using FeatureTrack = std::vector<std::array<std::uint32_t, 2>>;

// Joins pair matches into tracks (union of matched keypoints). Pairs are taken in the given order;
// a match that would put two keypoints of one frame into a track is skipped. `keypoints`: the
// keypoint count of every matched frame. Tracks seen on fewer than `min_frames` frames are dropped.
[[nodiscard]] std::vector<FeatureTrack> join_feature_tracks(std::span<const std::uint32_t> keypoints,
                                                            std::span<const FeaturePairMatches> pairs, std::size_t min_frames);

// The matches of `pairs` (in their order) that third frames confirm: a match a-b is kept when at least
// `confirmations` frames matched to both lead from a to the same b (a pair with fewer such frames
// needs all of them). Dune clip, 2026-11-30 (out/tracker-bench/solver/STATUS.md "Track budget"):
// unconfirmed matches (along the epipolar line to a similar feature) glue two features into one
// track: 37 % of the budgeted tracks were off the reference cameras by more than 6 px, 16 % with 3
// confirmations, at 98 % of the observations.
[[nodiscard]] std::vector<FeaturePairMatches> confirmed_feature_matches(std::span<const std::uint32_t> keypoints,
                                                                        std::span<const FeaturePairMatches> pairs,
                                                                        std::size_t confirmations);

// The tracks the solve reads: longest first (`seeded` tracks first among equal lengths: their samples
// on the frames between matched frames place those cameras), each kept while one of its matched
// frames holds fewer than `per_frame` kept tracks (bounds the solve's size; long tracks carry the
// geometry).
[[nodiscard]] std::vector<FeatureTrack> budget_feature_tracks(std::vector<FeatureTrack> tracks, std::size_t frames,
                                                              std::size_t per_frame,
                                                              const std::function<bool(const FeatureTrack&)>& seeded = {});

// VECTO_CAMERA_MATCH_DUMP=<folder>: writes matched frame `frame`'s keypoints (source px, pixel centres
// at +0.5) as keypoints-<frame>.txt; the verified pairs go to pairs.txt when matching finishes.
void dump_camera_keypoints(std::size_t frame, std::span<const float> positions);

// Decoded frames between matched frames for a source of this frame duration (seconds).
[[nodiscard]] std::uint32_t camera_match_step(double frame_seconds) noexcept;
// The earlier matched frames each matched frame is matched against (offsets, ascending).
[[nodiscard]] std::span<const std::uint32_t> camera_match_offsets() noexcept;
// Keypoints per matched frame, the extractor's frame width (source width above it is reduced),
// and the epipolar threshold of the pair check in source px.
inline constexpr std::uint32_t kCameraMatchKeypoints = 2048;
inline constexpr std::uint32_t kCameraMatchWidth = 1280;
inline constexpr double kCameraMatchEpipolarPx = 1.5;
// Extractor and matcher processes per run (two of each).
inline constexpr int kCameraMatchProcesses = 2;
// A track must be matched on at least this many matched frames.
inline constexpr std::size_t kCameraMatchMinFrames = 3;
// Third frames that must confirm a match before it joins tracks.
inline constexpr std::size_t kCameraMatchConfirmations = 3;

// The matching side of the front end: model processes (one thread each) match each added frame
// against the window of earlier ones while the caller decodes and tracks. A frame's window ends at
// its first weak pair.
class CameraFeatureMatching final {
 public:
  // `analyzer` verifies pairs (epipolar_inliers is const and may run beside the caller's tracking).
  CameraFeatureMatching(std::vector<std::unique_ptr<FeatureMatcher>> matchers, const MotionAnalyzer& analyzer);
  ~CameraFeatureMatching();
  CameraFeatureMatching(const CameraFeatureMatching&) = delete;
  CameraFeatureMatching& operator=(const CameraFeatureMatching&) = delete;

  struct Progress final {
    std::size_t frames_done{}, frames{}, pairs{};
  };
  // Queues the next matched frame (0, 1, 2, ... in order). Positions are source px.
  void add(std::shared_ptr<const FeatureSet> features);
  // Waits for every queued frame (reporting progress every quarter second) and joins the tracks
  // from the confirmed matches. Throws a matching thread's failure.
  [[nodiscard]] std::vector<FeatureTrack> finish(std::stop_token, const std::function<void(const Progress&)>& progress = {});
  // Ends the model processes; a blocked finish() then throws.
  void cancel() noexcept;
  [[nodiscard]] Progress progress() const;
  // Seconds the matchers spent matching and verifying (summed over processes).
  [[nodiscard]] double seconds() const;

 private:
  struct State;
  std::shared_ptr<State> state_;
};
} // namespace vecto::core
