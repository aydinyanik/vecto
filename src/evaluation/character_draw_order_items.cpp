// GAME-035: Vecto draws the parts of a defined character in their Draw Order
// (character_draw_order_items.hpp).
#include "character_draw_order_items.hpp"

#include "layer_3d_occurrences.hpp"
#include "vecto/core/character_definition.hpp"
#include "vecto/core/character_draw_order.hpp"
#include "vecto/core/document.hpp"

#include <unordered_map>

namespace vecto::core {

void apply_character_draw_order(const Document& document, const Uuid& node, EvaluatedBranch& branch) {
  if (branch.items.size() < 2 || !document.characters.find(node) || !draw_order_container(document, node) ||
      draw_order_character(document, node))
    return;
  const auto plan = character_draw_order(document, node);
  if (plan.moves.empty()) return;
  const auto order = character_part_order(plan);

  std::unordered_map<Uuid, std::uint32_t> part_of;
  for (std::uint32_t index = 0; index < plan.parts.size(); ++index) part_of.emplace(plan.parts[index], index);
  constexpr auto kNoPart = ~std::uint32_t{};
  // The part an item belongs to: its owner or the nearest ancestor that is a part.
  std::unordered_map<Uuid, std::uint32_t> owner_part;
  const auto part_of_owner = [&](const Uuid& owner) {
    if (const auto found = owner_part.find(owner); found != owner_part.end()) return found->second;
    auto part = kNoPart;
    for (std::optional<Uuid> at = owner; at && *at != node; at = document.parent_of(*at))
      if (const auto found = part_of.find(*at); found != part_of.end()) {
        part = found->second;
        break;
      }
    owner_part.emplace(owner, part);
    return part;
  };

  // Per part, its items in their order; items before the first part stay at the back.
  std::vector<std::vector<std::size_t>> buckets(plan.parts.size());
  std::vector<std::size_t> leading;
  auto current = kNoPart;
  std::size_t count = 0;
  branch.items.for_each([&](const DrawItem& item, Point) {
    if (const auto part = part_of_owner(item.owner); part != kNoPart) current = part;
    (current == kNoPart ? leading : buckets[current]).push_back(count++);
  });
  std::vector<std::size_t> sequence = std::move(leading);
  sequence.reserve(count);
  for (const auto part : order) sequence.insert(sequence.end(), buckets[part].begin(), buckets[part].end());

  bool moved = false;
  for (std::size_t index = 0; index < sequence.size(); ++index) moved = moved || sequence[index] != index;
  if (!moved) return;
  auto& items = branch.items.edit();
  std::vector<std::optional<std::size_t>> map(items.size());
  std::vector<DrawItem> sorted;
  sorted.reserve(items.size());
  for (const auto index : sequence) {
    map[index] = sorted.size();
    sorted.push_back(std::move(items[index]));
  }
  items = std::move(sorted);
  remap_occurrence_items(branch.occurrences, map);
}

}  // namespace vecto::core
