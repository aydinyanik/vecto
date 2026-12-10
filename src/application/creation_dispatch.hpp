#pragma once
// Shared creation-mode dispatch for hierarchy object creation
// (docs/workflows/modifier-key-creation.md). Editors supply the kind-specific
// Normal, per-root Child, per-root Sibling and Parent/wrap steps; this owns mode
// resolution, the per-root loop and derivation of the new primary selection.
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/action_result.hpp"

#include <algorithm>
#include <optional>
#include <vector>

namespace vecto::core::creation_dispatch {

// No selected roots always creates normally; SelectionAware resolves to the
// activation's documented default (Parent/wrap for Group, Layout, Live Boolean,
// hierarchy modifiers and Cloner; Normal otherwise).
[[nodiscard]] constexpr CreationMode resolve_mode(CreationMode mode, bool has_roots,
                                                  CreationMode selection_aware_mode) noexcept {
  if (!has_roots) return CreationMode::normal;
  return mode == CreationMode::selection_aware ? selection_aware_mode : mode;
}

// Selected root whose branch contains the former primary selection.
[[nodiscard]] inline std::optional<Uuid> primary_root(const Document& document,
                                                      const std::vector<Uuid>& roots,
                                                      const std::optional<Uuid>& primary) {
  if (!primary) return std::nullopt;
  const auto found = std::ranges::find_if(roots, [&](const Uuid& root) {
    for (std::optional<Uuid> node = *primary; node; node = document.parent_of(*node))
      if (*node == root) return true;
    return false;
  });
  return found == roots.end() ? std::nullopt : std::optional<Uuid>{*found};
}

struct CreatedNodes final {
  // A Child/Sibling node created for this root becomes the derived primary.
  std::optional<Uuid> primary_root;
  std::vector<Uuid> ids{};
  std::optional<Uuid> derived_primary{};
};

// Runs one resolved mode. Each step writes the created id and returns its result;
// a failed step aborts without recording further nodes. Parent/wrap output always
// becomes the derived primary.
template <class Normal, class Child, class Sibling, class Wrap>
ActionResult dispatch(CreationMode mode, const std::vector<Uuid>& roots, CreatedNodes& out,
                      Normal&& normal, Child&& child, Sibling&& sibling, Wrap&& wrap) {
  Uuid id;
  if (mode == CreationMode::child || mode == CreationMode::sibling) {
    for (const auto& root : roots) {
      ActionResult result = mode == CreationMode::child ? child(root, id) : sibling(root, id);
      if (!result.ok) return result;
      out.ids.push_back(id);
      if (out.primary_root == root) out.derived_primary = id;
    }
    return {true, {}};
  }
  ActionResult result = mode == CreationMode::normal ? normal(id) : wrap(id);
  if (!result.ok) return result;
  out.ids.push_back(id);
  if (mode != CreationMode::normal) out.derived_primary = id;
  return result;
}

// Created nodes replace the selection; the derived primary (else the first node)
// becomes primary.
inline void select_created(SelectionState& selection, const CreatedNodes& out) {
  selection.ordered = out.ids;
  selection.primary = out.derived_primary ? out.derived_primary
                                          : std::optional<Uuid>{out.ids.front()};
  selection.range_anchor = selection.primary;
}

}  // namespace vecto::core::creation_dispatch
