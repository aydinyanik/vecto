#pragma once
#include "vecto/core/lens_flare.hpp"
#include "vecto/core/lens_flare_textures.hpp"
#include "include/core/SkColor.h"
#include "include/core/SkRefCnt.h"
#include <cstdint>
#include <vector>
class SkBlender;
class SkCanvas;
class SkImage;
class SkShader;
namespace vecto::core {
struct EvaluatedLensFlare;
}
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
// Pixels from lens_flare_textures.hpp as a mipmapped image (A8 or RGBA8); nothing is read back.
[[nodiscard]] sk_sp<SkImage> upload_lens_flare_pixels(SkCanvas&, const core::LensFlareTexturePixels&, SceneDrawMetrics&);
// The built-in Lens Flare textures (LF-5) on the GPU. Each is generated on the CPU once
// per GPU context owner (lens_flare_textures.hpp) and uploaded with mipmaps; nothing is
// read back. Optical textures: at most 16 resident (about 1.4 MB each). Surface masks:
// A8 in 512 / 1024 / 2048 px buckets from the frame's stage pixels, at most three.
[[nodiscard]] sk_sp<SkImage> lens_flare_optical_image(SkCanvas&, std::int32_t index, SceneDrawMetrics&);
[[nodiscard]] sk_sp<SkImage> lens_flare_surface_image(SkCanvas&, core::LensFlareSurface, std::int32_t seed, double stage_pixels,
                                                      SceneDrawMetrics&);

// How the flare's Textured elements meet the light: plain, the single light's
// visibility (1x1), each population light's visibility (lights x 1), or the Bright
// Spots state (skia_lens_flare_spots.hpp), with the pass's additive blender.
struct LensFlareTexturePass final {
  enum class Mode : std::uint8_t { plain, single, population, spots };
  Mode mode{Mode::plain};
  sk_sp<SkShader> visibility, spot_state, spot_color;
  bool use_visibility{};
  SkColor4f light{1, 1, 1, 1};          // the single light's working colour
  std::vector<SkColor4f> light_colors;  // population lights' working colours
  double spot_reach{}, spot_scale{1};   // how far a spot moves and grows (Bright Spots)
  sk_sp<SkBlender> blender;
};
// Draws the flare's Texture instances additively onto `canvas`, which already maps
// artboard units to the stage; one draw per instance over its own bounds in the frame.
void draw_lens_flare_textures(SkCanvas&, const core::EvaluatedLensFlare&, const LensFlareTexturePass&,
                              SceneDrawMetrics&);
} // namespace detail
} // namespace vecto::renderer
