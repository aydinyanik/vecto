#pragma once
// Track constraint capture (docs/features/motion-tracking.md 4.5, 6.2): references and offsets
// that keep a follower where it is when its tracks are assigned, retargeted or Set Offset, and
// the offset frame that viewport drags edit. The commands (Set Track Target, Create Null) are
// TrackingCommands members (tracking_links.cpp).
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/object_constraint_pass.hpp"

#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
class Document;
class EditorCore;

// Assignment and retarget (ConstraintCommands' hold_pose for Track tags): every target valid on
// the displayed frame (or held) re-captures its reference there, so the Rotation/Scale fit is the
// identity now, then every target's offsets are captured from a zero-Strength preview so the
// owner's pose holds. Lost targets keep their earlier reference.
void track_hold_pose(const EditorCore&, const Uuid& owner, std::vector<ConstraintTag>& tags, ConstraintTag& tag);
// Set Offset's first step: re-captures the references of the tag's targets valid on the
// displayed frame. True when any changed.
bool track_recapture_references(const EditorCore&, ConstraintTag&);
// The offsets that make `target` reproduce the world pose `pose` of `owner`, measured in the
// attach frame `state` published for it (track_constraint_candidates). Channels the tag does
// not write keep identity offsets.
[[nodiscard]] std::optional<ConstraintTarget> track_held_offset(const Document& shown, const Uuid& owner,
                                                                const AffineTransform& pose, const ConstraintTag&,
                                                                const ConstraintTarget&, const ConstraintTagState* state);
// Whether a Track tag's target has a usable sample (valid or held) on the displayed frame: only
// those blend into the follower, so only they share a viewport drag.
[[nodiscard]] bool track_target_valid(const ConstraintTagState* state, const Uuid& target);
// Stabilize tags (tracking_stabilize_commands.cpp): why `owner` cannot carry one (empty: it can),
// and a new tag's start: Position channels and the source frame shown now as its Reference Frame.
[[nodiscard]] std::string stabilize_owner_problem(const Document&, const Uuid& owner);
void start_stabilize_tag(const EditorCore&, const Uuid& owner, ConstraintTag&);
// Viewport drags of a Track follower: the linear map of a world delta into the target's offset
// units (its attach frame's axes), if the target is framed on the displayed frame.
[[nodiscard]] std::optional<AffineTransform> track_offset_map(const ConstraintTagState* state, const Uuid& target);
}  // namespace vecto::core
