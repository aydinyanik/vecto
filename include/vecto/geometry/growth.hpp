#pragma once

#include "vecto/geometry/generate.hpp"

namespace vecto::geometry {

struct GrowthResult final {
  GenerateResult geometry;
  std::optional<std::string> warning;
};

// Inputs and Field queries are generator-local. Growth is a deterministic replay
// from authored seeds, independent of timeline scrub direction and cache history.
[[nodiscard]] GrowthResult evaluate_growth(
    std::span<const core::CanonicalPath> curves, std::span<const core::Point> points,
    const core::GenerateModifierIntent& intent, std::size_t maximum_segments = 100'000,
    const GenerateEvaluationContext& context = {});

} // namespace vecto::geometry
