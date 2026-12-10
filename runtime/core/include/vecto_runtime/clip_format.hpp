#pragma once

// GAME-034: records of the CLIP and PNTS chunks (runtime/spec/format.md, section 23). Like
// format.hpp, every record is a flat sequence of 4-byte little-endian fields; field order
// and sizes are normative.
//
// CLIP holds shapes: clips (a clip mask that clips some slots) and bounds (a polygon that
// answers hit tests and is never drawn). Each shape is one or more closed contours in the
// frame of one node. PNTS holds attach points: nodes a game follows by name.

#include "vecto_runtime/format.hpp"

#include <cstdint>

namespace vecto_runtime {

namespace tag {
inline constexpr std::uint32_t clip = make_tag('C', 'L', 'I', 'P');
inline constexpr std::uint32_t pnts = make_tag('P', 'N', 'T', 'S');
}  // namespace tag

enum class ShapeKind : std::uint32_t { clip = 0, bounds = 1 };
enum class ShapeFillRule : std::uint32_t { non_zero = 0, even_odd = 1 };

// Most points of one clip shape, over all its contours: an engine clips a fragment by
// testing every edge, so the count is bounded.
inline constexpr std::uint32_t kMaximumClipPoints = 64;

// CLIP table 0: one shape.
struct ShapeRecord {
  std::uint32_t id;    // str
  std::uint32_t name;  // str
  std::uint32_t node;  // ref node: the points are in this node's carried frame
  std::uint32_t kind;  // ShapeKind
  std::uint32_t fill_rule;  // ShapeFillRule
  std::uint32_t first_contour;
  std::uint32_t contour_count;
  std::uint32_t first_slot;  // into CLIP table 3; clips only
  std::uint32_t slot_count;
};

// CLIP table 1: one closed contour (the last point joins the first).
struct ShapeContourRecord {
  std::uint32_t first_point;
  std::uint32_t point_count;
};

// CLIP table 2: one contour point.
struct ShapePointRecord {
  float x;
  float y;
};

// CLIP table 3: a slot a clip clips (ref slot).
struct ClipSlotRecord {
  std::uint32_t slot;
};

// PNTS table 0: one attach point.
struct AttachPointRecord {
  std::uint32_t id;    // str
  std::uint32_t name;  // str
  std::uint32_t node;  // ref node
};

static_assert(sizeof(ShapeRecord) == 36);
static_assert(sizeof(ShapeContourRecord) == 8);
static_assert(sizeof(ShapePointRecord) == 8);
static_assert(sizeof(ClipSlotRecord) == 4);
static_assert(sizeof(AttachPointRecord) == 12);

}  // namespace vecto_runtime
