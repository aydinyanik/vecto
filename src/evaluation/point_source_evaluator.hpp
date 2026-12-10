#pragma once
#include "vecto/core/evaluator.hpp"

namespace vecto::core {
struct EvalContext;
struct PointSourceCache;
[[nodiscard]] std::shared_ptr<PointSourceCache> make_point_source_cache();
[[nodiscard]] std::shared_ptr<const EvaluatedPointSource> evaluate_point_source(
    const EvalContext&, const Document&, const Uuid&, std::span<const DrawItem>,
    PointSourceCache&, EvaluationQuality, const PointSourceResolver& = {}, const AppearanceProbeResolver& = {}, double time_seconds = 0.0, const SoundAudioResolver& = {});
// Includes source subtrees, owner ancestors, Effectors and their Field references.
[[nodiscard]] bool point_source_depends_on(
    const Document&, const Uuid& owner, std::span<const Uuid> changed,
    std::optional<Uuid> input_parent = {});
}
