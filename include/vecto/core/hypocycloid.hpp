#pragma once

#include "vecto/core/document_intents.hpp"

namespace vecto::core {
struct CanonicalPath;
struct PrimitivePointFields;
struct HypocycloidMember final {
  double radius{};
  std::uint32_t cusps{};
  AffineTransform to_object;
};

// Outermost first. Levels are capped at the final three-cusped member only in
// evaluation; authored counts and phase are never normalized back into intent.
[[nodiscard]] std::vector<HypocycloidMember> hypocycloid_members(const PrimitiveIntent&);
// All levels in object space; per point (primitive_paths.hpp) each sample poses them.
[[nodiscard]] CanonicalPath make_hypocycloid_path(const PrimitiveIntent&, const PrimitivePointFields* points = nullptr);
} // namespace vecto::core
