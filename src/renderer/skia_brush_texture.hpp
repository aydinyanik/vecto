#pragma once
#include "vecto/geometry/brush.hpp"

#include "include/core/SkImage.h"
#include "include/core/SkRefCnt.h"
#include "include/core/SkShader.h"

class SkCanvas;
struct SkRect;

namespace vecto::renderer::detail {
// A runtime shader producing a brush's texture-mask alpha in owner-local
// coordinates; mirrors geometry::brush_texture_alpha. Null when unavailable.
[[nodiscard]] sk_sp<SkShader> brush_texture_shader(const geometry::BrushTextureMask& mask);
// An embedded grain or tip image as a one-channel raster image, cached by content
// within a byte budget so Ganesh keeps one uploaded texture across edits.
[[nodiscard]] sk_sp<SkImage> brush_image(const core::BrushTextureImage& image);
// Masks already drawn brush marks inside the current layer. The marks are
// multiplied by the mask, or, for dry stroke grain (`buildup`), their coverage
// fills the mask's contact as core::brush_grain_buildup does.
void apply_brush_texture(SkCanvas& canvas, const sk_sp<SkShader>& mask, const SkRect& bounds, bool buildup = false);
}  // namespace vecto::renderer::detail
