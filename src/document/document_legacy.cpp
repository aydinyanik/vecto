#include "vecto/core/document.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace vecto::core {

NodeId Document::create_node(std::string name, std::optional<NodeId> parent) {
  if (parent && find(*parent) == nullptr) {
    throw std::invalid_argument("parent must identify a node in this document");
  }
  const NodeId id{next_id_++};
  legacy_nodes_.push_back(NodeIntent{id, std::move(name), parent});
  return id;
}

const NodeIntent* Document::find(NodeId id) const noexcept {
  const auto found = std::ranges::find(legacy_nodes_, id, &NodeIntent::id);
  return found == legacy_nodes_.end() ? nullptr : &*found;
}

std::size_t Document::size() const noexcept { return legacy_nodes_.size(); }

std::string_view foundation_contract() noexcept {
  return "store intent; evaluate results; render disposable caches";
}

}  // namespace vecto::core
