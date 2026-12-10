#pragma once
#include "vecto/core/appearance_probe.hpp"
class GrDirectContext;
namespace vecto::core { class ResourceBudget; }

namespace vecto::renderer {
[[nodiscard]] core::AppearanceProbeResult sample_appearance(
     const core::EvaluatedScene&, std::span<const core::Point> document_positions);
[[nodiscard]] core::AppearanceProbeResult sample_appearance_on_context(
    const core::EvaluatedScene&, std::span<const core::Point>, GrDirectContext*,
    const core::ResourceBudget* budget = nullptr);
[[nodiscard]] core::AppearanceProbeResult sample_appearance_with_effects(
    const core::EvaluatedScene&, std::span<const core::Point>);
[[nodiscard]] core::AppearanceProbeResult sample_appearance_with_effects(
    const core::EvaluatedScene&, std::span<const core::Point>, const core::ResourceBudget*);
// Without a completion callback, output evaluation waits for an exact result.
// Desktop callers receive a pending result and an invalidation on completion.
[[nodiscard]] core::AppearanceProbeRenderer make_appearance_renderer(
    std::function<void(const core::Uuid&)> image_ready = {}, const core::ResourceBudget* budget = nullptr);
}
