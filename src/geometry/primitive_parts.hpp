#pragma once

#include "vecto/core/canonical_path.hpp"
#include "vecto/core/document_intents.hpp"

#include <cstddef>
#include <string_view>
#include <vector>

namespace vecto::core {

// An element range of a primitive's path that a named part output selects
// (generated/<key>), in the path make_primitive_path builds.
struct PrimitivePart final {
  std::string_view key;
  std::size_t first{}, end{};
};

// The named parts of `path`: Star Tips and Valleys, Polygon Corners, Rectangle and
// Capsule Corners and edges, Gear Teeth and Roots, Arrow Tips, Barbs and Tail. Empty
// when the kind has none or `path` lacks the layout its kind builds (point-Field
// primitives, a replaced path).
[[nodiscard]] std::vector<PrimitivePart> primitive_parts(const PrimitiveIntent& primitive, const CanonicalPath& path);

}  // namespace vecto::core
