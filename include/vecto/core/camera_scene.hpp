#pragma once
// Scene alignment of a Motion Tracker's camera solve (TRACK-003 T3b; motion-tracking.md 4.9, 11.3).
//
// The accepted solve lives in its own solver world (an arbitrary gauge). The scene frame places that
// world in the artboard's 3-D space (X right, Y down, Z away from the default viewer) as one proper
// similarity, applied coherently to the solved cameras and the landmarks; observations are never
// touched:  A = scale * R * X + origin.
//
// The alignment is authored intent of the tracker (`MotionTrackerIntent::scene`): the landmarks the
// user picked, never a baked transform. The frame is derived from the current snapshot and those
// picks whenever it is needed, so a new solve of the same tracks (Auto or Refine) is aligned the same
// way. Alignment is a structural scene setting, not an animated property: a per-frame change of the
// frame would move the whole reconstruction (camera and landmarks) against the plate it was solved
// from, so it is edited by explicit commands with one undo step each.
//
//   - Ground (Set Ground / Origin; a camera with depth): the origin landmark, the X-direction
//     landmark and a third ground landmark. X runs from the origin toward the X landmark; the three
//     landmarks span the ground plane, which becomes the artboard's XZ plane with up = -Y, on the
//     side of the cameras (a camera looks down on the ground it stands on).
//   - Directions (a rotation-only camera): Up and Forward landmarks (directions). Forward becomes +Z
//     (level); Up is the part of the Up direction square to Forward, -Y. The camera stays where the
//     default frame put it: a rotation-only solve has no positions to move.
//   - Set Origin Here: one landmark is the origin (position only); the orientation stays.
//   - Known distance: two landmarks are `distance` artboard units apart (the document's length units;
//     physical scale), scaling the scene about its origin landmark; without an origin pick, about the
//     reference camera (which keeps its default position).
//
// Without a known distance the scale stays the default frame's (the median landmark depth appears at
// about 1:1 on the plate). The scene origin sits on `anchor` (the artboard's centre at Z = 0 when the
// origin was picked); without an origin pick the reference camera keeps its default position.
// A pick that is not a landmark of the current solve (a new solve rejected it) leaves that part of
// the alignment out with a note, never a different landmark.
#include "vecto/core/camera_solve.hpp"
#include "vecto/core/document_value_types.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace vecto::core {
// An artboard-space 3-D point (x, y, z).
using ScenePoint = std::array<double, 3>;

enum class SceneOrientation : std::uint8_t { none, ground, directions };
[[nodiscard]] std::string_view scene_orientation_name(SceneOrientation) noexcept;
[[nodiscard]] std::optional<SceneOrientation> scene_orientation_of_name(std::string_view) noexcept;

struct CameraSceneAlignment final {
  SceneOrientation orientation{SceneOrientation::none};
  Uuid origin;                  // the scene origin's landmark (ground picks or Set Origin Here); empty: none
  Uuid basis;                   // ground: the origin pick the X direction runs from (Set Origin Here keeps it)
  Uuid axis;                    // ground: the X-direction landmark; directions: Forward
  Uuid plane;                   // ground: the third ground landmark; directions: Up
  Uuid distance_a, distance_b;  // Set Known Distance: the two landmarks
  double distance{};            // their distance, artboard units (px); 0: no known distance
  Point anchor{};               // the artboard point (Z = 0) the scene origin sits on
  friend bool operator==(const CameraSceneAlignment&, const CameraSceneAlignment&) = default;
};
[[nodiscard]] bool valid_camera_scene_alignment(const CameraSceneAlignment&) noexcept;
// Copies: the picks follow the copied tracker's renewed tracks.
void remap_camera_scene_alignment(CameraSceneAlignment&, const std::unordered_map<Uuid, Uuid>& renewed);

