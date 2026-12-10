// GAME-035: Draw Order of the parts of a defined character (part_draw_order.hpp).

#include "vecto/core/part_draw_order.hpp"

#include <cstddef>

namespace vecto::core {

void part_draw_order(std::span<const PartDrawOrderMove> moves, std::span<std::uint32_t> order,
                     std::span<std::uint32_t> scratch) noexcept {
  const auto size = static_cast<std::int64_t>(order.size());
  if (scratch.size() < order.size()) {
    return;
  }
  for (const PartDrawOrderMove& move : moves) {
    const auto count = static_cast<std::int64_t>(move.count);
    if (move.offset == 0 || count == 0 || static_cast<std::int64_t>(move.first) + count > size) {
      continue;
    }
    // The parts outside the block go to the front of the scratch, the block to its end;
    // `place` is the number of outside parts drawn before the block's first part.
    std::int64_t others = 0;
    std::int64_t block = size - count;
    std::int64_t place = -1;
    for (std::int64_t index = 0; index < size; ++index) {
      const std::uint32_t part = order[static_cast<std::size_t>(index)];
      if (part >= move.first && part - move.first < move.count) {
        if (place < 0) {
          place = others;
        }
        scratch[static_cast<std::size_t>(block++)] = part;
      } else {
        scratch[static_cast<std::size_t>(others++)] = part;
      }
    }
    std::int64_t target = place + move.offset;
    if (target < 0) {
      target = 0;
    }
    if (target > others) {
      target = others;
    }
    std::size_t out = 0;
    for (std::int64_t index = 0; index < target; ++index) {
      order[out++] = scratch[static_cast<std::size_t>(index)];
    }
    for (std::int64_t index = others; index < size; ++index) {
      order[out++] = scratch[static_cast<std::size_t>(index)];
    }
    for (std::int64_t index = target; index < others; ++index) {
      order[out++] = scratch[static_cast<std::size_t>(index)];
    }
  }
}

}  // namespace vecto::core
