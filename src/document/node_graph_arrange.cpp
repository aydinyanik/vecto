#include "vecto/core/node_graph_arrange.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <unordered_map>

namespace vecto::core {
namespace {
struct Link final {
  std::size_t item{}, port{};
};
struct Item final {
  PropertyGraphNode* node{};
  GraphNodeExtent size;
  Point start;
  std::vector<Link> consumers;  // the arranged nodes this one feeds, and their input port
  int rank{};                   // 0 for nodes that feed no arranged node
  std::size_t component{};
  double sort_key{}, sort_port{};
};

std::size_t root(std::vector<std::size_t>& parent, std::size_t i) {
  while (parent[i] != i) {
    parent[i] = parent[parent[i]];
    i = parent[i];
  }
  return i;
}

// Longest consumer chain below each item. A wire back into a node still being
// visited (a loop) is ignored, so a cycle cannot recurse.
void rank_items(std::vector<Item>& items) {
  std::vector<int> state(items.size());
  for (std::size_t start = 0; start < items.size(); ++start) {
    if (state[start] != 0) continue;
    std::vector<std::pair<std::size_t, std::size_t>> stack{{start, 0}};
    state[start] = 1;
    while (!stack.empty()) {
      const auto i = stack.back().first;
      auto& next = stack.back().second;
      if (next < items[i].consumers.size()) {
        const auto consumer = items[i].consumers[next].item;
        ++next;
        if (state[consumer] == 0) {
          state[consumer] = 1;
          stack.emplace_back(consumer, 0);
        }
        continue;
      }
      int rank = 0;
      for (const auto& link : items[i].consumers)
        if (state[link.item] == 2) rank = std::max(rank, items[link.item].rank + 1);
      items[i].rank = rank;
      state[i] = 2;
      stack.pop_back();
    }
  }
}
}  // namespace

bool arrange_graph_nodes(NodeGraphTag& graph, std::span<const Uuid> nodes, const GraphNodeExtentOf& extent,
                         GraphArrangeOptions options) {
  std::vector<Item> items;
  std::unordered_map<std::uint32_t, std::size_t> index;
  for (auto& node : graph.nodes) {
    if (!nodes.empty() && std::ranges::find(nodes, node.id) == nodes.end()) continue;
    if (index.contains(node.id.handle())) continue;
    index.emplace(node.id.handle(), items.size());
    Item item;
    item.node = &node;
    item.size = extent(node);
    item.start = node.position;
    items.push_back(std::move(item));
  }
  if (items.size() < 2) return false;

  // Wires between arranged nodes; connected parts are laid out separately.
  std::vector<std::size_t> parent(items.size());
  std::iota(parent.begin(), parent.end(), std::size_t{0});
  for (std::size_t i = 0; i < items.size(); ++i) {
    const auto& inputs = items[i].node->inputs;
    for (std::size_t port = 0; port < inputs.size(); ++port) {
      if (!inputs[port]) continue;
      const auto source = index.find(inputs[port]->handle());
      if (source == index.end() || source->second == i) continue;
      items[source->second].consumers.push_back({i, port});
      parent[root(parent, source->second)] = root(parent, i);
    }
  }
  rank_items(items);

  const double spacing = options.spacing > 0 ? options.spacing : 55;
  const auto snap_up = [&](double value) {
    return options.snap ? std::ceil(value / spacing - 1e-9) * spacing : value;
  };
  double left = items.front().start.x, top = items.front().start.y;
  for (const auto& item : items) {
    left = std::min(left, item.start.x);
    top = std::min(top, item.start.y);
  }
  if (options.snap) {
    left = std::round(left / spacing) * spacing;
    top = std::round(top / spacing) * spacing;
  }

  // Parts keep their original top-to-bottom order.
  std::map<std::size_t, std::vector<std::size_t>> parts;
  for (std::size_t i = 0; i < items.size(); ++i) parts[root(parent, i)].push_back(i);
  std::vector<std::vector<std::size_t>> ordered;
  for (auto& [key, members] : parts) ordered.push_back(std::move(members));
  const auto part_top = [&](const std::vector<std::size_t>& members) {
    double y = items[members.front()].start.y;
    for (const auto i : members) y = std::min(y, items[i].start.y);
    return y;
  };
  std::ranges::stable_sort(ordered, {}, part_top);

  double part_y = top;
  for (const auto& members : ordered) {
    int max_rank = 0;
    for (const auto i : members) max_rank = std::max(max_rank, items[i].rank);
    // Column 0 is leftmost; nodes that feed nothing form the last column.
    std::vector<std::vector<std::size_t>> columns(static_cast<std::size_t>(max_rank) + 1);
    for (const auto i : members) columns[static_cast<std::size_t>(max_rank - items[i].rank)].push_back(i);

    std::vector<double> column_x(columns.size(), left);
    for (std::size_t c = 1; c < columns.size(); ++c) {
      double width = 0;
      for (const auto i : columns[c - 1]) width = std::max(width, items[i].size.width);
      column_x[c] = snap_up(column_x[c - 1] + width + spacing);
    }

    // Right to left: each node lines up with the nodes it feeds, ordered by
    // their height and input port, and stacks below its column neighbour.
    double bottom = part_y;
    for (std::size_t c = columns.size(); c-- > 0;) {
      auto& column = columns[c];
      for (const auto i : column) {
        auto& item = items[i];
        if (item.consumers.empty()) {
          item.sort_key = item.start.y;
          item.sort_port = item.start.x;
          continue;
        }
        double y = 0, port = 0;
        for (const auto& link : item.consumers) {
          y += items[link.item].node->position.y;
          port += static_cast<double>(link.port);
        }
        item.sort_key = y / static_cast<double>(item.consumers.size());
        item.sort_port = port / static_cast<double>(item.consumers.size());
      }
      std::ranges::stable_sort(column, [&](std::size_t a, std::size_t b) {
        if (items[a].sort_key != items[b].sort_key) return items[a].sort_key < items[b].sort_key;
        if (items[a].sort_port != items[b].sort_port) return items[a].sort_port < items[b].sort_port;
        return items[a].start.y < items[b].start.y;
      });
      double next = part_y;
      for (const auto i : column) {
        auto& item = items[i];
        const double target = item.consumers.empty() ? next : std::max(next, item.sort_key);
        const double y = snap_up(target);
        item.node->position = {column_x[c], y};
        next = y + item.size.height + spacing / 2;
        bottom = std::max(bottom, y + item.size.height);
      }
    }
    part_y = snap_up(bottom + spacing);
  }

  bool moved = false;
  for (const auto& item : items) moved = moved || item.node->position != item.start;
  return moved;
}
}  // namespace vecto::core
