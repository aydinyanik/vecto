#pragma once
// Object constraint tags (docs/features/constraints.md). An owner-keyed record holds
// the ordered tags of one object; tags never become hierarchy nodes. Authored values
// are intent; the constraint pass writes evaluation-only mappings.
#include "vecto/core/bone_intent.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/object_constraint_family.hpp"
#include "vecto/core/object_constraint_settings.hpp"
#include "vecto/core/rig_poses.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;

inline constexpr std::string_view kConstraintTagPrefix = "constraint_tag.";
// Members after "constraint_tag.<tag>.".
inline constexpr std::string_view kConstraintEnabled = "enabled";
inline constexpr std::string_view kConstraintStrength = "strength";
inline constexpr std::string_view kConstraintSpace = "space";
inline constexpr std::string_view kConstraintPositionX = "position_x";
inline constexpr std::string_view kConstraintPositionY = "position_y";
inline constexpr std::string_view kConstraintRotation = "rotation";
inline constexpr std::string_view kConstraintScaleX = "scale_x";
inline constexpr std::string_view kConstraintScaleY = "scale_y";
// Members after "constraint_tag.<tag>.target.<target>.".
inline constexpr std::string_view kConstraintWeight = "weight";
inline constexpr std::string_view kConstraintOffsetX = "offset.x";
inline constexpr std::string_view kConstraintOffsetY = "offset.y";
inline constexpr std::string_view kConstraintOffsetRotation = "offset.rotation";
inline constexpr std::string_view kConstraintOffsetScaleX = "offset.scale_x";
inline constexpr std::string_view kConstraintOffsetScaleY = "offset.scale_y";
inline constexpr double kConstraintMaxWeight = 1000;

// IK Chain tags sit on a chain's root Bone; their settings live in ConstraintTag::ik.
// The other kinds' settings live in ConstraintTag::settings (object_constraint_settings.hpp).
// Transform and Limit constraints work in world (artboard) or local (parent) space;
// every other kind relates world matrices.
enum class ObjectConstraintSpace : std::uint8_t { world, local };

[[nodiscard]] std::string_view object_constraint_kind_name(ObjectConstraintKind) noexcept;
[[nodiscard]] std::string_view object_constraint_kind_label(ObjectConstraintKind) noexcept;
[[nodiscard]] std::optional<ObjectConstraintKind> parse_object_constraint_kind(std::string_view) noexcept;
[[nodiscard]] std::string_view object_constraint_space_name(ObjectConstraintSpace) noexcept;
[[nodiscard]] std::optional<ObjectConstraintSpace> parse_object_constraint_space(std::string_view) noexcept;

struct ConstraintChannels final {
  bool position_x{true}, position_y{true}, rotation{true}, scale_x{true}, scale_y{true};
  friend bool operator==(const ConstraintChannels&, const ConstraintChannels&) = default;
};

// Attach on bound artwork: a point of `part` (the target or a node inside it) in the
// part's own space at rest. The owner pins to where the Rig Bindings deforming the
// part place it; captured when the target is assigned and by Set Offset.
struct ConstraintPin final {
  Uuid part;
  Point point{};
  friend bool operator==(const ConstraintPin&, const ConstraintPin&) = default;
};

// Track (motion-tracking.md 6.2): the followed track of the target's Motion Tracker and its
// attach point in source pixels when the offsets were captured (structural, never keyed);
// the Rotation and Scale fit maps these references onto the tracks' current attach points.
struct ConstraintTrackRef final {
  Uuid track;
  Point reference{};
  // Surface Follow (a surface track target): the surface's four corners (TL..BL, source px)
  // captured with `reference`; the fit then uses four corner pairs. Empty for a point track.
  std::optional<std::array<Point, 4>> corners{};
  friend bool operator==(const ConstraintTrackRef&, const ConstraintTrackRef&) = default;
};

// One weighted target. `id` is the entry's structural identity (its animation
// addresses survive retargeting); `object` is the followed object. Transform
// constraints add the offset to the copied channels; Parent constraints use it as
// the owner's matrix relative to the target, captured by Set Offset. Aim adds the
// rotation offset to the aimed angle; Path Follow and Attach place the owner at the
// position offset in the curve's frame (along, across) and add the rotation offset.
struct ConstraintTarget final {
  Uuid id;
  Uuid object;
  // Attach: a Point Selection tag of the target curve, pinned at its centroid; empty
  // pins `pin` on bound artwork, else the nearest curve point.
  Uuid selection;
  std::optional<ConstraintPin> pin;
  std::optional<ConstraintTrackRef> track;  // Track and Stabilize: `object` is the Motion Tracker
  double weight{1};
  Point offset_position{};
  double offset_rotation{};  // degrees
  Point offset_scale{1, 1};
  friend bool operator==(const ConstraintTarget&, const ConstraintTarget&) = default;
};

struct ConstraintTag final {
  Uuid id;
  std::string name;
  ObjectConstraintKind kind{ObjectConstraintKind::transform};
  bool enabled{true};
  double strength{1};  // 0..1; Field layers targeting this tag's strength address modulate it
  ObjectConstraintSpace space{ObjectConstraintSpace::world};
  ConstraintChannels channels;
  // Every kind but Limit, Spring and Delay; IK Chain names its targets in `ik`.
  std::vector<ConstraintTarget> targets;
  IkChainSettings ik;  // IK Chain; a Spring Chain uses only `end_bone` (empty: the root alone)
  ConstraintTagSettings settings;  // Aim, Limit, Distance, Path Follow, Attach, Spring, Delay, Spring Chain
  RigPoseSet poses;  // Poses (rig_poses.hpp); empty on every other kind
  friend bool operator==(const ConstraintTag&, const ConstraintTag&) = default;
};

