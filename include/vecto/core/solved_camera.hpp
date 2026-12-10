#pragma once
// The Solved Camera (TRACK-003 T3a-1; motion-tracking.md 6.3, 11.3, 12.1, 12.3): a native camera
// object driven by a Motion Tracker's accepted camera solve through an ordinary graph tag
//
//   Solved Camera Sample (tracker, Hold) ── Position X/Y/Z, Rotation X/Y/Z, Focal Length, Shift X/Y ──→ Write
//
// The Write publishes the camera's Position X/Y/Z, Rotation X/Y/Z, Focal Length and Shift X/Y for
// the frame the plate shows (spec 12.3: the same decoded frame identity as the footage; across an
// interpolated retime frame the pose moves toward frame B coherently). Nothing is baked: the
// camera's authored values stay its own; where the solve has no camera (Hold off, an unsolved
// frame) or its outcome publishes none, the sample passes the camera's own sampled (pre-graph)
// values through with Valid off. The conversion (solver world -> artboard space) is explicit:
//   - the scene frame A = scale * R X + origin places the solve in the artboard (the default frame
//     A = scene_scale * X + scene_origin until the tracker's scene alignment applies, camera_scene.hpp);
//   - the camera's view space equals the solver's camera space (x right, y down, z forward), rolled
//     by the footage's on-artboard rotation; the view is world_to_camera = Rz(roll) R;
//   - the footage's source -> artboard similarity (uniform scale s, rotation, offset) gives the
//     artboard-pixel focal length s * f and principal point; Focal Length and Shift X/Y invert the
//     native gate fit (camera_intrinsics) for the camera's own film gate, squeeze and overscan;
//   - the pose is expressed in the camera's parent space (rigid ancestry only) with its own origin.
// A footage placement that is not a similarity (non-uniform scale, shear) cannot carry a pinhole
// camera: a structural problem, not a loss.
#include "vecto/core/camera_intent.hpp"
#include "vecto/core/camera_scene.hpp"
#include "vecto/core/camera_solve.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/spatial.hpp"
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;
struct NodeGraphTag;
struct GraphWriteProperty;
struct GraphEvaluation;
struct GraphSolvedWrite;

inline constexpr std::string_view kSolvedCameraValid = "valid", kSolvedCameraError = "error";
// Output sockets in Write order, and the camera property each one drives. The lens sockets (TRACK-004)
// publish the solve's lens model and distortion terms (camera_intent.hpp: focal-normalised, so they
// equal the solve's; the tangential pair turns with the footage's on-artboard rotation). Lens Model
// is a text socket (a lens_model_id), every other one a number.
inline constexpr std::array<std::string_view, 15> kSolvedCameraSockets{
    "position_x", "position_y", "position_z", "rotation_x", "rotation_y", "rotation_z", "focal_length", "shift_x", "shift_y",
    "lens_model", "k1", "k2", "k3", "p1", "p2"};
inline constexpr std::array<std::string_view, 15> kSolvedCameraProperties{
    "transform.position.x", "transform.position.y", "transform.position.z", "transform.rotation.x", "transform.rotation.y",
    "transform.rotation", "camera.focal_length", "camera.horizontal_film_offset", "camera.vertical_film_offset",
    "camera.lens_model", "camera.distortion_k1", "camera.distortion_k2", "camera.distortion_k3", "camera.distortion_p1",
    "camera.distortion_p2"};
inline constexpr std::string_view kSolvedCameraLensModel = "lens_model";
[[nodiscard]] std::vector<GraphWriteProperty> graph_solved_camera_outputs();
// One rule for every edit path (motion-tracking.md 12.1, WRAP-A fix): a channel a Solved Camera graph shows solved on
// the evaluated frame (a GraphEvaluation::solved_writes entry that applies a solved camera) is never written, by the
// inspector, a key gesture or a canvas manipulation. In a mixed selection the edit applies to every other object and
// to the solved object's other channels. Null: an ordinary channel (also where the sample applies no camera).
[[nodiscard]] const GraphSolvedWrite* applied_solved_write(const GraphEvaluation&, const Uuid& owner, std::string_view property) noexcept;
// The status of an edit that skipped `property` of `owners` that way: "Solved Camera position is driven by the solve;
// skipped" (the channel family: position, rotation, focal length, film offset or lens).
[[nodiscard]] std::string solved_channels_skipped_text(const Document&, const std::vector<Uuid>& owners, std::string_view property);

