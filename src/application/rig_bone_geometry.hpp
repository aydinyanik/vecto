#pragma once
// Bone geometry shared by Bone drawing (rig_bone_drawing.cpp) and the bone tools
// (rig_bone_tools.cpp): world segments, the Mirror Bones line and mirrored partners.
#include "vecto/core/document.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/rig_mirror.hpp"

#include <optional>

namespace vecto::core::bone_geometry {

// The topmost Bone above `id` through Bones and ordinary Groups, or `id` itself.
[[nodiscard]] Uuid root_bone(const Document& doc, const Uuid& id);

// A Bone's world segment.
struct BoneSegment final {
  Point base, tip;
};
[[nodiscard]] std::optional<BoneSegment> segment_of(const Document& doc, const Uuid& id);

// Distance from `p` to the infinite line through `line`.
[[nodiscard]] double line_distance(const BoneSegment& line, Point p) noexcept;

// The point of `line` (through its two points) nearest `p`.
[[nodiscard]] Point project(const BoneSegment& line, Point p) noexcept;

// The world mirror line of the rig `id` belongs to: vertical or horizontal through its
// root Bone's base or the artboard's centre.
[[nodiscard]] std::optional<BoneSegment> mirror_line(const Document& doc, const Uuid& id, const RigMirrorSettings& settings);

// Whether Bone `id` (`segment`) lies on `line`: it stays single.
[[nodiscard]] bool on_line(const Document& doc, const Uuid& id, const BoneSegment& line, const BoneSegment& segment);

// A mirrored partner of Bone `id` across `line`: under its parent's partner (whose contents
// mirror across its X axis), or beside it across the line in their shared parent's space.
// With `adopt`, an unpaired Bone already there near the mirror image (a side drawn by hand)
// becomes the partner instead of a new one. Named by side and paired for live symmetry;
// empty when it cannot be made.
std::optional<Uuid> make_partner(Document& doc, const DrawingLayerCommands& rig, const Uuid& id, const BoneSegment& line,
                                 const RigMirrorSettings& settings, bool adopt = false);

// The reflection pairing Bones `a` and `b` beside each other under one parent, from where
// they lie: across their bisector (between their tips, or their bases when the tips
// meet), in the parent's space. Empty when they coincide.
[[nodiscard]] std::optional<RigReflection> bisector_reflection(const Document& doc, const Uuid& a, const Uuid& b);

// The parent space of a node (a Group's world, else the artboard's).
[[nodiscard]] std::optional<AffineTransform> parent_world(const Document& doc, const Uuid& id);

}  // namespace vecto::core::bone_geometry
