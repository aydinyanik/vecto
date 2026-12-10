#pragma once

#include "vecto/core/evaluator.hpp"

#include <memory>
#include <span>

namespace vecto::core {
struct EvalContext;
// One back-to-front member of the path-level Overlap Trim, in modifier-local space.
struct OverlapTrimMember {
  std::shared_ptr<const CanonicalPath> silhouette;
  double stroke_radius{};
  // Members of one group never trim each other.
  std::size_t group{};
  double gap{};
  bool visible{true};
};
// Path-level Overlap Trim shared by the hierarchy and the graph Modifier node: each
// member is cut by every member in front of it, expanded by the gap and stroke radii.
// Returns the trimmed silhouettes in member order (empty ones included), or nothing
// with `failure` set when the native algorithm shows its source instead.
[[nodiscard]] std::optional<std::vector<std::shared_ptr<const CanonicalPath>>> trim_overlap_paths(
    std::span<const OverlapTrimMember> members, EvaluationQuality quality, const char*& failure);
// Cuts ordered members in modifier-local space; leaves their source appearance intact.
[[nodiscard]] std::vector<DrawItem> apply_overlap_trim(
    const EvalContext& eval, const Document& document,
    const GenerateModifierIntent& generate, AffineTransform generate_matrix,
    const std::vector<DrawItem>& items, EvaluationQuality quality,
    std::optional<EvaluationWarning>& warning);
}  // namespace vecto::core
