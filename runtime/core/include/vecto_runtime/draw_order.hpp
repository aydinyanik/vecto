#pragma once

// GAME-035: the Draw Order of an Instance (runtime/spec/format.md, section 24): every DORD
// entry's value in this pose and the slot order it gives. Sized once per character; a pose
// allocates nothing.

#include "vecto_runtime/character.hpp"

#include "vecto/core/part_draw_order.hpp"  // runtime/solver: the rule Vecto draws with

#include <cstdint>
#include <span>
#include <vector>

namespace vecto_runtime {

class DrawOrder final {
 public:
  // Sizes the state for `character` (allocates).
  void reset(const Character& character);
  // Every entry takes its rest value.
  void begin_pose() noexcept;
  // The entry of a node or slot, or kNone when it has no Draw Order.
  std::uint32_t entry(TargetKind kind, std::uint32_t target) const noexcept;
  void set(std::uint32_t entry, double value) noexcept;
  double value(std::uint32_t entry) const noexcept;
  std::uint32_t count() const noexcept {
    return static_cast<std::uint32_t>(values_.size());
  }
  // Applies the entries in table order to the slots (resolving each value to a whole number
  // of slots, clamped to the format's range).
  void resolve() noexcept;
  // Slot indices back to front after resolve(); the slot table's order before it.
  std::span<const std::uint32_t> order() const noexcept {
    return order_;
  }

 private:
  std::vector<double> rest_;
  std::vector<double> values_;
  std::vector<vecto::core::PartDrawOrderMove> moves_;
  std::vector<std::uint32_t> node_entry_;
  std::vector<std::uint32_t> slot_entry_;
  std::vector<std::uint32_t> order_;
  std::vector<std::uint32_t> scratch_;
};

// Whether `slot` is one of `node`'s slots: its node is `node` or lies below it.
bool slot_below(const Character& character, std::uint32_t slot, std::uint32_t node) noexcept;

}  // namespace vecto_runtime
