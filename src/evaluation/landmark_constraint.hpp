#pragma once
// Landmark constraint (motion-tracking.md 6.2 Landmark mode; TRACK-003 T3b): a 3-D owner (a card,
// a 3-D Group, a Null with 3D on) sits on the weighted landmarks of its targets' tracks in the
// aligned solved scene (camera_scene.hpp). A rotation-only solve's landmarks are directions: the
// owner sits `landmark_distance` along each one from the camera. The tag writes the owner's 3-D
// position (no channel mask): its XY part as the pass's ordinary evaluation-only mapping and its Z
// as the frame's depth mapping (FrameState::rig_depth), both in the owner's input space, so authored
// values, keys and the inspector keep the base intent.
//
// Structural problems (the tag returns its incoming pose): no track picked, a deleted track, a
// target that is not a Motion Tracker, an owner without 3D. Ordinary losses (the target drops out
// of the weighted average with a note; no valid target keeps the incoming pose): no solve, an
// outcome without a published camera (Ambiguous, Insufficient), a track that is not a landmark of
// the accepted solve.
#include "vecto/core/camera_scene.hpp"
#include "vecto/core/document_value_types.hpp"
#include <optional>
#include <string>

namespace vecto::core {
class Document;
struct ConstraintTag;
struct ConstraintTagState;

// The weighted landmark point of the tag's targets (artboard space); fills each target's state.
[[nodiscard]] std::optional<ScenePoint> landmark_constraint_point(const Document&, const ConstraintTag&, ConstraintTagState&,
                                                                 std::string& problem, std::string& note);
// The translation in the owner's input space (its parent's space, before its own transform) that
// moves its pivot `strength` of the way to `point`; none with `problem` set.
[[nodiscard]] std::optional<ScenePoint> landmark_input_delta(const Document&, const Uuid& owner, const ScenePoint& point, double strength,
                                                            std::string& problem);
} // namespace vecto::core
