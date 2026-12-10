#pragma once
#include "include/core/SkRefCnt.h"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
#include <memory>
class SkImage;
class SkPath;
class SkSurface;
namespace vecto::core { struct DrawItem; struct EvaluatedEffect; }
namespace vecto::renderer {
[[nodiscard]] bool draw_spectral_refraction(SkSurface&, const sk_sp<SkImage>&,
    const core::DrawItem&, const core::EvaluatedEffect&, core::Rect,
    double raster_scale, core::EvaluationQuality, std::shared_ptr<const SkPath> scope_boundary = {});
}
