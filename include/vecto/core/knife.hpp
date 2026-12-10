#pragma once

#include "vecto/core/document.hpp"

namespace vecto::core {
// Roles are derived from ordered direct children, never stored on source nodes.
enum class KnifeBranchRole : std::uint8_t { none, source, cutters };
[[nodiscard]] bool is_knife(const Document& document, const Uuid& id) noexcept;
[[nodiscard]] KnifeBranchRole knife_branch_role(
    const Document& document, const Uuid& knife, const Uuid& descendant) noexcept;
[[nodiscard]] std::vector<Uuid> knife_cutter_paths(const Document& document, const Uuid& knife);
}  // namespace vecto::core
