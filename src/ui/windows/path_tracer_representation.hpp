#pragma once

#include "vecto/core/frame_occurrence.hpp"
#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_set>

namespace vecto::core { class Document; struct DrawItem; }

namespace vecto::ui::windows {
// Whether a solid still takes part in the artboard's trace: on that board, visible and
// enabled through every ancestor.
[[nodiscard]] bool active_participant(const core::Document&, core::Uuid owner, core::Uuid artboard);

// Representation outlives image availability. Only document retirement forgets an
// occurrence; changing geometry or temporarily suspending sampling never does.
class PathTracerRepresentation final {
 public:
  using Occurrence = core::SolidFrameOccurrence;
  [[nodiscard]] static Occurrence occurrence(core::Uuid solid_owner, const core::DrawItem&);
  [[nodiscard]] bool suppresses(const Occurrence&) const;
  [[nodiscard]] bool adopt(std::span<const Occurrence> occurrences);
  [[nodiscard]] bool retire(const core::Document&, core::Uuid artboard);
  [[nodiscard]] bool retire_membership(std::span<const Occurrence> current);
  void clear();
  [[nodiscard]] std::uint64_t revision() const noexcept;
 private:
  std::unordered_set<Occurrence,core::SolidFrameOccurrenceHash> represented_;
  std::uint64_t revision_{};
};
} // namespace vecto::ui::windows
