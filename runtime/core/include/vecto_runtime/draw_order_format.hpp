#pragma once

// GAME-035: records of the DORD chunk (runtime/spec/format.md, section 24 "Draw Order"). Like
// format.hpp, every record is a flat sequence of 4-byte little-endian fields; field order and
// sizes are normative.

#include <cstdint>

namespace vecto_runtime {

// Largest Draw Order magnitude, in slots.
inline constexpr std::int32_t kMaximumDrawOrder = 99;

// DORD table 0: one record per node or slot that has a Draw Order (a non-zero rest value or a
// draw_order track), applied in table order. Its block is the slots [first_slot, first_slot +
// slot_count): the slot itself, or every slot whose node is the node or lies below it.
struct DrawOrderRecord {
  std::uint32_t target_kind;  // TargetKind: node or slot
  std::uint32_t target;       // ref node or slot
  std::uint32_t first_slot;
  std::uint32_t slot_count;
  std::int32_t offset;  // rest value: slots the block moves toward the front (> 0) or back
};

static_assert(sizeof(DrawOrderRecord) == 20);

}  // namespace vecto_runtime
