#include "document_hierarchy_validation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
namespace vecto::core {
bool valid_document_hierarchy(const Document& document, std::unordered_set<Uuid>& owned) {
  auto walk = [&](auto&& self, const Uuid& node, const std::optional<Uuid>& expected,
                  std::unordered_set<Uuid>& path) -> bool {
    if (!document.contains_node(node) || document.parent_of(node) != expected || !owned.insert(node).second ||
        !path.insert(node).second) return false;
    if (const auto* children = document.children_of(node)) {
      for (const auto& child : *children) if (!self(self, child, node, path)) return false;
    }
    path.erase(node);
    return true;
  };
  for (const auto& board : document.artboards()) {
    std::unordered_set<Uuid> path;
    for (const auto& root : board.children) if (!walk(walk, root, std::nullopt, path)) return false;
  }
  return true;
}
}