struct ObjectConstraints final {
  Uuid owner;
  std::vector<ConstraintTag> tags;  // evaluated top to bottom
  // Field layers of an owner without its own Field list (field_layers_in). Owners
  // such as Cloners, Effectors or Bends keep their tags' Strength layers there.
  std::vector<FieldAssignment> fields;
  friend bool operator==(const ObjectConstraints&, const ObjectConstraints&) = default;
};

// Whether a kind follows target objects (Limit, Spring, Delay and Spring Chain act on
// the incoming pose).
[[nodiscard]] constexpr bool constraint_kind_has_targets(ObjectConstraintKind kind) noexcept {
  return kind != ObjectConstraintKind::ik_chain && kind != ObjectConstraintKind::limit &&
         kind != ObjectConstraintKind::spring && kind != ObjectConstraintKind::delay &&
         kind != ObjectConstraintKind::spring_chain && kind != ObjectConstraintKind::poses;
}
// Spring, Delay and Spring Chain depend on earlier frames (docs/features/constraints.md 4.5).
[[nodiscard]] constexpr bool constraint_kind_has_history(ObjectConstraintKind kind) noexcept {
  return kind == ObjectConstraintKind::spring || kind == ObjectConstraintKind::delay ||
         kind == ObjectConstraintKind::spring_chain;
}
// Kinds whose targets are tracks of a Motion Tracker (ConstraintTarget::track): Track follows
// them, Stabilize (on the tracker's footage) moves the plate by their inverse motion, Landmark
// places a 3-D owner on their reconstructed landmarks (TRACK-003 T3b).
[[nodiscard]] constexpr bool constraint_kind_follows_tracks(ObjectConstraintKind kind) noexcept {
  return kind == ObjectConstraintKind::track || kind == ObjectConstraintKind::stabilize || kind == ObjectConstraintKind::landmark;
}
// Kinds whose result changes with time on its own, with no key or edit (history, and Track and
// Stabilize reading footage samples): every frame re-evaluates them.
[[nodiscard]] constexpr bool constraint_kind_time_driven(ObjectConstraintKind kind) noexcept {
  return constraint_kind_has_history(kind) || constraint_kind_follows_tracks(kind);
}
// IK Chain and Spring Chain pose the Bones from their owner (the root Bone) to `ik.end_bone`.
[[nodiscard]] constexpr bool constraint_kind_is_chain(ObjectConstraintKind kind) noexcept {
  return kind == ObjectConstraintKind::ik_chain || kind == ObjectConstraintKind::spring_chain;
}
// The channels a tag can write: its mask where the kind honors it, Aim rotation only,
// Distance position only, and Path Follow / Attach without scale (rotation when aligned).
[[nodiscard]] ConstraintChannels constraint_written_channels(const ConstraintTag&) noexcept;
// The channel mask and settings a new tag of `kind` starts with.
[[nodiscard]] ConstraintChannels constraint_default_channels(ObjectConstraintKind) noexcept;
[[nodiscard]] bool valid_constraint_owner(const Document&, const Uuid&) noexcept;
[[nodiscard]] bool valid_constraint_tag(const ConstraintTag&) noexcept;
// The generator whose Effectors manage this object's transform (a Cloner, Packing or
// other Generate ancestor), if any. Its constraint tags are inactive.
[[nodiscard]] std::optional<Uuid> constraint_generator_owner(const Document&, const Uuid&);
[[nodiscard]] bool constraint_tag_property(std::string_view property) noexcept;
[[nodiscard]] std::string constraint_tag_address(const Uuid& tag, std::string_view member);
[[nodiscard]] std::string constraint_target_address(const Uuid& tag, const Uuid& target, std::string_view member);
// The tag id embedded in a "constraint_tag.<tag>." address, if any.
[[nodiscard]] std::optional<Uuid> constraint_tag_of_address(std::string_view property);
// Every authored member address of a tag, including its targets' members.
[[nodiscard]] std::vector<std::string> constraint_tag_addresses(const ConstraintTag&);
// A matrix's channels about a pivot: M = T(position) R(rotation) [[sx, k], [0, sy]] T(-pivot).
// The shear k is not a channel; constraint edits preserve the incoming shear.
struct ConstraintPose final {
  Point position{};
  double rotation{};  // degrees
  Point scale{1, 1};
};
[[nodiscard]] ConstraintPose constraint_pose(const AffineTransform&, Point pivot) noexcept;
// The offset that makes a Parent target reproduce `relative` (target world⁻¹ ∘ owner world).
void set_parent_offset(ConstraintTarget&, const AffineTransform& relative) noexcept;
// The owner-local matrix a target offset describes (Parent constraints).
[[nodiscard]] AffineTransform constraint_offset_matrix(const ConstraintTarget&) noexcept;
// Renews tag, target and Field layer identities (copies), recording old -> new text ids.
void renew_constraint_identities(std::vector<ConstraintTag>&, std::vector<std::pair<std::string, Uuid>>& renamed);
}  // namespace vecto::core
