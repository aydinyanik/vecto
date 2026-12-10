#pragma once
#include "include/core/SkRefCnt.h"
class SkImage;
class SkShader;
class SkSurface;
namespace vecto::core { struct EvaluatedEffect; struct Rect; }
namespace vecto::renderer::detail {
// Halftone FX: one pass that redraws `input` as a screen of tone-sized or
// tone-picked marks. Null when the shader or a required glyph atlas fails.
[[nodiscard]] sk_sp<SkShader> halftone_fx_shader(SkSurface& target, const core::EvaluatedEffect&,
    core::Rect bounds, core::Rect source_bounds, double scale, const sk_sp<SkImage>& input);
}
