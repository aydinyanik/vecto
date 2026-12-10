#pragma once

#include "vecto/core/evaluator.hpp"
#include "vecto/core/generated_draw_order.hpp"

#include <optional>
#include <span>
#include <vector>

namespace vecto::core {

// One member of a generated population, in the generator's own stacking order.
struct DrawOrderMember final {
  Rect bounds{};  // evaluated document-space geometry bounds
  double offset{};  // summed Effector Draw Order places
};

// Back-to-front member order: the members ranked by mode (ties keep their stacking;
// Random ranks stacking positions by seed), then moved by their Effector offsets.
// order[k] is the member painted k-th; empty when the stacking is unchanged.
[[nodiscard]] std::vector<std::size_t> generated_member_order(GeneratedDrawOrder mode,
                                                              std::span<const DrawOrderMember> members,
                                                              std::uint32_t seed = 0);

// Applies the Draw Order to a generator's output. A member is a run of adjacent items
// sharing member_index and instance_index, or each item when per_item. Consumes the
// items' Effector offsets so an enclosing generator sees only its own. Returns the
// item map (old index to new) when the order changed, for occurrence records.
std::vector<std::optional<std::size_t>> sort_generated_members(
    std::vector<DrawItem>& items, GeneratedDrawOrder mode, std::uint32_t seed, bool per_item = false);

// A generator's output in its Draw Order, remapping its occurrence records. Kinds
// without ordered members and bypassed generators keep their output unchanged.
[[nodiscard]] std::vector<DrawItem> ordered_generate_output(const GenerateModifierIntent& generate,
                                                            std::vector<DrawItem> items,
                                                            EvaluatedOccurrences* occurrences = nullptr);

}  // namespace vecto::core
