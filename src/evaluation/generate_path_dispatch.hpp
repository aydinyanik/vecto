#pragma once

#include "vecto/geometry/generate.hpp"
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace vecto::core {

// Generate-local inputs of the path-level Generate modifier algorithms. The
// hierarchy evaluator and the node-graph Modifier node share this dispatch, so a
// graph node evaluates exactly the native kind-specific algorithm.
struct GeneratePathInputs {
  const std::vector<CanonicalPath>* paths{};
  // SDF Blend logical source per path; empty gives every path its own source.
  std::span<const std::uint64_t> logical_sources;
  std::span<const Point> points;
  bool maze_rectangle_fallback{};
  std::span<const CanonicalPath> maze_cutters;
  geometry::ConnectNearestPointEffect connect_effect;
};

struct GeneratePathDispatch {
  geometry::GenerateResult generated;
  // Growth replay diagnostics; nonfatal.
  std::optional<std::string> warning;
  // Path Outline could not union several contributors; the source stays visible.
  bool aggregate_failed{};
};

[[nodiscard]] GeneratePathDispatch evaluate_generate_paths(const GeneratePathInputs& inputs,
    const GenerateModifierIntent& intent, std::size_t segment_budget,
    const geometry::GenerateEvaluationContext& context);

}  // namespace vecto::core
