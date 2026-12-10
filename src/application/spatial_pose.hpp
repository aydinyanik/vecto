#pragma once
// Local rotations that realise an artboard-spatial orientation under a parent frame,
// shared by 3D object creation (lights, shadow catchers) and the catcher placement
// presets. Spaces: `axes` are unit directions in artboard spatial coordinates (X right,
// Y down, Z away from the default camera); the result is the node's own Transform
// rotation in its parent's frame.
#include "vecto/core/spatial.hpp"

#include <array>
#include <optional>

namespace vecto::core {

// The linear part of `m` applied to `v` (a direction, no translation).
[[nodiscard]] SpatialPoint spatial_direction(const SpatialMatrix& m, SpatialPoint v) noexcept;

// Transform Rotation (about Z), Rotation X and Rotation Y, in degrees, with
// R = Rz(rotation) Ry(rotation_y) Rx(rotation_x).
struct LocalRotation final {
  double rotation{}, rotation_x{}, rotation_y{};
};

// The local rotation whose axes, seen from artboard spatial through `above` (the
// inverse of the parent's artboard-spatial matrix), are `axes`. nullopt when `above`
// is singular or sheared, so that no rotation can express the axes.
[[nodiscard]] std::optional<LocalRotation> local_rotation(const SpatialMatrix& above,
                                                          const std::array<SpatialPoint, 3>& axes) noexcept;

// The node Transform that realises `pose` (an artboard-spatial position and
// orientation) under a parent whose inverse artboard-spatial matrix is `above`.
// Scale and skew are left at identity. nullopt when the parent cannot hold the pose.
[[nodiscard]] std::optional<TransformIntent> pose_in_parent(const SpatialMatrix& above,
                                                            const TransformIntent& pose) noexcept;

}  // namespace vecto::core
