#pragma once
#include "include/effects/SkRuntimeEffect.h"

namespace vecto::renderer {
// The paint layers' spectral Kubelka-Munk model (core::paint_pigment, Spectral.js
// bases) for SkSL: the per-band tables as uniforms and the split of a straight
// color into white, secondary and primary base weights. Reflectance at band i is
// max(dot(low, pigmentBasesA[i]) + dot(high, pigmentBasesB[i]), minimumReflectance),
// written inline in loops (uniform arrays take loop indices only).
extern const char kPigmentSksl[];
void set_pigment_uniforms(SkRuntimeShaderBuilder& builder);
}  // namespace vecto::renderer
