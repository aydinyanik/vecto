#include "vecto/core/paint_items_below.hpp"

#include <algorithm>
#include <string>
#include <unordered_map>

namespace vecto::core {

std::size_t paint_items_below(const Document& document, const std::vector<DrawItem>& items, const Uuid& layer,
                              const std::optional<Uuid>& fallback) {
  const auto own = std::ranges::find_if(items, [&](const DrawItem& item) {
    return item.paint_raster && (item.owner == layer || item.source == layer);
  });
  if (own != items.end()) return static_cast<std::size_t>(own - items.begin());
  std::unordered_map<std::string, std::size_t> order;
  const auto visit = [&](const auto& self, const Uuid& node) -> void {
    order.emplace(node.text(), order.size());
    if (const auto* children = document.children_of(node))
      for (const auto& child : *children) self(self, child);
  };
  for (const auto& board : document.artboards())
    for (const auto& child : board.children) visit(visit, child);
  auto anchor = order.find(layer.text());
  if (anchor == order.end() && fallback) anchor = order.find(fallback->text());
  if (anchor == order.end()) return 0;
  for (std::size_t i = 0; i < items.size(); ++i)
    if (const auto found = order.find(items[i].owner.text()); found != order.end() && found->second >= anchor->second)
      return i;
  return items.size();
}

}  // namespace vecto::core
