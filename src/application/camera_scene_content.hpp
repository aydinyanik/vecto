#pragma once
// The 3-D content of a Motion Tracker's aligned scene (TRACK-003 T3b fix, review M3; camera_scene.hpp,
// motion-tracking.md 4.9): how big a placement starts on the plate, and how the content follows a
// change of the alignment.
//
// An alignment change (Set Ground, Set Up / Forward, Set Origin, Known Distance, Reset) moves the
// Solved Camera in the artboard's 3-D space: the scene frame changes from A_old to A_new. It never
// changes the picture: every 3-D object drawn through that camera moves by the same similarity
// D = A_new · A_old^-1 in the same undo step, so it keeps its plate pixels on every frame (camera
// and object move together; the projection is invariant). The content is every outermost 3-D object
// of the tracker's artboard (3D on, no 3-D ancestor; cameras and Alembic proxies excluded) while
// the tracker's Solved Camera is the artboard's output camera; with another output camera nothing
// on the artboard is drawn through the solve, so nothing moves. Animated (keyed transform channels),
// locked or non-similar placements cannot follow exactly and are counted, never silently moved.
#include "vecto/core/camera_scene.hpp"
#include "vecto/core/solved_camera.hpp"
#include <cstddef>
#include <optional>
#include <string>

namespace vecto::core {
class Document;
struct MotionTrackerIntent;
// The footage's source -> artboard similarity on the shown frame (`shown`: the evaluated document).
[[nodiscard]] std::optional<SolvedPlateMap> scene_plate_map(const Document& shown, double frame, const Document& authored,
                                                            const Uuid& tracker_id, const MotionTrackerIntent& tracker);
// The depth of an artboard point in front of a scene camera (along its view axis), artboard units.
[[nodiscard]] double scene_depth(const SceneCamera&, const ScenePoint&) noexcept;
// A new Card's side, artboard units: a sixth of the plate's short side on the plate at `depth`
// (the same plate size at any scene scale); none without a usable lens.
[[nodiscard]] std::optional<double> scene_card_size(const MotionTrackerIntent&, double depth) noexcept;
// The 3D Layer `tracker`'s new 3-D content goes into (MotionTrackerIntent::layer_3d): the picked layer
// while it is a 3D Layer of the tracker's artboard, else that artboard's first 3D Layer, else a new one
// made on top of the artboard. The tracker's pick is set to the layer returned (same candidate, so the
// caller's undo step). Empty: no layer could be made.
[[nodiscard]] Uuid ensure_tracker_layer_3d(Document& candidate, const Uuid& tracker);
// Whether `layer` is a 3D Layer on `tracker`'s artboard (what the tracker's 3D Layer picker accepts).
[[nodiscard]] bool tracker_layer_3d_candidate(const Document&, const Uuid& tracker, const Uuid& layer);

struct SceneCarry final {
  std::size_t kept{};      // moved with the scene: unchanged on the plate
  std::size_t stuck{};     // animated, locked or not a similarity: left where they were
};
// Moves `tracker`'s scene content in `document` for a change of its scene frame from `before` to `after`.
[[nodiscard]] SceneCarry carry_scene_content(Document&, const Uuid& tracker, const SceneFrame& before, const SceneFrame& after);
// "2 placements kept on the plate" (empty when nothing was affected).
[[nodiscard]] std::string scene_carry_text(const SceneCarry&);
} // namespace vecto::core
