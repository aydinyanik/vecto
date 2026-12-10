#pragma once

#include "vecto/core/canonical_path.hpp"
#include "vecto/core/document_intents.hpp"

namespace vecto::core {

// Shared local geometry for drawing and intrinsic Layout measurement. Bounds
// follow the actual outline, including rounded tips, rather than the radius box.
[[nodiscard]] CanonicalPath make_star_path(const PrimitiveIntent& primitive);

} // namespace vecto::core
