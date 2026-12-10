#pragma once
#include "skia_scene_draw_internal.hpp"
#include "include/effects/SkRuntimeEffect.h"
#include <array>

namespace vecto::renderer::detail {
// Raster pixels -> pattern cells and back. Screen means composition coordinates.
struct DitherMapping {
  std::array<float, 4> linear;
  std::array<float, 2> translation;
  std::array<float, 4> inverse;
  std::array<float, 2> inverse_translation;
};
DitherMapping dither_mapping(const core::EvaluatedEffect&, core::Rect,
                             double, core::AffineTransform);
void bind_dither_colors(SkRuntimeEffectBuilder&, const core::EvaluatedEffect&);
sk_sp<SkRuntimeEffect> compile_dither(const char* body);
sk_sp<SkShader> dither_diffusion_shader(SkSurface&, const core::EvaluatedEffect&,
    const DitherMapping&, const sk_sp<SkImage>&, SceneDrawMetrics&);
}
