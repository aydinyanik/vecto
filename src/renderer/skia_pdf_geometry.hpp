#pragma once
#include "vecto/application/pdf_plan.hpp"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include <optional>

// Geometry of PDF plan paths as the Skia PDF adapter draws them, shared by the
// PDF writer and the Separations Preview coverage so both separate the same shapes.
namespace vecto::renderer {

[[nodiscard]] SkMatrix pdf_matrix(const core::AffineTransform& t);
[[nodiscard]] SkPath pdf_path(const core::CanonicalPath& path);

struct PdfPathGeometry final {
  SkPath path;
  SkPaint style;  // Fill, or the native stroke of a centered stroke.
};
// The path a plan path op draws: dashes applied, and inside/outside strokes turned into
// filled outlines. Nullopt when the aligned outline cannot be computed.
[[nodiscard]] std::optional<PdfPathGeometry> pdf_path_geometry(const core::CanonicalPath& path,
                                                               const application::pdf::Stroke* stroke);

}  // namespace vecto::renderer
