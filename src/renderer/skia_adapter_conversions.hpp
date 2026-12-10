#pragma once

// Shared renderer-adapter conversions from authoritative core types to Skia.
// Skia types stay confined to the renderer; core types never depend on them.

#include "vecto/core/appearance.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/document_value_types.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"

#include <cstdint>

namespace vecto::renderer::detail {

[[nodiscard]] inline SkMatrix sk_matrix(const core::AffineTransform& m) noexcept {
  return SkMatrix::MakeAll(static_cast<SkScalar>(m.a), static_cast<SkScalar>(m.c),
      static_cast<SkScalar>(m.tx), static_cast<SkScalar>(m.b), static_cast<SkScalar>(m.d),
      static_cast<SkScalar>(m.ty), 0.0F, 0.0F, 1.0F);
}

[[nodiscard]] inline SkPaint::Cap sk_stroke_cap(core::StrokeCap cap) noexcept {
  return cap == core::StrokeCap::butt ? SkPaint::kButt_Cap
      : cap == core::StrokeCap::square ? SkPaint::kSquare_Cap : SkPaint::kRound_Cap;
}

[[nodiscard]] inline SkPaint::Join sk_stroke_join(core::StrokeJoin join) noexcept {
  return join == core::StrokeJoin::round ? SkPaint::kRound_Join
      : join == core::StrokeJoin::bevel ? SkPaint::kBevel_Join : SkPaint::kMiter_Join;
}

// Raster canvases never share GPU-backed caches. Cached rasters are ordinary
// textures of the context, not tied to one canvas; keying by context lets every
// flip-chain buffer share them.
[[nodiscard]] inline std::uintptr_t backend_identity(SkCanvas& canvas) noexcept {
  SkPixmap pixels;
  if (canvas.peekPixels(&pixels)) return 0;
  if (auto* context = canvas.recordingContext()) return reinterpret_cast<std::uintptr_t>(context);
  return reinterpret_cast<std::uintptr_t>(&canvas);
}

}  // namespace vecto::renderer::detail
