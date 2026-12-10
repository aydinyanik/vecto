#pragma once
// The solved camera on an evaluated frame (TRACK-003 T3a-1/T3b; motion-tracking.md 12.3).
//
// At a frame's centre time the camera is the one of the source frame the footage shows (its frame
// identity): frame A's camera, slerped toward frame B's across an interpolated retime frame. A
// motion probe inside the frame's shutter (TrackFrame::shutter, temporal_track_sample.hpp) keeps
// that identity and moves the camera along its path through the solved cameras of consecutive
// decoded frames: the centre by the change of a Catmull-Rom path through the neighbouring centres,
// the rotation by the change of the quaternion interpolation between them, both from the centre's
// continuous position to the tap's. One snapshot supplies the pose and the intrinsics together.
// Taps never cross an unsolved frame, the end of the tracked interval, a cut or a held plate (they
// hold the centre's camera there), and the centre tap equals the frame-identity camera exactly.
#include "vecto/core/camera_solve.hpp"
#include "vecto/core/document_value_types.hpp"
#include <array>
#include <optional>
#include <string>

namespace vecto::core {
struct MotionTrackerIntent;
struct TrackFrame;
struct TrackingFrameTable;

struct SolvedCameraNow final {
  SolvedCamera camera;
  std::array<double, 3> hint{};  // the rotation channels' continuity hint (the solve's unwrapped Euler angles)
  bool held{};                   // Hold: the nearest solved frame (this frame has no camera)
};
// None when the frame shows no solved source frame (and `hold` is off or the solve has no camera).
[[nodiscard]] std::optional<SolvedCameraNow> solved_camera_now(const CameraSolve&, const TrackingFrameTable&, const TrackFrame&, bool hold);
// Use Solved Point (syntheyes-gap row 26): the track's landmark reprojected through `camera` (raw
// source px; valid where the track is lost, occluded or off the frame; a rotation-only solve's
// direction projects the same way), or none (no landmark, behind the camera or outside the lens).
[[nodiscard]] std::optional<Point> solved_track_point(const CameraSolve&, const SolvedCamera&, Uuid track);
// Use Solved Point on the frame `frame` describes (TrackConstraintLookup::frame_of): `track`'s
// reprojected landmark, or none with `note` saying why the tracked sample is followed instead.
[[nodiscard]] std::optional<Point> solved_track_source(const MotionTrackerIntent&, const TrackFrame&, Uuid track, bool hold, std::string& note);
// Quaternion product a * b (w, x, y, z).
[[nodiscard]] std::array<double, 4> solved_quaternion_product(const std::array<double, 4>& a, const std::array<double, 4>& b) noexcept;
} // namespace vecto::core
