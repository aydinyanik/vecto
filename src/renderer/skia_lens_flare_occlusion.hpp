#pragma once
#include "include/core/SkRefCnt.h"
class SkShader;
class SkSurface;
namespace vecto::core {
struct EvaluatedEffect;
struct EvaluatedLensFlare;
struct Rect;
}
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
// Lens Flare occlusion, measured on the GPU without readback. The Mask-object
// occluder captures draw into a small coverage texture around the light's disc; one
// tiny pass combines that coverage with the Field occluders' coverage at the fixed
// sample pattern (alpha union: 1 - (1 - mask)(1 - field)) and writes the visibility V
// (R) and the visible centroid (G/B: 0.5 + 0.5 x offset in disc radii) into a 1x1
// image, returned as a shader the flare pass samples at (0.5, 0.5). Null when no
// occluder reaches the disc or no element reacts to occlusion: the flare then draws
// exactly as without occluders.
[[nodiscard]] sk_sp<SkShader> lens_flare_visibility(SkSurface&, const core::EvaluatedEffect&,
    const core::EvaluatedLensFlare&, SceneDrawMetrics&);
// Population lights (LF-4a): the same measure for every light, as a lights x 1 image
// (texel i: light i's V and visible centroid) the flare pass samples at
// (light + 0.5, 0.5). The Mask-object captures draw once into a texture over all the
// lights' discs. Null when nothing occludes any light or no element reacts.
[[nodiscard]] sk_sp<SkShader> lens_flare_population_visibility(SkSurface&, const core::EvaluatedEffect&,
    const core::EvaluatedLensFlare&, SceneDrawMetrics&);
// The Mask-object occluders' union coverage over `box` (world units) at
// `texels_per_unit` (at most 1024 texels a side), as a linear decal texture shader in
// texel coordinates; its alpha is the coverage. Null when no surface is available.
[[nodiscard]] sk_sp<SkShader> lens_flare_occluder_coverage(SkSurface&, const core::EvaluatedEffect&, core::Rect box,
    double texels_per_unit, SceneDrawMetrics&);
}
}
