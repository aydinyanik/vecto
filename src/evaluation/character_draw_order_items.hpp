#pragma once
// GAME-035: Vecto draws the parts of a defined character in their Draw Order
// (vecto/core/character_draw_order.hpp), the order the game runtime gives their slots.
#include "parallel_walk.hpp"

namespace vecto::core {

// When `node` is the root of an outermost defined character whose parts move by a Draw
// Order, reorders the branch's items part by part (every item of a part keeps its place in
// the part) and remaps its occurrence records. Items of no part stay with the part before
// them. Leaves every other branch as it is.
void apply_character_draw_order(const Document& document, const Uuid& node, EvaluatedBranch& branch);

}  // namespace vecto::core
