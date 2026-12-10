#pragma once
#include "skia_lens_flare_textures.hpp"

namespace vecto::core {
struct LensFlareInstance;
}
namespace vecto::renderer::detail {
// One Moon instance, additively onto `canvas`, which already maps artboard units to the stage. Its
// surface is generated on the CPU once per Seed and size (512 / 1024 / 2048 px from the disc's
// stage pixels, at most four resident) and lit here every frame, so nothing is read back and
// animating Phase never bakes. A live presentation (ProgressiveDrawScope) never waits for a bake:
// it runs on a worker while the frame draws the closest surface at hand and is marked provisional.
// Any other draw bakes in place, so exports and playback warming are always complete. A Moon draws
// with the plain, single and population passes; it stays a single body and does not repeat on each
// Bright Spot.
void draw_lens_flare_moon(SkCanvas&, const core::EvaluatedLensFlare&, const core::LensFlareInstance&,
                          const LensFlareTexturePass&, SceneDrawMetrics&);
} // namespace vecto::renderer::detail
