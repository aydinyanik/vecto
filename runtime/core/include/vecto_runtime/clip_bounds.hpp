#pragma once

// GAME-034: world-space queries on clip and bounds shapes and attach points (chunks CLIP and
// PNTS, runtime/spec/format.md section 23). Every query reads the instance's last pose; none
// allocates. Positions are in character space (X right, Y down), like Pose::world().

#include "vecto_runtime/instance.hpp"

#include <cstdint>
#include <string_view>

namespace vecto_runtime {

// The bounds shape, clip shape or attach point named `name`, or kNone.
std::uint32_t find_bounds(const Character& character, std::string_view name) noexcept;
std::uint32_t find_clip(const Character& character, std::string_view name) noexcept;
std::uint32_t find_attach_point(const Character& character, std::string_view name) noexcept;

// The clip that clips `slot`, or kNone.
std::uint32_t clip_of_slot(const Character& character, std::uint32_t slot) noexcept;

// Whether the character-space point (x, y) lies inside shape `shape` in the last pose: the
// shape's contours are placed by its node's carried frame and filled by its fill rule
// (winding numbers, section 23.3). A point exactly on an edge may fall on either side.
bool shape_contains(const Instance& instance, std::uint32_t shape, double x, double y) noexcept;

// The first bounds shape, in table order, that contains (x, y), or kNone.
std::uint32_t hit_test_bounds(const Instance& instance, double x, double y) noexcept;

// The character-space frame (a, b, c, d, tx, ty; x' = a x + c y + tx) of attach point `point`
// after the last pose: its node's joint frame.
void attach_point_frame(const Instance& instance, std::uint32_t point, double frame[6]) noexcept;

// Maps character space into the frame shape `shape`'s points are given in (the inverse of its
// node's carried frame in the last pose). False, with the identity, when that frame is singular.
bool shape_inverse_frame(const Instance& instance, std::uint32_t shape, double frame[6]) noexcept;

}  // namespace vecto_runtime
