#pragma once

// GAME-035: Draw Order of the parts of a defined character. Vecto orders the drawn parts
// of its canvas with it (src/evaluation/character_draw_order_items.cpp) and the game
// runtime the slots of a character (runtime/core/src/draw_order.cpp), so both draw the
// same parts in the same order. The rule is runtime/spec/format.md section 24 and
// docs/features/game-character-export.md "Draw Order".

#include <cstdint>
#include <span>

namespace vecto::core {

// One object with a Draw Order: its block is the parts [first, first + count) of the rest
// order (back to front), and it moves `offset` parts toward the front (positive) or the
// back (negative).
struct PartDrawOrderMove final {
  std::uint32_t first{};
  std::uint32_t count{};
  std::int32_t offset{};
};

// Applies `moves` in the order given (outer objects before the objects inside them,
// back to front) to `order`, which holds the rest index of the part drawn at each place
// and is the rest order (0, 1, ..., n - 1) on entry. For each move with a non-zero offset
// and a non-empty block: the block's parts leave the list keeping their order; the place
// of its first part, counted among the parts left, moves by the offset and is clamped to
// the ends; the block goes back in there. `scratch` holds at least as many values as
// `order`. Allocates nothing.
void part_draw_order(std::span<const PartDrawOrderMove> moves, std::span<std::uint32_t> order,
                     std::span<std::uint32_t> scratch) noexcept;

}  // namespace vecto::core
