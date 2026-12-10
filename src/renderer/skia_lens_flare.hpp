#pragma once
#include "include/core/SkRefCnt.h"
class SkImage;
class SkSurface;
#include <cstdint>
namespace vecto::core {
enum class EvaluationQuality : std::uint8_t;
struct EvaluatedEffect;
struct Rect;
}
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
// Lens Flare: draws the evaluated flare instances (artboard units) into the stage
// surface (pixels of `bounds` at `scale`) as one linear-light runtime-effect pass
// over the instances' bounded union. Output alpha is the flare's luminance
// coverage, so the result composites like light. Image + Flare with the Normal FX
// Blend adds the flare to the input in the same pass; any other Blend, and Flare
// Only, draw the flare alone (the shared FX Blend then mixes it with the input,
// except Flare Only, which replaces it). `stack_dirt` is the output of the earlier stage
// feeding a live Dirt Image (EvaluatedEffect::lens_flare_dirt_stage), else null.
[[nodiscard]] bool draw_lens_flare_stage(SkSurface&, const core::EvaluatedEffect&, core::Rect bounds, double scale,
    core::EvaluationQuality, const sk_sp<SkImage>& stack_dirt, const sk_sp<SkImage>& input, SceneDrawMetrics&);
// True when the stage output must not be composited with the input by the FX Blend.
[[nodiscard]] bool lens_flare_replaces_input(const core::EvaluatedEffect&) noexcept;
}
}
