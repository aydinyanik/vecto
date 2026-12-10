#pragma once
#include "vecto/core/evaluator.hpp"
namespace vecto::core {
// Resolves every enabled Lens Flare FX for the current frame: the light (Point or
// Object origin plus Offset) and the Lens Center in artboard units and the sampled
// values into bounded draw instances that cover the owning `board` (artboard units,
// 0..width x 0..height), plus the Field occluders' coverage over the light's disc.
// `owner_inverse` maps world to the FX raster's owner-local frame; the board's transform
// maps its artboard units to world, so a board moved off the origin draws in place.
// Flicker, Shimmer and Sparkle read the frame's absolute time at `fps`.
void bind_lens_flare_effects(const EvalContext&, const Document&, std::vector<EvaluatedStyleProgram>&,
    AffineTransform owner_inverse, const ArtboardIntent* board, double fps);
// Where `board`'s output camera draws a 3D light object's origin (artboard units): the
// object or an ancestor is 3D. None for a 2D object, without a camera or off screen.
[[nodiscard]] std::optional<Point> spatial_light_point(const Document&, const ArtboardIntent& board, const Uuid& light);
// The stage that can feed `flare`'s Dirt Image in the same render pass: the source must
// be a top-level stage of this object's FX (any style tag in `styles`) that finishes
// before the flare's top-level stage in `style` runs. Anything else needs a capture.
[[nodiscard]] std::optional<Uuid> lens_flare_stack_dirt_stage(const std::vector<EvaluatedStyleProgram>& styles,
    const EvaluatedStyleProgram& style, const EvaluatedEffect& flare, const FxBranchSource& source,
    const std::optional<Uuid>& owner);
} // namespace vecto::core
