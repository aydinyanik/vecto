#pragma once
#include "skia_lens_flare_textures.hpp"
#include "include/core/SkMatrix.h"
class SkSurface;
namespace vecto::core {
struct EvaluatedEffect;
enum class EvaluationQuality : std::uint8_t;
}
namespace vecto::renderer::detail {
// The Image Ghost elements of one flare: reflections of the input's own highlights, drawn
// additively onto `canvas` (which maps artboard units to the stage). Each distinct Threshold,
// Softness and Recovery gets one low-resolution pyramid of the frame's highlights. Every
// reflection then gathers from it over its aperture shape, in a separate low-resolution
// buffer, so the cost follows the number of reflections and not what the image contains.
// Nothing is read back.
struct LensFlareImageGhostPass final {
  sk_sp<SkImage> input;
  SkMatrix to_pixels;  // artboard units -> stage pixels
  sk_sp<SkShader> dirt;  // the Lens Surface mask in artboard units; null: none
  int dirt_mode{};       // 1: alpha, 2: luminance
  core::EvaluationQuality quality{};
  LensFlareTexturePass lights;
};
void draw_lens_flare_image_ghosts(SkSurface&, SkCanvas&, const core::EvaluatedEffect&, const core::EvaluatedLensFlare&,
                                  const LensFlareImageGhostPass&, SceneDrawMetrics&);
}
