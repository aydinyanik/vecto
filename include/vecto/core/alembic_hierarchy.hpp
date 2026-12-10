#pragma once
#include "vecto/core/spatial.hpp"
#include <span>

namespace vecto::core {
[[nodiscard]] bool alembic_parenting(const Document&, std::span<const Uuid>, const HierarchyTarget&);
// Consumes the sampled document. Only exact native TRS representations are returned.
[[nodiscard]] std::optional<TransformIntent> alembic_reparent_local(const Document&, const Uuid&, const HierarchyTarget&);
[[nodiscard]] std::string alembic_parenting_reason(const Document&, std::span<const Uuid>, const HierarchyTarget&, double frame);
} // namespace vecto::core
