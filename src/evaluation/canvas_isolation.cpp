#include "vecto/core/canvas_isolation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"

#include <algorithm>

namespace vecto::core {
std::optional<Uuid> CanvasIsolation::root_for(const Document& document, const Uuid& owner) const {
  if (!active()) return std::nullopt;
  std::optional<Uuid> result;
  for (auto node = std::optional{owner}; node; node = document.parent_of(*node)) {
    if (std::ranges::find(roots, *node) != roots.end()) result = node;
    if (mode == CanvasIsolationMode::selected) break;
  }
  return result;
}

bool CanvasIsolation::contains(const Document& document, const Uuid& owner) const {
  return !active() || root_for(document, owner).has_value();
}

bool CanvasIsolation::visible(const Document& document, const Uuid& owner) const {
  return active() ? document.object_of(owner) && contains(document, owner) : document.effective_visibility(owner);
}

std::vector<Uuid> CanvasIsolation::roots_for_artboard(const Document& document, const Uuid& artboard) const {
  std::vector<Uuid> result;
  if (!active()) return result;
  for (const auto& root : roots) {
    const auto* board = document.owning_artboard(root);
    if (!board || board->id != artboard || root_for(document, root) != root) continue;
    result.push_back(root);
  }
  return result;
}
}  // namespace vecto::core