// The solve placed in the artboard: A = scale * R X + origin (R row-major, a proper rotation).
struct SceneFrame final {
  std::array<double, 9> rotation{1, 0, 0, 0, 1, 0, 0, 0, 1};
  double scale{1};
  std::array<double, 3> origin{};
  SceneOrientation orientation{SceneOrientation::none};  // what was applied
  bool origin_picked{}, scaled{};
  ScenePoint anchor{};  // where the origin landmark sits (origin_picked)
  // Ground: the ground plane's height (Y), through the ground picks; Set Origin Here never moves it.
  std::optional<double> ground;
  std::string note;  // a pick the current solve cannot use (shown with the solve's status)
};
// The frame of `solve` under `alignment`; the default frame (CameraSolve::scene_scale/scene_origin)
// where nothing applies.
[[nodiscard]] SceneFrame camera_scene_frame(const CameraSolve&, const CameraSceneAlignment&);
[[nodiscard]] ScenePoint scene_point(const SceneFrame&, const std::array<double, 3>& world) noexcept;
// A solver-world direction in artboard axes (unit length).
[[nodiscard]] std::array<double, 3> scene_direction(const SceneFrame&, const std::array<double, 3>& world) noexcept;
// A camera in the aligned scene: its centre and its camera -> artboard rotation (row-major; columns
// are the camera's right, down and forward axes). The plate's roll on the artboard is not included.
struct SceneCamera final {
  ScenePoint center;
  std::array<double, 9> to_world{1, 0, 0, 0, 1, 0, 0, 0, 1};
};
[[nodiscard]] SceneCamera scene_camera(const SceneFrame&, const SolvedCamera&) noexcept;
// A track's point in the aligned scene: its landmark, or (rotation-only) the point at `distance`
// artboard units along its direction from the camera. None when the solve has no such landmark.
[[nodiscard]] std::optional<ScenePoint> scene_landmark(const CameraSolve&, const SceneFrame&, Uuid track, double distance);

// The alignment the picks give, validated against the solve (a published camera with depth for
// ground picks and known distances, a rotation-only camera for direction picks; distinct landmarks,
// the ground picks not collinear, the directions not parallel). None with `problem` set otherwise.
[[nodiscard]] std::optional<CameraSceneAlignment> scene_ground_alignment(const CameraSolve&, CameraSceneAlignment base, Uuid origin, Uuid axis,
                                                                        Uuid plane, Point anchor, std::string& problem);
[[nodiscard]] std::optional<CameraSceneAlignment> scene_direction_alignment(const CameraSolve&, CameraSceneAlignment base, Uuid up,
                                                                           Uuid forward, std::string& problem);
[[nodiscard]] std::optional<CameraSceneAlignment> scene_origin_alignment(const CameraSolve&, CameraSceneAlignment base, Uuid origin,
                                                                        Point anchor, std::string& problem);
[[nodiscard]] std::optional<CameraSceneAlignment> scene_distance_alignment(const CameraSolve&, CameraSceneAlignment base, Uuid a, Uuid b,
                                                                          double distance, std::string& problem);
// The current distance of two landmarks in the aligned scene (artboard units), or none.
[[nodiscard]] std::optional<double> scene_landmark_distance(const CameraSolve&, const SceneFrame&, Uuid a, Uuid b);
// Why the solve cannot be aligned or placed in (empty: it can): no solve, an outcome without a
// published camera (Ambiguous, Insufficient), or (depth = true) a rotation-only camera.
[[nodiscard]] std::string scene_unusable_reason(const CameraSolve*, bool depth);

// Placement (spec 4.9 steps 9-11): a card's orientation as a local -> artboard rotation (row-major,
// columns = the card's X, Y and normal). Ground: lying on the aligned ground with its top away from
// the camera at `eye`. Upright: standing, facing the camera (its normal level when the ground is
// known, else parallel to the camera's image plane).
[[nodiscard]] std::array<double, 9> scene_card_on_ground(ScenePoint eye, ScenePoint at) noexcept;
[[nodiscard]] std::array<double, 9> scene_card_facing(const SceneCamera&, ScenePoint at, bool level) noexcept;
// The ground point (aligned scene: the plane Y = `ground_y`) seen through raw source pixel `source`
// by `camera` (lens: the solve's), or none (above the horizon, behind the camera, outside the lens).
[[nodiscard]] std::optional<ScenePoint> scene_ground_point(const CameraSolve&, const SceneFrame&, const SolvedCamera&, Point source,
                                                             double ground_y) noexcept;
// The ground plane's height in the aligned scene (the plane through the ground picks), when ground
// picks applied; an origin off the ground (Set Origin Here) does not change it.
[[nodiscard]] std::optional<double> scene_ground_height(const SceneFrame&) noexcept;
} // namespace vecto::core
