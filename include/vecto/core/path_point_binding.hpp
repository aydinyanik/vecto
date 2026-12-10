#pragma once

#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"

namespace vecto::core {

[[nodiscard]] bool has_path_point_bindings(const PathIntent& path) noexcept;
[[nodiscard]] bool has_path_point_bindings(const Document& document) noexcept;
// Maps unbound curve-local points into the controller's sampled pose. Handles
// use only the linear part. An unavailable controller leaves source intent visible.
[[nodiscard]] AffineTransform path_point_binding_matrix(const Document& sampled,
    const Uuid& path, const PathPointBinding& binding) noexcept;
void transform_path_anchor(PathAnchorIntent& anchor, AffineTransform matrix) noexcept;
// Evaluation snapshots only: consumes associations so resolution is idempotent.
// The authoritative document always retains both the source points and bindings.
void apply_path_point_bindings(Document& sampled);

}  // namespace vecto::core
