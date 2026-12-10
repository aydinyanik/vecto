#pragma once

#include "vecto/core/document.hpp"

#include <cstdint>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace vecto::core {

// Forward edges from the same declarations used by incremental evaluation.
[[nodiscard]] std::vector<Uuid> node_dependencies(const Document&, const Uuid&);

// Nodes in insertion order with constant-time membership.
class NodeSet final {
 public:
  NodeSet() = default;
  explicit NodeSet(std::span<const Uuid> nodes) {
    for (const auto& id : nodes) insert(id);
  }
  bool insert(const Uuid& id) {
    if (!members_.insert(id).second) return false;
    order_.push_back(id);
    return true;
  }
  [[nodiscard]] bool contains(const Uuid& id) const { return members_.contains(id); }
  [[nodiscard]] auto begin() const noexcept { return order_.begin(); }
  [[nodiscard]] auto end() const noexcept { return order_.end(); }
  [[nodiscard]] std::size_t size() const noexcept { return order_.size(); }
  [[nodiscard]] bool empty() const noexcept { return order_.empty(); }
  [[nodiscard]] const Uuid& operator[](std::size_t index) const noexcept { return order_[index]; }

 private:
  std::vector<Uuid> order_;
  std::unordered_set<Uuid> members_;
};

// Reverse reference edges between document nodes, so an edit finds the nodes
// that consume it without scanning every consumer.
//
// A dependent consumes a target's evaluated geometry: the edge fires when the
// target, one of its ancestors, or one of its descendants changes. A self edge
// makes a node re-evaluate when an ancestor changes. Each consumer kind
// declares its edges in dependency_index.cpp; a new feature dependency is a new
// declaration there, not a new scan.
//
// The index is rebuilt when the document or its structural revision changes.
// Reference edits are not structural, so sync() redeclares the edges of every
// node changed since the last sync and rebuilds when any of them differ, or when a
// changed node's names differ while Selection Set Field name rows depend on names.
class DependencyIndex final {
 public:
  void sync(const Document& document);
  void reset() noexcept { built_ = false; }

  // Breadth-first: adds every node that depends on a node in `dirty`, directly
  // or transitively, and calls `reached` once per addition in discovery order.
  // A dirty node with a self edge is reached too, so it re-evaluates even when
  // it was dirty from the start.
  template <class Reached>
  void propagate(const Document& document, NodeSet& dirty, Reached&& reached) const {
    std::vector<Uuid> found;
    for (std::size_t next = 0; next < dirty.size(); ++next) {
      const Uuid node = dirty[next];
      found.clear();
      collect_dependents(document, node, found);
      for (const auto& id : found)
        if (dirty.insert(id) || id == node) reached(id);
    }
  }
  [[nodiscard]] bool has_dependents(const Document& document, const Uuid& node) const;

 private:
  using Edges = std::unordered_map<Uuid, std::vector<Uuid>>;
  void rebuild(const Document& document);
  void collect_dependents(const Document& document, const Uuid& node, std::vector<Uuid>& out) const;

  Edges declared_;     // dependent -> targets, in declaration order
  Edges by_target_;    // target -> dependents
  Edges by_ancestor_;  // strict ancestor of a target -> dependents
  // Name signatures (selection_name_signature) of every node while a Selection Set
  // Field's name rows choose its targets: renaming one changes those targets.
  std::unordered_map<Uuid, std::size_t> names_;
  Uuid document_;
  std::uint64_t structural_revision_{};
  std::uint64_t mutation_revision_{};
  bool built_{};
};

}  // namespace vecto::core