// The footage's source pixels -> artboard pixels on a frame: p_art = scale * Rot(rotation) p + offset.
struct SolvedPlateMap final {
  double scale{1}, rotation{}; // rotation in radians (Y down: positive turns clockwise on screen)
  Point offset{};
};
// The map from three mapped source points (centre, centre + x, centre + y); none when the placement
// is not a similarity (relative tolerance 1e-6).
[[nodiscard]] std::optional<SolvedPlateMap> solved_plate_map(Point center, Point mapped_center, Point mapped_x, Point mapped_y) noexcept;
// The footage's local space -> its artboard's pixels: Document::world_matrix without the artboard's
// own placement on the workspace. The camera's film and the scene live in artboard pixels, so the
// plate map must not move with the artboard. None when the footage has no placement.
[[nodiscard]] std::optional<AffineTransform> solved_plate_placement(const Document&, const Uuid& footage) noexcept;
// The native camera values of one solved camera.
struct SolvedCameraPose final {
  double position_x{}, position_y{}, position_z{};
  double rotation_x{}, rotation_y{}, rotation_z{}; // degrees, the native X then Y then Z order
  double focal_length{35}, shift_x{}, shift_y{};   // mm, cm (the camera's own film gate)
  LensModelKind lens_model{LensModelKind::brown_conrady};
  double k1{}, k2{}, k3{}, p1{}, p2{};              // the camera's distortion terms (camera_intent.hpp)
  // A number socket's value (0 for Lens Model, a text socket: lens_model_id(lens_model)).
  [[nodiscard]] double value(std::string_view socket) const noexcept;
};
// One Solved Camera Sample's outputs for its frame.
struct SolvedCameraOutput final {
  SolvedCameraPose pose;
  bool valid{};
  double error{}; // the camera's RMS reprojection error on its frame, source px
  bool held{};    // Hold: the nearest solved frame's camera (this frame has none)
};
// `camera`: the solved camera; `lens`: the native camera's sampled lens (film gate, squeeze,
// overscan); `parent`: the camera's parent world matrix (null: the artboard); `origin`: the camera's
// own pivot (its scale must be 1); `near`: the continuity hint of the rotation channels (the solve's
// unwrapped `euler` on this frame; solved_euler), none: the principal angles. None with `problem` set
// when the conversion is impossible.
// `scene`: the solve's aligned scene frame (camera_scene.hpp; camera_scene_frame).
[[nodiscard]] std::optional<SolvedCameraPose> solved_camera_pose(const CameraSolve&, const SceneFrame& scene, const SolvedCamera& camera,
    const SolvedPlateMap& plate, const CameraIntent& lens, double artboard_width, double artboard_height, const SpatialMatrix* parent,
    SpatialPoint origin, std::string* problem = nullptr, const std::array<double, 3>* near = nullptr);
// The camera between two solved frames: rotation slerped, centre interpolated (fraction toward b).
[[nodiscard]] SolvedCamera solved_camera_between(const SolvedCamera& a, const SolvedCamera& b, double fraction) noexcept;
// A landmark (or a direction at the scene's unit distance) in artboard space, in the default frame
// (before scene alignment; camera_scene.hpp places it in the aligned scene).
[[nodiscard]] SpatialPoint solved_scene_point(const CameraSolve&, const std::array<double, 3>& world) noexcept;
// The default scene frame (until scene alignment, TRACK-003 T3b): the gauge camera (the solver world's
// identity pose at its origin: fixed by construction, also when the publication gate leaves its frame
// unsolved) becomes the artboard's front camera at the framing distance d = s * f (its plate pixel focal
// length), facing +Z from (W / 2, H / 2, -d), scaled so the median landmark depth `reference_depth`
// (camera_solve_reference_depth) lands on the artboard plane (Z = 0). Writes scene_scale and scene_origin.
void set_default_scene_frame(CameraSolve&, double reference_depth, const SolvedPlateMap& plate, double artboard_width, double artboard_height) noexcept;

// The Solved Camera graph tag a camera carries for `tracker` (recognised by its Solved Camera Sample).
[[nodiscard]] std::optional<NodeGraphTag> make_solved_camera_graph(const Document&, const Uuid& camera, const Uuid& tracker);
// The camera driven by `tracker`'s solve (the first object whose enabled graph reads it), or empty.
[[nodiscard]] Uuid solved_camera_of(const Document&, const Uuid& tracker);
// Whether a camera's enabled graphs write its lens (Lens Model and the distortion terms) from a Solved
// Camera Sample. A Solved Camera made before the lens sockets existed does not (TRACK-004): the tracker
// says how to get them (kSolvedCameraLensHint) rather than changing the user's graph.
[[nodiscard]] bool solved_camera_drives_lens(const Document&, const Uuid& camera);
inline constexpr std::string_view kSolvedCameraLensHint =
    "the Solved Camera does not drive its lens distortion (it predates lens support): delete it and solve again to make a new one, "
    "or connect its Lens Model and K1–P2 outputs";
} // namespace vecto::core
