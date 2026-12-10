#pragma once

#include "vecto/core/maze_intent.hpp"
#include <algorithm>
#include <array>
#include <numeric>
#include <random>
#include <vector>

namespace vecto::geometry::maze_detail {
using Neighbors = std::vector<int>;
using Tree = std::vector<std::vector<int>>;

class Random final {
 public:
  explicit Random(std::uint32_t seed) : engine_(seed) {}
  std::size_t index(std::size_t count) {
    // Explicit rejection and shuffle keep results reproducible across STL vendors.
    const auto n = static_cast<std::uint32_t>(count);
    const auto threshold = (std::uint32_t{0} - n) % n;
    std::uint32_t value;
    do { value = engine_(); } while (value < threshold);
    return value % n;
  }
  template<class T> void shuffle(std::vector<T>& values) {
    for (std::size_t n = values.size(); n > 1; --n) std::swap(values[n - 1], values[index(n)]);
  }
 private:
  std::mt19937 engine_;
};

inline void link(Tree& tree, int a, int b) { tree[a].push_back(b); tree[b].push_back(a); }

inline bool carve(const std::vector<Neighbors>& neighbors, const std::vector<int>& cells,
    core::MazeAlgorithm algorithm, Random& random, std::size_t& walk_budget, Tree& tree) {
  tree.assign(neighbors.size(), {});
  std::vector<bool> visited(neighbors.size());
  const int root = cells[random.index(cells.size())];
  visited[root] = true;
  const auto choices = [&](int cell, bool unvisited) {
    std::vector<int> result;
    for (const int next : neighbors[cell])
      if (next >= 0 && (!unvisited || !visited[next])) result.push_back(next);
    return result;
  };
  using Algorithm = core::MazeAlgorithm;
  if (algorithm == Algorithm::recursive_backtracker) {
    // An explicit stack avoids recursion limits on long, thin input shapes.
    std::vector<int> stack{root};
    while (!stack.empty()) {
      const int cell = stack.back();
      const auto options = choices(cell, true);
      if (options.empty()) { stack.pop_back(); continue; }
      const int next = options[random.index(options.size())];
      link(tree, cell, next); visited[next] = true; stack.push_back(next);
    }
  } else if (algorithm == Algorithm::prim) {
    std::vector<std::pair<int, int>> frontier;
    const auto extend = [&](int cell) {
      for (const int next : neighbors[cell]) if (next >= 0 && !visited[next]) frontier.emplace_back(cell, next);
    };
    extend(root);
    while (!frontier.empty()) {
      const auto i = random.index(frontier.size());
      const auto [cell, next] = frontier[i];
      frontier[i] = frontier.back(); frontier.pop_back();
      if (visited[next]) continue;
      link(tree, cell, next); visited[next] = true; extend(next);
    }
  } else if (algorithm == Algorithm::kruskal) {
    std::vector<std::pair<int, int>> edges;
    for (const int cell : cells)
      for (const int next : neighbors[cell]) if (next > cell) edges.emplace_back(cell, next);
    random.shuffle(edges);
    std::vector<int> parent(neighbors.size()), size(neighbors.size(), 1);
    std::iota(parent.begin(), parent.end(), 0);
    const auto representative = [&](int cell) {
      while (parent[cell] != cell) { parent[cell] = parent[parent[cell]]; cell = parent[cell]; }
      return cell;
    };
    for (const auto& [cell, next] : edges) {
      int a = representative(cell), b = representative(next);
      if (a == b) continue;
      if (size[a] < size[b]) std::swap(a, b);
      parent[b] = a; size[a] += size[b]; link(tree, cell, next);
    }
  } else if (algorithm == Algorithm::aldous_broder) {
    std::size_t remaining = cells.size() - 1;
    int cell = root;
    while (remaining) {
      if (!walk_budget) return false;
      --walk_budget;
      const auto options = choices(cell, false);
      const int next = options[random.index(options.size())];
      if (!visited[next]) { visited[next] = true; --remaining; link(tree, cell, next); }
      cell = next;
    }
  } else if (algorithm == Algorithm::wilson) {
    auto starts = cells; random.shuffle(starts);
    std::vector<int> successor(neighbors.size(), -1);
    for (const int start : starts) {
      int cell = start;
      // Last exits erase loops without repeatedly searching or copying the walk.
      while (!visited[cell]) {
        if (!walk_budget) return false;
        --walk_budget;
        const auto options = choices(cell, false);
        const int next = options[random.index(options.size())];
        successor[cell] = next; cell = next;
      }
      cell = start;
      while (!visited[cell]) {
        const int next = successor[cell];
        visited[cell] = true; link(tree, cell, next); cell = next;
      }
    }
  } else return false;
  return true;
}
}  // namespace vecto::geometry::maze_detail
