#pragma once
#include "vecto/core/dimension.hpp"
#include <memory>

namespace vecto::core {
struct BendIntent;
struct BendEvaluationContext;
struct DrawItem;
// Freeze point results while the actual prepared map and its Field context are
// alive. Published geometry retains values, never callbacks into an old document.
[[nodiscard]] std::shared_ptr<const std::vector<AttachmentPoint>> attachment_point_map(
    const Document&, const BendIntent&, Rect, const BendEvaluationContext&, const DrawItem&, AffineTransform host);
}
