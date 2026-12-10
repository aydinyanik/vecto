#pragma once
#include "vecto/core/canonical_path.hpp"

namespace vecto::geometry {
// Reverse traversal within each contour, retaining segment types, closure,
// contour order, bounds, fill rule and disposable source/selection provenance.
[[nodiscard]] core::CanonicalPath reverse_path(const core::CanonicalPath& path);
}
