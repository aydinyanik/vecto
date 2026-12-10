#pragma once
// Dense Point Cloud job (TRACK-005; motion-tracking.md 4.12): one background job on the tracking lane
// that decodes every frame of the solved range once at full resolution, feeds the frames to the
// reconstruction (dense_point_cloud.hpp) and writes the measured points as a Gaussian Splat capture
// in the scene's artboard space. The worker reads an immutable request snapshot; the commands accept
// the result only while the tracker still holds the very same solve (stale results are rejected).
#include "vecto/core/camera_scene.hpp"
#include "vecto/core/dense_point_cloud.hpp"
#include "vecto/core/motion_tracking.hpp"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <stop_token>
#include <string>

namespace vecto::core {
class VideoFrameSource;
class TrackingAutoMaskProducer;

struct DenseCloudRequest final {
  Uuid tracker;
  Uuid footage;
  // The accepted solve at launch, shared with the tracker (never copied).
  std::shared_ptr<const CameraSolve> solve;
  // The footage the solve was tracked on: every decoded frame must still match it.
  TrackingSourceIdentity source;
  // Source PTS at source time zero (TrackingFrameTable::origin_pts): places the first solved frame.
  std::int64_t origin_pts{};
  std::shared_ptr<VideoFrameSource> reader_source;
  DenseCloudSettings settings;
  // Where the solve sits on the artboard at launch (camera_scene_frame): the points are written there.
  SceneFrame scene;
  // The saved document's Bakes folder: the capture is written into it.
  std::filesystem::path folder;
  // Auto Masks of the tracker (null: off): keyframe pixels they mask are not measured.
  std::shared_ptr<TrackingAutoMaskProducer> auto_masks;
};

// Seconds the job spent decoding the footage, reducing frames to the analysis size, following the
// paths through the flow, measuring and merging the points, and writing the capture.
struct DenseCloudTiming final {
  double decode{}, reduce{}, follow{}, measure{}, write{};
};

struct DenseCloudSnapshot final {
  bool finished{};
  bool stopped{};
  std::string stage;      // "Reconstructing points", "Measuring points", "Writing the point cloud"
  double fraction{};      // 0..1 of the whole job
  std::size_t frames{};   // frames reconstructed so far
  std::size_t total{};    // frames of the solved range
  std::string error;
  // Results of a finished job without an error: the written capture and what was measured.
  std::filesystem::path file;
  DenseCloudStats stats;
  DenseCloudTiming timing;
};

class DenseCloudJob final {
 public:
  explicit DenseCloudJob(DenseCloudRequest);
  ~DenseCloudJob();
  DenseCloudJob(const DenseCloudJob&) = delete;
  DenseCloudJob& operator=(const DenseCloudJob&) = delete;

  void stop() noexcept;
  [[nodiscard]] DenseCloudSnapshot snapshot() const;
  [[nodiscard]] const DenseCloudRequest& request() const noexcept { return request_; }

 private:
  struct State;
  DenseCloudRequest request_;
  std::shared_ptr<State> state_;
};
}  // namespace vecto::core
