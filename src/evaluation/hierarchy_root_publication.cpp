#include "hierarchy_root_publication.hpp"
#include "layer_3d_occurrences.hpp"
#include "parallel_walk.hpp"
#include "vecto/core/canvas_isolation.hpp"

#include <algorithm>
#include <iterator>

namespace vecto::core {
std::uint64_t publish_root_branch(const CanvasIsolation& isolation, const Document& document,
    const Uuid& root, EvaluatedBranch branch, EvaluatedScene& scene,
    std::vector<DrawItem>& items, std::size_t begin) {
  if (isolation.active()) {
    auto& output = branch.items.edit();
    const auto included = [&](const DrawItem& item) {
      if (isolation.mode == CanvasIsolationMode::hierarchies) return isolation.contains(document, item.owner);
      return item.owner == root || std::ranges::find(item.modifiers, root) != item.modifiers.end();
    };
    std::vector<std::optional<std::size_t>> map(output.size());
    std::size_t kept{};
    for (std::size_t i = 0; i < output.size(); ++i) if (included(output[i])) map[i] = kept++;
    remap_occurrence_items(branch.occurrences, map);
    std::erase_if(output, [&](const auto& item) { return !included(item); });
    std::erase_if(branch.manipulation_proxies, [&](const auto& proxy) {
      return isolation.mode == CanvasIsolationMode::selected ? proxy.owner != root : !isolation.contains(document, proxy.owner);
    });
  }
  append_evaluated_occurrences(scene.occurrences, branch.occurrences, scene.items.size() + begin, 0);
  std::move(branch.items).move_into(items);
  scene.manipulation_proxies.insert(scene.manipulation_proxies.end(),
      std::make_move_iterator(branch.manipulation_proxies.begin()),
      std::make_move_iterator(branch.manipulation_proxies.end()));
  // Root modifiers read items only: a child adding none is a stable input, even when edited.
  return items.size() == begin ? kEmptyBranch : branch.cache_generation;
}

void publish_root_items(EvaluatedScene& scene, std::vector<DrawItem> items) {
  if (std::ranges::any_of(items, [](const auto& item) { return !item.paint_visible; })) {
    std::vector<std::optional<std::size_t>> map(scene.items.size() + items.size());
    for (std::size_t i = 0; i < scene.items.size(); ++i) map[i] = i;
    auto kept = scene.items.size();
    for (std::size_t i = 0; i < items.size(); ++i)
      if (items[i].paint_visible) map[scene.items.size() + i] = kept++;
    remap_occurrence_items(scene.occurrences, map);
    std::erase_if(items, [](const auto& item) { return !item.paint_visible; });
  }
  if (scene.items.empty()) scene.items.edit().swap(items);
  else scene.items.insert(scene.items.end(), std::make_move_iterator(items.begin()), std::make_move_iterator(items.end()));
}
}  // namespace vecto::core
