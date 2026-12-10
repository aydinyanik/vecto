#pragma once

#include "vecto/core/document_value_types.hpp"
#include <memory>
#include <optional>

class SkPath;
class SkCanvas;
namespace vecto::core { struct DrawItem; struct EvaluatedEffect; }
namespace vecto::renderer {
// Exact evaluated vector coverage where it can be represented by opaque fills
// and ordinary strokes. Null selects the actual current FX input's GPU alpha.
[[nodiscard]] std::shared_ptr<const SkPath> spectral_boundary(
    const core::DrawItem&, const core::EvaluatedEffect&);
[[nodiscard]] std::shared_ptr<const SkPath> spectral_input_boundary(const core::DrawItem&);
// Keep visible light at device density instead of fitting its whole travel
// envelope into one texture. Null preserves a dependent FX stack's full domain.
[[nodiscard]] std::optional<core::Rect> spectral_viewport_bounds(SkCanvas&, const core::DrawItem&, core::Rect,
    bool exact_scope_boundary = false);
}
