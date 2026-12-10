#include "generated_draw_order.hpp"

#include "layer_3d_occurrences.hpp"
#include "seeded_random.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace vecto::core {

std::vector<std::size_t> generated_member_order(GeneratedDrawOrder mode, std::span<const DrawOrderMember> members,
                                                std::uint32_t seed) {
  using enum GeneratedDrawOrder;
  const auto count = members.size();
  const bool offsets = std::ranges::any_of(members, [](const DrawOrderMember& member) { return member.offset != 0.0; });
  if (count < 2 || (mode == automatic && !offsets)) return {};
  // Position modes measure member centers against the population bounds.
  Rect frame{};
  for (const auto& member : members)
    if (!member.bounds.empty()) frame = frame.empty() ? member.bounds : united(frame, member.bounds);
  const double left = frame.x, top = frame.y, right = frame.x + frame.width, bottom = frame.y + frame.height;
  const double middle_x = left + frame.width * 0.5, middle_y = top + frame.height * 0.5;
  // Ascending key paints first, so later entries in each pair sit on top.
  const auto key = [&](std::size_t index) {
    const auto& b = members[index].bounds;
    const double x = b.x + b.width * 0.5, y = b.y + b.height * 0.5;
    // Squared distance ranks like the distance.
    const auto distance = [&](double to_x, double to_y) { return (x - to_x) * (x - to_x) + (y - to_y) * (y - to_y); };
    switch (mode) {
      case lower_on_top: return y;
      case higher_on_top: return -y;
      case right_on_top: return x;
      case left_on_top: return -x;
      case larger_on_top: return b.width * b.height;
      case smaller_on_top: return -(b.width * b.height);
      case random: return seeded_random::random_unit(static_cast<std::int32_t>(seed), static_cast<std::uint32_t>(index));
      case center_on_top: return -distance(middle_x, middle_y);
      case edges_on_top: return distance(middle_x, middle_y);
      case vertical_center_on_top: return -std::abs(y - middle_y);
      case horizontal_center_on_top: return -std::abs(x - middle_x);
      case top_left_on_top: return -distance(left, top);
      case top_right_on_top: return -distance(right, top);
      case bottom_left_on_top: return -distance(left, bottom);
      case bottom_right_on_top: return -distance(right, bottom);
      case wider_on_top: return b.width;
      case narrower_on_top: return -b.width;
      case taller_on_top: return b.height;
      case shorter_on_top: return -b.height;
      case automatic:
      case reverse: break;
    }
    return 0.0;
  };
  std::vector<std::size_t> ranked(count);
  std::iota(ranked.begin(), ranked.end(), std::size_t{});
  if (mode == reverse) std::ranges::reverse(ranked);
  else if (mode != automatic) {
    std::vector<double> keys(count);
    for (std::size_t index = 0; index < count; ++index) keys[index] = key(index);
    std::ranges::stable_sort(ranked, {}, [&](std::size_t index) { return keys[index]; });
    // Symmetric layouts tie up to rounding noise that changes from frame to frame;
    // near-equal keys keep their stacking so the order cannot flicker.
    double scale{};
    for (const auto value : keys) scale = std::max(scale, std::abs(value));
    const double tolerance = scale * 1e-9;
    for (std::size_t start = 0; start < count;) {
      auto end = start + 1;
      while (end < count && keys[ranked[end]] - keys[ranked[end - 1]] <= tolerance) ++end;
      std::sort(ranked.begin() + static_cast<std::ptrdiff_t>(start), ranked.begin() + static_cast<std::ptrdiff_t>(end));
      start = end;
    }
  }
  if (offsets) {
    std::vector<double> place(count);
    for (std::size_t rank = 0; rank < count; ++rank)
      place[ranked[rank]] = static_cast<double>(rank) + members[ranked[rank]].offset;
    std::ranges::stable_sort(ranked, {}, [&](std::size_t index) { return place[index]; });
  }
  for (std::size_t index = 0; index < count; ++index)
    if (ranked[index] != index) return ranked;
  return {};
}

std::vector<std::optional<std::size_t>> sort_generated_members(std::vector<DrawItem>& items, GeneratedDrawOrder mode,
                                                               std::uint32_t seed, bool per_item) {
  const bool offsets = std::ranges::any_of(items, [](const DrawItem& item) { return item.member_draw_order != 0.0; });
  if (items.size() < 2 || (mode == GeneratedDrawOrder::automatic && !offsets)) return {};
  std::vector<std::size_t> starts;
  std::vector<DrawOrderMember> members;
  for (std::size_t index = 0; index < items.size(); ++index) {
    const auto& item = items[index];
    const bool joins = !per_item && index && item.member_index == items[index - 1].member_index &&
        item.instance_index == items[index - 1].instance_index;
    if (!joins) {
      starts.push_back(index);
      members.push_back({item.transformed_bounds, item.member_draw_order});
    } else if (!item.transformed_bounds.empty()) {
      auto& bounds = members.back().bounds;
      bounds = bounds.empty() ? item.transformed_bounds : united(bounds, item.transformed_bounds);
    }
  }
  for (auto& item : items) item.member_draw_order = 0.0;
  const auto order = generated_member_order(mode, members, seed);
  if (order.empty()) return {};
  starts.push_back(items.size());
  std::vector<DrawItem> sorted;
  sorted.reserve(items.size());
  std::vector<std::optional<std::size_t>> map(items.size());
  for (const auto member : order)
    for (auto index = starts[member]; index < starts[member + 1]; ++index) {
      map[index] = sorted.size();
      sorted.push_back(std::move(items[index]));
    }
  items = std::move(sorted);
  return map;
}

std::vector<DrawItem> ordered_generate_output(const GenerateModifierIntent& generate, std::vector<DrawItem> items,
                                              EvaluatedOccurrences* occurrences) {
  if (!generate.enabled || !generates_ordered_members(generate.kind)) return items;
  const auto map = sort_generated_members(items, generate.draw_order, generate.draw_order_seed,
                                          generate.kind == GenerateModifierKind::point_loom);
  if (!map.empty() && occurrences) remap_occurrence_items(*occurrences, map);
  return items;
}

}  // namespace vecto::core
