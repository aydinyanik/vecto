#include "vecto/core/knife.hpp"
#include "vecto/core/document_intents.hpp"

namespace vecto::core {
bool is_knife(const Document& document, const Uuid& id) noexcept {
  const auto* value = document.find_generate_modifier(id);
  return value && value->kind == GenerateModifierKind::knife;
}

KnifeBranchRole knife_branch_role(const Document& document, const Uuid& knife,
    const Uuid& descendant) noexcept {
  if (!is_knife(document, knife)) return KnifeBranchRole::none;
  const auto* children = document.children_of(knife);
  if (!children || children->empty()) return KnifeBranchRole::none;
  for (std::optional<Uuid> id = descendant; id; id = document.parent_of(*id)) {
    if (document.parent_of(*id) == knife)
      return *id == children->back() ? KnifeBranchRole::cutters : KnifeBranchRole::source;
    if (*id == knife) break;
  }
  return KnifeBranchRole::none;
}

std::vector<Uuid> knife_cutter_paths(const Document& document, const Uuid& knife) {
  std::vector<Uuid> result;
  if (!is_knife(document, knife)) return result;
  for (const auto& path : document.paths())
    if (knife_branch_role(document, knife, path.id) == KnifeBranchRole::cutters) result.push_back(path.id);
  return result;
}
}  // namespace vecto::core
